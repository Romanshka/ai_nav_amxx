#include "core/nav_graph.h"
#include "core/hl_utils.h"
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>

namespace ainav {

void NavGraph::clear() {
    m_nodes.clear();
    m_edges.clear();
    m_outEdges.clear();
    m_splinePoints.clear();
    m_grid.clear();
    m_createdTime = static_cast<uint32_t>(std::time(nullptr));
    m_dirty = false;
}

uint32_t NavGraph::addNode(const float pos[3], uint16_t flags, uint32_t now, uint32_t maxNodes) {
    if (m_nodes.size() >= maxNodes) {
        return INVALID_NODE;
    }

    NavNode node;
    node.id = static_cast<uint32_t>(m_nodes.size());
    node.pos[0] = pos[0];
    node.pos[1] = pos[1];
    node.pos[2] = pos[2];
    node.flags = flags;
    node.hits = 1;
    node.lastSeen = now;

    m_nodes.push_back(node);
    m_outEdges.emplace_back();
    m_grid.insert(node.id, node.pos);
    m_dirty = true;
    return node.id;
}

uint32_t NavGraph::findNearestNode(const float pos[3], float maxRadius, uint16_t requiredFlags) const {
    uint32_t bestId = INVALID_NODE;
    float bestDistSq = maxRadius * maxRadius;

    m_grid.queryBox(pos, maxRadius, [&](uint32_t id) {
        if (id >= m_nodes.size()) return;
        const auto& n = m_nodes[id];
        if (requiredFlags != 0 && (n.flags & requiredFlags) != requiredFlags) return;

        float dSq = hl::distSq3D(pos, n.pos);
        if (dSq <= bestDistSq) {
            bestDistSq = dSq;
            bestId = id;
        }
    });

    return bestId;
}

uint32_t NavGraph::addOrReinforceEdge(
    uint32_t fromId,
    uint32_t toId,
    EdgeType type,
    uint8_t flags,
    float length,
    const std::vector<SplinePoint>* spline,
    uint32_t now,
    uint32_t maxEdges
) {
    if (fromId == INVALID_NODE || toId == INVALID_NODE || fromId == toId) {
        return INVALID_EDGE;
    }
    if (fromId >= m_nodes.size() || toId >= m_nodes.size()) {
        return INVALID_EDGE;
    }

    for (uint32_t edgeIdx : m_outEdges[fromId]) {
        NavEdge& e = m_edges[edgeIdx];
        if (e.toId == toId && e.type == type) {
            if (e.flags & EDGE_DEAD) continue;
            if (e.hits < 65535) e.hits++;
            e.lastUsed = now;
            if (m_nodes[toId].hits < 65535) m_nodes[toId].hits++;
            m_nodes[toId].lastSeen = now;
            m_dirty = true;
            return edgeIdx;
        }
    }

    if (m_edges.size() >= maxEdges) {
        return INVALID_EDGE;
    }

    NavEdge edge;
    edge.fromId = fromId;
    edge.toId = toId;
    edge.type = type;
    edge.flags = flags;
    edge.hits = 1;
    edge.length = (length > 0.1f) ? length : hl::dist3D(m_nodes[fromId].pos, m_nodes[toId].pos);
    edge.lastUsed = now;

    if (spline && !spline->empty()) {
        edge.splineOffset = static_cast<uint32_t>(m_splinePoints.size());
        edge.splineCount = static_cast<uint16_t>((std::min<size_t>)(spline->size(), 65535));
        m_splinePoints.insert(m_splinePoints.end(), spline->begin(), spline->begin() + edge.splineCount);
    }

    uint32_t newIdx = static_cast<uint32_t>(m_edges.size());
    m_edges.push_back(edge);
    m_outEdges[fromId].push_back(newIdx);

    if (m_nodes[toId].hits < 65535) m_nodes[toId].hits++;
    m_nodes[toId].lastSeen = now;
    m_dirty = true;
    return newIdx;
}

void NavGraph::reportEdgeOutcome(uint32_t edgeIdx, bool success, bool allowPrune) {
    if (edgeIdx >= m_edges.size()) return;
    NavEdge& e = m_edges[edgeIdx];

    if (success) {
        e.failCount = 0;
        return;
    }

    if (!allowPrune) return;
    if (e.failCount < 65535) e.failCount++;

    uint16_t threshold = (e.hits <= 3) ? 3 : 6;
    if (e.failCount >= threshold && !(e.flags & EDGE_DEAD)) {
        e.flags |= EDGE_DEAD;
        m_dirty = true;
    }
}

void NavGraph::connectNearbyWalkable(uint32_t nodeId, float maxDist, bool crouch, edict_t* skip, uint32_t now, uint32_t maxEdges) {
    if (nodeId >= m_nodes.size()) return;

    struct Candidate {
        uint32_t id;
        float distSq;
    };
    std::vector<Candidate> candidates;
    const float* origin = m_nodes[nodeId].pos;
    float maxDistSq = maxDist * maxDist;

    m_grid.queryBox(origin, maxDist, [&](uint32_t otherId) {
        if (otherId == nodeId || otherId >= m_nodes.size()) return;
        float dSq = hl::distSq3D(origin, m_nodes[otherId].pos);
        if (dSq <= maxDistSq) {
            candidates.push_back({ otherId, dSq });
        }
    });

    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.distSq < b.distSq;
    });

    int linked = 0;
    for (const auto& cand : candidates) {
        if (linked >= 4) break;

        const NavNode& other = m_nodes[cand.id];
        bool useCrouch = crouch || ((other.flags & NODE_CROUCH) != 0);

        if (hl::canWalkBetween(origin, other.pos, useCrouch, skip)) {
            float d = std::sqrt(cand.distSq);
            EdgeType et = useCrouch ? EdgeType::Crouch : EdgeType::Walk;
            addOrReinforceEdge(nodeId, cand.id, et, EDGE_NONE, d, nullptr, now, maxEdges);
            addOrReinforceEdge(cand.id, nodeId, et, EDGE_NONE, d, nullptr, now, maxEdges);
            linked++;
        }
    }
}

