#include <amxmodx>
#include <fakemeta>
#include <hamsandwich>
#include <aiframework>

#define PLUGIN  "AI Framework Showcase"
#define VERSION "2.0"
#define AUTHOR  "AI_Framework"

new const NPC_CLASSNAME[] = "npc_ai_unit";
new const MODEL_HUNTER[]  = "models/player/leet/leet.mdl";
new const MODEL_HIDER[]   = "models/player/gign/gign.mdl";

enum {
    SEQ_IDLE   = 1,
    SEQ_RUN    = 4,
    SEQ_CROUCH = 5,
    SEQ_JUMP   = 6,
    SEQ_SWIM   = 8,
    SEQ_ATTACK = 75
};

enum {
    MODE_NONE = 0,
    MODE_SINGLE,
    MODE_SWARM,
    MODE_HIDESEEK
};

enum {
    ROLE_NONE = 0,
    ROLE_SINGLE_HUNTER,
    ROLE_SWARM_HUNTER,
    ROLE_HIDER,
    ROLE_HS_HUNTER
};

#define MAX_AI_NPCS 20

// Общий пул ботов
new g_ActiveMode = MODE_NONE;
new g_NpcEnt[MAX_AI_NPCS];
new g_NpcRole[MAX_AI_NPCS];
new bool:g_NpcAlive[MAX_AI_NPCS];
new g_NpcTargetSlot[MAX_AI_NPCS];       // Для пряток: индекс цели среди 0..9
new bool:g_NpcRoamer[MAX_AI_NPCS];      // true = перебегает (7 ботов), false = сидит в укрытии (3 бота)
new g_NpcWpFlags[MAX_AI_NPCS];
new g_NpcOrderNum[MAX_AI_NPCS];         // Номер бота (1..10 для прячущихся, 1..5 для хантеров)
new Float:g_NpcNextAttack[MAX_AI_NPCS];
new Float:g_NpcNextMove[MAX_AI_NPCS];
new Float:g_NpcNextFailMsg[MAX_AI_NPCS];

// Настройки для "Тест 1 AI" и "Тест РОЙ"
new Float:g_CfgSpeed = 260.0;
new Float:g_CfgNoise = 0.20;
new Float:g_CfgSep   = 36.0;
new bool:g_CfgHunting = false;
new bool:g_CfgRandomMode = true;
new bool:g_CfgAllowSpecial = true;
new AITrapMode:g_CfgTrapMode = AI_TRAP_NOCLIP;
new g_CfgTargetPlayer = 0;

// Состояние для "Пряток"
new g_HideSeekCountdown = 0;
new bool:g_HuntersReleased = false;
new g_AdminCaller = 0;

new const g_HunterOrd[][] = { "ПЕРВЫЙ", "ВТОРОЙ", "ТРЕТИЙ", "ЧЕТВЁРТЫЙ", "ПЯТЫЙ" };

public plugin_precache() {
    precache_model(MODEL_HUNTER);
    precache_model(MODEL_HIDER);
}

public plugin_init() {
    register_plugin(PLUGIN, VERSION, AUTHOR);
    register_clcmd("say /aimenu", "Cmd_OpenRootMenu");
    register_clcmd("ai_menu", "Cmd_OpenRootMenu");

    set_task(0.2, "Task_UpdateAllAI", 1001, _, _, "b");
    set_task(1.0, "Task_HideSeekTimer", 1002, _, _, "b");
}

// ======================= ГЛАВНОЕ МЕНЮ (/aimenu) =======================

public Cmd_OpenRootMenu(id) {
    new menu = menu_create("\y[AI Framework] \wВыбор режима теста", "Menu_RootHandler");

    menu_additem(menu, "\w1. Тест \y1 AI \w(одиночный охотник)", "1");
    menu_additem(menu, "\w2. Тест \yРОЙ \w(5 ботов с разными путями)", "2");
    menu_additem(menu, "\w3. Тест \yПРЯТКИ \w(10 прячущихся vs 5 хантеров)", "3");
    menu_additem(menu, "\r4. Удалить всех активных ботов", "4");

    menu_display(id, menu, 0);
    return PLUGIN_HANDLED;
}

public Menu_RootHandler(id, menu, item) {
    if (item == MENU_EXIT) {
        menu_destroy(menu);
        return PLUGIN_HANDLED;
    }

    new szData[6], iAccess, iCallback;
    menu_item_getinfo(menu, item, iAccess, szData, charsmax(szData), _, _, iCallback);
    new key = str_to_num(szData);
    menu_destroy(menu);

    switch (key) {
        case 1: OpenSingleOrSwarmMenu(id, false);
        case 2: OpenSingleOrSwarmMenu(id, true);
        case 3: OpenHideSeekMenu(id);
        case 4: {
            DestroyAllNpcs();
            client_print(id, print_chat, "[AI] Все боты удалены.");
            Cmd_OpenRootMenu(id);
        }
    }
    return PLUGIN_HANDLED;
}

