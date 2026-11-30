#pragma once
#include "amxxmodule.h"
#include "core/nav_graph.h"
#include "pathfinder/astar.h"
#include <vector>

namespace ainav {

class DebugDrawer {
public:
    void setBeamSprite(int spriteIdx) { m_beamSprite = spriteIdx; }
    int  beamSprite() const { return m_beamSprite; }
    void resetOnMapLoad();
    void setPreviewPath(const PathResult& path, const NavGraph& graph, float durationSec = 10.0f);
    void update(const NavGraph& graph, int viewerSlot);

private:
    void drawBeam(edict_t* viewer, const float a[3], const float b[3], uint8_t r, uint8_t g, uint8_t bl, uint8_t width);

    int   m_beamSprite = 0;
    float m_nextDrawTime = 0.0f;

    struct PreviewSeg { float a[3]; float b[3]; };
    std::vector<PreviewSeg> m_previewSegs;
    float m_previewUntil = 0.0f;
};

} // namespace ainav