#if defined _aiframework_included
    #endinput
#endif
#define _aiframework_included

#pragma reqlib ainav

// Флаги поведения NPC
#define AI_FLAG_NONE            0
#define AI_FLAG_BREAK_GLASS     (1 << 0) // Сообщать о func_breakable (стёкла, венты) в ai_on_obstacle
#define AI_FLAG_USE_BUTTONS     (1 << 1) // Искать и нажимать привязанные кнопки перед закрытыми дверьми
#define AI_FLAG_CAN_SURF        (1 << 2) // Разрешить паркур / сёрф / прыжковые сплайны
#define AI_FLAG_CAN_TELEPORT    (1 << 3) // Разрешить пользоваться телепортами
#define AI_FLAG_STRICT_DOORS    (1 << 4) // Запретить открывать "напролом" двери без доступной кнопки
#define AI_FLAG_ALLOW_SPECIAL   (1 << 5) // Разрешить SPECIAL-пути (2x-4x прыжки/хук/подсадки), если честного пути нет
#define AI_FLAG_DEFAULT         (AI_FLAG_BREAK_GLASS | AI_FLAG_USE_BUTTONS | AI_FLAG_CAN_SURF | AI_FLAG_CAN_TELEPORT)

// Фильтры для ai_nav_random_waypoint
#define AI_WP_WALK_ONLY         0         // Строго только пешком по земле
#define AI_WP_ALLOW_CROUCH      (1 << 0)  // Разрешить пути через присед/венты
#define AI_WP_ALLOW_JUMP        (1 << 1)  // Разрешить паркур / прыжки / сёрф
#define AI_WP_ALLOW_LADDER      (1 << 2)  // Разрешить лестницы
#define AI_WP_ALLOW_TELEPORT    (1 << 3)  // Разрешить телепорты
#define AI_WP_ALLOW_PLATFORM    (1 << 4)  // Разрешить лифты и мосты
#define AI_WP_ALLOW_SPECIAL     (1 << 5)  // Разрешить SPECIAL-пути
#define AI_WP_NO_CROUCH_END     (1 << 6)  // Конечная точка не должна быть внутри низкой дырки
#define AI_WP_POPULAR_ONLY      (1 << 7)  // Брать только хорошо протоптанные узлы (hits >= 3)
#define AI_WP_PATH_DIST         (1 << 8)  // Считать min/max по длине пути, а не по прямой
#define AI_WP_STANDARD          (AI_WP_ALLOW_CROUCH | AI_WP_ALLOW_JUMP | AI_WP_ALLOW_LADDER | AI_WP_ALLOW_TELEPORT)

enum AIAction {
    AI_ACT_IDLE = 0,
    AI_ACT_WALK,
    AI_ACT_CROUCH,
    AI_ACT_JUMP,
    AI_ACT_SURF,
    AI_ACT_LADDER,
    AI_ACT_TELEPORT,
    AI_ACT_PLATFORM,
    AI_ACT_SPECIAL
};

enum AIFailReason {
    AI_FAIL_NONE = 0,
    AI_FAIL_NO_START_NODE = 1,
    AI_FAIL_NO_GOAL_NODE  = 2,
    AI_FAIL_UNREACHABLE   = 3
};

enum AIObstacle {
    AI_OBS_BREAKABLE = 0,
    AI_OBS_DOOR,
    AI_OBS_ENTITY
};

enum AITrapMode {
    AI_TRAP_NOTIFY = 0,
    AI_TRAP_NOCLIP = 1,
    AI_TRAP_RESPAWN = 2
};

native ai_register_npc(ent, Float:speed = 250.0, Float:gravity = 1.0, Float:z_offset = 0.0, flags = AI_FLAG_DEFAULT);
native ai_unregister_npc(ent);
native ai_set_params(ent, Float:speed = -1.0, Float:gravity = -1.0, flags = -1);
native ai_set_trap_mode(ent, AITrapMode:mode = AI_TRAP_NOTIFY, Float:timeout = 3.0);
native ai_set_crowd_params(ent, Float:path_noise = 0.20, Float:separation_radius = 36.0);
native ai_move_to(ent, const Float:target[3]);
native ai_stop(ent);
native ai_pause(ent, bool:paused);
native ai_get_lookahead(ent, Float:dist, Float:out_pos[3]);
native ai_nav_random_waypoint(const Float:origin[3], Float:out_pos[3], Float:min_dist = 300.0, Float:max_dist = 1500.0, flags = AI_WP_STANDARD, min_hits = 1);

forward ai_on_action(ent, AIAction:action);
forward ai_on_goal_reached(ent);
forward ai_on_path_failed(ent, AIFailReason:reason);
forward ai_on_obstacle(ent, obstacle_ent, AIObstacle:type);
forward ai_on_trapped(ent, AITrapMode:mode_used);