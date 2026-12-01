AI NAVIGATION FRAMEWORK FOR AMX MOD X (CS 1.6)
Author: thezolotoi (GitHub: Romanshka)
License: Attribution Non-Commercial Module License
  - Free to use with attribution; servers with donations/VIP and plugins/modes
    built on top of the module are allowed.
  - Selling, reselling, renting, or including the ai_nav_amxx module itself
    (source or binaries, original or modified) in paid products is prohibited
    without explicit prior written permission from the author.

------------------------------------------------------------------------
ABOUT
------------------------------------------------------------------------
Self-learning C++ navigation engine and locomotion controller for custom
info_target NPCs in Counter-Strike 1.6 (HLDS / ReHLDS).

Instead of manually placing waypoints on every map, the module records
live player movements into a weighted 3D graph (.aigraph):
- Walking, crouching / narrow ducts (auto-crouch head_hull)
- Parkour, surf, bhop, long jumps (spline traversal)
- Ladders (func_ladder) and teleports (trigger_teleport via Touch)
- Doors & buttons (func_button -> target / relay / multisource / multi_manager -> func_door)
- Elevators & moving bridges (func_train, func_tracktrain, func_plat, vertical func_door)
- Breakable vents and glass (func_breakable)
- SPECIAL paths (2x-4x jumps, player boosts, hook, grab, low gravity, speed boost)
- Crowd diversity (per-NPC path noise, congestion avoidance, floor-safe separation)
- Trap recovery (Notify / Noclip recover / Respawn at start)
- Auto-pruning of broken/impossible edges (EDGE_DEAD)

Compatibility:
- HLDS & ReHLDS
- AMX Mod X 1.8.1 / 1.8.2 / 1.9.0 / 1.10+ (compatible with ReAPI)
- Windows (ai_nav_amxx.dll) and Linux x86 (ai_nav_amxx_i386.so)

Performance:
- Time-sliced A* path queue spread across frames to avoid frame spikes
- Fast spatial node lookup without scanning the whole graph
- Tested with 15 simultaneous NPCs (10 hiders + 5 hunters): 0.00-0.78% server CPU, 100 client FPS, 0 loss.

------------------------------------------------------------------------
1. INSTALLATION
------------------------------------------------------------------------
1. Copy module binary to cstrike/addons/amxmodx/modules/:
   - Windows: ai_nav_amxx.dll
   - Linux:   ai_nav_amxx_i386.so

2. Open cstrike/addons/amxmodx/configs/modules.ini and add a new line:
   ai_nav
   (Do NOT add to metamod/plugins.ini - AMXX attaches Metamod hooks automatically.)

3. For compiling Pawn plugins, copy include/aiframework.inc to:
   cstrike/addons/amxmodx/scripting/include/aiframework.inc

4. Optional test plugin: compile examples/ai_hunter_test.sma and add it to plugins.ini.
   Use /aimenu in game chat to test: Single AI, 5-bot Swarm, and 15-bot Hide & Seek.

5. On first map load, the module automatically creates:
   - cstrike/addons/amxmodx/configs/ai_framework.cfg
   - cstrike/addons/amxmodx/data/graph/ (stores <mapname>.aigraph files)

6. Check server console command "amxx modules" -> status must be "running".

------------------------------------------------------------------------
2. CONFIGURATION (addons/amxmodx/configs/ai_framework.cfg)
------------------------------------------------------------------------
Auto-generated and executed on every map load:

ai_record "1"
  1 = record player paths into .aigraph
  0 = read-only mode (0% recording overhead once maps are learned)

ai_record_bots "0"
  1 = allow recording FakeClient bots (YaPB/PODBot), 0 = real players only

ai_record_detail "1"
  0 = sparse (96u), 1 = balanced (72u), 2 = dense (48u)

ai_max_nodes "8192"
  Max nodes per map (weak 1-hit nodes auto-pruned above 90% capacity)

ai_autosave_sec "120"
  Autosave interval in seconds (active only when ai_record is 1)

ai_prune_failed "1"
  1 = mark impossible/broken edges as EDGE_DEAD after repeated failures and remove on save

ai_debug_mode "1"
  Master debug switch. Set "0" on production servers to disable all debug tools.

ai_client_debug "1"
  Allow players to use ai_debug / ai_mark / ai_test / ai_npc_debug in game console (0 on public)

ai_debug_draw "0"
  Player slot (1..32) receiving 3D beam visualization (0 = off)

ai_debug_logs "0"
  1 = print detailed recording logs (e.g. teleport capture) to server console

------------------------------------------------------------------------
3. DEBUG COMMANDS
------------------------------------------------------------------------
Client Console (~) [requires ai_debug_mode "1" and ai_client_debug "1"]:
  ai_debug      - Toggle 3D beam graph drawing around you:
                  Green  = Walk (thicker = more popular)
                  Cyan   = Crouch / vents
                  Yellow = Parkour / Surf / Jump splines
                  Orange = Ladders
                  Purple = Teleports
                  White  = Elevators / moving platforms
                  Pink   = EDGE_SPECIAL (boosts, 2x-4x jumps, hook, grab)
  ai_mark       - Save Point A at your current position
  ai_test       - Build A* path from Point A to you (drawn as bold Red beam)
  ai_npc_debug  - Print active NPC state, edge type, step, detour, and hit entity

