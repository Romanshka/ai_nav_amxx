#include "recorder/player_recorder.h"
#include "core/hl_utils.h"
#include <cstring>
#include <ctime>
#include <cmath>

namespace ainav {

namespace {

inline float getSpacingForDetail(int detail) {
    if (detail <= 0) return 96.0f;
    if (detail == 1) return 72.0f;
    return 48.0f;
}

inline bool isPlayerEntity(edict_t* ent) {
    if (!ent || ent->free) return false;
    int idx = ENTINDEX(ent);
    return idx >= 1 && idx <= gpGlobals->maxClients;
}

inline bool isOnMovingPlatform(edict_t* player, bool& outIsDoor) {
    outIsDoor = false;
    edict_t* ground = player->v.groundentity;
    if (!ground || ground->free || ENTINDEX(ground) == 0) return false;
    const char* cls = STRING(ground->v.classname);
    if (!cls) return false;
    if (std::strncmp(cls, "func_train", 10) == 0 ||
        std::strncmp(cls, "func_tracktrain", 15) == 0 ||
        std::strcmp(cls, "func_plat") == 0 ||
        std::strcmp(cls, "func_platrot") == 0) {
        return true;
    }
    if (std::strcmp(cls, "func_door") == 0) {
        float speedSq = ground->v.velocity[0] * ground->v.velocity[0] +
                        ground->v.velocity[1] * ground->v.velocity[1] +
                        ground->v.velocity[2] * ground->v.velocity[2];
        if (speedSq > 1.0f) {
            outIsDoor = true;
            return true;
        }
    }
    return false;
}

inline uint16_t computeNodeFlags(edict_t* player) {
    uint16_t flags = NODE_NONE;
    if (player->v.flags & FL_DUCKING) flags |= NODE_CROUCH;
    if (player->v.waterlevel >= 2)    flags |= NODE_WATER;
    if (player->v.movetype == MOVETYPE_FLY) flags |= NODE_LADDER;
    return flags;
}

} // namespace

void PlayerRecorder::resetAllPlayers() {
    for (auto& st : m_players) {
        st.resetAll();
    }
}

void PlayerRecorder::onPlayerDisconnect(edict_t* pEntity) {
    if (!isPlayerEntity(pEntity)) return;
    m_players[ENTINDEX(pEntity)].resetAll();
}

uint32_t PlayerRecorder::ensureNodeAt(
    const float pos[3],
    uint16_t flags,
    float spacing,
    bool crouch,
    edict_t* skip,
    NavGraph& graph,
    const RecorderConfig& cfg,
    uint32_t now
) {
    float mergeRadius = spacing * 0.62f;
    uint32_t existing = graph.findNearestNode(pos, mergeRadius);
    if (existing != INVALID_NODE) {
        auto& n = graph.nodesMutable()[existing];
        if (n.hits < 65535) n.hits++;
        n.lastSeen = now;
        if (flags & NODE_CROUCH) n.flags |= NODE_CROUCH;
        if (flags & NODE_WATER)  n.flags |= NODE_WATER;
        return existing;
    }

    uint32_t created = graph.addNode(pos, flags, now, cfg.maxNodes);
    if (created != INVALID_NODE) {
        graph.connectNearbyWalkable(created, spacing * 1.15f, crouch, skip, now, cfg.maxEdges);
    }
    return created;
}

void PlayerRecorder::sampleSplinePoint(PlayerTrackState& st, const float pos[3], bool ducking, float time) {
    if (st.pendingSpline.size() >= 120) return;

    if (st.pendingSpline.empty() ||
        (time - st.lastSampleTime >= 0.06f && hl::dist3D(pos, st.lastSamplePos) >= 18.0f) ||
        hl::dist3D(pos, st.lastSamplePos) >= 40.0f) {

        SplinePoint pt{};
        hl::copyVec(pos, pt.pos);
        pt.ducking = ducking ? 1 : 0;
        st.pendingSpline.push_back(pt);

        st.lastSampleTime = time;
        hl::copyVec(pos, st.lastSamplePos);
        if (pos[2] > st.maxApexZ) st.maxApexZ = pos[2];
    }
}

void PlayerRecorder::onTouch(edict_t* pentTouched, edict_t* pentOther, NavGraph& graph, const RecorderConfig& cfg) {
    if (!cfg.enabled) return;

    edict_t* trig = nullptr;
    edict_t* player = nullptr;
    if (pentTouched && !pentTouched->free && isPlayerEntity(pentOther)) {
        trig = pentTouched; player = pentOther;
    } else if (pentOther && !pentOther->free && isPlayerEntity(pentTouched)) {
        trig = pentOther; player = pentTouched;
    } else {
        return;
    }

    if (!cfg.recordBots && (player->v.flags & FL_FAKECLIENT)) return;

    const char* cls = STRING(trig->v.classname);
    if (!cls) return;

    int idx = ENTINDEX(player);
    if (std::strcmp(cls, "trigger_push") == 0) {
        m_players[idx].lastPushTime = gpGlobals->time;
        return;
    }

    if (std::strcmp(cls, "trigger_teleport") != 0) return;
    if (player->v.deadflag != DEAD_NO || player->v.health <= 0.0f) return;

    PlayerTrackState& st = m_players[idx];
    if (!st.initialized) return;

    float dist = hl::dist3D(st.prevOrigin, player->v.origin);
    if (dist < 48.0f) return;

    float nowGame = gpGlobals->time;
    if (nowGame - st.lastTeleportTime < 0.15f) return;

    uint32_t nowUnix = static_cast<uint32_t>(std::time(nullptr));
    float spacing = getSpacingForDetail(cfg.detailLevel);

    uint32_t entryId = st.lastNodeId;
    if (entryId == INVALID_NODE || hl::dist3D(graph.nodes()[entryId].pos, st.prevOrigin) > spacing) {
        entryId = ensureNodeAt(st.prevOrigin, NODE_TELEPORT, spacing, false, player, graph, cfg, nowUnix);
    } else {
        graph.nodesMutable()[entryId].flags |= NODE_TELEPORT;
    }

    uint32_t exitId = ensureNodeAt(player->v.origin, NODE_TELEPORT, spacing, false, player, graph, cfg, nowUnix);

    if (entryId != INVALID_NODE && exitId != INVALID_NODE && entryId != exitId) {
        graph.addOrReinforceEdge(entryId, exitId, EdgeType::Teleport, EDGE_ONEWAY, 10.0f, nullptr, nowUnix, cfg.maxEdges);
        if (cfg.debugLogs) MF_PrintSrvConsole("[AINAV] Recorded TELEPORT: #%u -> #%u (dist: %.0f)\n", entryId, exitId, dist);
    }

    st.resetSpecial();
    st.lastNodeId = exitId;
    st.lastTeleportTime = nowGame;
    st.ignoreUntil = nowGame + 0.20f;
    hl::copyVec(player->v.origin, st.prevOrigin);
}

void PlayerRecorder::onPlayerPreThink(edict_t* pEntity, NavGraph& graph, const RecorderConfig& cfg) {
    if (!cfg.enabled || !isPlayerEntity(pEntity)) return;
    if (!cfg.recordBots && (pEntity->v.flags & FL_FAKECLIENT)) return;

    int idx = ENTINDEX(pEntity);
    PlayerTrackState& st = m_players[idx];
    float nowGame = gpGlobals->time;

    bool validAlive = (pEntity->v.deadflag == DEAD_NO) &&
                      (pEntity->v.health > 0.0f) &&
                      (pEntity->v.solid != SOLID_NOT) &&
                      (pEntity->v.movetype == MOVETYPE_WALK || pEntity->v.movetype == MOVETYPE_FLY);

    if (!validAlive) {
        st.resetAll();
        return;
    }

    const float* curPos = pEntity->v.origin;

    if (!st.initialized) {
        st.initialized = true;
        hl::copyVec(curPos, st.prevOrigin);
        st.lastHealth = pEntity->v.health;
        st.lastThinkTime = nowGame;
        st.ignoreUntil = nowGame + 0.4f;
        return;
    }

    float dt = nowGame - st.lastThinkTime;
    st.lastThinkTime = nowGame;

    float frameMove = hl::dist3D(st.prevOrigin, curPos);
    if (frameMove > 95.0f && (nowGame - st.lastTeleportTime > 0.25f)) {
        if (st.lastNodeId != INVALID_NODE && frameMove < 4500.0f && std::fabs(pEntity->v.health - st.lastHealth) < 1.0f) {
            uint32_t nowUnix = static_cast<uint32_t>(std::time(nullptr));
            float spacing = getSpacingForDetail(cfg.detailLevel);
            uint32_t entryId = st.lastNodeId;
            graph.nodesMutable()[entryId].flags |= NODE_TELEPORT;
            uint32_t exitId = ensureNodeAt(curPos, NODE_TELEPORT, spacing, false, pEntity, graph, cfg, nowUnix);
            if (entryId != exitId && exitId != INVALID_NODE) {
                graph.addOrReinforceEdge(entryId, exitId, EdgeType::Teleport, EDGE_ONEWAY, 10.0f, nullptr, nowUnix, cfg.maxEdges);
                if (cfg.debugLogs) MF_PrintSrvConsole("[AINAV] Recorded TELEPORT (jump-detect): #%u -> #%u (dist: %.0f)\n", entryId, exitId, frameMove);
            }
            st.lastNodeId = exitId;
            st.lastTeleportTime = nowGame;
        } else {
            st.lastNodeId = INVALID_NODE;
        }
        st.resetSpecial();
        st.ignoreUntil = nowGame + 0.3f;
        hl::copyVec(curPos, st.prevOrigin);
        st.lastHealth = pEntity->v.health;
        return;
    }

    if (st.inSpecial && (st.lastHealth - pEntity->v.health > 55.0f)) {
        st.resetSpecial();
        st.ignoreUntil = nowGame + 0.3f;
    }
    st.lastHealth = pEntity->v.health;

    if (nowGame < st.ignoreUntil) {
        hl::copyVec(curPos, st.prevOrigin);
        return;
    }

    uint32_t nowUnix = static_cast<uint32_t>(std::time(nullptr));
    float spacing = getSpacingForDetail(cfg.detailLevel);
    bool onGround = (pEntity->v.flags & FL_ONGROUND) != 0;
    bool onLadder = (pEntity->v.movetype == MOVETYPE_FLY);
    bool inWater = (pEntity->v.waterlevel >= 2);
    bool ducking = (pEntity->v.flags & FL_DUCKING) != 0;
    bool groundIsDoor = false;
    bool onPlatform = onGround && isOnMovingPlatform(pEntity, groundIsDoor);

    int groundIdx = (pEntity->v.groundentity) ? ENTINDEX(pEntity->v.groundentity) : 0;
    bool boostOnPlayer = (onGround && groundIdx >= 1 && groundIdx <= gpGlobals->maxClients);
    bool lowGrav = (pEntity->v.gravity > 0.01f && pEntity->v.gravity < 0.85f) || (CVAR_GET_FLOAT("sv_gravity") < 700.0f);
    bool highSpeed = (dt > 0.001f && dt < 0.1f && onGround && (frameMove / dt) > 345.0f) || (pEntity->v.maxspeed > 295.0f);
    bool isCheatNow = boostOnPlayer || lowGrav || highSpeed;

    if (onLadder || onPlatform || (!onGround && !inWater)) {
        EdgeType neededType = EdgeType::Spline;
        if (onLadder) neededType = EdgeType::Ladder;
        else if (onPlatform) neededType = EdgeType::Platform;

        if (!st.inSpecial) {
            st.inSpecial = true;
            st.specialType = neededType;
            st.specialStartTime = nowGame;
            st.specialGroundIsDoor = groundIsDoor;
            st.specialIsCheat = isCheatNow;
            st.prevAirVelZ = pEntity->v.velocity[2];
            st.specialStartNodeId = st.lastNodeId;
            if (st.specialStartNodeId == INVALID_NODE) {
                st.specialStartNodeId = ensureNodeAt(st.prevOrigin, computeNodeFlags(pEntity), spacing, ducking, pEntity, graph, cfg, nowUnix);
            }
            hl::copyVec(st.prevOrigin, st.specialStartPos);
            st.pendingSpline.clear();
            st.maxApexZ = st.prevOrigin[2];
            sampleSplinePoint(st, st.prevOrigin, ducking, nowGame);
        } else {
            if (neededType == EdgeType::Ladder || neededType == EdgeType::Platform) {
                st.specialType = neededType;
                if (groundIsDoor) st.specialGroundIsDoor = true;
            }
            if (isCheatNow) st.specialIsCheat = true;

            // Ловим 2x/3x/4x прыжок (и в высоту, и в длину!) или hook/grab в воздухе (без сёрф-рампы под ногами)
            if (st.specialType == EdgeType::Spline && (nowGame - st.specialStartTime > 0.12f) && (nowGame - st.lastPushTime > 1.5f)) {
                float velDeltaZ = pEntity->v.velocity[2] - st.prevAirVelZ;
                if (velDeltaZ > 100.0f && !hl::hasFloorBelow(curPos, 28.0f, pEntity)) {
                    st.specialIsCheat = true;
                }
            }
            st.prevAirVelZ = pEntity->v.velocity[2];
        }

        sampleSplinePoint(st, curPos, ducking, nowGame);
        hl::copyVec(curPos, st.prevOrigin);
        return;
    }

    if (st.inSpecial) {
        sampleSplinePoint(st, curPos, ducking, nowGame);

        uint16_t endFlags = computeNodeFlags(pEntity);
        if (st.specialType == EdgeType::Ladder) endFlags |= NODE_LADDER;

        uint32_t endNodeId = ensureNodeAt(curPos, endFlags, spacing, ducking, pEntity, graph, cfg, nowUnix);

        if (st.specialStartNodeId != INVALID_NODE && endNodeId != INVALID_NODE && st.specialStartNodeId != endNodeId) {
            float totalLen = 0.0f;
            for (size_t i = 1; i < st.pendingSpline.size(); ++i) {
                totalLen += hl::dist3D(st.pendingSpline[i - 1].pos, st.pendingSpline[i].pos);
            }
            if (totalLen < 1.0f) totalLen = hl::dist3D(st.specialStartPos, curPos);

            float dz = curPos[2] - st.specialStartPos[2];
            float apexLift = st.maxApexZ - st.specialStartPos[2];
            float dur = nowGame - st.specialStartTime;

            bool fakeDoorPlatform = (st.specialType == EdgeType::Platform) &&
                                    st.specialGroundIsDoor &&
                                    (dur < 0.40f || totalLen < 48.0f);

            bool superJumpOrHook = (st.specialType == EdgeType::Spline) &&
                                   (apexLift > 76.0f) &&
                                   (nowGame - st.lastPushTime > 1.5f);

            bool trivialHop = (st.specialType == EdgeType::Spline) &&
                              !st.specialIsCheat &&
                              !superJumpOrHook &&
                              (totalLen < spacing * 1.6f) &&
                              (std::fabs(dz) < 18.0f) &&
                              (apexLift < 30.0f) &&
                              hl::canWalkBetween(st.specialStartPos, curPos, ducking, pEntity);

            if (fakeDoorPlatform || trivialHop) {
                EdgeType et = ducking ? EdgeType::Crouch : EdgeType::Walk;
                graph.addOrReinforceEdge(st.specialStartNodeId, endNodeId, et, EDGE_NONE, totalLen, nullptr, nowUnix, cfg.maxEdges);
                graph.addOrReinforceEdge(endNodeId, st.specialStartNodeId, et, EDGE_NONE, totalLen, nullptr, nowUnix, cfg.maxEdges);
            } else {
                uint8_t eflags = EDGE_NONE;
                if (st.specialType == EdgeType::Spline && (dz < -42.0f || totalLen > 140.0f)) {
                    eflags |= EDGE_ONEWAY;
                }
                if (st.specialIsCheat || superJumpOrHook || boostOnPlayer) {
                    eflags |= EDGE_SPECIAL;
                }
                graph.addOrReinforceEdge(
                    st.specialStartNodeId,
                    endNodeId,
                    st.specialType,
                    eflags,
                    totalLen,
                    &st.pendingSpline,
                    nowUnix,
                    cfg.maxEdges
                );
            }
        }

        st.lastNodeId = endNodeId;
        st.resetSpecial();
        hl::copyVec(curPos, st.prevOrigin);
        return;
    }

    // 3. Обычная ходьба / присед / плавание
    uint16_t curFlags = computeNodeFlags(pEntity);
    if (st.lastNodeId == INVALID_NODE) {
        st.lastNodeId = ensureNodeAt(curPos, curFlags, spacing, ducking, pEntity, graph, cfg, nowUnix);
        hl::copyVec(curPos, st.prevOrigin);
        return;
    }

    const float* lastPos = graph.nodes()[st.lastNodeId].pos;
    float distFromLast = hl::dist3D(curPos, lastPos);
    float stepThreshold = ducking ? (spacing * 0.72f) : spacing;

    float dx1 = st.prevOrigin[0] - lastPos[0];
    float dy1 = st.prevOrigin[1] - lastPos[1];
    float len1 = std::sqrt(dx1 * dx1 + dy1 * dy1);

    float dx2 = curPos[0] - st.prevOrigin[0];
    float dy2 = curPos[1] - st.prevOrigin[1];
    float len2 = std::sqrt(dx2 * dx2 + dy2 * dy2);

    bool sharpTurn = false;
    if (len1 >= 24.0f && len2 >= 3.0f) {
        float dot = (dx1 * dx2 + dy1 * dy2) / (len1 * len2);
        if (dot < 0.64f) {
            sharpTurn = true;
        }
    }

    bool cornerBroken = (sharpTurn || ((distFromLast >= 26.0f) && !hl::canWalkBetween(lastPos, curPos, ducking, pEntity))) &&
                        hl::canWalkBetween(lastPos, st.prevOrigin, ducking, pEntity);

    uint8_t walkFlags = isCheatNow ? EDGE_SPECIAL : EDGE_NONE;

    if (cornerBroken) {
        uint32_t cornerId = ensureNodeAt(st.prevOrigin, curFlags, 36.0f, ducking, pEntity, graph, cfg, nowUnix);
        if (cornerId != INVALID_NODE && cornerId != st.lastNodeId) {
            const float* cPos = graph.nodes()[cornerId].pos;
            float d = hl::dist3D(lastPos, cPos);
            EdgeType et = ducking ? EdgeType::Crouch : EdgeType::Walk;
            graph.addOrReinforceEdge(st.lastNodeId, cornerId, et, walkFlags, d, nullptr, nowUnix, cfg.maxEdges);
            if (hl::canWalkBetween(cPos, lastPos, ducking, pEntity)) {
                graph.addOrReinforceEdge(cornerId, st.lastNodeId, et, walkFlags, d, nullptr, nowUnix, cfg.maxEdges);
            }
            st.lastNodeId = cornerId;
        }
    } else if (distFromLast >= stepThreshold) {
        uint32_t nextNodeId = ensureNodeAt(curPos, curFlags, spacing, ducking, pEntity, graph, cfg, nowUnix);
        if (nextNodeId != INVALID_NODE && nextNodeId != st.lastNodeId) {
            const float* prevPos = graph.nodes()[st.lastNodeId].pos;
            const float* nextPos = graph.nodes()[nextNodeId].pos;
            float d = hl::dist3D(prevPos, nextPos);
            EdgeType et = ducking ? EdgeType::Crouch : EdgeType::Walk;

            if (hl::canWalkBetween(prevPos, nextPos, ducking, pEntity)) {
                graph.addOrReinforceEdge(st.lastNodeId, nextNodeId, et, walkFlags, d, nullptr, nowUnix, cfg.maxEdges);
                if (hl::canWalkBetween(nextPos, prevPos, ducking, pEntity)) {
                    graph.addOrReinforceEdge(nextNodeId, st.lastNodeId, et, walkFlags, d, nullptr, nowUnix, cfg.maxEdges);
                }
            }
            st.lastNodeId = nextNodeId;
        }
    }

    hl::copyVec(curPos, st.prevOrigin);
}

} // namespace ainav