// ======================= МЕНЮ "ТЕСТ 1 AI" и "ТЕСТ РОЙ" =======================

OpenSingleOrSwarmMenu(id, bool:isSwarm) {
    new title[96];
    formatex(title, charsmax(title), isSwarm ? "\y[AI] \wТест РОЙ (5 ботов)" : "\y[AI] \wТест 1 AI");
    new menu = menu_create(title, isSwarm ? "Menu_SwarmHandler" : "Menu_SingleHandler");

    new bool:hasBots = isSwarm ? (g_ActiveMode == MODE_SWARM && CountAliveByRole(ROLE_SWARM_HUNTER) > 0)
                               : (g_ActiveMode == MODE_SINGLE && CountAliveByRole(ROLE_SINGLE_HUNTER) > 0);

    if (isSwarm) {
        menu_additem(menu, hasBots ? "\rУдалить рой (5 ботов)" : "\yЗаспавнить рой (5 ботов)", "1");
    } else {
        menu_additem(menu, hasBots ? "\rУдалить NPC" : "\yСоздать NPC (перед собой)", "1");
    }

    new szItem[128];
    formatex(szItem, charsmax(szItem), "Скорость: \y%.0f", g_CfgSpeed);
    menu_additem(menu, szItem, "2");

    formatex(szItem, charsmax(szItem), "Шум маршрута: \y%.2f", g_CfgNoise);
    menu_additem(menu, szItem, "3");

    formatex(szItem, charsmax(szItem), "Расталкивание: \y%.0f u", g_CfgSep);
    menu_additem(menu, szItem, "4");

    if (g_CfgRandomMode) {
        menu_additem(menu, "Жертва: \y[Случайный игрок]", "5");
    } else {
        new szName[32] = "Не выбран";
        if (is_user_alive(g_CfgTargetPlayer)) get_user_name(g_CfgTargetPlayer, szName, charsmax(szName));
        formatex(szItem, charsmax(szItem), "Жертва: \y[Игрок: %s]", szName);
        menu_additem(menu, szItem, "5");
    }

    menu_additem(menu, "Выбрать игрока...", "6");
    menu_additem(menu, g_CfgHunting ? "\r[Остановить охоту]" : "\y[Запустить охоту]", "7");

    formatex(szItem, charsmax(szItem), "SPECIAL-пути: \y[%s]", g_CfgAllowSpecial ? "Вкл" : "Выкл");
    menu_additem(menu, szItem, "8");

    new const szTrapNames[][] = { "Ошибка", "Noclip", "Респавн" };
    formatex(szItem, charsmax(szItem), "Ловушка: \y[%s]", szTrapNames[_:g_CfgTrapMode]);
    menu_additem(menu, szItem, "9");

    menu_display(id, menu, 0);
}

public Menu_SingleHandler(id, menu, item) {
    return HandleSingleOrSwarm(id, menu, item, false);
}

public Menu_SwarmHandler(id, menu, item) {
    return HandleSingleOrSwarm(id, menu, item, true);
}

