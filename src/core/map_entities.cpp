#include "core/map_entities.h"
#include "core/hl_utils.h"
#include <cstring>

namespace ainav {

bool MapEntities::getEntityCenter(edict_t* ent, float outCenter[3]) {
    if (!ent || ent->free) return false;
    outCenter[0] = (ent->v.absmin[0] + ent->v.absmax[0]) * 0.5f;
    outCenter[1] = (ent->v.absmin[1] + ent->v.absmax[1]) * 0.5f;
    outCenter[2] = (ent->v.absmin[2] + ent->v.absmax[2]) * 0.5f;
    return true;
}

bool MapEntities::isBreakableEntity(edict_t* ent) {
    if (!ent || ent->free || ENTINDEX(ent) == 0) return false;
    if (ent->v.solid == SOLID_NOT || ent->v.takedamage == DAMAGE_NO) return false;
    const char* cls = STRING(ent->v.classname);
    if (!cls) return false;
    return (std::strcmp(cls, "func_breakable") == 0) ||
           (std::strcmp(cls, "func_pushable") == 0);
}

bool MapEntities::isDoorEntity(edict_t* ent) {
    if (!ent || ent->free || ENTINDEX(ent) == 0) return false;
    const char* cls = STRING(ent->v.classname);
    if (!cls) return false;
    return (std::strcmp(cls, "func_door") == 0) ||
           (std::strcmp(cls, "func_door_rotating") == 0);
}

bool MapEntities::isPlatformEntity(edict_t* ent) {
    if (!ent || ent->free || ENTINDEX(ent) == 0) return false;
    const char* cls = STRING(ent->v.classname);
    if (!cls) return false;
    return (std::strncmp(cls, "func_train", 10) == 0) ||
           (std::strncmp(cls, "func_tracktrain", 15) == 0) ||
           (std::strcmp(cls, "func_plat") == 0) ||
           (std::strcmp(cls, "func_platrot") == 0) ||
           (std::strcmp(cls, "func_door") == 0);
}

bool MapEntities::isDoorMoving(edict_t* doorEnt) {
    if (!doorEnt || doorEnt->free) return false;
    float velSq = doorEnt->v.velocity[0] * doorEnt->v.velocity[0] +
                  doorEnt->v.velocity[1] * doorEnt->v.velocity[1] +
                  doorEnt->v.velocity[2] * doorEnt->v.velocity[2];
    float avelSq = doorEnt->v.avelocity[0] * doorEnt->v.avelocity[0] +
                   doorEnt->v.avelocity[1] * doorEnt->v.avelocity[1] +
                   doorEnt->v.avelocity[2] * doorEnt->v.avelocity[2];
    return (velSq > 0.5f) || (avelSq > 0.5f);
}

void MapEntities::onKeyValue(edict_t* ent, KeyValueData* pkvd) {
    if (!ent || !pkvd || !pkvd->szClassName || !pkvd->szKeyName) return;
    if (std::strcmp(pkvd->szClassName, "multi_manager") != 0) return;

    const char* k = pkvd->szKeyName;
    if (std::strcmp(k, "classname") == 0 ||
        std::strcmp(k, "targetname") == 0 ||
        std::strcmp(k, "origin") == 0 ||
        std::strcmp(k, "angles") == 0 ||
        std::strcmp(k, "spawnflags") == 0 ||
        std::strcmp(k, "globalname") == 0) {
        return;
    }

    std::string tgt(k);
    size_t hashPos = tgt.find('#');
    if (hashPos != std::string::npos) {
        tgt.resize(hashPos);
    }
    if (!tgt.empty()) {
        m_multiManagerRaw[ENTINDEX(ent)].push_back(std::move(tgt));
    }
}

void MapEntities::clear() {
    m_doors.clear();
    m_platforms.clear();
    m_buttons.clear();
    m_entToButtons.clear();
    m_doorToTriggers.clear();
    m_multiManagerRaw.clear();
}

void MapEntities::scanMap() {
    m_doors.clear();
    m_platforms.clear();
    m_buttons.clear();
    m_entToButtons.clear();
    m_doorToTriggers.clear();

    std::unordered_map<std::string, std::vector<std::string>> relayLinks;
    std::unordered_map<std::string, std::vector<int>> nameToTargetEnts;
    std::vector<std::pair<int, std::string>> multiTriggers;

    int startEnt = gpGlobals->maxClients + 1;
    for (int i = startEnt; i < gpGlobals->maxEntities; ++i) {
        edict_t* ent = INDEXENT(i);
        if (!ent || ent->free) continue;

        const char* cls = STRING(ent->v.classname);
        if (!cls || !cls[0]) continue;

        if (std::strcmp(cls, "func_door") == 0 || std::strcmp(cls, "func_door_rotating") == 0) {
            const char* tname = STRING(ent->v.targetname);
            MapDoorInfo info;
            info.entIndex = i;
            getEntityCenter(ent, info.center);
            if (tname && tname[0]) info.targetname = tname;
            m_doors[i] = info;

            MapPlatformInfo pinfo{ i, { info.center[0], info.center[1], info.center[2] }, info.targetname };
            m_platforms[i] = pinfo;

            if (!info.targetname.empty()) {
                nameToTargetEnts[info.targetname].push_back(i);
            }
        } else if (std::strncmp(cls, "func_train", 10) == 0 ||
                   std::strncmp(cls, "func_tracktrain", 15) == 0 ||
                   std::strcmp(cls, "func_plat") == 0 ||
                   std::strcmp(cls, "func_platrot") == 0) {
            const char* tname = STRING(ent->v.targetname);
            MapPlatformInfo pinfo;
            pinfo.entIndex = i;
            getEntityCenter(ent, pinfo.center);
            if (tname && tname[0]) pinfo.targetname = tname;
            m_platforms[i] = pinfo;

            if (!pinfo.targetname.empty()) {
                nameToTargetEnts[pinfo.targetname].push_back(i);
            }
        } else if (std::strcmp(cls, "func_button") == 0 || std::strcmp(cls, "func_rot_button") == 0) {
            const char* tgt = STRING(ent->v.target);
            MapButtonInfo info;
            info.entIndex = i;
            getEntityCenter(ent, info.center);
            if (tgt && tgt[0]) info.target = tgt;
            m_buttons[i] = info;
        } else if (std::strcmp(cls, "trigger_multiple") == 0 || std::strcmp(cls, "trigger_once") == 0) {
            const char* tgt = STRING(ent->v.target);
            if (tgt && tgt[0]) {
                multiTriggers.emplace_back(i, tgt);
            }
        } else if (std::strcmp(cls, "trigger_relay") == 0 || std::strcmp(cls, "multisource") == 0) {
            const char* tname = STRING(ent->v.targetname);
            const char* tgt = STRING(ent->v.target);
            if (tname && tname[0] && tgt && tgt[0]) {
                relayLinks[tname].push_back(tgt);
            }
        } else if (std::strcmp(cls, "multi_manager") == 0) {
            const char* tname = STRING(ent->v.targetname);
            auto itMM = m_multiManagerRaw.find(i);
            if (tname && tname[0] && itMM != m_multiManagerRaw.end()) {
                for (const auto& tgt : itMM->second) {
                    relayLinks[tname].push_back(tgt);
                }
            }
        }
    }

    for (const auto& kv : m_buttons) {
        const MapButtonInfo& btn = kv.second;
        if (btn.target.empty()) continue;

        auto attachTarget = [&](const std::string& targetName) {
            auto itD = nameToTargetEnts.find(targetName);
            if (itD == nameToTargetEnts.end()) return;
            for (int entIdx : itD->second) {
                m_entToButtons[entIdx].push_back(btn.entIndex);
            }
        };
        attachTarget(btn.target);
        auto itR = relayLinks.find(btn.target);
        if (itR != relayLinks.end()) {
            for (const std::string& nextTarget : itR->second) {
                attachTarget(nextTarget);
                auto itR2 = relayLinks.find(nextTarget);
                if (itR2 != relayLinks.end()) {
                    for (const std::string& t2 : itR2->second) attachTarget(t2);
                }
            }
        }
    }

    for (const auto& tr : multiTriggers) {
        auto attachTrig = [&](const std::string& targetName) {
            auto itD = nameToTargetEnts.find(targetName);
            if (itD == nameToTargetEnts.end()) return;
            for (int doorIdx : itD->second) {
                m_doorToTriggers[doorIdx].push_back(tr.first);
            }
        };
        attachTrig(tr.second);
        auto itR = relayLinks.find(tr.second);
        if (itR != relayLinks.end()) {
            for (const std::string& nextTarget : itR->second) {
                attachTrig(nextTarget);
            }
        }
    }
}

int MapEntities::findNearestButtonForDoor(int doorEntIndex, const float npcPos[3]) const {
    const auto* list = getButtonsForDoor(doorEntIndex);
    if (list && !list->empty()) {
        int bestBtn = 0;
        float bestDistSq = 1e18f;
        for (int bIdx : *list) {
            const auto* bInfo = getButtonInfo(bIdx);
            if (!bInfo) continue;
            float dSq = hl::distSq3D(npcPos, bInfo->center);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                bestBtn = bIdx;
            }
        }
        if (bestBtn > 0) return bestBtn;
    }
    return 0;
}

