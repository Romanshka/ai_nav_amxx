#pragma once
#include "amxxmodule.h"
#include "core/nav_graph.h"
#include "pathfinder/astar.h"
#include "locomotion/npc_controller.h"

namespace ainav {

void RegisterAmxxNatives(NpcController* controller, NavGraph* graph, AStarSolver* solver);
ForwardIds RegisterAmxxForwards();

} // namespace ainav