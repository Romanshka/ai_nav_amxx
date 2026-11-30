#pragma once
#include "core/graph_format.h"
#include "core/spatial_grid.h"
#include <cstdint>
#include <string>
#include <vector>

struct edict_s;
typedef struct edict_s edict_t;

namespace ainav {

constexpr uint32_t INVALID_NODE = 0xFFFFFFFFu;
constexpr uint32_t INVALID_EDGE = 0xFFFFFFFFu;

struct NavNode {
    uint32_t id = INVALID_NODE;
    float    pos[3]{};
    uint16_t flags = NODE_NONE;
    uint16_t hits = 1;
    uint32_t lastSeen = 0;
};

struct NavEdge {
    uint32_t fromId = INVALID_NODE;
    uint32_t toId = INVALID_NODE;
    EdgeType type = EdgeType::Walk;
    uint8_t  flags = EDGE_NONE;
    uint16_t hits = 1;
    float    length = 0.0f;
    uint32_t lastUsed = 0;
    uint32_t splineOffset = 0;
    uint16_t splineCount = 0;
    uint16_t reserved = 0;
    float    blockedUntil = 0.0f; // Runtime: для временно закрытых дверей
	uint16_t failCount = 0;       // Runtime: счётчик провалов NPC на этом ребре
};

class NavGraph {
public:
    void clear();
	void reportEdgeOutcome(uint32_t edgeIdx, bool success, bool allowPrune);
    uint32_t addNode(const float pos[3], uint16_t flags, uint32_t now, uint32_t maxNodes);
    uint32_t findNearestNode(const float pos[3], float maxRadius, uint16_t requiredFlags = 0) const;

    uint32_t addOrReinforceEdge(
        uint32_t fromId,
        uint32_t toId,
        EdgeType type,
        uint8_t flags,
        float length,
        const std::vector<SplinePoint>* spline,
        uint32_t now,
        uint32_t maxEdges
    );

    // Автоматически сшивает новый узел с ближайшими соседями (превращает след в сетку)
    void connectNearbyWalkable(uint32_t nodeId, float maxDist, bool crouch, edict_t* skip, uint32_t now, uint32_t maxEdges);

    // Чистка мусора (одноразовых старых узлов/рёбер) при приближении к лимиту
    void pruneWeakEntries(uint32_t targetMaxNodes, uint32_t now);

    bool saveToFile(const std::string& filePath, uint32_t maxNodes);
    bool loadFromFile(const std::string& filePath);

    const std::vector<NavNode>& nodes() const { return m_nodes; }
    std::vector<NavNode>& nodesMutable() { return m_nodes; }
    const std::vector<NavEdge>& edges() const { return m_edges; }
    std::vector<NavEdge>& edgesMutable() { return m_edges; }
    const std::vector<std::vector<uint32_t>>& outEdges() const { return m_outEdges; }
    const std::vector<SplinePoint>& splinePoints() const { return m_splinePoints; }
    const SpatialGrid& grid() const { return m_grid; }

    bool isDirty() const { return m_dirty; }
    void markClean() { m_dirty = false; }

private:
    std::vector<NavNode> m_nodes;
    std::vector<NavEdge> m_edges;
    std::vector<std::vector<uint32_t>> m_outEdges;
    std::vector<SplinePoint> m_splinePoints;
    SpatialGrid m_grid;

    uint32_t m_createdTime = 0;
    bool m_dirty = false;
};

} // namespace ainav