#include "locomotion/npc_controller.h"
#include "core/hl_utils.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ainav {

void NpcController::clear() {
    m_npcs.clear();
    m_nodeCrowd.clear();
    m_tickCounter = 0;
}

bool NpcController::registerNpc(int entIndex, float speed, float gravity, float zOffset, int flags) {
    if (entIndex <= gpGlobals->maxClients || entIndex >= gpGlobals->maxEntities) return false;
    edict_t* ent = INDEXENT(entIndex);
    if (!ent || ent->free) return false;

    NpcAgent npc;
    npc.entIndex = entIndex;
    npc.speed = (speed > 10.0f) ? speed : 250.0f;
    npc.gravity = (gravity > 0.05f) ? gravity : 1.0f;
    npc.zOffset = zOffset;
    npc.flags = flags;
    hl::copyVec(ent->v.origin, npc.spawnOrigin);
    npc.noProgressSince = gpGlobals->time;

    ent->v.movetype = MOVETYPE_NONE;

    m_npcs[entIndex] = std::move(npc);
    return true;
}

void NpcController::unregisterNpc(int entIndex) {
    m_npcs.erase(entIndex);
}

bool NpcController::setParams(int entIndex, float speed, float gravity, int flags) {
    auto it = m_npcs.find(entIndex);
    if (it == m_npcs.end()) return false;
    if (speed > 0.0f) it->second.speed = speed;
    if (gravity > 0.0f) it->second.gravity = gravity;
    if (flags >= 0) it->second.flags = flags;
    return true;
}

bool NpcController::setTrapMode(int entIndex, AITrapMode mode, float timeout) {
    auto it = m_npcs.find(entIndex);
    if (it == m_npcs.end()) return false;
    it->second.trapMode = mode;
    it->second.trapTimeout = (timeout >= 0.5f) ? timeout : 3.0f;
    return true;
}

bool NpcController::setCrowdParams(int entIndex, float pathNoise, float separationRadius) {
    auto it = m_npcs.find(entIndex);
    if (it == m_npcs.end()) return false;
    if (pathNoise >= 0.0f) it->second.pathNoise = (std::min)(pathNoise, 2.0f);
    if (separationRadius >= 0.0f) it->second.separationRadius = separationRadius;
    return true;
}

bool NpcController::moveTo(int entIndex, const float target[3]) {
    auto it = m_npcs.find(entIndex);
    if (it == m_npcs.end()) return false;

    NpcAgent& npc = it->second;
    if (npc.detourForButton) {
        hl::copyVec(target, npc.mainGoalBackup);
        return true;
    }

    bool firstGoal = !npc.hasGoal;
    hl::copyVec(target, npc.desiredGoal);
    npc.hasGoal = true;
    npc.active = true;

    if (firstGoal || !npc.path.success || hl::dist3D(npc.goalPos, target) > 84.0f) {
        if (npc.nextRepathTime > gpGlobals->time + 0.15f) {
            npc.nextRepathTime = gpGlobals->time + 0.15f;
        }
    }
    return true;
}

bool NpcController::stop(int entIndex) {
    auto it = m_npcs.find(entIndex);
    if (it == m_npcs.end()) return false;
    NpcAgent& npc = it->second;
    npc.active = false;
    npc.hasGoal = false;
    npc.detourForButton = false;
    npc.inTrapNoclip = false;
    npc.unreachableSince = -1.0f;
    npc.activePlatformEnt = 0;
    npc.hasLastPlatOrigin = false;
    npc.platformWaitSince = -1.0f;
    npc.path.steps.clear();
    npc.path.success = false;
    npc.stepIdx = 0;
    npc.splineIdx = 0;
    emitAction(npc, AIAction::Idle);
    return true;
}

bool NpcController::pause(int entIndex, bool paused) {
    auto it = m_npcs.find(entIndex);
    if (it == m_npcs.end()) return false;
    it->second.paused = paused;
    if (paused) emitAction(it->second, AIAction::Idle);
    return true;
}

bool NpcController::getLookahead(int entIndex, const NavGraph& graph, float dist, float outPos[3]) const {
    auto it = m_npcs.find(entIndex);
    if (it == m_npcs.end()) return false;
    const NpcAgent& npc = it->second;
    if (!npc.active || !npc.hasGoal) return false;

    edict_t* ent = INDEXENT(entIndex);
    if (!ent || ent->free) return false;

    float cur[3];
    getNpcCenter(ent, npc, cur);

    if (!npc.path.success || npc.stepIdx >= npc.path.steps.size()) {
        hl::copyVec(npc.desiredGoal, outPos);
        return true;
    }

    const auto& nodes = graph.nodes();
    float accum = 0.0f;
    float prev[3] = { cur[0], cur[1], cur[2] };

    for (size_t i = npc.stepIdx; i < npc.path.steps.size(); ++i) {
        uint32_t tid = npc.path.steps[i].toNode;
        if (tid >= nodes.size()) break;
        const float* np = nodes[tid].pos;
        float seg = hl::dist3D(prev, np);
        if (accum + seg >= dist && seg > 0.1f) {
            float t = (dist - accum) / seg;
            outPos[0] = prev[0] + (np[0] - prev[0]) * t;
            outPos[1] = prev[1] + (np[1] - prev[1]) * t;
            outPos[2] = prev[2] + (np[2] - prev[2]) * t;
            return true;
        }
        accum += seg;
        prev[0] = np[0]; prev[1] = np[1]; prev[2] = np[2];
    }

    hl::copyVec(npc.desiredGoal, outPos);
    return true;
}

bool NpcController::isExecutingSpecialEdge(const NpcAgent& npc, const NavGraph& graph) const {
    if (!npc.path.success || npc.stepIdx >= npc.path.steps.size()) return false;
    uint32_t eIdx = npc.path.steps[npc.stepIdx].edgeIdx;
    if (eIdx >= graph.edges().size()) return false;
    EdgeType t = graph.edges()[eIdx].type;
    if (t == EdgeType::Spline && npc.splineIdx > 0) return true;
    if (t == EdgeType::Ladder || t == EdgeType::Platform || t == EdgeType::Teleport) return true;
    return false;
}

void NpcController::resetProgressTracker(NpcAgent& npc, float curDist, float now) {
    npc.bestStepDist = curDist;
    npc.noProgressSince = now;
    npc.trackedStepIdx = npc.stepIdx;
}

