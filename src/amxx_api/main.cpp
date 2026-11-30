#include "amxxmodule.h"
#include "core/nav_graph.h"
#include "core/map_entities.h"
#include "pathfinder/astar.h"
#include "recorder/player_recorder.h"
#include "recorder/debug_draw.h"
#include "locomotion/npc_controller.h"
#include "amxx_api/natives.h"
#include <string>
#include <cstdlib>
#include <cstring>
#include <cstdio>

#if defined(_MSC_VER)
#pragma comment(linker, "/EXPORT:GiveFnptrsToDll=_GiveFnptrsToDll@8")
#endif

namespace {

ainav::NavGraph       g_graph;
ainav::MapEntities    g_mapEntities;
ainav::AStarSolver    g_astar;
ainav::PathQueue      g_pathQueue;
ainav::PlayerRecorder g_recorder;
ainav::DebugDrawer    g_debugDraw;
ainav::NpcController  g_npcCtrl;
ainav::RecorderConfig g_cfgCache;
std::string           g_graphPath;
float                 g_nextAutosave = 0.0f;

bool  g_hasMarkA = false;
float g_markAPos[3]{};

cvar_t cv_ai_record        = { "ai_record",        "1",    FCVAR_SERVER };
cvar_t cv_ai_record_bots   = { "ai_record_bots",   "0",    FCVAR_SERVER };
cvar_t cv_ai_record_detail = { "ai_record_detail", "1",    FCVAR_SERVER };
cvar_t cv_ai_max_nodes     = { "ai_max_nodes",     "8192", FCVAR_SERVER };
cvar_t cv_ai_autosave_sec  = { "ai_autosave_sec",  "120",  FCVAR_SERVER };
cvar_t cv_ai_prune_failed  = { "ai_prune_failed",  "1",    FCVAR_SERVER };
cvar_t cv_ai_debug_mode    = { "ai_debug_mode",    "1",    FCVAR_SERVER };
cvar_t cv_ai_debug_draw    = { "ai_debug_draw",    "0",    FCVAR_SERVER };
cvar_t cv_ai_client_debug  = { "ai_client_debug",  "1",    FCVAR_SERVER };
cvar_t cv_ai_debug_logs    = { "ai_debug_logs",    "0",    FCVAR_SERVER };

int findBeamSpriteFallback() {
    const char* candidates[] = {
        "sprites/laserbeam.spr",
        "sprites/dot.spr",
        "sprites/lgtning.spr",
        "sprites/zbeam4.spr"
    };
    for (const char* sprName : candidates) {
        int idx = (*g_engfuncs.pfnModelIndex)(sprName);
        if (idx > 0) return idx;
    }
    return 0;
}

void refreshConfigCache() {
    g_cfgCache.enabled     = (CVAR_GET_FLOAT("ai_record") > 0.5f);
    g_cfgCache.recordBots  = (CVAR_GET_FLOAT("ai_record_bots") > 0.5f);
    g_cfgCache.debugLogs   = (CVAR_GET_FLOAT("ai_debug_mode") > 0.5f) && (CVAR_GET_FLOAT("ai_debug_logs") > 0.5f);
    g_cfgCache.detailLevel = static_cast<int>(CVAR_GET_FLOAT("ai_record_detail"));
    int maxN = static_cast<int>(CVAR_GET_FLOAT("ai_max_nodes"));
    g_cfgCache.maxNodes    = (maxN >= 256 && maxN <= 65535) ? static_cast<uint32_t>(maxN) : ainav::MAX_NODES_DEFAULT;
    g_cfgCache.maxEdges    = g_cfgCache.maxNodes * 4;
}

bool isDebugEnabled() {
    return CVAR_GET_FLOAT("ai_debug_mode") > 0.5f;
}

void loadOrCreateConfig() {
    const char* cfgDir = MF_GetLocalInfo("amxx_configsdir", "addons/amxmodx/configs");
    const char* fullCfgPath = MF_BuildPathname("%s/ai_framework.cfg", cfgDir);

    FILE* fp = std::fopen(fullCfgPath, "rb");
    if (!fp) {
        fp = std::fopen(fullCfgPath, "wb");
        if (fp) {
            const char* defaultCfg =
                "// AI Navigation Framework — Конфигурация\n"
                "// 1 = записывать маршруты игроков, 0 = отключить запись (только чтение готовых графов)\n"
                "ai_record \"1\"\n\n"
                "// Записывать ли ботов (YaPB/PODBot) в граф (0 = нет, 1 = да)\n"
                "ai_record_bots \"0\"\n\n"
                "// Подробность записи: 0 = редкая (96u), 1 = средняя (72u), 2 = плотная (48u)\n"
                "ai_record_detail \"1\"\n\n"
                "// Максимум узлов на карту\n"
                "ai_max_nodes \"8192\"\n\n"
                "// Автосохранение графа каждые N секунд (работает только при ai_record 1)\n"
                "ai_autosave_sec \"120\"\n\n"
                "// Автоудаление невозможных/битых рёбер после 3 провалов NPC (1 = вкл, 0 = выкл)\n"
                "ai_prune_failed \"1\"\n\n"
                "// === ДЕБАГ НАСТРОЙКИ ===\n"
                "ai_debug_mode \"1\"\n"
                "ai_client_debug \"1\"\n"
                "ai_debug_draw \"0\"\n"
                "ai_debug_logs \"0\"\n";
            std::fwrite(defaultCfg, 1, std::strlen(defaultCfg), fp);
            std::fclose(fp);
        }
    } else {
        std::fclose(fp);
    }

    char cmd[256];
    std::snprintf(cmd, sizeof(cmd), "exec \"%s/ai_framework.cfg\"\n", cfgDir);
    SERVER_COMMAND(cmd);
    SERVER_EXECUTE();
}

void saveCurrentGraph(bool force) {
    if (g_graphPath.empty()) return;
    if (!force && (!g_cfgCache.enabled || !g_graph.isDirty())) return;
    if (g_graph.nodes().empty()) return;

    refreshConfigCache();
    if (g_graph.saveToFile(g_graphPath, g_cfgCache.maxNodes)) {
        MF_PrintSrvConsole("[AINAV] Saved graph: %s (nodes: %u, edges: %u, splines: %u)\n",
            g_graphPath.c_str(),
            static_cast<unsigned>(g_graph.nodes().size()),
            static_cast<unsigned>(g_graph.edges().size()),
            static_cast<unsigned>(g_graph.splinePoints().size()));
    }
}

void markPointFromPlayer(edict_t* pl, int slot) {
    g_markAPos[0] = pl->v.origin[0];
    g_markAPos[1] = pl->v.origin[1];
    g_markAPos[2] = pl->v.origin[2];
    g_hasMarkA = true;
    MF_PrintSrvConsole("[AINAV] Marked Point A at (%.1f, %.1f, %.1f) from slot %d\n",
        g_markAPos[0], g_markAPos[1], g_markAPos[2], slot);
}

void testPathToPlayer(edict_t* pl, int slot, bool printToClient) {
    if (!g_hasMarkA) {
        const char* msg = "[AINAV] Mark point A first (ai_mark)\n";
        MF_PrintSrvConsole("%s", msg);
        if (printToClient) CLIENT_PRINTF(pl, print_console, msg);
        return;
    }

    ainav::NavQueryFlags flags;
    auto res = g_astar.findPath(g_graph, g_markAPos, pl->v.origin, flags, gpGlobals->time);
    char buf[256];
    if (res.success) {
        std::snprintf(buf, sizeof(buf), "[AINAV] PATH FOUND! Steps: %u | Cost: %.1f | Expanded: %u\n",
            static_cast<unsigned>(res.steps.size()), res.totalCost, res.expandedNodes);
        g_debugDraw.setPreviewPath(res, g_graph, 15.0f);
    } else {
        std::snprintf(buf, sizeof(buf), "[AINAV] PATH FAILED! Reason: %d (1=NoStart,2=NoGoal,3=Unreachable) | Expanded: %u\n",
            static_cast<int>(res.failReason), res.expandedNodes);
    }
    MF_PrintSrvConsole("%s", buf);
    if (printToClient) CLIENT_PRINTF(pl, print_console, buf);
}

void SvrCmd_GraphSave()  { saveCurrentGraph(true); }

void SvrCmd_GraphStats() {
    MF_PrintSrvConsole("[AINAV] Map: %s | Record: %s | Debug: %s | Nodes: %u | Edges: %u | Splines: %u | Doors: %u | Buttons: %u | Sprite: %d | Dirty: %s\n",
        STRING(gpGlobals->mapname),
        g_cfgCache.enabled ? "ON" : "OFF",
        isDebugEnabled() ? "ON" : "OFF",
        static_cast<unsigned>(g_graph.nodes().size()),
        static_cast<unsigned>(g_graph.edges().size()),
        static_cast<unsigned>(g_graph.splinePoints().size()),
        static_cast<unsigned>(g_mapEntities.doorCount()),
        static_cast<unsigned>(g_mapEntities.buttonCount()),
        g_debugDraw.beamSprite(),
        g_graph.isDirty() ? "YES" : "NO");
}

void SvrCmd_GraphClear() {
    g_graph.clear();
    g_recorder.resetAllPlayers();
    MF_PrintSrvConsole("[AINAV] Current map graph cleared in memory.\n");
}

void SvrCmd_PathMark() {
    if (!isDebugEnabled()) {
        MF_PrintSrvConsole("[AINAV] Debug mode is disabled (ai_debug_mode 0).\n");
        return;
    }
    int slot = (CMD_ARGC() >= 2) ? std::atoi(CMD_ARGV(1)) : 1;
    if (slot < 1 || slot > gpGlobals->maxClients) slot = 1;
    edict_t* pl = INDEXENT(slot);
    if (pl && !pl->free) markPointFromPlayer(pl, slot);
}

void SvrCmd_PathTest() {
    if (!isDebugEnabled()) {
        MF_PrintSrvConsole("[AINAV] Debug mode is disabled (ai_debug_mode 0).\n");
        return;
    }
    int slot = (CMD_ARGC() >= 2) ? std::atoi(CMD_ARGV(1)) : 1;
    if (slot < 1 || slot > gpGlobals->maxClients) slot = 1;
    edict_t* pl = INDEXENT(slot);
    if (pl && !pl->free) testPathToPlayer(pl, slot, false);
}

void SvrCmd_NpcDebug() {
    if (!isDebugEnabled()) {
        MF_PrintSrvConsole("[AINAV] Debug mode is disabled (ai_debug_mode 0).\n");
        return;
    }
    g_npcCtrl.printDebugInfo(nullptr);
}

} // namespace