void NavGraph::pruneWeakEntries(uint32_t targetMaxNodes, uint32_t now) {
    if (m_nodes.size() < targetMaxNodes) return;

    constexpr uint32_t THREE_DAYS = 3 * 24 * 3600;
    std::vector<uint32_t> remap(m_nodes.size(), INVALID_NODE);
    std::vector<NavNode> newNodes;
    newNodes.reserve(m_nodes.size());

    for (size_t i = 0; i < m_nodes.size(); ++i) {
        const auto& n = m_nodes[i];
        bool keep = (n.hits >= 2) ||
                    ((n.flags & NODE_PROTECTED) != 0) ||
                    (now >= n.lastSeen && (now - n.lastSeen) < THREE_DAYS);

        if (keep) {
            remap[i] = static_cast<uint32_t>(newNodes.size());
            NavNode copy = n;
            copy.id = remap[i];
            newNodes.push_back(copy);
        }
    }

    if (newNodes.size() == m_nodes.size()) return;

    std::vector<NavEdge> newEdges;
    std::vector<SplinePoint> newSplines;
    std::vector<std::vector<uint32_t>> newOut(newNodes.size());

    for (const auto& e : m_edges) {
        if (e.flags & EDGE_DEAD) continue;
        if (e.fromId >= remap.size() || e.toId >= remap.size()) continue;
        uint32_t nf = remap[e.fromId];
        uint32_t nt = remap[e.toId];
        if (nf == INVALID_NODE || nt == INVALID_NODE) continue;

        NavEdge ne = e;
        ne.fromId = nf;
        ne.toId = nt;

        if (e.splineCount > 0 && e.splineOffset + e.splineCount <= m_splinePoints.size()) {
            ne.splineOffset = static_cast<uint32_t>(newSplines.size());
            newSplines.insert(
                newSplines.end(),
                m_splinePoints.begin() + e.splineOffset,
                m_splinePoints.begin() + e.splineOffset + e.splineCount
            );
        } else {
            ne.splineOffset = 0;
            ne.splineCount = 0;
        }

        uint32_t idx = static_cast<uint32_t>(newEdges.size());
        newEdges.push_back(ne);
        newOut[nf].push_back(idx);
    }

    m_nodes = std::move(newNodes);
    m_edges = std::move(newEdges);
    m_splinePoints = std::move(newSplines);
    m_outEdges = std::move(newOut);

    m_grid.clear();
    for (const auto& n : m_nodes) {
        m_grid.insert(n.id, n.pos);
    }
    m_dirty = true;
}

