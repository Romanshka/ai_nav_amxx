#include "recorder/debug_draw.h"
#include "core/hl_utils.h"
#include <algorithm>
#include <vector>

namespace ainav {

void DebugDrawer::resetOnMapLoad() {
    m_nextDrawTime = 0.0f;
    m_previewUntil = 0.0f;
    m_previewSegs.clear();
}

void DebugDrawer::setPreviewPath(const PathResult& path, const NavGraph& graph, float durationSec) {
    m_previewSegs.clear();
    if (!path.success || path.steps.empty()) {
        m_previewUntil = 0.0f;
        return;
    }

    const auto& nodes = graph.nodes();
    const auto& edges = graph.edges();
    const auto& splines = graph.splinePoints();

    for (const auto& step : path.steps) {
        if (step.fromNode >= nodes.size() || step.toNode >= nodes.size()) continue;
        const float* fromP = nodes[step.fromNode].pos;
        const float* toP = nodes[step.toNode].pos;

        if (step.edgeIdx < edges.size()) {
            const auto& e = edges[step.edgeIdx];
            if (e.type == EdgeType::Spline && e.splineCount >= 2 && e.splineOffset + e.splineCount <= splines.size()) {
                uint32_t stepSz = (e.splineCount > 8) ? (e.splineCount / 6) : 1;
                float prev[3] = { fromP[0], fromP[1], fromP[2] + 6.0f };
                for (uint32_t s = stepSz; s < e.splineCount; s += stepSz) {
                    const float* sp = splines[e.splineOffset + s].pos;
                    PreviewSeg seg{ {prev[0], prev[1], prev[2]}, {sp[0], sp[1], sp[2] + 6.0f} };
                    m_previewSegs.push_back(seg);
                    prev[0] = sp[0];
                    prev[1] = sp[1];
                    prev[2] = sp[2] + 6.0f;
                }
                PreviewSeg lastSeg{ {prev[0], prev[1], prev[2]}, {toP[0], toP[1], toP[2] + 6.0f} };
                m_previewSegs.push_back(lastSeg);
                continue;
            }
        }

        PreviewSeg seg{ {fromP[0], fromP[1], fromP[2] + 6.0f}, {toP[0], toP[1], toP[2] + 6.0f} };
        m_previewSegs.push_back(seg);
    }

    m_previewUntil = gpGlobals->time + durationSec;
}

void DebugDrawer::drawBeam(edict_t* viewer, const float a[3], const float b[3], uint8_t r, uint8_t g, uint8_t bl, uint8_t width) {
    MESSAGE_BEGIN(MSG_ONE_UNRELIABLE, SVC_TEMPENTITY, nullptr, viewer);
    WRITE_BYTE(TE_BEAMPOINTS);
    WRITE_COORD(a[0]);
    WRITE_COORD(a[1]);
    WRITE_COORD(a[2]);
    WRITE_COORD(b[0]);
    WRITE_COORD(b[1]);
    WRITE_COORD(b[2]);
    WRITE_SHORT(m_beamSprite);
    WRITE_BYTE(0);     // startframe
    WRITE_BYTE(0);     // framerate
    WRITE_BYTE(8);     // life (0.8 sec)
    WRITE_BYTE(width); // width (в десятых долях юнита)
    WRITE_BYTE(0);     // noise
    WRITE_BYTE(r);
    WRITE_BYTE(g);
    WRITE_BYTE(bl);
    WRITE_BYTE(255);   // brightness
    WRITE_BYTE(0);     // speed
    MESSAGE_END();
}

void DebugDrawer::update(const NavGraph& graph, int viewerSlot) {
    if (viewerSlot <= 0 || viewerSlot > gpGlobals->maxClients) return;
    if (m_beamSprite <= 0) return;

    float now = gpGlobals->time;
    if (now < m_nextDrawTime) return;
    m_nextDrawTime = now + 0.5f;

    edict_t* viewer = INDEXENT(viewerSlot);
    if (!viewer || viewer->free || (viewer->v.flags & FL_FAKECLIENT)) return;

    const float* vpos = viewer->v.origin;
    const auto& nodes = graph.nodes();
    const auto& edges = graph.edges();
    const auto& out = graph.outEdges();
    const auto& splines = graph.splinePoints();

    struct NodeDist { uint32_t id; float dSq; };
    std::vector<NodeDist> nearNodes;

    graph.grid().queryBox(vpos, 650.0f, [&](uint32_t id) {
        if (id >= nodes.size()) return;
        float dSq = hl::distSq3D(vpos, nodes[id].pos);
        if (dSq <= 650.0f * 650.0f) {
            nearNodes.push_back({ id, dSq });
        }
    });

    std::sort(nearNodes.begin(), nearNodes.end(), [](const NodeDist& a, const NodeDist& b) {
        return a.dSq < b.dSq;
    });

    int beamsSent = 0;
    constexpr int MAX_BEAMS = 45;

    if (now < m_previewUntil && !m_previewSegs.empty()) {
        for (const auto& seg : m_previewSegs) {
            if (beamsSent >= MAX_BEAMS) break;
            if (hl::distSq3D(vpos, seg.a) <= 1400.0f * 1400.0f || hl::distSq3D(vpos, seg.b) <= 1400.0f * 1400.0f) {
                drawBeam(viewer, seg.a, seg.b, 255, 30, 30, 26); // Жирный КРАСНЫЙ путь A*
                beamsSent++;
            }
        }
    }

    for (const auto& nd : nearNodes) {
        if (beamsSent >= MAX_BEAMS) break;
        const NavNode& n = nodes[nd.id];

        float top[3] = { n.pos[0], n.pos[1], n.pos[2] + ((n.flags & NODE_CROUCH) ? 14.0f : 26.0f) };
        float bot[3] = { n.pos[0], n.pos[1], n.pos[2] - 24.0f };
        uint8_t nr = (n.flags & NODE_TELEPORT) ? 200 : 180;
        uint8_t ng = (n.flags & NODE_CROUCH) ? 220 : 255;
        uint8_t nb = (n.flags & NODE_TELEPORT) ? 255 : 180;
        drawBeam(viewer, bot, top, nr, ng, nb, 14);
        beamsSent++;

        for (uint32_t eIdx : out[nd.id]) {
            if (beamsSent >= MAX_BEAMS) break;
            const NavEdge& e = edges[eIdx];
            if (e.toId >= nodes.size()) continue;
			if (e.flags & EDGE_DEAD) continue;

            if (e.type == EdgeType::Walk && e.fromId > e.toId) continue;

            uint8_t r = 0, g = 255, b = 0;
            uint8_t w = (e.hits >= 10) ? 18 : 12;

            switch (e.type) {
                case EdgeType::Walk:     r = 40;  g = 255; b = 40;  break;
                case EdgeType::Crouch:   r = 0;   g = 220; b = 255; break;
                case EdgeType::Spline:   r = 255; g = 220; b = 0;   break;
                case EdgeType::Ladder:   r = 255; g = 120; b = 0;   break;
                case EdgeType::Teleport: r = 200; g = 0;   b = 255; break;
                case EdgeType::Platform: r = 255; g = 255; b = 255; break;
            }
			if (e.flags & EDGE_SPECIAL) {
                r = 255; g = 80; b = 180; // Ярко-розовый = читерный/SPECIAL путь (hook/grab/подсадка)
            }
            if (e.type == EdgeType::Spline && e.splineCount >= 2 && e.splineOffset + e.splineCount <= splines.size()) {
                uint32_t step = (e.splineCount > 8) ? (e.splineCount / 6) : 1;
                const float* prevPt = n.pos;
                for (uint32_t s = step; s < e.splineCount && beamsSent < MAX_BEAMS; s += step) {
                    const float* curPt = splines[e.splineOffset + s].pos;
                    drawBeam(viewer, prevPt, curPt, r, g, b, w);
                    beamsSent++;
                    prevPt = curPt;
                }
                if (beamsSent < MAX_BEAMS) {
                    drawBeam(viewer, prevPt, nodes[e.toId].pos, r, g, b, w);
                    beamsSent++;
                }
            } else {
                drawBeam(viewer, n.pos, nodes[e.toId].pos, r, g, b, w);
                beamsSent++;
            }
        }
    }
}

} // namespace ainav