void OnAmxxAttach() {
    ainav::RegisterAmxxNatives(&g_npcCtrl, &g_graph, &g_astar);
    MF_PrintSrvConsole("[AINAV] Module attached! Version %s\n", MODULE_VERSION);
}

void OnPluginsLoaded() {
    g_npcCtrl.setForwards(ainav::RegisterAmxxForwards());
}

void OnAmxxDetach() {
    saveCurrentGraph(false);
    g_npcCtrl.clear();
}

void OnMetaAttach() {
    CVAR_REGISTER(&cv_ai_record);
    CVAR_REGISTER(&cv_ai_record_bots);
    CVAR_REGISTER(&cv_ai_record_detail);
    CVAR_REGISTER(&cv_ai_max_nodes);
    CVAR_REGISTER(&cv_ai_autosave_sec);
    CVAR_REGISTER(&cv_ai_prune_failed);
    CVAR_REGISTER(&cv_ai_debug_mode);
    CVAR_REGISTER(&cv_ai_debug_draw);
    CVAR_REGISTER(&cv_ai_client_debug);
    CVAR_REGISTER(&cv_ai_debug_logs);

    REG_SVR_COMMAND("ai_graph_save", SvrCmd_GraphSave);
    REG_SVR_COMMAND("ai_graph_stats", SvrCmd_GraphStats);
    REG_SVR_COMMAND("ai_graph_clear", SvrCmd_GraphClear);
    REG_SVR_COMMAND("ai_path_mark", SvrCmd_PathMark);
    REG_SVR_COMMAND("ai_path_test", SvrCmd_PathTest);
    REG_SVR_COMMAND("ai_npc_debug", SvrCmd_NpcDebug);
}