HandleSingleOrSwarm(id, menu, item, bool:isSwarm) {
    if (item == MENU_EXIT) {
        menu_destroy(menu);
        Cmd_OpenRootMenu(id);
        return PLUGIN_HANDLED;
    }

    new szData[6], iAccess, iCallback;
    menu_item_getinfo(menu, item, iAccess, szData, charsmax(szData), _, _, iCallback);
    new key = str_to_num(szData);
    menu_destroy(menu);

    switch (key) {
        case 1: {
            new targetMode = isSwarm ? MODE_SWARM : MODE_SINGLE;
            if (g_ActiveMode == targetMode && CountAliveByRole(isSwarm ? ROLE_SWARM_HUNTER : ROLE_SINGLE_HUNTER) > 0) {
                DestroyAllNpcs();
                client_print(id, print_chat, "[AI] Боты удалены.");
            } else {
                DestroyAllNpcs();
                g_ActiveMode = targetMode;
                if (isSwarm) SpawnSwarm(id);
                else SpawnSingle(id);
            }
        }
        case 2: {
            g_CfgSpeed += 50.0;
            if (g_CfgSpeed > 450.0) g_CfgSpeed = 200.0;
            ApplyParamsToActive();
        }
        case 3: {
            if (g_CfgNoise < 0.05)      g_CfgNoise = 0.20;
            else if (g_CfgNoise < 0.30) g_CfgNoise = 0.45;
            else if (g_CfgNoise < 0.60) g_CfgNoise = 0.85;
            else                        g_CfgNoise = 0.0;
            ApplyParamsToActive();
        }
        case 4: {
            if (g_CfgSep < 5.0)       g_CfgSep = 36.0;
            else if (g_CfgSep < 45.0) g_CfgSep = 56.0;
            else                      g_CfgSep = 0.0;
            ApplyParamsToActive();
        }
        case 5: {
            g_CfgRandomMode = !g_CfgRandomMode;
            if (g_CfgRandomMode) g_CfgTargetPlayer = PickRandomAlivePlayer();
        }
        case 6: {
            g_AdminCaller = isSwarm ? 1 : 0;
            ShowPlayerSelectMenu(id);
            return PLUGIN_HANDLED;
        }
        case 7: {
            if (CountAliveByRole(isSwarm ? ROLE_SWARM_HUNTER : ROLE_SINGLE_HUNTER) == 0) {
                client_print(id, print_chat, "[AI] Сначала заспавните ботов!");
            } else {
                g_CfgHunting = !g_CfgHunting;
                if (!g_CfgHunting) {
                    StopAllActive();
                } else if (g_CfgRandomMode || !is_user_alive(g_CfgTargetPlayer)) {
                    g_CfgTargetPlayer = PickRandomAlivePlayer();
                }
            }
        }
        case 8: {
            g_CfgAllowSpecial = !g_CfgAllowSpecial;
            ApplyParamsToActive();
        }
        case 9: {
            g_CfgTrapMode = AITrapMode:((_:g_CfgTrapMode + 1) % 3);
            ApplyParamsToActive();
        }
    }

    OpenSingleOrSwarmMenu(id, isSwarm);
    return PLUGIN_HANDLED;
}

ShowPlayerSelectMenu(id) {
    new menu = menu_create("\yВыберите игрока-жертву", "Menu_PlayerHandler");
    new players[32], num, szName[32], szId[4];
    get_players(players, num, "a");

    for (new i = 0; i < num; i++) {
        new pid = players[i];
        get_user_name(pid, szName, charsmax(szName));
        num_to_str(pid, szId, charsmax(szId));
        menu_additem(menu, szName, szId);
    }
    menu_display(id, menu, 0);
}

public Menu_PlayerHandler(id, menu, item) {
    if (item != MENU_EXIT) {
        new szData[6], iAccess, iCallback;
        menu_item_getinfo(menu, item, iAccess, szData, charsmax(szData), _, _, iCallback);
        new pid = str_to_num(szData);
        if (is_user_alive(pid)) {
            g_CfgRandomMode = false;
            g_CfgTargetPlayer = pid;
        }
    }
    menu_destroy(menu);
    OpenSingleOrSwarmMenu(id, g_AdminCaller != 0);
    return PLUGIN_HANDLED;
}

// ======================= МЕНЮ "ТЕСТ ПРЯТКИ" =======================

OpenHideSeekMenu(id) {
    new menu = menu_create("\y[AI] \wТест ПРЯТКИ (10 vs 5)", "Menu_HideSeekHandler");

    if (g_ActiveMode == MODE_HIDESEEK && CountTotalAlive() > 0) {
        new szInfo[96];
        formatex(szInfo, charsmax(szInfo), "\rОстановить прятки (Живы: %d пряч. / %d хант.)",
            CountAliveByRole(ROLE_HIDER), CountAliveByRole(ROLE_HS_HUNTER));
        menu_additem(menu, szInfo, "1");
    } else {
        menu_additem(menu, "\yЗапустить ПРЯТКИ (10 прячущихся + 5 хантеров)", "1");
    }

    menu_additem(menu, "\wНазад в главное меню", "2");
    menu_display(id, menu, 0);
}

public Menu_HideSeekHandler(id, menu, item) {
    if (item == MENU_EXIT) {
        menu_destroy(menu);
        Cmd_OpenRootMenu(id);
        return PLUGIN_HANDLED;
    }

    new szData[6], iAccess, iCallback;
    menu_item_getinfo(menu, item, iAccess, szData, charsmax(szData), _, _, iCallback);
    new key = str_to_num(szData);
    menu_destroy(menu);

    if (key == 1) {
        if (g_ActiveMode == MODE_HIDESEEK && CountTotalAlive() > 0) {
            DestroyAllNpcs();
            client_print(0, print_chat, "[ПРЯТКИ] Игра остановлена админом.");
        } else {
            StartHideAndSeek(id);
        }
        OpenHideSeekMenu(id);
    } else {
        Cmd_OpenRootMenu(id);
    }
    return PLUGIN_HANDLED;
}

// ======================= СПАВН РЕЖИМОВ =======================

