#pragma once
#include <cstdint>
#include <cmath>
#include <vector>
#include <unordered_map>

namespace ainav {

class SpatialGrid {
public:
    static constexpr float CELL_SIZE = 128.0f;

    void clear() {
        m_cells.clear();
    }

    void insert(uint32_t nodeId, const float pos[3]) {
        uint64_t key = packPos(pos);
        m_cells[key].push_back(nodeId);
    }

    void remove(uint32_t nodeId, const float pos[3]) {
        uint64_t key = packPos(pos);
        auto it = m_cells.find(key);
        if (it == m_cells.end()) return;

        auto& vec = it->second;
        for (size_t i = 0; i < vec.size(); ++i) {
            if (vec[i] == nodeId) {
                vec[i] = vec.back();
                vec.pop_back();
                break;
            }
        }
        if (vec.empty()) {
            m_cells.erase(it);
        }
    }

    template <typename Callback>
    void queryBox(const float pos[3], float radius, Callback&& cb) const {
        int32_t cx = toCell(pos[0]);
        int32_t cy = toCell(pos[1]);
        int32_t cz = toCell(pos[2]);
        int32_t span = static_cast<int32_t>(std::ceil(radius / CELL_SIZE));

        for (int32_t dx = -span; dx <= span; ++dx) {
            for (int32_t dy = -span; dy <= span; ++dy) {
                for (int32_t dz = -span; dz <= span; ++dz) {
                    uint64_t key = packCell(cx + dx, cy + dy, cz + dz);
                    auto it = m_cells.find(key);
                    if (it == m_cells.end()) continue;

                    for (uint32_t id : it->second) {
                        cb(id);
                    }
                }
            }
        }
    }

private:
    struct SplitMix64Hash {
        size_t operator()(uint64_t x) const noexcept {
            x += 0x9e3779b97f4a7c15ULL;
            x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
            x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
            return static_cast<size_t>(x ^ (x >> 31));
        }
    };

    static int32_t toCell(float v) {
        return static_cast<int32_t>(std::floor(v / CELL_SIZE));
    }

    static uint64_t packCell(int32_t x, int32_t y, int32_t z) {
        constexpr int32_t OFFSET = (1 << 20);
        uint64_t ux = static_cast<uint64_t>(static_cast<uint32_t>(x + OFFSET) & 0x1FFFFFu);
        uint64_t uy = static_cast<uint64_t>(static_cast<uint32_t>(y + OFFSET) & 0x1FFFFFu);
        uint64_t uz = static_cast<uint64_t>(static_cast<uint32_t>(z + OFFSET) & 0x1FFFFFu);
        return (ux << 42) | (uy << 21) | uz;
    }

    static uint64_t packPos(const float pos[3]) {
        return packCell(toCell(pos[0]), toCell(pos[1]), toCell(pos[2]));
    }

    std::unordered_map<uint64_t, std::vector<uint32_t>, SplitMix64Hash> m_cells;
};

} // namespace ainav