int OnDispatchSpawn(edict_t* pEntity) {
    if (pEntity && ENTINDEX(pEntity) == 0) {
        int spr = PRECACHE_MODEL("sprites/laserbeam.spr");
        if (spr > 0) g_debugDraw.setBeamSprite(spr);
    }
    RETURN_META_VALUE(MRES_IGNORED, 0);
}

int OnDispatchSpawn_Post(edict_t* pEntity) {
    if (pEntity && ENTINDEX(pEntity) == 0 && g_debugDraw.beamSprite() <= 0) {
        int spr = PRECACHE_MODEL("sprites/laserbeam.spr");
        if (spr > 0) g_debugDraw.setBeamSprite(spr);
    }
    RETURN_META_VALUE(MRES_IGNORED, 0);
}

void OnServerActivate_Post(edict_t* pEdictList, int edictCount, int clientMax) {
    g_recorder.resetAllPlayers();
    g_debugDraw.resetOnMapLoad();
    g_npcCtrl.clear();
    g_pathQueue.clear();
    g_hasMarkA = false;
    g_mapEntities.scanMap();

    loadOrCreateConfig();
    refreshConfigCache();

    if (g_debugDraw.beamSprite() <= 0) {
        g_debugDraw.setBeamSprite(findBeamSpriteFallback());
    }

    const char* mapName = STRING(gpGlobals->mapname);
    const char* dataDir = MF_GetLocalInfo("amxx_datadir", "addons/amxmodx/data");
    g_graphPath = MF_BuildPathname("%s/graph/%s.aigraph", dataDir, mapName ? mapName : "unknown");

    if (g_graph.loadFromFile(g_graphPath)) {
        MF_PrintSrvConsole("[AINAV] Loaded graph %s (nodes: %u, edges: %u, record: %s)\n",
            g_graphPath.c_str(),
            static_cast<unsigned>(g_graph.nodes().size()),
            static_cast<unsigned>(g_graph.edges().size()),
            g_cfgCache.enabled ? "ON" : "OFF");
    } else {
        g_graph.clear();
        MF_PrintSrvConsole("[AINAV] New graph for %s (doors: %u, buttons: %u, record: %s)\n",
            mapName ? mapName : "unknown",
            static_cast<unsigned>(g_mapEntities.doorCount()),
            static_cast<unsigned>(g_mapEntities.buttonCount()),
            g_cfgCache.enabled ? "ON" : "OFF");
    }

    float autoSec = CVAR_GET_FLOAT("ai_autosave_sec");
    g_nextAutosave = gpGlobals->time + (autoSec > 10.0f ? autoSec : 120.0f);

    RETURN_META(MRES_IGNORED);
}