Server Console / RCON:
  ai_graph_stats        - Show map graph & entity link stats
  ai_graph_save         - Force save .aigraph to disk
  ai_graph_clear        - Clear current map graph in memory
  ai_path_mark [slot]   - Server-side Point A mark
  ai_path_test [slot]   - Server-side A* path test
  ai_npc_debug          - Server-side NPC diagnostics

------------------------------------------------------------------------
4. 3D WEB STUDIO (web_tools/edit_mapgraph_entities.html)
------------------------------------------------------------------------
Open web_tools/edit_mapgraph_entities.html in any modern browser:
- Drag & drop .aigraph and .bsp files
- View textured BSP geometry and map entities in 3D
- Filter edges by type, EDGE_SPECIAL, EDGE_DEAD, min hits, or heatmaps
- Click to add nodes on BSP geometry, link nodes, toggle EDGE_DEAD, and export .aigraph

------------------------------------------------------------------------
5. PAWN API (include/aiframework.inc)
------------------------------------------------------------------------
NPC Flags (AI_FLAG_*):
  AI_FLAG_NONE          = 0
  AI_FLAG_BREAK_GLASS   = (1 << 0)  Notify ai_on_obstacle on func_breakable
  AI_FLAG_USE_BUTTONS   = (1 << 1)  Detour to reachable buttons before closed doors
  AI_FLAG_CAN_SURF      = (1 << 2)  Allow parkour / surf / jump splines
  AI_FLAG_CAN_TELEPORT  = (1 << 3)  Allow teleports
  AI_FLAG_STRICT_DOORS  = (1 << 4)  Do not force unlinked/unreachable doors
  AI_FLAG_ALLOW_SPECIAL = (1 << 5)  Allow EDGE_SPECIAL only when no honest path exists
  AI_FLAG_DEFAULT       = BREAK_GLASS | USE_BUTTONS | CAN_SURF | CAN_TELEPORT

Random Waypoint Filters (AI_WP_*):
  AI_WP_WALK_ONLY       = 0
  AI_WP_ALLOW_CROUCH    = (1 << 0)
  AI_WP_ALLOW_JUMP      = (1 << 1)
  AI_WP_ALLOW_LADDER    = (1 << 2)
  AI_WP_ALLOW_TELEPORT  = (1 << 3)
  AI_WP_ALLOW_PLATFORM  = (1 << 4)
  AI_WP_ALLOW_SPECIAL   = (1 << 5)
  AI_WP_NO_CROUCH_END   = (1 << 6)
  AI_WP_POPULAR_ONLY    = (1 << 7)
  AI_WP_PATH_DIST       = (1 << 8)
  AI_WP_STANDARD        = ALLOW_CROUCH | ALLOW_JUMP | ALLOW_LADDER | ALLOW_TELEPORT

Enums:
  AIAction:     IDLE(0), WALK(1), CROUCH(2), JUMP(3), SURF(4), LADDER(5), TELEPORT(6), PLATFORM(7), SPECIAL(8)
  AIFailReason: NONE(0), NO_START_NODE(1), NO_GOAL_NODE(2), UNREACHABLE(3)
  AIObstacle:   BREAKABLE(0), DOOR(1), ENTITY(2)
  AITrapMode:   NOTIFY(0), NOCLIP(1), RESPAWN(2)

Natives:
  ai_register_npc(ent, Float:speed=250.0, Float:gravity=1.0, Float:z_offset=0.0, flags=AI_FLAG_DEFAULT)
  ai_unregister_npc(ent)
  ai_set_params(ent, Float:speed=-1.0, Float:gravity=-1.0, flags=-1)
  ai_set_trap_mode(ent, AITrapMode:mode=AI_TRAP_NOTIFY, Float:timeout=3.0)
  ai_set_crowd_params(ent, Float:path_noise=0.20, Float:separation_radius=36.0)
  ai_move_to(ent, const Float:target[3])
  ai_stop(ent)
  ai_pause(ent, bool:paused)
  ai_get_lookahead(ent, Float:dist, Float:out_pos[3])
  ai_nav_random_waypoint(const Float:origin[3], Float:out_pos[3], Float:min_dist=300.0, Float:max_dist=1500.0, flags=AI_WP_STANDARD, min_hits=1)

Forwards:
  ai_on_action(ent, AIAction:action)
  ai_on_goal_reached(ent)
  ai_on_path_failed(ent, AIFailReason:reason)
  ai_on_obstacle(ent, obstacle_ent, AIObstacle:type)
  ai_on_trapped(ent, AITrapMode:mode_used)

------------------------------------------------------------------------
6. BUILD FROM SOURCE
------------------------------------------------------------------------
Clone with submodules:
  git clone --recursive https://github.com/Romanshka/ai_nav_amxx.git
  cd ai_nav_amxx

Windows (32-bit x86, Visual Studio 2022/2026):
  cmake -B build -A Win32
  cmake --build build --config Release
  -> Output: build/Release/ai_nav_amxx.dll

Linux (32-bit x86, requires g++-multilib and cmake):
  cmake -B build_linux
  cmake --build build_linux -j4
  -> Output: build_linux/ai_nav_amxx_i386.so


## Support & Donations

If this framework saved you time or helped your server, you can support further development (`v0.6+`):

- **USDT (TRC20):** `TPwYpSVrPdgkWH3ovDr4B9sN4oRfEGmMhN`
- **USDT (ERC20):** `0x1a3d686901e890c94f30a789ddd20285936c39ab`
- **BTC:** `16Nfbt2jtunZYthqett5gyzMpmwLv4UNyp`