SpawnSingle(adminId) {
    new iOrigin[3], Float:fOrigin[3];
    get_user_origin(adminId, iOrigin, 3);
    IVecFVec(iOrigin, fOrigin);
    fOrigin[2] += 40.0;

    new flags = AI_FLAG_DEFAULT | (g_CfgAllowSpecial ? AI_FLAG_ALLOW_SPECIAL : 0);
    CreateNpcSlot(0, ROLE_SINGLE_HUNTER, MODEL_HUNTER, fOrigin, g_CfgSpeed, flags, g_CfgNoise, g_CfgSep, 255, 60, 60);
    client_print(adminId, print_chat, "[AI] Одиночный NPC создан.");
}

SpawnSwarm(adminId) {
    new iOrigin[3], Float:fBase[3];
    get_user_origin(adminId, iOrigin, 3);
    IVecFVec(iOrigin, fBase);
    fBase[2] += 40.0;

    // 5 вариантов настроек для роя: разный шум и разрешения, чтобы шли разными путями
    new Float:noiseOffsets[5] = { 0.05, 0.25, 0.50, 0.75, 1.00 };
    new extraFlags[5] = {
        AI_FLAG_DEFAULT,
        AI_FLAG_DEFAULT | AI_FLAG_ALLOW_SPECIAL,
        AI_FLAG_BREAK_GLASS | AI_FLAG_USE_BUTTONS | AI_FLAG_CAN_TELEPORT,
        AI_FLAG_DEFAULT | AI_FLAG_ALLOW_SPECIAL,
        AI_FLAG_DEFAULT
    };

    for (new i = 0; i < 5; i++) {
        new Float:spawnPos[3];
        if (!ai_nav_random_waypoint(fBase, spawnPos, 100.0, 650.0, AI_WP_STANDARD | AI_WP_NO_CROUCH_END, 1)) {
            // Запасной спавн сеткой вокруг прицела, если графа в этой зоне ещё нет
            spawnPos[0] = fBase[0] + floatcos(float(i) * 1.256, radian) * 90.0;
            spawnPos[1] = fBase[1] + floatsin(float(i) * 1.256, radian) * 90.0;
            spawnPos[2] = fBase[2];
        }

        new Float:botSpeed = g_CfgSpeed + float((i - 2) * 12);
        new Float:botNoise = g_CfgNoise + noiseOffsets[i] * 0.35;
        new flags = extraFlags[i] | (g_CfgAllowSpecial ? AI_FLAG_ALLOW_SPECIAL : 0);

        CreateNpcSlot(i, ROLE_SWARM_HUNTER, MODEL_HUNTER, spawnPos, botSpeed, flags, botNoise, g_CfgSep, 255, 80, 40);
    }

    client_print(adminId, print_chat, "[AI] Заспавнен РОЙ из 5 ботов с разными параметрами поиска и шума!");
}