void OnServerDeactivate_Post() {
    saveCurrentGraph(false);
    g_recorder.resetAllPlayers();
    g_npcCtrl.clear();
    g_pathQueue.clear();
    g_mapEntities.clear();
    RETURN_META(MRES_IGNORED);
}

void OnClientDisconnect_Post(edict_t* pEntity) {
    g_recorder.onPlayerDisconnect(pEntity);
    RETURN_META(MRES_IGNORED);
}

void OnClientCommand(edict_t* pEntity) {
    if (!isDebugEnabled() || CVAR_GET_FLOAT("ai_client_debug") <= 0.5f || !pEntity || pEntity->free) {
        RETURN_META(MRES_IGNORED);
    }

    const char* cmd = CMD_ARGV(0);
    if (!cmd) RETURN_META(MRES_IGNORED);

    int slot = ENTINDEX(pEntity);
    if (std::strcmp(cmd, "ai_debug") == 0) {
        int cur = static_cast<int>(CVAR_GET_FLOAT("ai_debug_draw"));
        int next = (cur == slot) ? 0 : slot;
        CVAR_SET_FLOAT("ai_debug_draw", static_cast<float>(next));
        CLIENT_PRINTF(pEntity, print_console, next ? "[AINAV] Debug draw ON\n" : "[AINAV] Debug draw OFF\n");
        RETURN_META(MRES_SUPERCEDE);
    }
    if (std::strcmp(cmd, "ai_mark") == 0) {
        markPointFromPlayer(pEntity, slot);
        CLIENT_PRINTF(pEntity, print_console, "[AINAV] Marked Point A at your position!\n");
        RETURN_META(MRES_SUPERCEDE);
    }
    if (std::strcmp(cmd, "ai_test") == 0) {
        testPathToPlayer(pEntity, slot, true);
        RETURN_META(MRES_SUPERCEDE);
    }
    if (std::strcmp(cmd, "ai_npc_debug") == 0) {
        g_npcCtrl.printDebugInfo(pEntity);
        RETURN_META(MRES_SUPERCEDE);
    }

    RETURN_META(MRES_IGNORED);
}

void OnStartFrame_Post() {
    refreshConfigCache();
    bool allowPrune = (CVAR_GET_FLOAT("ai_prune_failed") > 0.5f);
    g_npcCtrl.updateAll(g_graph, g_mapEntities, g_astar, g_pathQueue, allowPrune);

    if (isDebugEnabled()) {
        int viewer = static_cast<int>(CVAR_GET_FLOAT("ai_debug_draw"));
        if (viewer > 0) {
            g_debugDraw.update(g_graph, viewer);
        }
    }

    if (g_cfgCache.enabled) {
        float autoSec = CVAR_GET_FLOAT("ai_autosave_sec");
        if (autoSec >= 15.0f && gpGlobals->time >= g_nextAutosave) {
            saveCurrentGraph(false);
            g_nextAutosave = gpGlobals->time + autoSec;
        }
    }

    RETURN_META(MRES_IGNORED);
}

void OnPlayerPreThink_Post(edict_t* pEntity) {
    if (g_cfgCache.enabled) {
        g_recorder.onPlayerPreThink(pEntity, g_graph, g_cfgCache);
    }
    RETURN_META(MRES_IGNORED);
}

void OnDispatchTouch_Post(edict_t* pentTouched, edict_t* pentOther) {
    if (g_cfgCache.enabled) {
        g_recorder.onTouch(pentTouched, pentOther, g_graph, g_cfgCache);
    }
    RETURN_META(MRES_IGNORED);
}

void OnDispatchKeyValue(edict_t* pentKeyvalue, KeyValueData* pkvd) {
    g_mapEntities.onKeyValue(pentKeyvalue, pkvd);
    RETURN_META(MRES_IGNORED);
}