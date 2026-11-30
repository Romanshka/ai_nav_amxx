#pragma once
#include "amxxmodule.h"
#include "core/nav_graph.h"
#include <array>
#include <vector>

namespace ainav {

struct RecorderConfig {
    bool     enabled = true;
    bool     recordBots = false;
    bool     debugLogs = false;
    int      detailLevel = 1;
    uint32_t maxNodes = MAX_NODES_DEFAULT;
    uint32_t maxEdges = MAX_EDGES_DEFAULT;
};

struct PlayerTrackState {
    bool     initialized = false;
    uint32_t lastNodeId = INVALID_NODE;
    float    prevOrigin[3]{};
    float    lastHealth = 100.0f;
    float    ignoreUntil = 0.0f;
    float    lastTeleportTime = -10.0f;
    float    lastPushTime = -10.0f;
    float    lastThinkTime = 0.0f;

    bool     inSpecial = false;
    EdgeType specialType = EdgeType::Spline;
    float    specialStartTime = 0.0f;
    bool     specialGroundIsDoor = false;
    bool     specialIsCheat = false;
    float    prevAirVelZ = 0.0f;
    uint32_t specialStartNodeId = INVALID_NODE;
    float    specialStartPos[3]{};
    float    lastSampleTime = 0.0f;
    float    lastSamplePos[3]{};
    float    maxApexZ = -99999.0f;
    std::vector<SplinePoint> pendingSpline;

    void resetSpecial() {
        inSpecial = false;
        specialGroundIsDoor = false;
        specialIsCheat = false;
        specialStartTime = 0.0f;
        prevAirVelZ = 0.0f;
        specialStartNodeId = INVALID_NODE;
        pendingSpline.clear();
        maxApexZ = -99999.0f;
    }

    void resetAll() {
        initialized = false;
        lastNodeId = INVALID_NODE;
        ignoreUntil = 0.0f;
        lastPushTime = -10.0f;
        resetSpecial();
    }
};

class PlayerRecorder {
public:
    void resetAllPlayers();
    void onPlayerDisconnect(edict_t* pEntity);
    void onPlayerPreThink(edict_t* pEntity, NavGraph& graph, const RecorderConfig& cfg);
    void onTouch(edict_t* pentTouched, edict_t* pentOther, NavGraph& graph, const RecorderConfig& cfg);

private:
    uint32_t ensureNodeAt(const float pos[3], uint16_t flags, float spacing, bool crouch, edict_t* skip, NavGraph& graph, const RecorderConfig& cfg, uint32_t now);
    void sampleSplinePoint(PlayerTrackState& st, const float pos[3], bool ducking, float time);

    std::array<PlayerTrackState, 33> m_players;
};

} // namespace ainav