StartHideAndSeek(adminId) {
    DestroyAllNpcs();
    g_ActiveMode = MODE_HIDESEEK;
    g_HideSeekCountdown = 20;
    g_HuntersReleased = false;

    new Float:adminPos[3];
    pev(adminId, pev_origin, adminPos);

    // Разные фильтры поиска точек для прячущихся (пешком / паркур / венты / лифты / телепорты)
    new const wpVariants[10] = {
        AI_WP_WALK_ONLY | AI_WP_NO_CROUCH_END,
        AI_WP_ALLOW_CROUCH | AI_WP_ALLOW_JUMP,
        AI_WP_STANDARD,
        AI_WP_STANDARD | AI_WP_ALLOW_PLATFORM,
        AI_WP_ALLOW_JUMP | AI_WP_ALLOW_LADDER | AI_WP_NO_CROUCH_END,
        AI_WP_STANDARD | AI_WP_POPULAR_ONLY,
        AI_WP_ALLOW_CROUCH | AI_WP_ALLOW_TELEPORT | AI_WP_ALLOW_JUMP,
        AI_WP_ALLOW_CROUCH | AI_WP_ALLOW_JUMP | AI_WP_ALLOW_LADDER, // 8-й (кемпер)
        AI_WP_STANDARD | AI_WP_ALLOW_SPECIAL,                        // 9-й (кемпер)
        AI_WP_ALLOW_CROUCH | AI_WP_ALLOW_PLATFORM                    // 10-й (кемпер)
    };

    // 1. Спавним 10 прячущихся (слоты 0..9)
    for (new i = 0; i < 10; i++) {
        new Float:spawnPos[3];
        if (!ai_nav_random_waypoint(adminPos, spawnPos, 150.0, -1.0, AI_WP_NO_CROUCH_END, 1)) {
            spawnPos[0] = adminPos[0] + float((i % 5) - 2) * 56.0;
            spawnPos[1] = adminPos[1] + float((i / 5) + 1) * 56.0;
            spawnPos[2] = adminPos[2];
        }

        new flags = AI_FLAG_DEFAULT | AI_FLAG_ALLOW_SPECIAL;
        new Float:spd = 245.0 + float(random_num(-15, 20));
        new Float:noise = 0.25 + float(random_num(0, 40)) * 0.01;

        CreateNpcSlot(i, ROLE_HIDER, MODEL_HIDER, spawnPos, spd, flags, noise, 32.0, 60, 220, 255);
        g_NpcOrderNum[i] = i + 1;
        g_NpcWpFlags[i] = wpVariants[i];
        g_NpcRoamer[i] = (i < 7); // 7 перебегают, 3 прячутся на одной точке!

        // Сразу задаём первую точку разбега
        SendHiderToRandomSpot(i);
    }

    // 2. Спавним 5 хантеров (слоты 10..14) чуть быстрее прячущихся
    for (new h = 0; h < 5; h++) {
        new slot = 10 + h;
        new Float:spawnPos[3];
        if (!ai_nav_random_waypoint(adminPos, spawnPos, 100.0, 500.0, AI_WP_NO_CROUCH_END, 1)) {
            spawnPos[0] = adminPos[0] + float(h - 2) * 52.0;
            spawnPos[1] = adminPos[1] - 80.0;
            spawnPos[2] = adminPos[2];
        }

        new flags = AI_FLAG_DEFAULT | AI_FLAG_ALLOW_SPECIAL;
        new Float:hunterSpeed = 325.0 + float(h * 8);
        new Float:hunterNoise = 0.15 + float(h) * 0.10;

        CreateNpcSlot(slot, ROLE_HS_HUNTER, MODEL_HUNTER, spawnPos, hunterSpeed, flags, hunterNoise, 36.0, 255, 40, 40);
        g_NpcOrderNum[slot] = h + 1;
        g_NpcTargetSlot[slot] = PickRandomAliveHiderSlot();
        ai_pause(g_NpcEnt[slot], true); // Ждут 20 секунд!
    }

    client_print(0, print_chat, "[ПРЯТКИ] Старт! 10 ботов разбегаются (7 бегунов, 3 прячутся). У 5 хантеров задержка 20 сек!");
}

CreateNpcSlot(slot, role, const model[], const Float:origin[3], Float:speed, flags, Float:noise, Float:sep, r, g, b) {
    new ent = engfunc(EngFunc_CreateNamedEntity, engfunc(EngFunc_AllocString, "info_target"));
    if (!pev_valid(ent)) return 0;

    set_pev(ent, pev_classname, NPC_CLASSNAME);
    engfunc(EngFunc_SetModel, ent, model);

    set_pev(ent, pev_solid, SOLID_BBOX);
    set_pev(ent, pev_movetype, MOVETYPE_NONE);
    set_pev(ent, pev_takedamage, DAMAGE_NO);
    engfunc(EngFunc_SetSize, ent, Float:{-16.0, -16.0, -36.0}, Float:{16.0, 16.0, 36.0});
    engfunc(EngFunc_SetOrigin, ent, origin);

    // Подсветка, чтобы легко различать в тесте
    set_pev(ent, pev_renderfx, kRenderFxGlowShell);
    new Float:col[3];
    col[0] = float(r); col[1] = float(g); col[2] = float(b);
    set_pev(ent, pev_rendercolor, col);
    set_pev(ent, pev_rendermode, kRenderNormal);
    set_pev(ent, pev_renderamt, 14.0);

    SetNpcAnim(ent, SEQ_IDLE);

    ai_register_npc(ent, speed, 1.0, 0.0, flags);
    ai_set_trap_mode(ent, g_CfgTrapMode, 3.0);
    ai_set_crowd_params(ent, noise, sep);

    g_NpcEnt[slot] = ent;
    g_NpcRole[slot] = role;
    g_NpcAlive[slot] = true;
    g_NpcTargetSlot[slot] = -1;
    g_NpcNextAttack[slot] = 0.0;
    g_NpcNextMove[slot] = 0.0;
    g_NpcNextFailMsg[slot] = 0.0;
    return ent;
}

DestroyAllNpcs() {
    g_CfgHunting = false;
    g_ActiveMode = MODE_NONE;
    g_HideSeekCountdown = 0;
    g_HuntersReleased = false;

    for (new i = 0; i < MAX_AI_NPCS; i++) {
        if (g_NpcAlive[i] && pev_valid(g_NpcEnt[i])) {
            ai_unregister_npc(g_NpcEnt[i]);
            engfunc(EngFunc_RemoveEntity, g_NpcEnt[i]);
        }
        g_NpcEnt[i] = 0;
        g_NpcRole[i] = ROLE_NONE;
        g_NpcAlive[i] = false;
        g_NpcTargetSlot[i] = -1;
    }
}