void NpcController::computeSeparation(const NpcAgent& self, const float curCenter[3], float& outSepX, float& outSepY) const {
    outSepX = 0.0f;
    outSepY = 0.0f;
    if (self.separationRadius <= 1.0f) return;

    float rSq = self.separationRadius * self.separationRadius;
    for (const auto& kv : m_npcs) {
        if (kv.first == self.entIndex) continue;
        edict_t* other = INDEXENT(kv.first);
        if (!other || other->free) continue;

        float oCenter[3];
        getNpcCenter(other, kv.second, oCenter);
        if (std::fabs(curCenter[2] - oCenter[2]) > 54.0f) continue;

        float dx = curCenter[0] - oCenter[0];
        float dy = curCenter[1] - oCenter[1];
        float dSq = dx * dx + dy * dy;
        if (dSq < rSq && dSq > 0.01f) {
            float d = std::sqrt(dSq);
            float push = (self.separationRadius - d) / self.separationRadius;
            outSepX += (dx / d) * push;
            outSepY += (dy / d) * push;
        }
    }

    float len = std::sqrt(outSepX * outSepX + outSepY * outSepY);
    if (len > 1.0f) {
        outSepX /= len;
        outSepY /= len;
    }
}

void NpcController::getNpcCenter(edict_t* ent, const NpcAgent& npc, float out[3]) const {
    out[0] = ent->v.origin[0];
    out[1] = ent->v.origin[1];
    out[2] = ent->v.origin[2] + npc.zOffset;
}

void NpcController::setNpcCenter(edict_t* ent, NpcAgent& npc, const float center[3], bool crouchHull) {
    if (crouchHull != npc.isCrouchingHull) {
        npc.isCrouchingHull = crouchHull;
        float minZ = (crouchHull ? -18.0f : -36.0f) + npc.zOffset;
        float maxZ = (crouchHull ?  18.0f :  36.0f) + npc.zOffset;
        float mins[3] = { -16.0f, -16.0f, minZ };
        float maxs[3] = {  16.0f,  16.0f, maxZ };
        SET_SIZE(ent, mins, maxs);
    }

    float newOrigin[3] = { center[0], center[1], center[2] - npc.zOffset };
    SET_ORIGIN(ent, newOrigin);
}

void NpcController::emitAction(NpcAgent& npc, AIAction act) {
    if (npc.lastAction == act) return;
    npc.lastAction = act;
    if (m_fwds.onAction >= 0) {
        MF_ExecuteForward(m_fwds.onAction, static_cast<cell>(npc.entIndex), static_cast<cell>(act));
    }
}

void NpcController::requestPath(NpcAgent& npc, const float startCenter[3], const float goalPos[3], PathQueue& queue) {
    npc.repathCount++;

    PathRequest req;
    req.npcId = npc.entIndex;
    hl::copyVec(startCenter, req.startPos);
    hl::copyVec(goalPos, req.goalPos);
    req.flags.canCrouch = true;
    req.flags.canSurf = (npc.flags & AI_FLAG_CAN_SURF) != 0;
    req.flags.canTeleport = (npc.flags & AI_FLAG_CAN_TELEPORT) != 0;
    req.flags.canLadder = true;
    req.flags.canPlatform = true;
    req.flags.canSpecial = false;
    req.flags.pathNoise = npc.pathNoise;
    req.flags.npcSeed = static_cast<uint32_t>(npc.entIndex) * 73856093u ^ npc.repathCount * 19349663u;
    req.flags.nodeCrowd = &m_nodeCrowd;
    req.allowSpecialFallback = (npc.flags & AI_FLAG_ALLOW_SPECIAL) != 0;

    req.callback = [this](int id, const PathResult& res) {
        auto it = m_npcs.find(id);
        if (it == m_npcs.end()) return;
        NpcAgent& n = it->second;

        if (!res.success) {
            n.lastFailReason = res.failReason;
            if (n.unreachableSince < 0.0f) {
                n.unreachableSince = gpGlobals->time;
            }
            if (n.detourForButton) {
                n.detourForButton = false;
                hl::copyVec(n.mainGoalBackup, n.desiredGoal);
            } else if (m_fwds.onPathFailed >= 0) {
                MF_ExecuteForward(m_fwds.onPathFailed, static_cast<cell>(id), static_cast<cell>(res.failReason));
            }
            return;
        }

        n.lastFailReason = PathFailReason::None;
        n.unreachableSince = -1.0f;
        n.path = res;
        n.stepIdx = 0;
        n.splineIdx = 0;
        n.trackedStepIdx = 0xFFFFFFFFu;
        n.platformWaitSince = -1.0f;
        n.hasLastPlatOrigin = false;
    };

    queue.enqueue(std::move(req));
}

void NpcController::handleTrapRecovery(NpcAgent& npc, edict_t* ent, float dt, NavGraph& graph, AStarSolver& solver) {
    float now = gpGlobals->time;
    float curCenter[3];
    getNpcCenter(ent, npc, curCenter);

    if (npc.inTrapNoclip) {
        float dx = npc.trapTargetPos[0] - curCenter[0];
        float dy = npc.trapTargetPos[1] - curCenter[1];
        float dz = npc.trapTargetPos[2] - curCenter[2];
        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        float flySpeed = (std::max)(npc.speed * 1.5f, 380.0f);

        if (d <= flySpeed * dt + 10.0f) {
            setNpcCenter(ent, npc, npc.trapTargetPos, false);
            npc.inTrapNoclip = false;
            npc.unreachableSince = -1.0f;
            npc.nextRepathTime = 0.0f;
        } else {
            float stepDist = flySpeed * dt;
            float nextP[3] = {
                curCenter[0] + (dx / d) * stepDist,
                curCenter[1] + (dy / d) * stepDist,
                curCenter[2] + (dz / d) * stepDist
            };
            setNpcCenter(ent, npc, nextP, false);
            emitAction(npc, AIAction::Special);
        }
        return;
    }

    if (npc.unreachableSince < 0.0f || (now - npc.unreachableSince < npc.trapTimeout)) {
        return;
    }

    if (npc.trapMode == AITrapMode::Notify) {
        npc.unreachableSince = now;
        if (m_fwds.onTrapped >= 0) {
            MF_ExecuteForward(m_fwds.onTrapped, static_cast<cell>(npc.entIndex), static_cast<cell>(AITrapMode::Notify));
        }
        return;
    }

    if (npc.trapMode == AITrapMode::RespawnStart) {
        float centerSpawn[3] = { npc.spawnOrigin[0], npc.spawnOrigin[1], npc.spawnOrigin[2] + npc.zOffset };
        setNpcCenter(ent, npc, centerSpawn, false);
        npc.path.steps.clear();
        npc.path.success = false;
        npc.stepIdx = 0;
        npc.splineIdx = 0;
        npc.unreachableSince = -1.0f;
        npc.nextRepathTime = 0.0f;
        emitAction(npc, AIAction::Teleport);
        if (m_fwds.onTrapped >= 0) {
            MF_ExecuteForward(m_fwds.onTrapped, static_cast<cell>(npc.entIndex), static_cast<cell>(AITrapMode::RespawnStart));
        }
        return;
    }

    if (npc.trapMode == AITrapMode::NoclipRecover) {
        const auto& nodes = graph.nodes();
        struct Cand { uint32_t id; float dSq; };
        std::vector<Cand> cands;
        graph.grid().queryBox(curCenter, 1800.0f, [&](uint32_t id) {
            if (id >= nodes.size()) return;
            float dSq = hl::distSq3D(curCenter, nodes[id].pos);
            if (dSq <= 1800.0f * 1800.0f) {
                cands.push_back({ id, dSq });
            }
        });
        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.dSq < b.dSq; });

        NavQueryFlags qf;
        qf.canCrouch = true;
        qf.canSurf = (npc.flags & AI_FLAG_CAN_SURF) != 0;
        qf.canTeleport = (npc.flags & AI_FLAG_CAN_TELEPORT) != 0;
        qf.canSpecial = (npc.flags & AI_FLAG_ALLOW_SPECIAL) != 0;
        qf.ignoreTempBlocks = true;

        uint32_t bestNode = INVALID_NODE;
        int checked = 0;
        for (const auto& c : cands) {
            if (checked >= 12) break;
            PathResult pr = solver.findPath(graph, nodes[c.id].pos, npc.desiredGoal, qf, now);
            checked++;
            if (pr.success) {
                bestNode = c.id;
                break;
            }
        }
        if (bestNode == INVALID_NODE && !cands.empty()) {
            bestNode = cands[0].id;
        }

        if (bestNode != INVALID_NODE) {
            hl::copyVec(nodes[bestNode].pos, npc.trapTargetPos);
            npc.inTrapNoclip = true;
            if (m_fwds.onTrapped >= 0) {
                MF_ExecuteForward(m_fwds.onTrapped, static_cast<cell>(npc.entIndex), static_cast<cell>(AITrapMode::NoclipRecover));
            }
        } else {
            npc.unreachableSince = now;
        }
    }
}

