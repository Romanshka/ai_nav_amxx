#include "pathfinder/astar.h"
#include "core/hl_utils.h"
#include "amxxmodule.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace ainav {

bool AStarSolver::isEdgeAllowed(const NavEdge& e, const NavQueryFlags& flags, float currentGameTime) const {
    if (e.flags & EDGE_DEAD) return false;
    if ((e.flags & EDGE_SPECIAL) && !flags.canSpecial) return false;
    if (!flags.ignoreTempBlocks && e.blockedUntil > currentGameTime) return false;

    switch (e.type) {
        case EdgeType::Walk:     return true;
        case EdgeType::Crouch:   return flags.canCrouch;
        case EdgeType::Spline:   return flags.canSurf;
        case EdgeType::Ladder:   return flags.canLadder;
        case EdgeType::Teleport: return flags.canTeleport;
        case EdgeType::Platform: return flags.canPlatform;
    }
    return true;
}

float AStarSolver::computeEdgeCost(uint32_t edgeIdx, const NavEdge& e, const NavQueryFlags& flags) const {
    float typeMult = 1.0f;
    float baseLen = e.length;

    switch (e.type) {
        case EdgeType::Walk:     typeMult = 1.00f; break;
        case EdgeType::Crouch:   typeMult = 1.35f; break;
        case EdgeType::Spline:   typeMult = 1.25f; break;
        case EdgeType::Ladder:   typeMult = 1.40f; break;
        case EdgeType::Teleport: typeMult = 1.00f; baseLen = 25.0f; break;
        case EdgeType::Platform: typeMult = 2.00f; break;
    }

    float confidence = 1.0f;
    if (e.hits <= 1)       confidence = 1.30f;
    else if (e.hits < 5)   confidence = 1.10f;
    else if (e.hits < 15)  confidence = 0.95f;
    else                   confidence = 0.78f;

    float cost = baseLen * typeMult * confidence;

    // Детерминированный шум маршрута для конкретного NPC (>= 1.0f, чтобы не ломать эвристику A*)
    if (flags.pathNoise > 0.001f) {
        uint32_t h = (edgeIdx + 1u) * 2654435761u ^ (flags.npcSeed + 1u) * 2246822519u;
        h ^= h >> 15;
        h *= 0x85ebca6bu;
        float rnd01 = static_cast<float>(h & 0xFFFFu) / 65535.0f;
        cost *= (1.0f + rnd01 * flags.pathNoise);
    }

    // Штраф за перегруженность узла другими NPC (чтобы толпа разделялась по разным дорогам)
    if (flags.nodeCrowd && e.toId < flags.nodeCrowd->size()) {
        uint16_t crowd = (*flags.nodeCrowd)[e.toId];
        if (crowd > 0) {
            cost += static_cast<float>(crowd) * 140.0f;
        }
    }

    if (e.flags & EDGE_SPECIAL) {
        cost = cost * 10.0f + 2000.0f;
    }

    return cost;
}

uint32_t AStarSolver::findBestNodeNear(const NavGraph& graph, const float pos[3], const NavQueryFlags& flags, float maxRadius) const {
    const auto& nodes = graph.nodes();
    const auto& edges = graph.edges();
    const auto& out = graph.outEdges();

    float searchPos[3] = { pos[0], pos[1], pos[2] };
    float downEnd[3]   = { pos[0], pos[1], pos[2] - 256.0f };
    TraceResult tr{};
    TRACE_HULL(searchPos, downEnd, ignore_monsters, head_hull, nullptr, &tr);
    if (tr.flFraction < 1.0f && !tr.fStartSolid) {
        searchPos[2] = tr.vecEndPos[2] + 18.0f;
    }

    auto searchRadius = [&](float radius) -> uint32_t {
        if (radius > maxRadius) radius = maxRadius;
        uint32_t best = INVALID_NODE;
        float bestScore = radius * radius * 4.0f;

        graph.grid().queryBox(searchPos, radius, [&](uint32_t id) {
            if (id >= nodes.size()) return;
            const NavNode& n = nodes[id];
            if (!flags.canCrouch && (n.flags & NODE_CROUCH)) return;

            float dSq = hl::distSq3D(searchPos, n.pos);
            if (dSq > radius * radius) return;

            bool hasLive = false;
            for (uint32_t eIdx : out[id]) {
                if (eIdx < edges.size() && !(edges[eIdx].flags & EDGE_DEAD)) {
                    hasLive = true;
                    break;
                }
            }

            float score = dSq;
            if (!hasLive) score += 10000.0f;
            if (score < bestScore) {
                bestScore = score;
                best = id;
            }
        });
        return best;
    };

    uint32_t id = searchRadius(110.0f);
    if (id != INVALID_NODE || maxRadius <= 110.0f) return id;
    id = searchRadius(260.0f);
    if (id != INVALID_NODE || maxRadius <= 260.0f) return id;
    return searchRadius(maxRadius);
}