ApplyParamsToActive() {
    new flags = AI_FLAG_DEFAULT | (g_CfgAllowSpecial ? AI_FLAG_ALLOW_SPECIAL : 0);
    for (new i = 0; i < MAX_AI_NPCS; i++) {
        if (!g_NpcAlive[i] || !pev_valid(g_NpcEnt[i])) continue;
        ai_set_params(g_NpcEnt[i], g_CfgSpeed, 1.0, flags);
        ai_set_trap_mode(g_NpcEnt[i], g_CfgTrapMode, 3.0);
        ai_set_crowd_params(g_NpcEnt[i], g_CfgNoise + (g_NpcRole[i] == ROLE_SWARM_HUNTER ? float(i) * 0.08 : 0.0), g_CfgSep);
    }
}

StopAllActive() {
    for (new i = 0; i < MAX_AI_NPCS; i++) {
        if (!g_NpcAlive[i] || !pev_valid(g_NpcEnt[i])) continue;
        ai_stop(g_NpcEnt[i]);
        SetNpcAnim(g_NpcEnt[i], SEQ_IDLE);
    }
}

// ======================= ТАЙМЕР ПРЯТОК (20 СЕК) =======================

public Task_HideSeekTimer() {
    if (g_ActiveMode != MODE_HIDESEEK || g_HuntersReleased) return;

    if (g_HideSeekCountdown > 0) {
        if (g_HideSeekCountdown == 20 || g_HideSeekCountdown == 15 || g_HideSeekCountdown == 10 || g_HideSeekCountdown <= 5) {
            client_print(0, print_chat, "[ПРЯТКИ] Охотники выйдут через %d сек...", g_HideSeekCountdown);
        }
        g_HideSeekCountdown--;
        return;
    }

    g_HuntersReleased = true;
    client_print(0, print_chat, "[ПРЯТКИ] 5 ХАНТЕРОВ НАЧАЛИ ОХОТУ!");
    for (new i = 10; i < 15; i++) {
        if (g_NpcAlive[i] && pev_valid(g_NpcEnt[i])) {
            ai_pause(g_NpcEnt[i], false);
        }
    }
}

// ======================= ОСНОВНОЙ ТИК ВСЕХ РЕЖИМОВ =======================

