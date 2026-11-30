#pragma once
#include <cstdint>

namespace ainav {

constexpr uint32_t GRAPH_MAGIC = 0x52474941; // "AIGR"
constexpr uint16_t GRAPH_VERSION = 1;

constexpr uint32_t MAX_NODES_DEFAULT = 8192;
constexpr uint32_t MAX_EDGES_DEFAULT = 32768;

enum class EdgeType : uint8_t {
    Walk     = 0, // Обычная ходьба
    Crouch   = 1, // Присед (вентиляции, низкие проёмы)
    Spline   = 2, // Прыжок / Паркур / Сёрф / Бхоп / trigger_push
    Ladder   = 3, // Лестница (func_ladder)
    Teleport = 4, // trigger_teleport
    Platform = 5  // Лифт / платформа (func_train)
};

enum NodeFlags : uint16_t {
    NODE_NONE      = 0,
    NODE_CROUCH    = (1 << 0),
    NODE_WATER     = (1 << 1),
    NODE_LADDER    = (1 << 2),
    NODE_TELEPORT  = (1 << 3),
    NODE_NEAR_BTN  = (1 << 4),
    NODE_PROTECTED = (1 << 5)
};

enum EdgeFlags : uint8_t {
    EDGE_NONE      = 0,
    EDGE_ONEWAY    = (1 << 0),
    EDGE_DYNAMIC   = (1 << 1),
    EDGE_SPECIAL   = (1 << 2), // Подсадка / hook / grab / читерная гравитация или скорость
    EDGE_DEAD      = (1 << 3)  // Помечено на удаление из файла как непроходимое
};

#pragma pack(push, 1)

struct GraphFileHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t flags;
    uint32_t node_count;
    uint32_t edge_count;
    uint32_t spline_pt_count;
    uint32_t created_time;
    uint32_t updated_time;
};

struct NavNodeDisk {
    uint32_t id;
    float    pos[3];
    uint16_t flags;
    uint16_t hits;
    uint32_t last_seen;
};

struct NavEdgeDisk {
    uint32_t from_id;
    uint32_t to_id;
    uint8_t  type;
    uint8_t  flags;
    uint16_t hits;
    float    length;
    uint32_t last_used;
    uint32_t spline_offset;
    uint16_t spline_count;
    uint16_t reserved;
};

struct SplinePoint {
    float   pos[3];
    uint8_t ducking;
    uint8_t reserved[3];
};

#pragma pack(pop)

static_assert(sizeof(GraphFileHeader) == 28, "GraphFileHeader size mismatch");
static_assert(sizeof(NavNodeDisk) == 24, "NavNodeDisk size mismatch");
static_assert(sizeof(NavEdgeDisk) == 28, "NavEdgeDisk size mismatch");
static_assert(sizeof(SplinePoint) == 16, "SplinePoint size mismatch");

} // namespace ainav