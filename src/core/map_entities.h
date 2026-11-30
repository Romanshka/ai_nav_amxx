#pragma once
#include "amxxmodule.h"
#include <string>
#include <vector>
#include <unordered_map>

namespace ainav {

struct MapButtonInfo {
    int   entIndex = 0;
    float center[3]{};
    std::string target;
};

struct MapDoorInfo {
    int   entIndex = 0;
    float center[3]{};
    std::string targetname;
};

struct MapPlatformInfo {
    int   entIndex = 0;
    float center[3]{};
    std::string targetname;
};

class MapEntities {
public:
    void onKeyValue(edict_t* ent, KeyValueData* pkvd);
    void scanMap();
    void clear();

    const std::vector<int>* getButtonsForDoor(int doorEntIndex) const;
    const std::vector<int>* getButtonsForPlatform(int platEntIndex) const;
    const MapButtonInfo* getButtonInfo(int buttonEntIndex) const;
    const MapDoorInfo* getDoorInfo(int doorEntIndex) const;

    int findNearestButtonForDoor(int doorEntIndex, const float npcPos[3]) const;
    int findPlatformNearSegment(const float a[3], const float b[3], float maxDist = 420.0f) const;
    int findButtonNearPos(const float pos[3], float maxDist = 180.0f, int linkedEntity = 0) const;

    // Умная активация двери (только если она реально авто-дверь / триггерная / E-дверь)
    bool tryOpenAutoDoor(edict_t* doorEnt, edict_t* activator) const;
    bool pressButton(edict_t* buttonEnt, edict_t* activator) const;

    size_t doorCount() const { return m_doors.size(); }
    size_t buttonCount() const { return m_buttons.size(); }

    static bool getEntityCenter(edict_t* ent, float outCenter[3]);
    static bool isBreakableEntity(edict_t* ent);
    static bool isDoorEntity(edict_t* ent);
    static bool isPlatformEntity(edict_t* ent);
    static bool isDoorMoving(edict_t* doorEnt);

private:
    std::unordered_map<int, MapDoorInfo> m_doors;
    std::unordered_map<int, MapPlatformInfo> m_platforms;
    std::unordered_map<int, MapButtonInfo> m_buttons;
    std::unordered_map<int, std::vector<int>> m_entToButtons;
    std::unordered_map<int, std::vector<int>> m_doorToTriggers;

    // Захваченные KeyValues для multi_manager (entIndex -> список целей)
    std::unordered_map<int, std::vector<std::string>> m_multiManagerRaw;
};

} // namespace ainav