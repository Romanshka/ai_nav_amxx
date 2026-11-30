#include "amxx_api/natives.h"

namespace ainav {

namespace {

NpcController* g_ctrl   = nullptr;
NavGraph*      g_nav    = nullptr;
AStarSolver*   g_solver = nullptr;

// native ai_register_npc(ent, Float:speed = 250.0, Float:gravity = 1.0, Float:z_offset = 0.0, flags = AI_FLAG_DEFAULT);
cell AMX_NATIVE_CALL n_ai_register_npc(AMX* amx, cell* params) {
    if (!g_ctrl) return 0;
    int ent = params[1];
    float speed = amx_ctof(params[2]);
    float grav  = amx_ctof(params[3]);
    float zOff  = amx_ctof(params[4]);
    int flags   = params[5];
    return g_ctrl->registerNpc(ent, speed, grav, zOff, flags) ? 1 : 0;
}

// native ai_unregister_npc(ent);
cell AMX_NATIVE_CALL n_ai_unregister_npc(AMX* amx, cell* params) {
    if (!g_ctrl) return 0;
    g_ctrl->unregisterNpc(params[1]);
    return 1;
}

// native ai_set_params(ent, Float:speed = -1.0, Float:gravity = -1.0, flags = -1);
cell AMX_NATIVE_CALL n_ai_set_params(AMX* amx, cell* params) {
    if (!g_ctrl) return 0;
    int ent = params[1];
    float speed = amx_ctof(params[2]);
    float grav  = amx_ctof(params[3]);
    int flags   = params[4];
    return g_ctrl->setParams(ent, speed, grav, flags) ? 1 : 0;
}

// native ai_set_trap_mode(ent, AITrapMode:mode = AI_TRAP_NOTIFY, Float:timeout = 3.0);
cell AMX_NATIVE_CALL n_ai_set_trap_mode(AMX* amx, cell* params) {
    if (!g_ctrl) return 0;
    int ent = params[1];
    AITrapMode mode = static_cast<AITrapMode>(params[2]);
    float timeout = amx_ctof(params[3]);
    return g_ctrl->setTrapMode(ent, mode, timeout) ? 1 : 0;
}

// native ai_set_crowd_params(ent, Float:path_noise = 0.20, Float:separation_radius = 36.0);
cell AMX_NATIVE_CALL n_ai_set_crowd_params(AMX* amx, cell* params) {
    if (!g_ctrl) return 0;
    return g_ctrl->setCrowdParams(params[1], amx_ctof(params[2]), amx_ctof(params[3])) ? 1 : 0;
}

// native ai_move_to(ent, const Float:target[3]);
cell AMX_NATIVE_CALL n_ai_move_to(AMX* amx, cell* params) {
    if (!g_ctrl) return 0;
    int ent = params[1];
    cell* addr = MF_GetAmxAddr(amx, params[2]);
    float target[3] = { amx_ctof(addr[0]), amx_ctof(addr[1]), amx_ctof(addr[2]) };
    return g_ctrl->moveTo(ent, target) ? 1 : 0;
}

// native ai_stop(ent);
cell AMX_NATIVE_CALL n_ai_stop(AMX* amx, cell* params) {
    if (!g_ctrl) return 0;
    return g_ctrl->stop(params[1]) ? 1 : 0;
}

// native ai_pause(ent, bool:paused);
cell AMX_NATIVE_CALL n_ai_pause(AMX* amx, cell* params) {
    if (!g_ctrl) return 0;
    return g_ctrl->pause(params[1], params[2] != 0) ? 1 : 0;
}

// native ai_get_lookahead(ent, Float:dist, Float:out_pos[3]);
cell AMX_NATIVE_CALL n_ai_get_lookahead(AMX* amx, cell* params) {
    if (!g_ctrl || !g_nav) return 0;
    int ent = params[1];
    float dist = amx_ctof(params[2]);
    float out[3]{};
    if (!g_ctrl->getLookahead(ent, *g_nav, dist, out)) return 0;

    cell* addr = MF_GetAmxAddr(amx, params[3]);
    addr[0] = amx_ftoc(out[0]);
    addr[1] = amx_ftoc(out[1]);
    addr[2] = amx_ftoc(out[2]);
    return 1;
}

// native ai_nav_random_waypoint(const Float:origin[3], Float:out_pos[3], Float:min_dist = 300.0, Float:max_dist = 1500.0, flags = AI_WP_STANDARD, min_hits = 1);
cell AMX_NATIVE_CALL n_ai_nav_random_waypoint(AMX* amx, cell* params) {
    if (!g_nav || !g_solver) return 0;
    cell* origAddr = MF_GetAmxAddr(amx, params[1]);
    float orig[3] = { amx_ctof(origAddr[0]), amx_ctof(origAddr[1]), amx_ctof(origAddr[2]) };

    float minDist = amx_ctof(params[3]);
    float maxDist = amx_ctof(params[4]);
    int flags     = params[5];
    int minHits   = params[6];

    float out[3]{};
    if (!g_solver->findRandomWaypoint(*g_nav, orig, minDist, maxDist, flags, minHits, gpGlobals->time, out)) {
        return 0;
    }

    cell* outAddr = MF_GetAmxAddr(amx, params[2]);
    outAddr[0] = amx_ftoc(out[0]);
    outAddr[1] = amx_ftoc(out[1]);
    outAddr[2] = amx_ftoc(out[2]);
    return 1;
}

AMX_NATIVE_INFO g_ainavNatives[] = {
    { "ai_register_npc",        n_ai_register_npc        },
    { "ai_unregister_npc",      n_ai_unregister_npc      },
    { "ai_set_params",          n_ai_set_params          },
    { "ai_set_trap_mode",       n_ai_set_trap_mode       },
    { "ai_set_crowd_params",    n_ai_set_crowd_params    },
    { "ai_move_to",             n_ai_move_to             },
    { "ai_stop",                n_ai_stop                },
    { "ai_pause",               n_ai_pause               },
    { "ai_get_lookahead",       n_ai_get_lookahead       },
    { "ai_nav_random_waypoint", n_ai_nav_random_waypoint },
    { nullptr,                  nullptr                  }
};

} // namespace

void RegisterAmxxNatives(NpcController* controller, NavGraph* graph, AStarSolver* solver) {
    g_ctrl = controller;
    g_nav = graph;
    g_solver = solver;
    MF_AddNatives(g_ainavNatives);
}

ForwardIds RegisterAmxxForwards() {
    ForwardIds ids;
    ids.onAction      = MF_RegisterForward("ai_on_action",       ET_IGNORE, FP_CELL, FP_CELL, FP_DONE);
    ids.onGoalReached = MF_RegisterForward("ai_on_goal_reached", ET_IGNORE, FP_CELL, FP_DONE);
    ids.onPathFailed  = MF_RegisterForward("ai_on_path_failed",  ET_IGNORE, FP_CELL, FP_CELL, FP_DONE);
    ids.onObstacle    = MF_RegisterForward("ai_on_obstacle",     ET_IGNORE, FP_CELL, FP_CELL, FP_CELL, FP_DONE);
    ids.onTrapped     = MF_RegisterForward("ai_on_trapped",      ET_IGNORE, FP_CELL, FP_CELL, FP_DONE);
    return ids;
}

} // namespace ainav