public Task_UpdateAllAI() {
    if (g_ActiveMode == MODE_NONE) return;

    new Float:fNow = get_gametime();

    // 1. Одиночный / Рой охотятся на игроков
    if (g_ActiveMode == MODE_SINGLE || g_ActiveMode == MODE_SWARM) {
        if (!g_CfgHunting) return;

        if (!is_user_alive(g_CfgTargetPlayer)) {
            if (g_CfgRandomMode) g_CfgTargetPlayer = PickRandomAlivePlayer();
            if (!is_user_alive(g_CfgTargetPlayer)) {
                StopAllActive();
                return;
            }
        }

        for (new i = 0; i < MAX_AI_NPCS; i++) {
            if (!g_NpcAlive[i] || !pev_valid(g_NpcEnt[i])) continue;
            new ent = g_NpcEnt[i];

            // В рое при рандоме каждый бот может выбрать свою жертву, если игроков несколько
            new vic = g_CfgTargetPlayer;
            if (g_CfgRandomMode && g_ActiveMode == MODE_SWARM) {
                if (!is_user_alive(g_NpcTargetSlot[i])) {
                    g_NpcTargetSlot[i] = PickRandomAlivePlayer();
                }
                if (is_user_alive(g_NpcTargetSlot[i])) vic = g_NpcTargetSlot[i];
            }

            new Float:fNpcPos[3], Float:fVicPos[3];
            pev(ent, pev_origin, fNpcPos);
            pev(vic, pev_origin, fVicPos);

            if (get_distance_f(fNpcPos, fVicPos) <= 68.0) {
                if (fNow >= g_NpcNextAttack[i]) {
                    ai_pause(ent, true);
                    FacePoint(ent, fVicPos);
                    SetNpcAnim(ent, SEQ_ATTACK);
                    ExecuteHamB(Ham_TakeDamage, vic, ent, ent, 100.0, DMG_SLASH);
                    g_NpcNextAttack[i] = fNow + 0.7;
                }
                continue;
            }

            if (fNow >= g_NpcNextAttack[i]) {
                ai_pause(ent, false);
                ai_move_to(ent, fVicPos);
                new Float:fLook[3];
                if (ai_get_lookahead(ent, 64.0, fLook)) FacePoint(ent, fLook);
            }
        }
        return;
    }

    // 2. Режим ПРЯТКИ (10 прячущихся + 5 хантеров)
    if (g_ActiveMode == MODE_HIDESEEK) {
        new aliveHiders = CountAliveByRole(ROLE_HIDER);
        if (aliveHiders == 0) {
            client_print(0, print_chat, "[ПРЯТКИ] ВСЕ 10 БОТОВ ПОЙМАНЫ! Удаляем всех ботов...");
            DestroyAllNpcs();
            return;
        }

        // Поворот и периодическая перебежка 7-ми прячущихся
        for (new i = 0; i < 10; i++) {
            if (!g_NpcAlive[i] || !pev_valid(g_NpcEnt[i])) continue;
            new ent = g_NpcEnt[i];

            new Float:fLook[3];
            if (ai_get_lookahead(ent, 64.0, fLook)) FacePoint(ent, fLook);

            if (g_NpcRoamer[i] && fNow >= g_NpcNextMove[i]) {
                SendHiderToRandomSpot(i);
            }
        }

        if (!g_HuntersReleased) return;

        // Охота 5 хантеров
        for (new h = 10; h < 15; h++) {
            if (!g_NpcAlive[h] || !pev_valid(g_NpcEnt[h])) continue;
            new hEnt = g_NpcEnt[h];

            new tSlot = g_NpcTargetSlot[h];
            if (tSlot < 0 || tSlot >= 10 || !g_NpcAlive[tSlot] || !pev_valid(g_NpcEnt[tSlot])) {
                tSlot = PickRandomAliveHiderSlot();
                g_NpcTargetSlot[h] = tSlot;
                if (tSlot < 0) continue;
            }

            new tEnt = g_NpcEnt[tSlot];
            new Float:fHPos[3], Float:fTPos[3];
            pev(hEnt, pev_origin, fHPos);
            pev(tEnt, pev_origin, fTPos);

            if (get_distance_f(fHPos, fTPos) <= 72.0) {
                // Поймал!
                ai_pause(hEnt, true);
                FacePoint(hEnt, fTPos);
                SetNpcAnim(hEnt, SEQ_ATTACK);

                ai_unregister_npc(tEnt);
                engfunc(EngFunc_RemoveEntity, tEnt);
                g_NpcEnt[tSlot] = 0;
                g_NpcAlive[tSlot] = false;

                new left = CountAliveByRole(ROLE_HIDER);
                client_print(0, print_chat, "[ПРЯТКИ] %s ХАНТЕР ПОЙМАЛ %d БОТА! (Осталось: %d)",
                    g_HunterOrd[g_NpcOrderNum[h] - 1], g_NpcOrderNum[tSlot], left);

                g_NpcNextAttack[h] = fNow + 0.5;
                g_NpcTargetSlot[h] = PickRandomAliveHiderSlot(); // Сразу рандомно меняет цель!
                continue;
            }

            if (fNow >= g_NpcNextAttack[h]) {
                ai_pause(hEnt, false);
                ai_move_to(hEnt, fTPos);

                new Float:fLook[3];
                if (ai_get_lookahead(hEnt, 64.0, fLook)) FacePoint(hEnt, fLook);
            }
        }
    }
}

SendHiderToRandomSpot(slot) {
    if (!g_NpcAlive[slot] || !pev_valid(g_NpcEnt[slot])) return;
    new ent = g_NpcEnt[slot];

    new Float:curPos[3], Float:destPos[3];
    pev(ent, pev_origin, curPos);

    new Float:minD = g_NpcRoamer[slot] ? 400.0 : 600.0;
    new Float:maxD = g_NpcRoamer[slot] ? 2200.0 : 3000.0;

    if (!ai_nav_random_waypoint(curPos, destPos, minD, maxD, g_NpcWpFlags[slot], 1)) {
        // Если с жёсткими фильтрами не нашли — пробуем стандартный поиск
        if (!ai_nav_random_waypoint(curPos, destPos, 250.0, -1.0, AI_WP_STANDARD, 1)) {
            g_NpcNextMove[slot] = get_gametime() + 4.0;
            return;
        }
    }

    ai_move_to(ent, destPos);
    g_NpcNextMove[slot] = get_gametime() + float(random_num(8, 14));
}

// ======================= СОБЫТИЯ ИЗ C++ МОДУЛЯ =======================

public ai_on_action(ent, AIAction:action) {
    new slot = FindNpcSlotByEnt(ent);
    if (slot < 0) return;

    switch (action) {
        case AI_ACT_IDLE:     SetNpcAnim(ent, SEQ_IDLE);
        case AI_ACT_WALK:     SetNpcAnim(ent, SEQ_RUN);
        case AI_ACT_CROUCH:   SetNpcAnim(ent, SEQ_CROUCH);
        case AI_ACT_JUMP:     SetNpcAnim(ent, SEQ_JUMP);
        case AI_ACT_SURF:     SetNpcAnim(ent, SEQ_JUMP);
        case AI_ACT_LADDER:   SetNpcAnim(ent, SEQ_SWIM);
        case AI_ACT_PLATFORM: SetNpcAnim(ent, SEQ_IDLE);
        case AI_ACT_SPECIAL:  SetNpcAnim(ent, SEQ_JUMP);
    }
}