void NpcController::handleDoorObstacle(
    NpcAgent& npc,
    edict_t* ent,
    edict_t* doorEnt,
    const float curCenter[3],
    NavGraph& graph,
    const MapEntities& mapEnts,
    AStarSolver& solver
) {
    float now = gpGlobals->time;
    int doorIdx = ENTINDEX(doorEnt);

    if (MapEntities::isDoorMoving(doorEnt)) {
        npc.waitingForDoor = true;
        return;
    }

    if (npc.lastForcedDoorEnt == doorIdx && now < npc.doorForceVerifyUntil) {
        npc.waitingForDoor = true;
        return;
    }

    if ((npc.flags & AI_FLAG_USE_BUTTONS) && !npc.detourForButton) {
        bool cooldownOk = (npc.lastBtnTryDoor != doorIdx) || (now - npc.lastBtnTryTime >= 6.0f);
        if (cooldownOk) {
            const auto* linkedBtns = mapEnts.getButtonsForDoor(doorIdx);
            if (linkedBtns && !linkedBtns->empty()) {
                uint32_t curEdgeIdx = (npc.stepIdx < npc.path.steps.size()) ? npc.path.steps[npc.stepIdx].edgeIdx : INVALID_EDGE;

                NavQueryFlags qf;
                qf.canCrouch = true;
                qf.canSurf = (npc.flags & AI_FLAG_CAN_SURF) != 0;
                qf.canTeleport = (npc.flags & AI_FLAG_CAN_TELEPORT) != 0;
                qf.canLadder = true;
                qf.canPlatform = true;
                qf.canSpecial = (npc.flags & AI_FLAG_ALLOW_SPECIAL) != 0;
                qf.excludeEdgeIdx = curEdgeIdx;
                qf.maxGoalSnapDist = 160.0f;

                int bestBtn = 0;
                PathResult bestBtnPath;
                float bestCost = 1e18f;

                for (int bIdx : *linkedBtns) {
                    const auto* bInfo = mapEnts.getButtonInfo(bIdx);
                    if (!bInfo) continue;

                    PathResult pr = solver.findPath(graph, curCenter, bInfo->center, qf, now);
                    if (pr.success && pr.totalCost < bestCost) {
                        bestCost = pr.totalCost;
                        bestBtn = bIdx;
                        bestBtnPath = std::move(pr);
                    }
                }

                if (bestBtn > 0) {
                    const auto* bInfo = mapEnts.getButtonInfo(bestBtn);
                    npc.detourForButton = true;
                    npc.targetButtonEnt = bestBtn;
                    npc.pendingDoorEnt = doorIdx;
                    npc.lastBtnTryDoor = doorIdx;
                    npc.lastBtnTryTime = now;

                    hl::copyVec(npc.desiredGoal, npc.mainGoalBackup);
                    hl::copyVec(bInfo->center, npc.desiredGoal);
                    hl::copyVec(bInfo->center, npc.goalPos);
                    npc.path = std::move(bestBtnPath);
                    npc.stepIdx = 0;
                    npc.splineIdx = 0;
                    npc.trackedStepIdx = 0xFFFFFFFFu;
                    npc.nextRepathTime = now + 1.5f;
                    return;
                }
            }
        }
    }

    bool allowForce = (npc.flags & AI_FLAG_STRICT_DOORS) == 0;
    if (allowForce && now >= npc.nextDoorUseTime) {
        if (gpGamedllFuncs && gpGamedllFuncs->dllapi_table) {
            if (gpGamedllFuncs->dllapi_table->pfnUse) {
                gpGamedllFuncs->dllapi_table->pfnUse(doorEnt, ent);
            }
            const char* tname = STRING(doorEnt->v.targetname);
            if (!MapEntities::isDoorMoving(doorEnt) && (!tname || !tname[0]) && gpGamedllFuncs->dllapi_table->pfnTouch) {
                gpGamedllFuncs->dllapi_table->pfnTouch(doorEnt, ent);
            }
        }
        npc.nextDoorUseTime = now + 3.0f;
        npc.lastForcedDoorEnt = doorIdx;
        npc.doorForceVerifyUntil = now + 0.45f;
        npc.waitingForDoor = true;
        return;
    }

    if (npc.stepIdx < npc.path.steps.size()) {
        uint32_t eIdx = npc.path.steps[npc.stepIdx].edgeIdx;
        if (eIdx < graph.edgesMutable().size()) {
            graph.edgesMutable()[eIdx].blockedUntil = now + 3.5f;
        }
        npc.nextRepathTime = 0.0f;
    }
    if (now >= npc.nextObstacleNotify) {
        npc.nextObstacleNotify = now + 0.6f;
        if (m_fwds.onObstacle >= 0) {
            MF_ExecuteForward(m_fwds.onObstacle, static_cast<cell>(npc.entIndex), static_cast<cell>(doorIdx), static_cast<cell>(AIObstacle::Door));
        }
    }
}

