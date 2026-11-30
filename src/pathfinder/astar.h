#pragma once
#include "core/nav_graph.h"
#include <cstdint>
#include <vector>
#include <deque>
#include <functional>

namespace ainav {

// Совпадает с флагами AI_WP_* в aiframework.inc
enum WaypointFilterFlags : int {
    AI_WP_WALK_ONLY      = 0,
    AI_WP_ALLOW_CROUCH   = (1 << 0),
    AI_WP_ALLOW_JUMP     = (1 << 1),
    AI_WP_ALLOW_LADDER   = (1 << 2),
    AI_WP_ALLOW_TELEPORT = (1 << 3),
    AI_WP_ALLOW_PLATFORM = (1 << 4),
    AI_WP_ALLOW_SPECIAL  = (1 << 5),
    AI_WP_NO_CROUCH_END  = (1 << 6),
    AI_WP_POPULAR_ONLY   = (1 << 7),
    AI_WP_PATH_DIST      = (1 << 8)
};

struct NavQueryFlags {
    bool     canCrouch = true;
    bool     canSurf = true;
    bool     canLadder = true;
    bool     canTeleport = true;
    bool     canPlatform = true;
    bool     canSpecial = false;
    bool     ignoreTempBlocks = false;
    uint32_t excludeEdgeIdx = INVALID_EDGE;
    float    maxGoalSnapDist = 480.0f;

    // Шум и избегание толпы (для "живых" и разных маршрутов у 10+ NPC)
    float    pathNoise = 0.0f;
    uint32_t npcSeed = 0;
    const std::vector<uint16_t>* nodeCrowd = nullptr;
};

enum class PathFailReason : uint8_t {
    None = 0,
    NoStartNode = 1,
    NoGoalNode = 2,
    Unreachable = 3
};

struct PathStep {
    uint32_t fromNode = INVALID_NODE;
    uint32_t toNode = INVALID_NODE;
    uint32_t edgeIdx = INVALID_EDGE;
};

struct PathResult {
    bool success = false;
    PathFailReason failReason = PathFailReason::None;
    uint32_t startNode = INVALID_NODE;
    uint32_t goalNode = INVALID_NODE;
    float totalCost = 0.0f;
    uint32_t expandedNodes = 0;
    std::vector<PathStep> steps;
};

class AStarSolver {
public:
    PathResult findPath(
        const NavGraph& graph,
        const float startPos[3],
        const float goalPos[3],
        const NavQueryFlags& flags,
        float currentGameTime
    );

    bool findRandomWaypoint(
        const NavGraph& graph,
        const float origin[3],
        float minDist,
        float maxDist,
        int wpFlags,
        int minHits,
        float currentGameTime,
        float outPos[3]
    );

private:
    struct HeapItem {
        float fScore;
        uint32_t nodeId;
        bool operator>(const HeapItem& other) const {
            return fScore > other.fScore;
        }
    };

    float computeEdgeCost(uint32_t edgeIdx, const NavEdge& e, const NavQueryFlags& flags) const;
    bool isEdgeAllowed(const NavEdge& e, const NavQueryFlags& flags, float currentGameTime) const;
    uint32_t findBestNodeNear(const NavGraph& graph, const float pos[3], const NavQueryFlags& flags, float maxRadius) const;

    uint32_t m_gen = 1;
    uint32_t m_rngState = 0x12345678u;
    std::vector<uint32_t> m_visitedGen;
    std::vector<uint32_t> m_closedGen;
    std::vector<float>    m_gScore;
    std::vector<uint32_t> m_cameFromNode;
    std::vector<uint32_t> m_cameFromEdge;
    std::vector<HeapItem> m_openHeap;
    std::vector<uint32_t> m_wpCandidates;
};

struct PathRequest {
    int           npcId = 0;
    float         startPos[3]{};
    float         goalPos[3]{};
    NavQueryFlags flags;
    bool          allowSpecialFallback = false;
    std::function<void(int npcId, const PathResult&)> callback;
};

class PathQueue {
public:
    void clear() { m_queue.clear(); }

    void enqueue(PathRequest req) {
        for (auto& existing : m_queue) {
            if (existing.npcId == req.npcId) {
                existing = std::move(req);
                return;
            }
        }
        m_queue.push_back(std::move(req));
    }

    void cancelNpc(int npcId) {
        for (auto it = m_queue.begin(); it != m_queue.end(); ) {
            if (it->npcId == npcId) it = m_queue.erase(it);
            else ++it;
        }
    }

    void processFrame(AStarSolver& solver, const NavGraph& graph, float gameTime, int maxQueriesPerFrame = 4, double maxMsBudget = 0.6);

    size_t pendingCount() const { return m_queue.size(); }

private:
    std::deque<PathRequest> m_queue;
};

} // namespace ainav