PathResult AStarSolver::findPath(
    const NavGraph& graph,
    const float startPos[3],
    const float goalPos[3],
    const NavQueryFlags& flags,
    float currentGameTime
) {
    PathResult res;
    const auto& nodes = graph.nodes();
    const auto& edges = graph.edges();
    const auto& out = graph.outEdges();

    if (nodes.empty()) {
        res.failReason = PathFailReason::NoStartNode;
        return res;
    }

    uint32_t startId = findBestNodeNear(graph, startPos, flags, 480.0f);
    if (startId == INVALID_NODE) {
        res.failReason = PathFailReason::NoStartNode;
        return res;
    }

    uint32_t goalId = findBestNodeNear(graph, goalPos, flags, flags.maxGoalSnapDist);
    if (goalId == INVALID_NODE) {
        res.failReason = PathFailReason::NoGoalNode;
        return res;
    }

    res.startNode = startId;
    res.goalNode = goalId;

    if (startId == goalId) {
        res.success = true;
        return res;
    }

    size_t nCount = nodes.size();
    if (m_visitedGen.size() < nCount) {
        m_visitedGen.assign(nCount, 0);
        m_closedGen.assign(nCount, 0);
        m_gScore.assign(nCount, 0.0f);
        m_cameFromNode.assign(nCount, INVALID_NODE);
        m_cameFromEdge.assign(nCount, INVALID_EDGE);
    }

    m_gen++;
    if (m_gen == 0) {
        std::fill(m_visitedGen.begin(), m_visitedGen.end(), 0);
        std::fill(m_closedGen.begin(), m_closedGen.end(), 0);
        m_gen = 1;
    }
    m_openHeap.clear();

    bool hasTeleports = false;
    if (flags.canTeleport) {
        for (const auto& n : nodes) {
            if (n.flags & NODE_TELEPORT) {
                hasTeleports = true;
                break;
            }
        }
    }
    const float hScale = hasTeleports ? 0.35f : 0.75f;
    const float* goalP = nodes[goalId].pos;

    m_visitedGen[startId] = m_gen;
    m_gScore[startId] = 0.0f;
    m_cameFromNode[startId] = INVALID_NODE;
    m_cameFromEdge[startId] = INVALID_EDGE;

    m_openHeap.push_back({ hl::dist3D(nodes[startId].pos, goalP) * hScale, startId });
    std::push_heap(m_openHeap.begin(), m_openHeap.end(), std::greater<HeapItem>{});

    bool found = false;
    while (!m_openHeap.empty()) {
        std::pop_heap(m_openHeap.begin(), m_openHeap.end(), std::greater<HeapItem>{});
        HeapItem cur = m_openHeap.back();
        m_openHeap.pop_back();

        uint32_t u = cur.nodeId;
        if (m_closedGen[u] == m_gen) continue;
        m_closedGen[u] = m_gen;
        res.expandedNodes++;

        if (u == goalId) {
            found = true;
            break;
        }

        float curG = m_gScore[u];
        for (uint32_t edgeIdx : out[u]) {
            if (edgeIdx == flags.excludeEdgeIdx) continue;
            const NavEdge& e = edges[edgeIdx];
            uint32_t v = e.toId;
            if (v >= nCount || m_closedGen[v] == m_gen) continue;
            if (!isEdgeAllowed(e, flags, currentGameTime)) continue;

            float tentativeG = curG + computeEdgeCost(edgeIdx, e, flags);
            if (m_visitedGen[v] != m_gen || tentativeG < m_gScore[v]) {
                m_visitedGen[v] = m_gen;
                m_gScore[v] = tentativeG;
                m_cameFromNode[v] = u;
                m_cameFromEdge[v] = edgeIdx;

                float f = tentativeG + hl::dist3D(nodes[v].pos, goalP) * hScale;
                m_openHeap.push_back({ f, v });
                std::push_heap(m_openHeap.begin(), m_openHeap.end(), std::greater<HeapItem>{});
            }
        }
    }

    if (!found) {
        res.failReason = PathFailReason::Unreachable;
        return res;
    }

    res.success = true;
    res.totalCost = m_gScore[goalId];

    uint32_t curNode = goalId;
    while (curNode != startId && curNode != INVALID_NODE) {
        PathStep step;
        step.fromNode = m_cameFromNode[curNode];
        step.toNode = curNode;
        step.edgeIdx = m_cameFromEdge[curNode];
        res.steps.push_back(step);
        curNode = step.fromNode;
    }
    std::reverse(res.steps.begin(), res.steps.end());
    return res;
}