bool NavGraph::saveToFile(const std::string& filePath, uint32_t maxNodes) {
    uint32_t now = static_cast<uint32_t>(std::time(nullptr));

    if (m_nodes.size() >= (maxNodes * 9) / 10) {
        pruneWeakEntries((maxNodes * 8) / 10, now);
    }

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path p(filePath);
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }

    FILE* fp = std::fopen(filePath.c_str(), "wb");
    if (!fp) return false;

    uint32_t validEdgeCount = 0;
    for (const auto& e : m_edges) {
        if (!(e.flags & EDGE_DEAD)) validEdgeCount++;
    }

    GraphFileHeader hdr{};
    hdr.magic = GRAPH_MAGIC;
    hdr.version = GRAPH_VERSION;
    hdr.flags = 0;
    hdr.node_count = static_cast<uint32_t>(m_nodes.size());
    hdr.edge_count = validEdgeCount;
    hdr.spline_pt_count = static_cast<uint32_t>(m_splinePoints.size());
    hdr.created_time = m_createdTime ? m_createdTime : now;
    hdr.updated_time = now;

    if (std::fwrite(&hdr, sizeof(hdr), 1, fp) != 1) {
        std::fclose(fp);
        return false;
    }

    for (const auto& n : m_nodes) {
        NavNodeDisk dn{};
        dn.id = n.id;
        dn.pos[0] = n.pos[0];
        dn.pos[1] = n.pos[1];
        dn.pos[2] = n.pos[2];
        dn.flags = n.flags;
        dn.hits = n.hits;
        dn.last_seen = n.lastSeen;
        std::fwrite(&dn, sizeof(dn), 1, fp);
    }

    for (const auto& e : m_edges) {
        if (e.flags & EDGE_DEAD) continue;
        NavEdgeDisk de{};
        de.from_id = e.fromId;
        de.to_id = e.toId;
        de.type = static_cast<uint8_t>(e.type);
        de.flags = e.flags;
        de.hits = e.hits;
        de.length = e.length;
        de.last_used = e.lastUsed;
        de.spline_offset = e.splineOffset;
        de.spline_count = e.splineCount;
        de.reserved = e.reserved;
        std::fwrite(&de, sizeof(de), 1, fp);
    }

    if (!m_splinePoints.empty()) {
        std::fwrite(m_splinePoints.data(), sizeof(SplinePoint), m_splinePoints.size(), fp);
    }

    std::fclose(fp);
    m_dirty = false;
    return true;
}

bool NavGraph::loadFromFile(const std::string& filePath) {
    clear();

    FILE* fp = std::fopen(filePath.c_str(), "rb");
    if (!fp) return false;

    GraphFileHeader hdr{};
    if (std::fread(&hdr, sizeof(hdr), 1, fp) != 1 ||
        hdr.magic != GRAPH_MAGIC ||
        hdr.version != GRAPH_VERSION) {
        std::fclose(fp);
        return false;
    }

    m_createdTime = hdr.created_time;
    m_nodes.resize(hdr.node_count);
    m_outEdges.resize(hdr.node_count);

    for (uint32_t i = 0; i < hdr.node_count; ++i) {
        NavNodeDisk dn{};
        if (std::fread(&dn, sizeof(dn), 1, fp) != 1) {
            clear();
            std::fclose(fp);
            return false;
        }
        NavNode& n = m_nodes[i];
        n.id = i;
        n.pos[0] = dn.pos[0];
        n.pos[1] = dn.pos[1];
        n.pos[2] = dn.pos[2];
        n.flags = dn.flags;
        n.hits = dn.hits;
        n.lastSeen = dn.last_seen;
        m_grid.insert(n.id, n.pos);
    }

    m_edges.resize(hdr.edge_count);
    for (uint32_t i = 0; i < hdr.edge_count; ++i) {
        NavEdgeDisk de{};
        if (std::fread(&de, sizeof(de), 1, fp) != 1) {
            clear();
            std::fclose(fp);
            return false;
        }
        NavEdge& e = m_edges[i];
        e.fromId = de.from_id;
        e.toId = de.to_id;
        e.type = static_cast<EdgeType>(de.type);
        e.flags = de.flags;
        e.hits = de.hits;
        e.length = de.length;
        e.lastUsed = de.last_used;
        e.splineOffset = de.spline_offset;
        e.splineCount = de.spline_count;
        e.reserved = de.reserved;

        if (e.fromId < m_outEdges.size()) {
            m_outEdges[e.fromId].push_back(i);
        }
    }

    if (hdr.spline_pt_count > 0) {
        m_splinePoints.resize(hdr.spline_pt_count);
        if (std::fread(m_splinePoints.data(), sizeof(SplinePoint), hdr.spline_pt_count, fp) != hdr.spline_pt_count) {
            clear();
            std::fclose(fp);
            return false;
        }
    }

    std::fclose(fp);
    m_dirty = false;
    return true;
}

} // namespace ainav