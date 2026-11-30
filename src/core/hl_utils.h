#pragma once
#include "amxxmodule.h"
#include <cmath>

namespace ainav::hl {

inline float distSq3D(const float a[3], const float b[3]) {
    float dx = a[0] - b[0];
    float dy = a[1] - b[1];
    float dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

inline float dist3D(const float a[3], const float b[3]) {
    return std::sqrt(distSq3D(a, b));
}

inline float dist2D(const float a[3], const float b[3]) {
    float dx = a[0] - b[0];
    float dy = a[1] - b[1];
    return std::sqrt(dx * dx + dy * dy);
}

inline void copyVec(const float src[3], float dst[3]) {
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];
}

// Проверяет, проходит ли хитбокс без столкновения со стенами
// hullNum: 1 = human_hull (стоя), 3 = head_hull (сидя)
inline bool traceHullClear(const float start[3], const float end[3], int hullNum, edict_t* skip) {
    TraceResult tr{};
    TRACE_HULL(start, end, ignore_monsters, hullNum, skip, &tr);
    return !tr.fAllSolid && !tr.fStartSolid && tr.flFraction >= 0.999f;
}

// Проверяет наличие пола под точкой (на случай обрыва)
inline bool hasFloorBelow(const float pos[3], float maxDrop, edict_t* skip) {
    if (POINT_CONTENTS(pos) == CONTENTS_WATER) {
        return true;
    }
    float end[3] = { pos[0], pos[1], pos[2] - maxDrop };
    TraceResult tr{};
    TRACE_HULL(pos, end, ignore_monsters, head_hull, skip, &tr);
    return tr.flFraction < 1.0f;
}

// Проверяет, можно ли пройти пешком напрямую от A к B (с учётом ступенек и рамп)
inline bool canWalkBetween(const float a[3], const float b[3], bool crouch, edict_t* skip) {
    float dz = std::fabs(a[2] - b[2]);
    if (dz > 48.0f) return false;

    // +6u вместо +12u, чтобы не перескакивать лучом поверх низких перил на лестницах
    float lift = crouch ? 3.0f : 6.0f;
    float s[3] = { a[0], a[1], a[2] + lift };
    float e[3] = { b[0], b[1], b[2] + lift };

    if (!traceHullClear(s, e, crouch ? head_hull : human_hull, skip)) {
        return false;
    }

    for (float t : { 0.25f, 0.5f, 0.75f }) {
        float pt[3] = {
            a[0] + (b[0] - a[0]) * t,
            a[1] + (b[1] - a[1]) * t,
            a[2] + (b[2] - a[2]) * t
        };
        if (!hasFloorBelow(pt, 54.0f, skip)) {
            return false;
        }
    }
    return true;
}

} // namespace ainav::hl