bool AStarSolver::findRandomWaypoint(
    const NavGraph& graph,
    const float origin[3],
    float minDist,
    float maxDist,
    int wpFlags,
    int minHits,
    float currentGameTime,
    float outPos[3]
) {
    const auto& nodes = graph.nodes();
    const auto& edges = graph.edges();
    const auto& out = graph.outEdges();
    if (nodes.empty()) return false;

    auto nextRand = [&]() -> uint32_t {
        uint32_t x = m_rngState ^ static_cast<uint32_t>(gpGlobals->time * 1000.0f);
        if (x == 0) x = 0x9E3779B9u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        m_rngState = x;
        return x;
    };

    bool noCrouchEnd = (wpFlags & AI_WP_NO_CROUCH_END) != 0;
    int reqHits = (wpFlags & AI_WP_POPULAR_ONLY) ? (std::max)(minHits, 3) : minHits;

    // Если maxDist < 0 — берём случайный узел по всей карте без привязки к достижимости от origin
    m_wpCandidates.clear();
    if (maxDist < 0.0f) {
        for (uint32_t i = 0; i < nodes.size(); ++i) {
            const NavNode& n = nodes[i];
            if (noCrouchEnd && (n.flags & NODE_CROUCH)) continue;
            if (static_cast<int>(n.hits) < reqHits) continue;
            if (minDist > 0.0f && hl::dist3D(origin, n.pos) < minDist) continue;
            m_wpCandidates.push_back(i);
        }
        if (m_wpCandidates.empty()) return false;
        uint32_t pick = m_wpCandidates[nextRand() % m_wpCandidates.size()];
        hl::copyVec(nodes[pick].pos, outPos);
        return true;
    }

    NavQueryFlags qf;
    qf.canCrouch   = (wpFlags & AI_WP_ALLOW_CROUCH) != 0;
    qf.canSurf     = (wpFlags & AI_WP_ALLOW_JUMP) != 0;
    qf.canLadder   = (wpFlags & AI_WP_ALLOW_LADDER) != 0;
    qf.canTeleport = (wpFlags & AI_WP_ALLOW_TELEPORT) != 0;
    qf.canPlatform = (wpFlags & AI_WP_ALLOW_PLATFORM) != 0;
    qf.canSpecial  = (wpFlags & AI_WP_ALLOW_SPECIAL) != 0;

    uint32_t startId = findBestNodeNear(graph, origin, qf, 480.0f);
    if (startId == INVALID_NODE) return false;

    size_t nCount = nodes.size();
    if (m_visitedGen.size() < nCount) {
        m_visitedGen.assign(nCount, 0);
        m_closedGen.assign(nCount, 0);
        m_gScore.assign(nCount, 0.0f);
        m_cameFromNode.assign(nCount, INVALID_NODE);
        m_cameFromEdge.assign(nCount, INVALID_EDGE);
    }

    m_gen++;
    if (m_gen == 0) {
        std::fill(m_visitedGen.begin(), m_visitedGen.end(), 0);
        std::fill(m_closedGen.begin(), m_closedGen.end(), 0);
        m_gen = 1;
    }
    m_openHeap.clear();

    bool usePathDist = (wpFlags & AI_WP_PATH_DIST) != 0;
    float expandCap = (maxDist > 0.0f) ? (usePathDist ? maxDist : maxDist * 2.2f) : 12000.0f;

    m_visitedGen[startId] = m_gen;
    m_gScore[startId] = 0.0f;
    m_openHeap.push_back({ 0.0f, startId });
    std::push_heap(m_openHeap.begin(), m_openHeap.end(), std::greater<HeapItem>{});

    uint32_t expanded = 0;
    while (!m_openHeap.empty() && expanded < 1400) {
        std::pop_heap(m_openHeap.begin(), m_openHeap.end(), std::greater<HeapItem>{});
        HeapItem cur = m_openHeap.back();
        m_openHeap.pop_back();

        uint32_t u = cur.nodeId;
        if (m_closedGen[u] == m_gen) continue;
        m_closedGen[u] = m_gen;
        expanded++;

        float pathDist = m_gScore[u];
        if (u != startId) {
            const NavNode& n = nodes[u];
            bool ok = true;
            if (noCrouchEnd && (n.flags & NODE_CROUCH)) ok = false;
            if (static_cast<int>(n.hits) < reqHits) ok = false;

            if (ok) {
                float d = usePathDist ? pathDist : hl::dist3D(origin, n.pos);
                if (d >= minDist && (maxDist <= 0.0f || d <= maxDist)) {
                    m_wpCandidates.push_back(u);
                }
            }
        }

        if (pathDist >= expandCap) continue;

        for (uint32_t edgeIdx : out[u]) {
            const NavEdge& e = edges[edgeIdx];
            uint32_t v = e.toId;
            if (v >= nCount || m_closedGen[v] == m_gen) continue;
            if (!isEdgeAllowed(e, qf, currentGameTime)) continue;

            float stepLen = (e.type == EdgeType::Teleport) ? 25.0f : e.length;
            float nextDist = pathDist + stepLen;
            if (nextDist > expandCap) continue;

            if (m_visitedGen[v] != m_gen || nextDist < m_gScore[v]) {
                m_visitedGen[v] = m_gen;
                m_gScore[v] = nextDist;
                m_openHeap.push_back({ nextDist, v });
                std::push_heap(m_openHeap.begin(), m_openHeap.end(), std::greater<HeapItem>{});
            }
        }
    }

    if (m_wpCandidates.empty()) return false;
    uint32_t pick = m_wpCandidates[nextRand() % m_wpCandidates.size()];
    hl::copyVec(nodes[pick].pos, outPos);
    return true;
}

void PathQueue::processFrame(AStarSolver& solver, const NavGraph& graph, float gameTime, int maxQueriesPerFrame, double maxMsBudget) {
    if (m_queue.empty()) return;

    auto tStart = std::chrono::steady_clock::now();
    int done = 0;

    while (!m_queue.empty() && done < maxQueriesPerFrame) {
        PathRequest req = std::move(m_queue.front());
        m_queue.pop_front();

        PathResult res = solver.findPath(graph, req.startPos, req.goalPos, req.flags, gameTime);
        if (!res.success && req.allowSpecialFallback && !req.flags.canSpecial) {
            req.flags.canSpecial = true;
            res = solver.findPath(graph, req.startPos, req.goalPos, req.flags, gameTime);
        }
        if (req.callback) {
            req.callback(req.npcId, res);
        }
        done++;

        auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
        if (elapsed >= maxMsBudget) break;
    }
}

} // namespace ainav