MoveResult NpcController::moveHorizontalWithSlide(
    NpcAgent& npc,
    edict_t* ent,
    const float curCenter[3],
    const float targetCenter[3],
    float speed,
    float dt,
    bool crouch,
    bool skipSlide,
    float outNextCenter[3]
) {
    MoveResult mr;
    float dx = targetCenter[0] - curCenter[0];
    float dy = targetCenter[1] - curCenter[1];
    float dist2d = std::sqrt(dx * dx + dy * dy);
    hl::copyVec(curCenter, outNextCenter);

    int hull = crouch ? head_hull : human_hull;

    if (dist2d > 0.5f) {
        float stepDist = (std::min)(dist2d, speed * dt);
        float dirX = dx / dist2d;
        float dirY = dy / dist2d;

        float startUp[3] = { curCenter[0], curCenter[1], curCenter[2] + 18.0f };
        float endUp[3]   = { curCenter[0] + dirX * stepDist, curCenter[1] + dirY * stepDist, curCenter[2] + 18.0f };

        TraceResult tr{};
        TRACE_HULL(startUp, endUp, ignore_monsters, hull, ent, &tr);

        if (tr.flFraction < 0.99f) {
            mr.blocked = true;
            mr.hitEnt = tr.pHit;
            mr.hitEntIndex = tr.pHit ? ENTINDEX(tr.pHit) : 0;
            npc.lastBlockedEnt = mr.hitEntIndex;
        }

        bool hitBreakable = mr.blocked && mr.hitEnt && MapEntities::isBreakableEntity(mr.hitEnt);

        if (tr.flFraction >= 0.99f || skipSlide || hitBreakable) {
            outNextCenter[0] = tr.vecEndPos[0];
            outNextCenter[1] = tr.vecEndPos[1];
        } else {
            float nx = tr.vecPlaneNormal[0];
            float ny = tr.vecPlaneNormal[1];
            float dot = dirX * nx + dirY * ny;
            float slideX = dirX - nx * dot;
            float slideY = dirY - ny * dot;
            float slideEnd[3] = {
                tr.vecEndPos[0] + slideX * stepDist * (1.0f - tr.flFraction),
                tr.vecEndPos[1] + slideY * stepDist * (1.0f - tr.flFraction),
                curCenter[2] + 18.0f
            };
            TraceResult trSlide{};
            TRACE_HULL(tr.vecEndPos, slideEnd, ignore_monsters, hull, ent, &trSlide);
            outNextCenter[0] = trSlide.vecEndPos[0];
            outNextCenter[1] = trSlide.vecEndPos[1];
        }
    }

    float dropStart[3] = { outNextCenter[0], outNextCenter[1], curCenter[2] + 18.0f };
    float dropEnd[3]   = { outNextCenter[0], outNextCenter[1], curCenter[2] - 42.0f };
    TraceResult trDown{};
    TRACE_HULL(dropStart, dropEnd, ignore_monsters, hull, ent, &trDown);

    if (trDown.flFraction < 1.0f && !trDown.fStartSolid) {
        outNextCenter[2] = trDown.vecEndPos[2];
        npc.verticalVel = 0.0f;
    } else if (trDown.fStartSolid) {
        outNextCenter[2] = curCenter[2];
        npc.verticalVel = 0.0f;
    } else {
        npc.verticalVel -= 800.0f * npc.gravity * dt;
        float fallStep = npc.verticalVel * dt;
        float airStart[3] = { outNextCenter[0], outNextCenter[1], curCenter[2] };
        float airEnd[3]   = { outNextCenter[0], outNextCenter[1], curCenter[2] + fallStep };
        TraceResult trAir{};
        TRACE_HULL(airStart, airEnd, ignore_monsters, hull, ent, &trAir);
        outNextCenter[2] = trAir.vecEndPos[2];
        if (trAir.flFraction < 1.0f) npc.verticalVel = 0.0f;
    }

    return mr;
}

