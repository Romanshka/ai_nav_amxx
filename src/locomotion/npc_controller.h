#pragma once
#include "amxxmodule.h"
#include "core/nav_graph.h"
#include "core/map_entities.h"
#include "pathfinder/astar.h"
#include <unordered_map>
#include <vector>

namespace ainav {

enum NpcFlags : int {
    AI_FLAG_NONE          = 0,
    AI_FLAG_BREAK_GLASS   = (1 << 0),
    AI_FLAG_USE_BUTTONS   = (1 << 1),
    AI_FLAG_CAN_SURF      = (1 << 2),
    AI_FLAG_CAN_TELEPORT  = (1 << 3),
    AI_FLAG_STRICT_DOORS  = (1 << 4),
    AI_FLAG_ALLOW_SPECIAL = (1 << 5),
    AI_FLAG_DEFAULT       = (AI_FLAG_BREAK_GLASS | AI_FLAG_USE_BUTTONS | AI_FLAG_CAN_SURF | AI_FLAG_CAN_TELEPORT)
};

enum class AIAction : int {
    Idle     = 0,
    Walk     = 1,
    Crouch   = 2,
    Jump     = 3,
    Surf     = 4,
    Ladder   = 5,
    Teleport = 6,
    Platform = 7,
    Special  = 8
};

enum class AIObstacle : int {
    Breakable = 0,
    Door      = 1,
    Entity    = 2
};

enum class AITrapMode : int {
    Notify        = 0,
    NoclipRecover = 1,
    RespawnStart  = 2
};

struct ForwardIds {
    int onAction      = -1;
    int onGoalReached = -1;
    int onPathFailed  = -1;
    int onObstacle    = -1;
    int onTrapped     = -1;
};

struct MoveResult {
    bool     blocked = false;
    edict_t* hitEnt = nullptr;
    int      hitEntIndex = -1;
};

struct NpcAgent {
    int   entIndex = 0;
    float speed = 250.0f;
    float gravity = 1.0f;
    float zOffset = 0.0f;
    int   flags = AI_FLAG_DEFAULT;

    float spawnOrigin[3]{};

    bool  active = false;
    bool  paused = false;
    bool  hasGoal = false;
    float goalPos[3]{};
    float desiredGoal[3]{};

    PathResult path;
    size_t stepIdx = 0;
    size_t splineIdx = 0;

    // Шум и анти-стак толпы
    float    pathNoise = 0.20f;
    float    separationRadius = 36.0f;
    uint32_t repathCount = 0;

    // Кнопки перед дверьми
    bool  detourForButton = false;
    int   targetButtonEnt = 0;
    int   pendingDoorEnt = 0;
    float mainGoalBackup[3]{};

    // Лифты
    int   activePlatformEnt = 0;
    bool  hasLastPlatOrigin = false;
    float lastPlatOrigin[3]{};
    float platformWaitSince = -1.0f;

    // Анти-застревание по прогрессу
    float nextRepathTime = 0.0f;
    float nextObstacleNotify = 0.0f;
    float bestStepDist = 1e9f;
    float noProgressSince = 0.0f;
    size_t trackedStepIdx = 0xFFFFFFFFu;
    float verticalVel = 0.0f;
    AIAction lastAction = AIAction::Idle;
    bool  isCrouchingHull = false;

    // Двери
    float nextButtonPressTime = 0.0f;
    float nextDoorUseTime = 0.0f;
    float doorForceVerifyUntil = 0.0f;
    int   lastForcedDoorEnt = 0;
    float lastBtnTryTime = -10.0f;
    int   lastBtnTryDoor = 0;
    bool  waitingForDoor = false;
    bool  breakingObstacle = false;

    // Ловушки
    AITrapMode trapMode = AITrapMode::Notify;
    float trapTimeout = 3.0f;
    float unreachableSince = -1.0f;
    bool  inTrapNoclip = false;
    float trapTargetPos[3]{};

    // Отладка
    PathFailReason lastFailReason = PathFailReason::None;
    int   lastBlockedEnt = -1;
    EdgeType lastStepType = EdgeType::Walk;
    float lastStepDist = 0.0f;
};

class NpcController {
public:
    void clear();
    void setForwards(const ForwardIds& fwds) { m_fwds = fwds; }

    bool registerNpc(int entIndex, float speed, float gravity, float zOffset, int flags);
    void unregisterNpc(int entIndex);
    bool setParams(int entIndex, float speed, float gravity, int flags);
    bool setTrapMode(int entIndex, AITrapMode mode, float timeout);
    bool setCrowdParams(int entIndex, float pathNoise, float separationRadius);
    bool moveTo(int entIndex, const float target[3]);
    bool stop(int entIndex);
    bool pause(int entIndex, bool paused);
    bool getLookahead(int entIndex, const NavGraph& graph, float dist, float outPos[3]) const;

    void updateAll(NavGraph& graph, const MapEntities& mapEnts, AStarSolver& solver, PathQueue& queue, bool allowPrune);
    void printDebugInfo(edict_t* clientViewer) const;

private:
    void getNpcCenter(edict_t* ent, const NpcAgent& npc, float out[3]) const;
    void setNpcCenter(edict_t* ent, NpcAgent& npc, const float center[3], bool crouchHull);
    void emitAction(NpcAgent& npc, AIAction act);
    void requestPath(NpcAgent& npc, const float startCenter[3], const float goalPos[3], PathQueue& queue);
    bool isExecutingSpecialEdge(const NpcAgent& npc, const NavGraph& graph) const;
    void resetProgressTracker(NpcAgent& npc, float curDist, float now);
    void computeSeparation(const NpcAgent& self, const float curCenter[3], float& outSepX, float& outSepY) const;

    void handleTrapRecovery(NpcAgent& npc, edict_t* ent, float dt, NavGraph& graph, AStarSolver& solver);

    void handleDoorObstacle(
        NpcAgent& npc,
        edict_t* ent,
        edict_t* doorEnt,
        const float curCenter[3],
        NavGraph& graph,
        const MapEntities& mapEnts,
        AStarSolver& solver
    );

    MoveResult moveHorizontalWithSlide(
        NpcAgent& npc,
        edict_t* ent,
        const float curCenter[3],
        const float targetCenter[3],
        float speed,
        float dt,
        bool crouch,
        bool skipSlide,
        float outNextCenter[3]
    );

    void tickNpc(NpcAgent& npc, edict_t* ent, float dt, NavGraph& graph, const MapEntities& mapEnts, AStarSolver& solver, PathQueue& queue, bool allowPrune);

    std::unordered_map<int, NpcAgent> m_npcs;
    std::vector<uint16_t> m_nodeCrowd;
    ForwardIds m_fwds;
    uint32_t m_tickCounter = 0;
};

} // namespace ainav