int MapEntities::findPlatformNearSegment(const float a[3], const float b[3], float maxDist) const {
    float mid[3] = { (a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f };
    int bestEnt = 0;
    float bestDistSq = maxDist * maxDist;

    for (const auto& kv : m_platforms) {
        edict_t* ent = INDEXENT(kv.first);
        if (!ent || ent->free) continue;
        float center[3];
        getEntityCenter(ent, center);
        float dSq = hl::distSq3D(mid, center);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            bestEnt = kv.first;
        }
    }
    return bestEnt;
}

int MapEntities::findButtonNearPos(const float pos[3], float maxDist, int linkedEntity) const {
    // 1. Строго ищем среди кнопок, связанных с этим лифтом/дверью
    if (linkedEntity > 0) {
        const auto* list = getButtonsForPlatform(linkedEntity);
        if (list && !list->empty()) {
            int bestBtn = 0;
            float bestDistSq = 1e18f;
            for (int bIdx : *list) {
                const auto* bInfo = getButtonInfo(bIdx);
                if (!bInfo) continue;
                float dSq = hl::distSq3D(pos, bInfo->center);
                if (dSq < bestDistSq) {
                    bestDistSq = dSq;
                    bestBtn = bIdx;
                }
            }
            if (bestBtn > 0) return bestBtn;
        }
        // Если у лифта есть targetname, но кнопок не нашли (или лифт с multi_manager до смены карты) —
        // ищем кнопку только в очень близком радиусе (<= 115u), и только ту, которая НЕ ведёт к обычной двери
        float closeSq = 115.0f * 115.0f;
        int bestClose = 0;
        for (const auto& kv : m_buttons) {
            float dSq = hl::distSq3D(pos, kv.second.center);
            if (dSq < closeSq) {
                closeSq = dSq;
                bestClose = kv.first;
            }
        }
        return bestClose;
    }

    float bestDistSq = maxDist * maxDist;
    int bestBtn = 0;
    for (const auto& kv : m_buttons) {
        float dSq = hl::distSq3D(pos, kv.second.center);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            bestBtn = kv.first;
        }
    }
    return bestBtn;
}