public ai_on_goal_reached(ent) {
    new slot = FindNpcSlotByEnt(ent);
    if (slot < 0) return;

    if (g_ActiveMode == MODE_HIDESEEK && g_NpcRole[slot] == ROLE_HIDER) {
        if (g_NpcRoamer[slot]) {
            // 7 перебегающих — дошли и сразу ищут новую точку!
            SendHiderToRandomSpot(slot);
        } else {
            // 3 прячущихся — дошли до укрытия и присели
            SetNpcAnim(ent, SEQ_CROUCH);
        }
    }
}

public ai_on_obstacle(ent, obstacle_ent, AIObstacle:type) {
    new slot = FindNpcSlotByEnt(ent);
    if (slot < 0) return;

    if (type == AI_OBS_BREAKABLE && pev_valid(obstacle_ent)) {
        SetNpcAnim(ent, SEQ_ATTACK);
        ExecuteHamB(Ham_TakeDamage, obstacle_ent, ent, ent, 250.0, DMG_SLASH);
    }
}

public ai_on_path_failed(ent, AIFailReason:reason) {
    new slot = FindNpcSlotByEnt(ent);
    if (slot < 0) return;

    if (g_ActiveMode == MODE_HIDESEEK) {
        if (g_NpcRole[slot] == ROLE_HIDER) {
            SendHiderToRandomSpot(slot);
        } else if (g_NpcRole[slot] == ROLE_HS_HUNTER) {
            g_NpcTargetSlot[slot] = PickRandomAliveHiderSlot();
        }
        return;
    }

    new Float:now = get_gametime();
    if (now >= g_NpcNextFailMsg[slot]) {
        g_NpcNextFailMsg[slot] = now + 4.0;
        client_print(0, print_chat, "[AI #%d] Не может дойти до цели (причина: %d)", slot + 1, _:reason);
    }
    if (g_CfgRandomMode) {
        g_NpcTargetSlot[slot] = PickRandomAlivePlayer();
    }
}

public ai_on_trapped(ent, AITrapMode:mode_used) {
    new slot = FindNpcSlotByEnt(ent);
    if (slot < 0) return;

    if (g_ActiveMode != MODE_HIDESEEK) {
        client_print(0, print_chat, "[AI #%d] Ловушка -> выход режим: %d", slot + 1, _:mode_used);
    }
}

// ======================= УТИЛИТЫ =======================

FindNpcSlotByEnt(ent) {
    for (new i = 0; i < MAX_AI_NPCS; i++) {
        if (g_NpcAlive[i] && g_NpcEnt[i] == ent) return i;
    }
    return -1;
}

CountAliveByRole(role) {
    new c = 0;
    for (new i = 0; i < MAX_AI_NPCS; i++) {
        if (g_NpcAlive[i] && g_NpcRole[i] == role) c++;
    }
    return c;
}

CountTotalAlive() {
    new c = 0;
    for (new i = 0; i < MAX_AI_NPCS; i++) {
        if (g_NpcAlive[i]) c++;
    }
    return c;
}

PickRandomAliveHiderSlot() {
    new alive[10], n = 0;
    for (new i = 0; i < 10; i++) {
        if (g_NpcAlive[i] && g_NpcRole[i] == ROLE_HIDER && pev_valid(g_NpcEnt[i])) {
            alive[n++] = i;
        }
    }
    if (n == 0) return -1;
    return alive[random(n)];
}

SetNpcAnim(ent, seq) {
    if (pev(ent, pev_sequence) == seq) return;
    set_pev(ent, pev_sequence, seq);
    set_pev(ent, pev_animtime, get_gametime());
    set_pev(ent, pev_framerate, 1.0);
}

FacePoint(ent, const Float:target[3]) {
    new Float:pos[3], Float:dir[3], Float:angles[3];
    pev(ent, pev_origin, pos);
    dir[0] = target[0] - pos[0];
    dir[1] = target[1] - pos[1];
    dir[2] = 0.0;
    engfunc(EngFunc_VecToAngles, dir, angles);
    angles[0] = 0.0;
    set_pev(ent, pev_angles, angles);
}

PickRandomAlivePlayer() {
    new players[32], num;
    get_players(players, num, "a");
    if (num == 0) return 0;
    return players[random(num)];
}