void NpcController::tickNpc(NpcAgent& npc, edict_t* ent, float dt, NavGraph& graph, const MapEntities& mapEnts, AStarSolver& solver, PathQueue& queue, bool allowPrune) {
    if (!npc.active || npc.paused || !npc.hasGoal) return;

    float now = gpGlobals->time;

    if (npc.inTrapNoclip) {
        handleTrapRecovery(npc, ent, dt, graph, solver);
        return;
    }

    float curCenter[3];
    getNpcCenter(ent, npc, curCenter);

    if (npc.detourForButton) {
        if (hl::dist3D(curCenter, npc.desiredGoal) <= 135.0f) {
            edict_t* btnEnt = INDEXENT(npc.targetButtonEnt);
            mapEnts.pressButton(btnEnt, ent);
            npc.lastBtnTryTime = now;
            npc.lastForcedDoorEnt = npc.pendingDoorEnt;
            npc.doorForceVerifyUntil = now + 0.8f;
            npc.detourForButton = false;
            npc.targetButtonEnt = 0;
            npc.pendingDoorEnt = 0;
            hl::copyVec(npc.mainGoalBackup, npc.desiredGoal);
            npc.path.steps.clear();
            npc.path.success = false;
            npc.stepIdx = 0;
            npc.splineIdx = 0;
            npc.nextRepathTime = now + 0.35f;
            return;
        }
    }

    if (!npc.detourForButton && hl::dist3D(curCenter, npc.desiredGoal) <= 38.0f) {
        npc.active = false;
        npc.unreachableSince = -1.0f;
        emitAction(npc, AIAction::Idle);
        if (m_fwds.onGoalReached >= 0) {
            MF_ExecuteForward(m_fwds.onGoalReached, static_cast<cell>(npc.entIndex));
        }
        return;
    }

    bool needRepath = !npc.path.success ||
                      (npc.stepIdx >= npc.path.steps.size() && hl::dist3D(curCenter, npc.desiredGoal) > 120.0f) ||
                      (hl::dist3D(npc.desiredGoal, npc.goalPos) > 72.0f);

    if (needRepath && now >= npc.nextRepathTime && !isExecutingSpecialEdge(npc, graph)) {
        hl::copyVec(npc.desiredGoal, npc.goalPos);
        requestPath(npc, curCenter, npc.goalPos, queue);
        npc.nextRepathTime = now + 0.85f;
    }

    if (!npc.path.success && npc.unreachableSince >= 0.0f) {
        handleTrapRecovery(npc, ent, dt, graph, solver);
        if (npc.inTrapNoclip || !npc.active) return;
    }

    npc.breakingObstacle = false;

    auto processHit = [&](const MoveResult& mr) {
        if (!mr.blocked) return;
        if (npc.detourForButton && hl::dist3D(curCenter, npc.desiredGoal) <= 220.0f) {
            edict_t* btnEnt = INDEXENT(npc.targetButtonEnt);
            mapEnts.pressButton(btnEnt, ent);
            npc.lastBtnTryTime = now;
            npc.lastForcedDoorEnt = npc.pendingDoorEnt;
            npc.doorForceVerifyUntil = now + 0.8f;
            npc.detourForButton = false;
            npc.targetButtonEnt = 0;
            npc.pendingDoorEnt = 0;
            hl::copyVec(npc.mainGoalBackup, npc.desiredGoal);
            npc.path.steps.clear();
            npc.path.success = false;
            npc.stepIdx = 0;
            npc.splineIdx = 0;
            npc.nextRepathTime = now + 0.35f;
            return;
        }
        if (mr.hitEnt && MapEntities::isBreakableEntity(mr.hitEnt)) {
            if (npc.flags & AI_FLAG_BREAK_GLASS) {
                npc.breakingObstacle = true;
                if (now >= npc.nextObstacleNotify) {
                    npc.nextObstacleNotify = now + 0.35f;
                    if (m_fwds.onObstacle >= 0) {
                        MF_ExecuteForward(m_fwds.onObstacle, static_cast<cell>(npc.entIndex), static_cast<cell>(mr.hitEntIndex), static_cast<cell>(AIObstacle::Breakable));
                    }
                }
            }
        } else if (mr.hitEnt && MapEntities::isDoorEntity(mr.hitEnt)) {
            handleDoorObstacle(npc, ent, mr.hitEnt, curCenter, graph, mapEnts, solver);
        }
    };

    auto checkAutoCrouch = [&](const float targetP[3]) -> bool {
        float dx = targetP[0] - curCenter[0];
        float dy = targetP[1] - curCenter[1];
        float d2 = std::sqrt(dx * dx + dy * dy);
        if (d2 < 1.0f) return false;
        float probe = (std::min)(d2, 28.0f);
        float sStand[3] = { curCenter[0], curCenter[1], curCenter[2] + 12.0f };
        float eStand[3] = { curCenter[0] + (dx / d2) * probe, curCenter[1] + (dy / d2) * probe, curCenter[2] + 12.0f };
        TraceResult trS{};
        TRACE_HULL(sStand, eStand, ignore_monsters, human_hull, ent, &trS);
        if (trS.flFraction < 0.95f) {
            float sDuck[3] = { curCenter[0], curCenter[1], curCenter[2] - 10.0f };
            float eDuck[3] = { curCenter[0] + (dx / d2) * probe, curCenter[1] + (dy / d2) * probe, curCenter[2] - 10.0f };
            TraceResult trD{};
            TRACE_HULL(sDuck, eDuck, ignore_monsters, head_hull, ent, &trD);
            if (trD.flFraction > trS.flFraction + 0.15f || trD.flFraction >= 0.99f) {
                return true;
            }
        }
        return false;
    };

    if (!npc.path.success || npc.stepIdx >= npc.path.steps.size()) {
        float distGoal = hl::dist3D(curCenter, npc.desiredGoal);
        bool canWalkDirect = (npc.path.success && distGoal < 550.0f) ||
                             (!npc.path.success && npc.lastFailReason == PathFailReason::None && distGoal < 350.0f);
        if (canWalkDirect) {
            npc.lastStepType = EdgeType::Walk;
            npc.lastStepDist = distGoal;
            npc.waitingForDoor = false;

            bool autoDuck = checkAutoCrouch(npc.desiredGoal);
            float moveTarget[3];
            hl::copyVec(npc.desiredGoal, moveTarget);

            if (!autoDuck && distGoal > 28.0f && npc.separationRadius > 1.0f) {
                float sepX = 0.0f, sepY = 0.0f;
                computeSeparation(npc, curCenter, sepX, sepY);
                if (sepX * sepX + sepY * sepY > 0.001f) {
                    float probeFloor[3] = { curCenter[0] + sepX * 22.0f, curCenter[1] + sepY * 22.0f, curCenter[2] };
                    if (hl::hasFloorBelow(probeFloor, 54.0f, ent)) {
                        moveTarget[0] += sepX * 26.0f;
                        moveTarget[1] += sepY * 26.0f;
                    }
                }
            }

            float nextP[3];
            MoveResult mr = moveHorizontalWithSlide(npc, ent, curCenter, moveTarget, npc.speed, dt, autoDuck, false, nextP);
            bool wasDetour = npc.detourForButton;
            processHit(mr);
            if (wasDetour != npc.detourForButton) return;

            if (!npc.waitingForDoor) {
                setNpcCenter(ent, npc, nextP, autoDuck);
                emitAction(npc, autoDuck ? AIAction::Crouch : AIAction::Walk);
            } else {
                emitAction(npc, AIAction::Idle);
            }
        }
        return;
    }

    const auto& nodes = graph.nodes();
    const auto& edges = graph.edges();
    const auto& splines = graph.splinePoints();

    const PathStep& step = npc.path.steps[npc.stepIdx];
    if (step.fromNode >= nodes.size() || step.toNode >= nodes.size() || step.edgeIdx >= edges.size()) {
        npc.stepIdx++;
        return;
    }

    const NavEdge& edge = edges[step.edgeIdx];
    const float* fromCenter = nodes[step.fromNode].pos;
    const float* destCenter = nodes[step.toNode].pos;
    npc.lastStepType = edge.type;
    npc.lastStepDist = hl::dist3D(curCenter, destCenter);

    // 1. ТЕЛЕПОРТ
    if (edge.type == EdgeType::Teleport) {
        if (hl::dist2D(curCenter, fromCenter) > 48.0f) {
            float nextP[3];
            MoveResult mr = moveHorizontalWithSlide(npc, ent, curCenter, fromCenter, npc.speed, dt, false, false, nextP);
            bool wasDetour = npc.detourForButton;
            processHit(mr);
            if (wasDetour != npc.detourForButton) return;
            setNpcCenter(ent, npc, nextP, false);
            emitAction(npc, AIAction::Walk);
        } else {
            setNpcCenter(ent, npc, destCenter, false);
            emitAction(npc, AIAction::Teleport);
            graph.reportEdgeOutcome(step.edgeIdx, true, allowPrune);
            npc.stepIdx++;
            npc.splineIdx = 0;
        }
        return;
    }

    // 2. СПЛАЙН (Паркур / Сёрф / Мульти-прыжок / SPECIAL + ломка вентелей)
    if (edge.type == EdgeType::Spline && edge.splineCount > 0 && edge.splineOffset + edge.splineCount <= splines.size()) {
        const SplinePoint& sp = splines[edge.splineOffset + npc.splineIdx];
        bool needDuck = (sp.ducking != 0);
        bool isSpecial = (edge.flags & EDGE_SPECIAL) != 0;

        float dx = sp.pos[0] - curCenter[0];
        float dy = sp.pos[1] - curCenter[1];
        float dz = sp.pos[2] - curCenter[2];
        float d = std::sqrt(dx * dx + dy * dy + dz * dz);

        float flySpeed = (std::max)(npc.speed * 1.35f, 360.0f);
        float nextP[3];
        bool reachedPt = (d <= flySpeed * dt + 8.0f);
        if (reachedPt) {
            hl::copyVec(sp.pos, nextP);
        } else {
            float stepDist = flySpeed * dt;
            nextP[0] = curCenter[0] + (dx / d) * stepDist;
            nextP[1] = curCenter[1] + (dy / d) * stepDist;
            nextP[2] = curCenter[2] + (dz / d) * stepDist;
        }

        TraceResult trVent{};
        TRACE_HULL(curCenter, nextP, ignore_monsters, needDuck ? head_hull : human_hull, ent, &trVent);
        if (trVent.flFraction < 0.99f && trVent.pHit && MapEntities::isBreakableEntity(trVent.pHit)) {
            if (npc.flags & AI_FLAG_BREAK_GLASS) {
                if (now >= npc.nextObstacleNotify) {
                    npc.nextObstacleNotify = now + 0.35f;
                    if (m_fwds.onObstacle >= 0) {
                        MF_ExecuteForward(m_fwds.onObstacle, static_cast<cell>(npc.entIndex), static_cast<cell>(ENTINDEX(trVent.pHit)), static_cast<cell>(AIObstacle::Breakable));
                    }
                }
                emitAction(npc, needDuck ? AIAction::Crouch : AIAction::Idle);
                return;
            }
        }

        setNpcCenter(ent, npc, nextP, needDuck);
        if (reachedPt) {
            npc.splineIdx++;
            if (npc.splineIdx >= edge.splineCount) {
                graph.reportEdgeOutcome(step.edgeIdx, true, allowPrune);
                npc.stepIdx++;
                npc.splineIdx = 0;
            }
        }

        if (isSpecial) emitAction(npc, AIAction::Special);
        else if (needDuck) emitAction(npc, AIAction::Crouch);
        else emitAction(npc, (std::fabs(dz) < 15.0f && d > 35.0f) ? AIAction::Surf : AIAction::Jump);
        return;
    }

    // 3. ЛЕСТНИЦА
    if (edge.type == EdgeType::Ladder) {
        const float* targetPt = destCenter;
        if (edge.splineCount > 0 && npc.splineIdx < edge.splineCount && edge.splineOffset + edge.splineCount <= splines.size()) {
            targetPt = splines[edge.splineOffset + npc.splineIdx].pos;
        }
        float dx = targetPt[0] - curCenter[0];
        float dy = targetPt[1] - curCenter[1];
        float dz = targetPt[2] - curCenter[2];
        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        float climbSpeed = (std::min)(npc.speed, 220.0f);

        if (d <= climbSpeed * dt + 10.0f) {
            setNpcCenter(ent, npc, targetPt, false);
            if (edge.splineCount > 0 && npc.splineIdx < edge.splineCount) {
                npc.splineIdx++;
            } else {
                graph.reportEdgeOutcome(step.edgeIdx, true, allowPrune);
                npc.stepIdx++;
                npc.splineIdx = 0;
            }
        } else {
            float stepDist = climbSpeed * dt;
            float nextP[3] = {
                curCenter[0] + (dx / d) * stepDist,
                curCenter[1] + (dy / d) * stepDist,
                curCenter[2] + (dz / d) * stepDist
            };
            setNpcCenter(ent, npc, nextP, false);
        }
        emitAction(npc, AIAction::Ladder);
        return;
    }

    // 4. УМНЫЙ ЛИФТ / ПЛАТФОРМА
    if (edge.type == EdgeType::Platform) {
        if (npc.activePlatformEnt == 0) {
            npc.activePlatformEnt = mapEnts.findPlatformNearSegment(fromCenter, destCenter, 450.0f);
            npc.hasLastPlatOrigin = false;
        }

        edict_t* trackedPlat = (npc.activePlatformEnt > 0) ? INDEXENT(npc.activePlatformEnt) : nullptr;
        if (trackedPlat && trackedPlat->free) {
            trackedPlat = nullptr;
            npc.activePlatformEnt = 0;
            npc.hasLastPlatOrigin = false;
        }

        float platDelta[3]{ 0.0f, 0.0f, 0.0f };
        if (trackedPlat) {
            if (npc.hasLastPlatOrigin) {
                platDelta[0] = trackedPlat->v.origin[0] - npc.lastPlatOrigin[0];
                platDelta[1] = trackedPlat->v.origin[1] - npc.lastPlatOrigin[1];
                platDelta[2] = trackedPlat->v.origin[2] - npc.lastPlatOrigin[2];
            }
            hl::copyVec(trackedPlat->v.origin, npc.lastPlatOrigin);
            npc.hasLastPlatOrigin = true;
        }

        bool standingOnTracked = false;
        if (trackedPlat) {
            bool inX = (curCenter[0] >= trackedPlat->v.absmin[0] - 20.0f) && (curCenter[0] <= trackedPlat->v.absmax[0] + 20.0f);
            bool inY = (curCenter[1] >= trackedPlat->v.absmin[1] - 20.0f) && (curCenter[1] <= trackedPlat->v.absmax[1] + 20.0f);
            bool inZ = (curCenter[2] >= trackedPlat->v.absmin[2] - 40.0f) && (curCenter[2] <= trackedPlat->v.absmax[2] + 72.0f);
            standingOnTracked = (inX && inY && inZ);
        }

        if (standingOnTracked && trackedPlat) {
            float shiftedCenter[3] = {
                curCenter[0] + platDelta[0],
                curCenter[1] + platDelta[1],
                curCenter[2] + platDelta[2]
            };

            float velSq = trackedPlat->v.velocity[0] * trackedPlat->v.velocity[0] +
                          trackedPlat->v.velocity[1] * trackedPlat->v.velocity[1] +
                          trackedPlat->v.velocity[2] * trackedPlat->v.velocity[2];

            if (velSq < 4.0f && std::fabs(shiftedCenter[2] - destCenter[2]) > 46.0f && now >= npc.nextButtonPressTime) {
                int cabBtn = mapEnts.findButtonNearPos(shiftedCenter, 190.0f, npc.activePlatformEnt);
                if (cabBtn > 0) {
                    mapEnts.pressButton(INDEXENT(cabBtn), ent);
                    npc.nextButtonPressTime = now + 3.0f;
                }
            }

            const float* stepPt = (edge.splineCount > 0 && npc.splineIdx < edge.splineCount && edge.splineOffset + edge.splineCount <= splines.size())
                                  ? splines[edge.splineOffset + npc.splineIdx].pos
                                  : destCenter;

            float nextP[3] = { shiftedCenter[0], shiftedCenter[1], shiftedCenter[2] };
            float dx = stepPt[0] - nextP[0];
            float dy = stepPt[1] - nextP[1];
            float d2d = std::sqrt(dx * dx + dy * dy);
            if (d2d > 8.0f) {
                float mv = (std::min)(d2d, npc.speed * dt * 0.85f);
                nextP[0] += (dx / d2d) * mv;
                nextP[1] += (dy / d2d) * mv;
            }

            float snapS[3] = { nextP[0], nextP[1], nextP[2] + 40.0f };
            float snapE[3] = { nextP[0], nextP[1], nextP[2] - 56.0f };
            TraceResult trSnap{};
            TRACE_HULL(snapS, snapE, ignore_monsters, human_hull, ent, &trSnap);
            if (trSnap.flFraction < 1.0f && !trSnap.fStartSolid) {
                nextP[2] = trSnap.vecEndPos[2];
            }

            setNpcCenter(ent, npc, nextP, false);
            emitAction(npc, AIAction::Platform);

            if (hl::dist2D(nextP, destCenter) <= 44.0f && std::fabs(nextP[2] - destCenter[2]) <= 52.0f) {
                graph.reportEdgeOutcome(step.edgeIdx, true, allowPrune);
                npc.activePlatformEnt = 0;
                npc.hasLastPlatOrigin = false;
                npc.platformWaitSince = -1.0f;
                npc.stepIdx++;
                npc.splineIdx = 0;
            } else if (edge.splineCount > 0 && npc.splineIdx + 1 < edge.splineCount &&
                       hl::dist2D(nextP, stepPt) <= 36.0f && std::fabs(nextP[2] - stepPt[2]) <= 44.0f) {
                npc.splineIdx++;
            }
            return;
        }

        float entryMid[3] = {
            (fromCenter[0] + destCenter[0]) * 0.5f,
            (fromCenter[1] + destCenter[1]) * 0.5f,
            fromCenter[2]
        };
        float dxE = destCenter[0] - fromCenter[0];
        float dyE = destCenter[1] - fromCenter[1];
        float d2dE = std::sqrt(dxE * dxE + dyE * dyE);
        if (d2dE > 1.0f) {
            float probeDist = (std::min)(d2dE, 52.0f);
            entryMid[0] = fromCenter[0] + (dxE / d2dE) * probeDist;
            entryMid[1] = fromCenter[1] + (dyE / d2dE) * probeDist;
        }

        float pStart[3] = { entryMid[0], entryMid[1], fromCenter[2] + 16.0f };
        float pEnd[3]   = { entryMid[0], entryMid[1], fromCenter[2] - 58.0f };
        TraceResult trEntry{};
        TRACE_HULL(pStart, pEnd, ignore_monsters, head_hull, ent, &trEntry);
        bool cabAtEntry = (trEntry.flFraction < 1.0f && trEntry.pHit && MapEntities::isPlatformEntity(trEntry.pHit));

        if (!cabAtEntry) {
            if (npc.platformWaitSince < 0.0f) npc.platformWaitSince = now;
            if (now >= npc.nextButtonPressTime) {
                int callBtn = mapEnts.findButtonNearPos(curCenter, 220.0f, npc.activePlatformEnt);
                if (callBtn > 0) {
                    mapEnts.pressButton(INDEXENT(callBtn), ent);
                    npc.nextButtonPressTime = now + 3.0f;
                }
            }
            if (now - npc.platformWaitSince > 14.0f) {
                graph.edgesMutable()[step.edgeIdx].blockedUntil = now + 4.0f;
                graph.reportEdgeOutcome(step.edgeIdx, false, allowPrune);
                npc.platformWaitSince = -1.0f;
                npc.activePlatformEnt = 0;
                npc.hasLastPlatOrigin = false;
                npc.path.steps.clear();
                npc.path.success = false;
                npc.stepIdx = 0;
                npc.nextRepathTime = 0.0f;
                return;
            }
            emitAction(npc, AIAction::Platform);
            return;
        }

        if (trEntry.pHit) {
            npc.activePlatformEnt = ENTINDEX(trEntry.pHit);
            hl::copyVec(trEntry.pHit->v.origin, npc.lastPlatOrigin);
            npc.hasLastPlatOrigin = true;
        }
        npc.platformWaitSince = -1.0f;
        npc.waitingForDoor = false;
        float nextP[3];
        MoveResult mr = moveHorizontalWithSlide(npc, ent, curCenter, entryMid, npc.speed, dt, false, false, nextP);
        bool wasDetour = npc.detourForButton;
        processHit(mr);
        if (wasDetour != npc.detourForButton) return;

        if (!npc.waitingForDoor) {
            if (nextP[2] < fromCenter[2] - 12.0f) {
                nextP[2] = fromCenter[2];
            }
            setNpcCenter(ent, npc, nextP, false);
            emitAction(npc, AIAction::Walk);
        }
        return;
    }

    // 5. ОБЫЧНАЯ ХОДЬБА / ПРИСЕД (+ мягкое отталкивание от толпы, если под сдвигом есть пол!)
    bool needCrouch = (edge.type == EdgeType::Crouch) || ((nodes[step.toNode].flags & NODE_CROUCH) != 0);
    float targetPos[3] = { destCenter[0], destCenter[1], destCenter[2] };
    if (needCrouch && !(nodes[step.toNode].flags & NODE_CROUCH)) {
        targetPos[2] -= 18.0f;
    }
    if (!needCrouch && checkAutoCrouch(targetPos)) {
        needCrouch = true;
    }

    float moveTarget[3];
    hl::copyVec(targetPos, moveTarget);
    if (!needCrouch && npc.separationRadius > 1.0f && hl::dist2D(curCenter, targetPos) > 24.0f) {
        float sepX = 0.0f, sepY = 0.0f;
        computeSeparation(npc, curCenter, sepX, sepY);
        if (sepX * sepX + sepY * sepY > 0.001f) {
            float probeFloor[3] = { curCenter[0] + sepX * 22.0f, curCenter[1] + sepY * 22.0f, curCenter[2] };
            if (hl::hasFloorBelow(probeFloor, 54.0f, ent)) {
                moveTarget[0] += sepX * 26.0f;
                moveTarget[1] += sepY * 26.0f;
            }
        }
    }

    npc.waitingForDoor = false;
    float nextP[3];
    MoveResult mr = moveHorizontalWithSlide(npc, ent, curCenter, moveTarget, npc.speed, dt, needCrouch, false, nextP);
    bool wasDetour = npc.detourForButton;
    processHit(mr);
    if (wasDetour != npc.detourForButton) return;

    if (!npc.waitingForDoor) {
        setNpcCenter(ent, npc, nextP, needCrouch);
        emitAction(npc, needCrouch ? AIAction::Crouch : AIAction::Walk);
    } else {
        emitAction(npc, AIAction::Idle);
    }

    if (std::fabs(nextP[2] - targetPos[2]) > 76.0f || hl::dist3D(nextP, targetPos) > 260.0f) {
        graph.reportEdgeOutcome(step.edgeIdx, false, allowPrune);
        npc.path.steps.clear();
        npc.path.success = false;
        npc.stepIdx = 0;
        npc.splineIdx = 0;
        npc.trackedStepIdx = 0xFFFFFFFFu;
        npc.nextRepathTime = 0.0f;
        return;
    }

    float curDist = hl::dist2D(nextP, targetPos);
    if (curDist <= 16.0f && std::fabs(nextP[2] - targetPos[2]) <= 44.0f) {
        graph.reportEdgeOutcome(step.edgeIdx, true, allowPrune);
        npc.stepIdx++;
        npc.splineIdx = 0;
        npc.trackedStepIdx = 0xFFFFFFFFu;
        return;
    }

    if (npc.waitingForDoor || npc.breakingObstacle) {
        resetProgressTracker(npc, curDist, now);
    } else {
        if (npc.trackedStepIdx != npc.stepIdx) {
            resetProgressTracker(npc, curDist, now);
        } else if (curDist < npc.bestStepDist - 6.0f) {
            npc.bestStepDist = curDist;
            npc.noProgressSince = now;
        } else if (now - npc.noProgressSince > 1.35f) {
            if (step.edgeIdx < graph.edgesMutable().size()) {
                graph.edgesMutable()[step.edgeIdx].blockedUntil = now + 2.5f;
                graph.reportEdgeOutcome(step.edgeIdx, false, allowPrune);
            }
            npc.path.steps.clear();
            npc.path.success = false;
            npc.stepIdx = 0;
            npc.splineIdx = 0;
            npc.trackedStepIdx = 0xFFFFFFFFu;
            npc.nextRepathTime = 0.0f;
        }
    }
}