bool MapEntities::tryOpenAutoDoor(edict_t* doorEnt, edict_t* activator) const {
    if (!doorEnt || doorEnt->free || !gpGamedllFuncs || !gpGamedllFuncs->dllapi_table) {
        return false;
    }

    const char* tname = STRING(doorEnt->v.targetname);
    int dIdx = ENTINDEX(doorEnt);

    bool hasNoTargetName = (!tname || !tname[0]);
    bool isUseOnly = (doorEnt->v.spawnflags & 256) != 0;
    auto itTr = m_doorToTriggers.find(dIdx);
    bool hasProxTrigger = (itTr != m_doorToTriggers.end() && !itTr->second.empty());

    if (hasNoTargetName || isUseOnly || hasProxTrigger) {
        if (gpGamedllFuncs->dllapi_table->pfnUse) {
            gpGamedllFuncs->dllapi_table->pfnUse(doorEnt, activator);
        }
        return true;
    }

    return false;
}

bool MapEntities::pressButton(edict_t* buttonEnt, edict_t* activator) const {
    if (!buttonEnt || buttonEnt->free || !gpGamedllFuncs || !gpGamedllFuncs->dllapi_table) {
        return false;
    }
    if (gpGamedllFuncs->dllapi_table->pfnUse) {
        gpGamedllFuncs->dllapi_table->pfnUse(buttonEnt, activator);
    }
    if (((buttonEnt->v.spawnflags & 256) != 0 || buttonEnt->v.takedamage != DAMAGE_NO) &&
        gpGamedllFuncs->dllapi_table->pfnTouch) {
        gpGamedllFuncs->dllapi_table->pfnTouch(buttonEnt, activator);
    }
    return true;
}

const std::vector<int>* MapEntities::getButtonsForDoor(int doorEntIndex) const {
    auto it = m_entToButtons.find(doorEntIndex);
    return (it != m_entToButtons.end()) ? &it->second : nullptr;
}

const std::vector<int>* MapEntities::getButtonsForPlatform(int platEntIndex) const {
    auto it = m_entToButtons.find(platEntIndex);
    return (it != m_entToButtons.end()) ? &it->second : nullptr;
}

const MapButtonInfo* MapEntities::getButtonInfo(int buttonEntIndex) const {
    auto it = m_buttons.find(buttonEntIndex);
    return (it != m_buttons.end()) ? &it->second : nullptr;
}

const MapDoorInfo* MapEntities::getDoorInfo(int doorEntIndex) const {
    auto it = m_doors.find(doorEntIndex);
    return (it != m_doors.end()) ? &it->second : nullptr;
}

} // namespace ainav