void NpcController::updateAll(NavGraph& graph, const MapEntities& mapEnts, AStarSolver& solver, PathQueue& queue, bool allowPrune) {
    m_tickCounter++;

    float dt = gpGlobals->frametime;
    if (dt <= 0.0001f) dt = 0.01f;
    if (dt > 0.05f) dt = 0.05f;

    // Считаем загруженность узлов толпой NPC за O(кол-во NPC)
    m_nodeCrowd.assign(graph.nodes().size(), 0);
    for (const auto& kv : m_npcs) {
        const NpcAgent& a = kv.second;
        if (!a.active || a.paused || !a.path.success) continue;
        for (size_t s = a.stepIdx; s < a.path.steps.size() && s < a.stepIdx + 3; ++s) {
            uint32_t nid = a.path.steps[s].toNode;
            if (nid < m_nodeCrowd.size() && m_nodeCrowd[nid] < 65535) {
                m_nodeCrowd[nid]++;
            }
        }
    }

    queue.processFrame(solver, graph, gpGlobals->time, 4, 0.6);

    for (auto it = m_npcs.begin(); it != m_npcs.end(); ) {
        edict_t* ent = INDEXENT(it->first);
        if (!ent || ent->free || (ent->v.flags & FL_KILLME)) {
            it = m_npcs.erase(it);
            continue;
        }
        tickNpc(it->second, ent, dt, graph, mapEnts, solver, queue, allowPrune);
        ++it;
    }
}

void NpcController::printDebugInfo(edict_t* clientViewer) const {
    char buf[512];
    if (m_npcs.empty()) {
        std::snprintf(buf, sizeof(buf), "[AINAV] Active NPCs: 0\n");
        MF_PrintSrvConsole("%s", buf);
        if (clientViewer) CLIENT_PRINTF(clientViewer, print_console, buf);
        return;
    }

    for (const auto& kv : m_npcs) {
        const NpcAgent& n = kv.second;
        edict_t* ent = INDEXENT(n.entIndex);
        float cur[3]{};
        if (ent && !ent->free) getNpcCenter(ent, n, cur);
        float dGoal = hl::dist3D(cur, n.desiredGoal);

        const char* blkCls = "none";
        const char* blkTgt = "";
        int blkFlags = 0;
        if (n.lastBlockedEnt == 0) {
            blkCls = "worldspawn";
        } else if (n.lastBlockedEnt > 0 && n.lastBlockedEnt < gpGlobals->maxEntities) {
            edict_t* be = INDEXENT(n.lastBlockedEnt);
            if (be && !be->free) {
                blkCls = STRING(be->v.classname) ? STRING(be->v.classname) : "?";
                blkTgt = STRING(be->v.targetname) ? STRING(be->v.targetname) : "";
                blkFlags = be->v.spawnflags;
            }
        }

        std::snprintf(buf, sizeof(buf),
            "[AINAV] NPC #%d | act:%d eType:%d stepDist:%.0f | distGoal:%.0f | pathOK:%d step:%u/%u | fail:%d | waitDoor:%d btnDetour:%d trapNoclip:%d | hit:#%d (%s '%s' sf:%d)\n",
            n.entIndex, static_cast<int>(n.lastAction), static_cast<int>(n.lastStepType), n.lastStepDist,
            dGoal, n.path.success ? 1 : 0,
            static_cast<unsigned>(n.stepIdx), static_cast<unsigned>(n.path.steps.size()),
            static_cast<int>(n.lastFailReason),
            n.waitingForDoor ? 1 : 0, n.detourForButton ? 1 : 0, n.inTrapNoclip ? 1 : 0,
            n.lastBlockedEnt, blkCls, blkTgt, blkFlags);

        MF_PrintSrvConsole("%s", buf);
        if (clientViewer) CLIENT_PRINTF(clientViewer, print_console, buf);
    }
}

} // namespace ainav