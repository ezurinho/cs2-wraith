#include "entities.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wraith {
namespace {

bool sane_vec(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
           std::fabs(v.x) < 100000.0f && std::fabs(v.y) < 100000.0f && std::fabs(v.z) < 100000.0f;
}

void copy_text(const char* src, char* dst, size_t dst_size) {
    if (dst_size == 0) return;
    size_t i = 0;
    for (; i + 1 < dst_size && src[i] != '\0'; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        dst[i] = (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    }
    dst[i] = '\0';
}

// 1.8.0: read the entity pointer for slot `idx`. The chunk pointer is read
// first, then the entity pointer inside that chunk.
uintptr_t read_entity(const Process& proc, uintptr_t entity_list, const Offsets& off, uint32_t idx) {
    uintptr_t chunk = 0;
    if (!proc.read(entity_chunk_slot(entity_list, off, idx), chunk) || chunk == 0) return 0;
    uintptr_t entity = 0;
    if (!proc.read(entity_in_chunk(chunk, off, idx), entity)) return 0;
    return entity;
}

// Resolves a 32-bit entity handle through the entity-list chunks. Returns 0
// on any failed read or out-of-range index.
uintptr_t resolve_handle(const Process& proc, uintptr_t entity_list, const Offsets& off, uint32_t handle) {
    const uint32_t idx = handle & 0x7FFF;
    if (idx == 0 || idx == 0x7FFF) return 0;
    return read_entity(proc, entity_list, off, idx);
}

// 1.32.0: shared reads for the local player row in the player table.
// 1.34.0: damage and headshot kills for the ADR and HS% columns.
bool read_match_stats(const Process& proc, uintptr_t controller, const Offsets& off, int& kills,
                      int& deaths, int& assists, int& damage, int& headshots, int& utility,
                      int& flashes) {
    if (!off.haveActionTracking || !off.haveMatchStats || !off.haveMatchKills ||
        !off.haveMatchDeaths || !off.haveMatchAssists) {
        return false;
    }
    uintptr_t tracking = 0;
    if (!proc.read(controller + off.actionTracking, tracking) || tracking == 0) return false;
    const uintptr_t stats = tracking + off.matchStats;
    int k = -1;
    int d = -1;
    int a = -1;
    if (!proc.read(stats + off.matchKills, k) || !proc.read(stats + off.matchDeaths, d) ||
        !proc.read(stats + off.matchAssists, a)) {
        return false;
    }
    if (k < 0 || k > 9999 || d < 0 || d > 9999 || a < 0 || a > 9999) return false;
    kills = k;
    deaths = d;
    assists = a;
    if (off.haveMatchDamage) {
        int dmg = -1;
        if (proc.read(stats + off.matchDamage, dmg) && dmg >= 0 && dmg <= 999999) damage = dmg;
    }
    if (off.haveMatchHeadshots) {
        int hs = -1;
        if (proc.read(stats + off.matchHeadshots, hs) && hs >= 0 && hs <= 9999) headshots = hs;
    }
    // 1.39.0: match utility damage and enemies flashed for the table.
    if (off.haveMatchUtility) {
        int u = -1;
        if (proc.read(stats + off.matchUtility, u) && u >= 0 && u <= 999999) utility = u;
    }
    if (off.haveMatchFlashes) {
        int f = -1;
        if (proc.read(stats + off.matchFlashes, f) && f >= 0 && f <= 99999) flashes = f;
    }
    return true;
}

// 1.40.0: m_sSanitizedPlayerName is a CUtlString: an 8-byte pointer to the
// text. Read the pointer first, then the string. Fall back to m_iszPlayerName.
void read_player_name(const Process& proc, uintptr_t controller, const Offsets& off, char* out,
                      size_t size) {
    char raw_name[33]{};
    auto read_raw = [&](uintptr_t addr, void* buf, size_t n) { return proc.read_raw(addr, buf, n); };
    if (!read_utf8_at(read_raw, controller + off.controllerSanitizedName, raw_name, 32)) {
        proc.read_raw(controller + off.controllerName, raw_name, 32);
    }
    copy_text(raw_name, out, size);
}

// 1.40.0: clan tag from m_sSanitizedClanTag (CUtlString), empty when unknown.
void read_controller_clan_tag(const Process& proc, uintptr_t controller, const Offsets& off,
                              char* out, size_t size) {
    if (size == 0) return;
    out[0] = '\0';
    if (!off.haveClanTag) return;
    char raw[17]{};
    auto read_raw = [&](uintptr_t addr, void* buf, size_t n) { return proc.read_raw(addr, buf, n); };
    if (read_utf8_at(read_raw, controller + off.clanTag, raw, 16)) copy_text(raw, out, size);
}

// 1.36.0: map m_nLastKillerIndex to a player slot. The field is a CEntityIndex:
// it can hold the killer's controller or pawn entity index. Match the entity
// address first, then fall back to the controller entity index (slot + 1) and
// the raw slot. Unknown killers stay empty and the kill feed shows "?".
void resolve_killer(const Process& proc, uintptr_t entity_list, const Offsets& off, Snapshot& out,
                    const uintptr_t* controllers, const uintptr_t* pawns, const int* teams,
                    int local_slot, uintptr_t local_controller, uintptr_t local_pawn, DeadEsp& d) {
    if (!off.haveKillerIndex || d.killer_index <= 0) return;
    uintptr_t ent = 0;
    if (d.killer_index < 0x7FFF) {
        ent = read_entity(proc, entity_list, off, static_cast<uint32_t>(d.killer_index));
    }
    if (ent != 0 && (ent == local_controller || ent == local_pawn)) {
        d.killer_local = true;
        d.killer_slot = local_slot;
        copy_text(out.local_name, d.killer, sizeof(d.killer));
        return;
    }
    int slot = -1;
    if (ent != 0) {
        for (int i = 0; i < kMaxPlayers; ++i) {
            if (controllers[i] == ent || pawns[i] == ent) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        if (d.killer_index >= 1 && d.killer_index <= kMaxPlayers) slot = d.killer_index - 1;
        else if (d.killer_index >= 0 && d.killer_index < kMaxPlayers) slot = d.killer_index;
    }
    if (slot < 0 || slot >= kMaxPlayers) return;
    d.killer_slot = slot;
    if (slot == local_slot) {
        d.killer_local = true;
        copy_text(out.local_name, d.killer, sizeof(d.killer));
        return;
    }
    if (controllers[slot] != 0) {
        read_player_name(proc, controllers[slot], off, d.killer, sizeof(d.killer));
    }
    // 1.38.0: killer distance and health for the local death info.
    if (pawns[slot] != 0) {
        int hp = 0;
        if (proc.read(pawns[slot] + off.pawnHealth, hp) && hp > 0 && hp <= 100) {
            d.killer_health = hp;
        }
        uintptr_t scene = 0;
        Vec3 korigin{};
        if (proc.read(pawns[slot] + off.pawnSceneNode, scene) && scene != 0 &&
            proc.read(scene + off.sceneOrigin, korigin) && sane_vec(korigin)) {
            const float dist = distance_3d(korigin, d.origin);
            if (std::isfinite(dist) && dist >= 0.0f && dist <= 20000.0f) {
                d.killer_distance = units_to_meters(dist);
            }
        }
    }
    const int team = teams[slot];
    d.killer_teammate = (team == out.local_team && team > 1);
}

bool read_money(const Process& proc, uintptr_t controller, const Offsets& off, int& money) {
    uintptr_t money_services = 0;
    if (!proc.read(controller + off.controllerMoneyServices, money_services) ||
        money_services == 0) {
        return false;
    }
    return proc.read(money_services + off.moneyAccount, money);
}

bool read_active_weapon_name(const Process& proc, uintptr_t entity_list, const Offsets& off,
                             uintptr_t pawn, char* out, size_t size) {
    uintptr_t weapons = 0;
    if (!proc.read(pawn + off.pawnWeaponServices, weapons) || weapons == 0) return false;
    uint32_t active_handle = 0;
    if (!proc.read(weapons + off.weaponActive, active_handle)) return false;
    const uintptr_t weapon = resolve_handle(proc, entity_list, off, active_handle);
    if (weapon == 0) return false;
    uint16_t id = 0;
    if (!proc.read(weapon + off.econAttributeManager + off.attributeItem, id)) return false;
    const char* wn = weapon_name(id);
    if (wn == nullptr || wn[0] == '\0') return false;
    copy_text(wn, out, size);
    return true;
}

bool read_designer_name(const Process& proc, uintptr_t entity, const Offsets& off, char* out,
                        size_t size) {
    uintptr_t identity = 0;
    if (!proc.read(entity + off.entityIdentity, identity) || identity == 0) return false;
    uintptr_t name_ptr = 0;
    if (!proc.read(identity + off.entityDesignerName, name_ptr) || name_ptr == 0) return false;
    char buf[48]{};
    if (!proc.read_raw(name_ptr, buf, sizeof(buf) - 1)) return false;
    buf[sizeof(buf) - 1] = '\0';
    copy_text(buf, out, size);
    return out[0] != '\0';
}

constexpr uint32_t kWorldScanChunks = 16;  // 16 * 512 = 8192 slots

void scan_world_entities(const Process& proc, uintptr_t entity_list, const Offsets& off,
                         WorldCache& cache) {
    cache.count = 0;
    const uint32_t per_chunk = 1u << off.entityChunkShift;
    for (uint32_t c = 0; c < kWorldScanChunks && cache.count < kMaxWorldEsp; ++c) {
        uintptr_t chunk = 0;
        if (!proc.read(entity_list + off.entityListStart +
                           static_cast<uintptr_t>(off.entityChunkStride) * c,
                       chunk) ||
            chunk == 0) {
            continue;
        }
        for (uint32_t s = 0; s < per_chunk && cache.count < kMaxWorldEsp; ++s) {
            const uint32_t idx = (c << off.entityChunkShift) | s;
            if (idx == 0) continue;
            uintptr_t entity = 0;
            if (!proc.read(chunk + static_cast<uintptr_t>(off.entityStride) * s, entity) ||
                entity == 0) {
                continue;
            }
            char name[48]{};
            if (!read_designer_name(proc, entity, off, name, sizeof(name))) continue;
            WorldKind kind{};
            WorldCache::Entry entry{};
            entry.addr = entity;
            if (classify_world(name, kind)) {
                entry.kind = kind;
            } else {
                const DroppedWeapon* dw = find_dropped_weapon(name);
                if (dw == nullptr) continue;
                entry.kind = WorldKind::Weapon;
                entry.cls = dw->cls;
                copy_text(dw->label, entry.label, sizeof(entry.label));
            }
            cache.entries[cache.count++] = entry;
        }
    }
}

// 1.28.0: find the player manager and both team managers for the round HUD
// and the radar site labels. Runs every 2 seconds and stops early when all
// three are found.
void scan_special_entities(const Process& proc, uintptr_t entity_list, const Offsets& off,
                           WorldCache& cache) {
    cache.player_manager = 0;
    cache.team_t = 0;
    cache.team_ct = 0;
    const uint32_t per_chunk = 1u << off.entityChunkShift;
    for (uint32_t c = 0; c < kWorldScanChunks; ++c) {
        uintptr_t chunk = 0;
        if (!proc.read(entity_list + off.entityListStart +
                           static_cast<uintptr_t>(off.entityChunkStride) * c,
                       chunk) ||
            chunk == 0) {
            continue;
        }
        for (uint32_t s = 0; s < per_chunk; ++s) {
            const uint32_t idx = (c << off.entityChunkShift) | s;
            if (idx == 0) continue;
            uintptr_t entity = 0;
            if (!proc.read(chunk + static_cast<uintptr_t>(off.entityStride) * s, entity) ||
                entity == 0) {
                continue;
            }
            char name[48]{};
            if (!read_designer_name(proc, entity, off, name, sizeof(name))) continue;
            if (std::strcmp(name, "cs_player_manager") == 0) {
                cache.player_manager = entity;
            } else if (std::strcmp(name, "cs_team_manager") == 0 && off.haveEntityTeam) {
                uint8_t team = 0;
                if (proc.read(entity + off.entityTeam, team)) {
                    if (team == 2) cache.team_t = entity;
                    else if (team == 3) cache.team_ct = entity;
                }
            }
            if (cache.player_manager != 0 &&
                (!off.haveEntityTeam || (cache.team_t != 0 && cache.team_ct != 0))) {
                return;
            }
        }
    }
}

// 1.28.0: read the round state from C_CSGameRules. Returns false when the
// values do not look like a real match, so a wrong pointer never draws.
bool read_match_rules_at(const Process& proc, uintptr_t rules, const Offsets& off, float curtime,
                         MatchInfo& out) {
    if (rules == 0) return false;
    uint8_t freeze = 0;
    uint8_t warmup = 0;
    int freeze_time = 0;
    int round_time = 0;
    int total_rounds = 0;
    float round_start = 0.0f;
    if (!proc.read(rules + off.matchFreezePeriod, freeze)) return false;
    if (!proc.read(rules + off.matchWarmupPeriod, warmup)) return false;
    if (!proc.read(rules + off.matchFreezeTime, freeze_time)) return false;
    if (!proc.read(rules + off.matchRoundTime, round_time)) return false;
    if (!proc.read(rules + off.matchRoundStart, round_start)) return false;
    if (!proc.read(rules + off.matchTotalRounds, total_rounds)) return false;
    if (freeze > 1 || warmup > 1) return false;
    if (!std::isfinite(round_start)) return false;
    if (warmup == 0 && curtime > 0.0f && round_start > 0.0f &&
        std::fabs(round_start - curtime) > 3600.0f) {
        return false;
    }
    if (freeze_time < 0 || freeze_time > 120) return false;
    if (round_time < 0 || round_time > 900) return false;
    if (total_rounds < 0 || total_rounds > 100) return false;
    if (warmup == 0 && round_time < 5) return false;
    MatchInfo m{};
    m.valid = true;
    m.freeze = freeze != 0;
    m.warmup = warmup != 0;
    m.freeze_time = static_cast<float>(freeze_time);
    m.round_time = round_time;
    m.round_start = round_start;
    // 1.34.0: round end banner and round history. Every field is optional.
    if (off.haveRoundWinStatus) {
        int ws = 0;
        if (proc.read(rules + off.roundWinStatus, ws) && ws >= 0 && ws <= 3) m.win_status = ws;
    }
    if (off.haveRoundWinReason) {
        int wr = 0;
        if (proc.read(rules + off.roundWinReason, wr) && wr >= 0 && wr <= 30) m.win_reason = wr;
    }
    if (off.haveRoundEndWinner) {
        int wt = 0;
        if (proc.read(rules + off.roundEndWinner, wt) && wt >= 0 && wt <= 3) m.winner_team = wt;
    }
    if (off.haveRoundEndReason) {
        int er = 0;
        if (proc.read(rules + off.roundEndReason, er) && er >= 0 && er <= 30) m.end_reason = er;
    }
    if (off.haveRoundResults) {
        int results[30]{};
        if (proc.read_raw(rules + off.roundResults, results, sizeof(results))) {
            bool any = false;
            for (int i = 0; i < 30; ++i) {
                const int v = results[i];
                m.round_results[i] = (v >= 0 && v <= 15) ? v : 0;
                if (m.round_results[i] != 0) any = true;
            }
            m.have_round_results = any;
        }
    }
    // 1.38.0: m_totalRoundsPlayed counts completed rounds, so during the
    // round end period it already includes the round that just ended.
    const bool round_over = m.win_status != 0 || m.win_reason > 0 || m.end_reason > 0 ||
                            m.winner_team == 2 || m.winner_team == 3;
    m.round_number = match_round_number(total_rounds, m.warmup, round_over);
    if (off.haveLossBonus) {
        int ctl = -1;
        int tl = -1;
        if (proc.read(rules + off.lossBonusCT, ctl) && ctl >= 0 && ctl <= 20) m.ct_losses = ctl;
        if (proc.read(rules + off.lossBonusT, tl) && tl >= 0 && tl <= 20) m.t_losses = tl;
    }
    // 1.37.0: overtime index and bomb dropped state.
    if (off.haveOvertime) {
        int ot = 0;
        if (proc.read(rules + off.overtimePlaying, ot) && ot >= 0 && ot <= 20) m.overtime = ot;
    }
    if (off.haveBombDropped) {
        uint8_t dropped = 0;
        if (proc.read(rules + off.bombDropped, dropped)) {
            m.bomb_dropped = dropped != 0;
            m.have_bomb_dropped = true;
        }
    }
    // 1.38.0: game phase, pause and timeouts for the match status pill.
    if (off.haveGamePhase) {
        int gp = 0;
        if (proc.read(rules + off.gamePhase, gp) && gp >= 0 && gp <= 10) {
            m.game_phase = gp;
            m.have_game_phase = true;
        }
    }
    if (off.haveMatchPause) {
        uint8_t paused = 0;
        if (proc.read(rules + off.matchPause, paused)) m.paused = paused != 0;
    }
    if (off.haveTechPause) {
        uint8_t tech = 0;
        if (proc.read(rules + off.techPause, tech)) m.tech_pause = tech != 0;
    }
    if (off.haveTimeoutT || off.haveTimeoutCT) {
        uint8_t tt = 0;
        uint8_t tc = 0;
        if (off.haveTimeoutT) proc.read(rules + off.timeoutT, tt);
        if (off.haveTimeoutCT) proc.read(rules + off.timeoutCT, tc);
        if (tt != 0) {
            m.timeout_team = 2;
            float rem = 0.0f;
            if (off.haveTimeoutTRemaining && proc.read(rules + off.timeoutTRemaining, rem) &&
                std::isfinite(rem) && rem >= 0.0f && rem <= 300.0f) {
                m.timeout_remaining = rem;
            }
        } else if (tc != 0) {
            m.timeout_team = 3;
            float rem = 0.0f;
            if (off.haveTimeoutCTRemaining && proc.read(rules + off.timeoutCTRemaining, rem) &&
                std::isfinite(rem) && rem >= 0.0f && rem <= 300.0f) {
                m.timeout_remaining = rem;
            }
        }
    }
    // 1.40.0: timeouts left for the timeout pill.
    if (off.haveTimeoutsT) {
        int left = 0;
        if (proc.read(rules + off.timeoutsT, left) && left >= 0 && left <= 20) {
            m.timeouts_t = left;
            m.have_timeouts_t = true;
        }
    }
    if (off.haveTimeoutsCT) {
        int left = 0;
        if (proc.read(rules + off.timeoutsCT, left) && left >= 0 && left <= 20) {
            m.timeouts_ct = left;
            m.have_timeouts_ct = true;
        }
    }
    // 1.42.0: match start time for the match summary card.
    if (off.haveGameStartTime) {
        float start = 0.0f;
        if (proc.read(rules + off.gameStartTime, start) && std::isfinite(start) && start > 0.0f) {
            m.game_start_time = start;
            m.have_game_start = true;
        }
    }
    // 1.43.0: hostage count, rescue zone and warmup end.
    if (off.haveHostagesRemaining) {
        int left = 0;
        if (proc.read(rules + off.hostagesRemaining, left) && left >= 0 && left <= 12) {
            m.hostages_remaining = left;
            m.have_hostages = true;
        }
    }
    if (off.haveMapHasRescueZone) {
        uint8_t rescue = 0;
        if (proc.read(rules + off.mapHasRescueZone, rescue)) m.map_has_rescue_zone = rescue != 0;
    }
    if (off.haveWarmupEnd) {
        float end = 0.0f;
        if (proc.read(rules + off.warmupEnd, end) && std::isfinite(end) && end > 0.0f &&
            end <= 10000000.0f) {
            m.warmup_end = end;
            m.have_warmup_end = true;
        }
    }
    // 1.41.0: world-space minimap bounds for the full-map radar.
    if (off.haveMinimapMins && off.haveMinimapMaxs) {
        Vec3 mins{};
        Vec3 maxs{};
        if (proc.read(rules + off.minimapMins, mins) && proc.read(rules + off.minimapMaxs, maxs) &&
            sane_vec(mins) && sane_vec(maxs) &&
            minimap_bounds_valid(mins.x, mins.y, maxs.x, maxs.y)) {
            m.minimap_min_x = mins.x;
            m.minimap_min_y = mins.y;
            m.minimap_max_x = maxs.x;
            m.minimap_max_y = maxs.y;
            m.have_minimap = true;
        }
    }
    m.have_round_end = off.haveRoundWinStatus || off.haveRoundEndWinner;
    out = m;
    return true;
}

void read_match_rules(const Process& proc, uintptr_t client, const Offsets& off, float curtime,
                      Snapshot& out) {
    if (!off.haveMatchRules) return;
    uintptr_t proxy = 0;
    if (!proc.read(client + off.dwGameRules, proxy) || proxy == 0) return;
    uintptr_t rules = 0;
    if (proc.read(proxy + off.gameRulesProxy, rules) && rules != 0) {
        if (read_match_rules_at(proc, rules, off, curtime, out.match)) return;
    }
    read_match_rules_at(proc, proxy, off, curtime, out.match);
}

void read_match_extra(const Process& proc, const Offsets& off, const WorldCache& cache,
                      Snapshot& out) {
    if (cache.player_manager != 0) {
        if (off.haveBombsiteA) {
            Vec3 a{};
            if (proc.read(cache.player_manager + off.bombsiteA, a) && sane_vec(a) &&
                (std::fabs(a.x) + std::fabs(a.y) + std::fabs(a.z) > 1.0f)) {
                out.sites.a = a;
                out.sites.have_a = true;
            }
        }
        if (off.haveBombsiteB) {
            Vec3 b{};
            if (proc.read(cache.player_manager + off.bombsiteB, b) && sane_vec(b) &&
                (std::fabs(b.x) + std::fabs(b.y) + std::fabs(b.z) > 1.0f)) {
                out.sites.b = b;
                out.sites.have_b = true;
            }
        }
        // 1.45.0: hostage rescue zone centers (int32[4] each). Unused slots
        // are all zero; duplicates are kept out.
        if (off.haveRescueZones) {
            int32_t rx[kMaxRescueZones]{};
            int32_t ry[kMaxRescueZones]{};
            int32_t rz[kMaxRescueZones]{};
            if (proc.read_raw(cache.player_manager + off.hostageRescueX, rx, sizeof(rx)) &&
                proc.read_raw(cache.player_manager + off.hostageRescueY, ry, sizeof(ry)) &&
                proc.read_raw(cache.player_manager + off.hostageRescueZ, rz, sizeof(rz))) {
                for (int i = 0; i < kMaxRescueZones; ++i) {
                    Vec3 p{};
                    if (!rescue_zone_valid(rx[i], ry[i], rz[i], p)) continue;
                    bool dup = false;
                    for (int k = 0; k < out.rescue.count; ++k) {
                        if (distance_3d(out.rescue.pos[k], p) < 1.0f) {
                            dup = true;
                            break;
                        }
                    }
                    if (!dup) out.rescue.pos[out.rescue.count++] = p;
                }
            }
        }
    }
    if (off.haveTeamScore && cache.team_t != 0 && cache.team_ct != 0) {
        int st = 0;
        int sct = 0;
        if (proc.read(cache.team_t + off.teamScore, st) &&
            proc.read(cache.team_ct + off.teamScore, sct) && st >= 0 && st <= 100 && sct >= 0 &&
            sct <= 100) {
            out.match.score_t = st;
            out.match.score_ct = sct;
            out.match.have_scores = true;
        }
    }
    // 1.40.0: half scores from the team entities.
    if (cache.team_t != 0 && cache.team_ct != 0 &&
        (off.haveScoreFirstHalf || off.haveScoreSecondHalf || off.haveScoreOvertime)) {
        int fh_t = 0;
        int fh_ct = 0;
        int sh_t = 0;
        int sh_ct = 0;
        int ot_t = 0;
        int ot_ct = 0;
        bool any = false;
        if (off.haveScoreFirstHalf && proc.read(cache.team_t + off.scoreFirstHalf, fh_t) &&
            proc.read(cache.team_ct + off.scoreFirstHalf, fh_ct) && fh_t >= 0 && fh_t <= 30 &&
            fh_ct >= 0 && fh_ct <= 30) {
            out.match.first_half_t = fh_t;
            out.match.first_half_ct = fh_ct;
            any = true;
        }
        if (off.haveScoreSecondHalf && proc.read(cache.team_t + off.scoreSecondHalf, sh_t) &&
            proc.read(cache.team_ct + off.scoreSecondHalf, sh_ct) && sh_t >= 0 && sh_t <= 30 &&
            sh_ct >= 0 && sh_ct <= 30) {
            out.match.second_half_t = sh_t;
            out.match.second_half_ct = sh_ct;
            any = true;
        }
        if (off.haveScoreOvertime && proc.read(cache.team_t + off.scoreOvertime, ot_t) &&
            proc.read(cache.team_ct + off.scoreOvertime, ot_ct) && ot_t >= 0 && ot_t <= 30 &&
            ot_ct >= 0 && ot_ct <= 30) {
            out.match.overtime_t = ot_t;
            out.match.overtime_ct = ot_ct;
            any = true;
        }
        out.match.have_half_scores = any;
    }
}

// 1.45.0: a pawn handle resolved to a player. Shared by the grenade thrower
// and the hostage carrier.
struct PawnRef {
    bool found = false;
    bool local = false;
    bool teammate = false;
    int team = 0;
    char name[48]{};
};

PawnRef resolve_pawn_ref(const Process& proc, uintptr_t entity_list, const Offsets& off,
                         uintptr_t handle_addr, const Snapshot& out,
                         const uintptr_t* controllers, const uintptr_t* pawns, const int* teams,
                         uintptr_t local_pawn) {
    PawnRef r{};
    uint32_t handle = 0;
    if (!proc.read(handle_addr, handle) || handle == 0 || handle == 0xFFFFFFFFu) return r;
    const uintptr_t owner = resolve_handle(proc, entity_list, off, handle);
    if (owner == 0) return r;
    if (owner == local_pawn) {
        r.found = true;
        r.local = true;
        r.team = out.local_team;
        copy_text(out.local_name, r.name, sizeof(r.name));
        return r;
    }
    for (int p = 0; p < kMaxPlayers; ++p) {
        if (pawns[p] != owner) continue;
        r.found = true;
        r.team = teams[p];
        r.teammate = (teams[p] == out.local_team && teams[p] > 1);
        for (int k = 0; k < out.player_count; ++k) {
            if (out.players[k].index == p) {
                copy_text(out.players[k].name, r.name, sizeof(r.name));
                return r;
            }
        }
        if (controllers[p] != 0) {
            read_player_name(proc, controllers[p], off, r.name, sizeof(r.name));
        }
        return r;
    }
    return r;
}

// 1.44.0: resolve a grenade or fire owner handle to a player and fill the
// thrower name and team. The owner is the thrower's pawn
// (C_BaseEntity::m_hOwnerEntity).
void read_world_thrower(const Process& proc, uintptr_t entity_list, const Offsets& off,
                        uintptr_t entity, const Snapshot& out, const uintptr_t* controllers,
                        const uintptr_t* pawns, const int* teams, uintptr_t local_pawn,
                        WorldEsp& w) {
    if (!off.haveOwnerEntity) return;
    const PawnRef r = resolve_pawn_ref(proc, entity_list, off, entity + off.ownerEntity, out,
                                       controllers, pawns, teams, local_pawn);
    if (!r.found) return;
    w.has_thrower = true;
    w.thrower_local = r.local;
    w.thrower_teammate = r.teammate;
    w.thrower_team = r.team;
    copy_text(r.name, w.thrower, sizeof(w.thrower));
}

void read_world_entities(const Process& proc, uintptr_t entity_list, const Offsets& off,
                         const WorldCache& cache, Snapshot& out, const uintptr_t* controllers,
                         const uintptr_t* pawns, const int* teams, uintptr_t local_pawn) {
    for (int i = 0; i < cache.count && out.world_count < kMaxWorldEsp; ++i) {
        const auto& e = cache.entries[i];
        uintptr_t scene = 0;
        Vec3 origin{};
        if (!proc.read(e.addr + off.pawnSceneNode, scene) || scene == 0) continue;
        if (!proc.read(scene + off.sceneOrigin, origin) || !sane_vec(origin)) continue;
        WorldEsp w{};
        w.kind = e.kind;
        w.id = e.addr;
        w.origin = origin;
        if (e.kind == WorldKind::Weapon) {
            copy_text(e.label, w.label, sizeof(w.label));
            w.cls = e.cls;
            int clip = -1;
            if (proc.read(e.addr + off.weaponClip, clip) && clip >= 0 && clip <= 999) {
                w.clip = clip;
            }
            if (off.haveWeaponReserve) {
                int reserve = 0;
                if (proc.read(e.addr + off.weaponReserve, reserve) && reserve >= 0 &&
                    reserve <= 999) {
                    w.reserve = reserve;
                }
            }
        }
        switch (e.kind) {
            case WorldKind::Smoke:
            case WorldKind::Flash:
            case WorldKind::HE:
            case WorldKind::Molotov:
            case WorldKind::Decoy: {
                read_world_thrower(proc, entity_list, off, e.addr, out, controllers, pawns, teams,
                                   local_pawn, w);
                proc.read(e.addr + off.grenadeDetonateTime, w.detonate_time);
                if (off.haveEntityVelocity) {
                    Vec3 vel{};
                    if (proc.read(e.addr + off.entityVelocity, vel) && sane_vec(vel)) {
                        const float sp2 = vel.x * vel.x + vel.y * vel.y + vel.z * vel.z;
                        if (sp2 <= 4096.0f * 4096.0f) {
                            w.velocity = vel;
                            w.has_velocity = true;
                        }
                    }
                }
                if (e.kind == WorldKind::Smoke) {
                    if (off.haveSmokeEffectTick) {
                        proc.read(e.addr + off.smokeEffectTickBegin, w.effect_tick);
                    }
                    if (off.haveSmokeDidEffect) {
                        uint8_t did = 0;
                        if (proc.read(e.addr + off.smokeDidEffect, did)) w.active_effect = did != 0;
                    }
                    if (w.active_effect && off.haveSmokeDetonationPos) {
                        Vec3 pos{};
                        if (proc.read(e.addr + off.smokeDetonationPos, pos) && sane_vec(pos)) {
                            w.origin = pos;
                        }
                    }
                }
                break;
            }
            case WorldKind::Fire: {
                read_world_thrower(proc, entity_list, off, e.addr, out, controllers, pawns, teams,
                                   local_pawn, w);
                if (off.haveInfernoFireCount) proc.read(e.addr + off.infernoFireCount, w.fire_count);
                if (off.haveInfernoFireLifetime) {
                    proc.read(e.addr + off.infernoFireLifetime, w.fire_lifetime);
                }
                if (off.haveInfernoFireTick) proc.read(e.addr + off.infernoFireTickBegin, w.effect_tick);
                if (off.haveInfernoType) proc.read(e.addr + off.infernoType, w.fire_type);
                uint8_t burning[kMaxFireCells]{};
                bool have_burning = false;
                if (off.haveInfernoFireBurning) {
                    have_burning =
                        proc.read_raw(e.addr + off.infernoFireIsBurning, burning, sizeof(burning));
                }
                if (have_burning) {
                    for (int c = 0; c < kMaxFireCells; ++c) {
                        if (burning[c] != 0) {
                            w.active_effect = true;
                            break;
                        }
                    }
                }
                if (off.haveInfernoFirePositions && w.fire_count > 0) {
                    Vec3 raw[kMaxFireCells]{};
                    if (proc.read_raw(e.addr + off.infernoFirePositions, raw, sizeof(raw))) {
                        const int n = std::min(w.fire_count, kMaxFireCells);
                        for (int c = 0; c < n; ++c) {
                            if (!sane_vec(raw[c])) continue;
                            if (w.fire_cells == 0) w.origin = raw[c];
                            w.fire_burning[w.fire_cells] =
                                have_burning ? (burning[c] != 0 ? 1 : 0) : 1;
                            w.fire_pos[w.fire_cells++] = raw[c];
                        }
                    }
                }
                break;
            }
            case WorldKind::DroppedC4:
            case WorldKind::DefuseKit:
            case WorldKind::Weapon:
                break;
            case WorldKind::Hostage: {
                if (off.haveHostageState) {
                    int state = 0;
                    if (proc.read(e.addr + off.hostageState, state) && state >= 0 && state <= 4) {
                        w.hostage_state = state;
                    }
                }
                // 1.45.0: rescued flag and carrier for hostage markers.
                if (off.haveHostageRescued) {
                    uint8_t rescued = 0;
                    if (proc.read(e.addr + off.hostageRescued, rescued)) {
                        w.hostage_rescued = rescued != 0;
                        if (w.hostage_rescued) w.hostage_state = 3;
                    }
                }
                if (off.haveHostageGrabber) {
                    const PawnRef r =
                        resolve_pawn_ref(proc, entity_list, off, e.addr + off.hostageGrabber, out,
                                         controllers, pawns, teams, local_pawn);
                    if (r.found) {
                        w.has_grabber = true;
                        w.grabber_local = r.local;
                        w.grabber_teammate = r.teammate;
                        w.grabber_team = r.team;
                        copy_text(r.name, w.grabber, sizeof(w.grabber));
                    }
                }
                break;
            }
            case WorldKind::RescueZone:
                break;
        }
        out.world[out.world_count++] = w;
    }
}

void read_bones(const Process& proc, uintptr_t scene, const Offsets& off, PlayerEsp& p) {
    uintptr_t bones = 0;
    if (!proc.read(scene + off.skeletonModelState + off.modelBonesRel, bones) || bones == 0) {
        return;
    }
    // Bone struct is 32 bytes (Vec3 + 0x14 pad); only the position is kept.
    unsigned char raw[kBoneCount * 32]{};
    if (!proc.read_raw(bones, raw, sizeof(raw))) return;
    for (int i = 0; i < kBoneCount; ++i) {
        Vec3 v{};
        std::memcpy(&v, raw + i * 32, sizeof(Vec3));
        if (!sane_vec(v)) return;
        p.bones[i] = v;
    }
    p.has_bones = true;
}

}  // namespace

bool read_frame(const Process& proc, uintptr_t client, const Offsets& off, Snapshot& out,
                WorldCache* cache) {
    out = Snapshot{};
    if (client == 0) return false;

    uintptr_t entity_list = 0;
    uintptr_t local_pawn = 0;
    uintptr_t local_controller = 0;
    if (!proc.read(client + off.dwEntityList, entity_list) || entity_list == 0) return false;
    if (!proc.read(client + off.dwLocalPlayerPawn, local_pawn) || local_pawn == 0) return false;
    if (!proc.read(client + off.dwLocalPlayerController, local_controller) || local_controller == 0) return false;

    proc.read_raw(client + off.dwViewMatrix, out.view.m, sizeof(out.view.m));

    uintptr_t globals = 0;
    if (proc.read(client + off.dwGlobalVars, globals) && globals != 0) {
        proc.read(globals + off.globalVarsCurtime, out.curtime);
    }

    out.has_local = true;
    proc.read(local_pawn + off.pawnTeam, out.local_team);
    uint8_t local_life = 1;
    if (proc.read(local_pawn + off.pawnLifeState, local_life)) {
        out.local_alive = local_life == 0;
    }
    uint8_t local_defusing = 0;
    if (proc.read(local_pawn + off.pawnDefusing, local_defusing)) {
        out.local_defusing = local_defusing != 0;
    }
    if (off.havePawnOnGround) {
        uint8_t local_ground = 1;
        if (proc.read(local_pawn + off.pawnOnGround, local_ground)) {
            out.local_on_ground = local_ground != 0;
        }
    }
    out.local_has_info = true;
    read_player_name(proc, local_controller, off, out.local_name, sizeof(out.local_name));
    read_controller_clan_tag(proc, local_controller, off, out.local_clan_tag,
                             sizeof(out.local_clan_tag));
    int local_health = 0;
    if (proc.read(local_pawn + off.pawnHealth, local_health) && local_health >= 0 &&
        local_health <= 1000) {
        out.local_health = local_health;
    }
    int local_armor = 0;
    if (proc.read(local_pawn + off.pawnArmor, local_armor) && local_armor >= 0 &&
        local_armor <= 1000) {
        out.local_armor = local_armor;
    }
    proc.read(local_controller + off.controllerPing, out.local_ping);
    read_money(proc, local_controller, off, out.local_money);
    int local_kills = -1;
    int local_deaths = -1;
    int local_assists = -1;
    int local_damage = -1;
    int local_headshots = -1;
    int local_utility = -1;
    int local_flashes = -1;
    if (read_match_stats(proc, local_controller, off, local_kills, local_deaths, local_assists,
                         local_damage, local_headshots, local_utility, local_flashes)) {
        out.local_kills = local_kills;
        out.local_deaths = local_deaths;
        out.local_assists = local_assists;
        out.local_damage = local_damage;
        out.local_headshots = local_headshots;
        out.local_utility_damage = local_utility;
        out.local_enemies_flashed = local_flashes;
    }
    if (off.haveMvps) {
        int mvp = -1;
        if (proc.read(local_controller + off.mvps, mvp) && mvp >= 0 && mvp <= 999) {
            out.local_mvps = mvp;
        }
    }
    if (off.haveMvpReason) {
        int reason = -1;
        if (proc.read(local_controller + off.mvpReason, reason) && reason >= 0 && reason <= 20) {
            out.local_mvp_reason = reason;
        }
    }
    // 1.39.0: local player rank for the table.
    if (off.haveRanking) {
        int rank = 0;
        if (proc.read(local_controller + off.ranking, rank) && rank >= 0 && rank <= 100000) {
            out.local_ranking = rank;
        }
    }
    if (off.haveRankType) {
        int8_t rank_type = 0;
        if (proc.read(local_controller + off.rankType, rank_type) && rank_type >= 0 &&
            rank_type <= 20) {
            out.local_rank_type = rank_type;
        }
    }
    // 1.41.0: predicted rating delta for the match summary card.
    if (off.havePredWin && off.havePredLoss && off.havePredTie) {
        int pw = 0;
        int pl = 0;
        int pt = 0;
        if (proc.read(local_controller + off.predWin, pw) &&
            proc.read(local_controller + off.predLoss, pl) &&
            proc.read(local_controller + off.predTie, pt) && pw >= -500 && pw <= 500 &&
            pl >= -500 && pl <= 500 && pt >= -500 && pt <= 500) {
            out.pred_win = pw;
            out.pred_loss = pl;
            out.pred_tie = pt;
            out.have_pred_rating = true;
        }
    }
    // 1.42.0: ranked wins and domination masks for the match summary card.
    if (off.haveCompetitiveWins) {
        int wins = 0;
        if (proc.read(local_controller + off.competitiveWins, wins) && wins >= 0 && wins <= 100000) {
            out.local_competitive_wins = wins;
            out.have_competitive_wins = true;
        }
    }
    if (off.haveDominated && off.haveDominatingMe) {
        uint64_t dom = 0;
        uint64_t dom_me = 0;
        if (proc.read(local_controller + off.dominated, dom) &&
            proc.read(local_controller + off.dominatingMe, dom_me)) {
            out.local_dominated = dom;
            out.local_dominating_me = dom_me;
            out.have_domination = true;
        }
    }
    if (off.haveActionTracking && off.haveRoundDamage) {
        uintptr_t tracking = 0;
        if (proc.read(local_controller + off.actionTracking, tracking) && tracking != 0) {
            float rdmg = -1.0f;
            if (proc.read(tracking + off.roundDamageDealt, rdmg) && std::isfinite(rdmg) &&
                rdmg >= 0.0f && rdmg <= 9999.0f) {
                out.local_round_damage = rdmg;
            }
            if (off.haveRoundKills) {
                int rk = -1;
                if (proc.read(tracking + off.roundKills, rk) && rk >= 0 && rk <= 99) {
                    out.local_round_kills = rk;
                }
            }
            if (off.haveRoundKillsHeadshots) {
                int rhs = -1;
                if (proc.read(tracking + off.roundKillsHeadshots, rhs) && rhs >= 0 && rhs <= 99) {
                    out.local_round_hs = rhs;
                }
            }
        }
    }
    read_active_weapon_name(proc, entity_list, off, local_pawn, out.local_weapon,
                            sizeof(out.local_weapon));
    uintptr_t local_scene = 0;
    if (proc.read(local_pawn + off.pawnSceneNode, local_scene) && local_scene != 0) {
        proc.read(local_scene + off.sceneOrigin, out.local_origin);
    }
    if (off.havePawnEyeAngles) {
        float angles[3]{};
        if (proc.read_raw(local_pawn + off.pawnEyeAngles, angles, sizeof(angles)) &&
            std::isfinite(angles[1])) {
            out.local_yaw = angles[1];
        }
    }
    const Vec3 local_eye{out.local_origin.x, out.local_origin.y, out.local_origin.z + 64.0f};

    uintptr_t controllers[kMaxPlayers]{};
    uintptr_t pawns[kMaxPlayers]{};
    int teams[kMaxPlayers]{};
    int local_slot = -1;
    for (int i = 0; i < kMaxPlayers; ++i) {
        const uintptr_t controller = read_entity(proc, entity_list, off, static_cast<uint32_t>(i + 1));
        if (controller == 0) continue;
        controllers[i] = controller;
        if (controller == local_controller) {
            local_slot = i;
            pawns[i] = local_pawn;
            teams[i] = out.local_team;
            continue;
        }

        uint32_t pawn_handle = 0;
        if (!proc.read(controller + off.controllerPawn, pawn_handle)) continue;
        const uintptr_t pawn = resolve_handle(proc, entity_list, off, pawn_handle);
        if (pawn == 0) continue;
        pawns[i] = pawn;

        PlayerEsp p{};
        p.index = i;

        int health = 0;
        uint8_t life_state = 1;
        int team = 0;
        if (!proc.read(pawn + off.pawnHealth, health)) continue;
        proc.read(pawn + off.pawnLifeState, life_state);
        proc.read(pawn + off.pawnTeam, team);
        teams[i] = team;
        if (life_state != 0 || health <= 0 || health > 1000) {
            // 1.10.0: a dead player may be watching the local player.
            if (off.haveObserverTarget && life_state != 0 && out.spectator_count < kMaxSpectators) {
                uintptr_t obs = 0;
                if (proc.read(pawn + off.pawnObserverServices, obs) && obs != 0) {
                    uint32_t target = 0;
                    if (proc.read(obs + off.observerTarget, target) && target != 0 &&
                        target != 0xFFFFFFFFu) {
                        const uintptr_t tgt = resolve_handle(proc, entity_list, off, target);
                        if (tgt != 0 && tgt == local_pawn) {
                            read_player_name(proc, controller, off,
                                             out.spectators[out.spectator_count], 33);
                            if (out.spectators[out.spectator_count][0] != '\0') {
                                uint8_t mode = 0;
                                if (off.haveObserverMode) proc.read(obs + off.observerMode, mode);
                                out.spectator_mode[out.spectator_count] = mode;
                                ++out.spectator_count;
                            }
                        }
                    }
                }
            }
            // 1.15.0: death marker at the spot where the player died.
            if (off.haveRagdollOrigin && off.haveDeathTime && out.curtime > 0.0f &&
                out.dead_count < kMaxPlayers) {
                Vec3 death_origin{};
                float death_time = 0.0f;
                if (proc.read(pawn + off.ragdollOrigin, death_origin) && sane_vec(death_origin) &&
                    proc.read(pawn + off.deathTime, death_time) && std::isfinite(death_time) &&
                    death_time > 0.0f) {
                    const float age = out.curtime - death_time;
                    if (age >= -1.0f && age <= kDeathMarkerSeconds) {
                        DeadEsp d{};
                        d.origin = death_origin;
                        d.death_time = death_time;
                        d.index = i;
                        d.teammate = (team == out.local_team && team > 1);
                        if (off.haveKilledByHeadshot) {
                            uint8_t hs = 0;
                            if (proc.read(pawn + off.killedByHeadshot, hs)) d.headshot = hs != 0;
                        }
                        if (off.haveRagdollWeapon) {
                            char raw_weapon[64]{};
                            if (proc.read_raw(pawn + off.ragdollWeapon, raw_weapon,
                                              sizeof(raw_weapon) - 1)) {
                                raw_weapon[sizeof(raw_weapon) - 1] = '\0';
                                WeaponClass wcls = WeaponClass::None;
                                const char* wl = weapon_label_from_raw(raw_weapon, &wcls);
                                if (wl != nullptr) {
                                    copy_text(wl, d.weapon, sizeof(d.weapon));
                                    d.weapon_cls = wcls;
                                }
                            }
                        }
                        read_player_name(proc, controller, off, d.name, sizeof(d.name));
                        if (off.haveKillerIndex) {
                            int ki = 0;
                            if (proc.read(pawn + off.killerIndex, ki) && ki >= 0 && ki <= 0x7FFF) {
                                d.killer_index = ki;
                            }
                        }
                        out.dead[out.dead_count++] = d;
                    }
                }
            }
            continue;
        }

        uintptr_t scene = 0;
        if (!proc.read(pawn + off.pawnSceneNode, scene) || scene == 0) continue;
        Vec3 origin{};
        if (!proc.read(scene + off.sceneOrigin, origin) || !sane_vec(origin)) continue;

        Vec3 view_offset{};
        if (!proc.read(pawn + off.pawnViewOffset, view_offset) || !sane_vec(view_offset)) {
            view_offset = Vec3{0.0f, 0.0f, 64.0f};
        }

        p.health = health;
        p.team = team;
        p.teammate = (team == out.local_team && team > 1);
        if (off.havePawnPlace) {
            char raw_place[18]{};
            if (proc.read_raw(pawn + off.pawnPlace, raw_place, 17)) {
                copy_text(raw_place, p.place, sizeof(p.place));
            }
        }
        if (off.havePawnOnGround) {
            uint8_t on_ground = 1;
            if (proc.read(pawn + off.pawnOnGround, on_ground)) p.airborne = on_ground == 0;
        }
        p.origin = origin;
        p.head = Vec3{origin.x + view_offset.x, origin.y + view_offset.y, origin.z + view_offset.z};
        proc.read(pawn + off.pawnArmor, p.armor);
        uint8_t spotted = 0;
        proc.read(pawn + off.pawnSpotted + off.spottedFlag, spotted);
        p.spotted = spotted != 0;
        uint8_t defusing = 0;
        proc.read(pawn + off.pawnDefusing, defusing);
        p.defusing = defusing != 0;
        // 1.1.0: the optional flags; the offsets carry a have* flag for each,
        // an absent field just leaves the default and the chip never draws.
        if (off.havePawnFlash) {
            float flash = 0.0f;
            proc.read(pawn + off.pawnFlashDuration, flash);
            p.flashed = flash > 0.0f;
            if (off.havePawnFlashEnd && out.curtime > 0.0f) {
                float flash_end = 0.0f;
                if (proc.read(pawn + off.pawnFlashEnd, flash_end) && std::isfinite(flash_end)) {
                    const float left = flash_end - out.curtime;
                    p.flashed = p.flashed && left > 0.0f;
                    p.flash_remaining = p.flashed ? std::min(left, 10.0f) : 0.0f;
                }
            }
        }
        if (off.havePawnEmitSound) {
            float emit = 0.0f;
            if (proc.read(pawn + off.pawnEmitSound, emit) && std::isfinite(emit)) {
                p.emit_sound_time = emit;
            }
        }
        if (off.havePawnWalking) {
            uint8_t walking = 0;
            if (proc.read(pawn + off.pawnWalking, walking)) p.walking = walking != 0;
        }
        // 1.38.0: hurt and tagged chips.
        if (off.haveLastInjury && out.curtime > 0.0f) {
            float injury = 0.0f;
            if (proc.read(pawn + off.lastInjury, injury) && std::isfinite(injury) && injury > 0.0f) {
                const float age = out.curtime - injury;
                if (age >= -1.0f && age <= kHurtSeconds) p.hurt = true;
            }
        }
        if (off.haveVelocityModifier) {
            float vm = 1.0f;
            if (proc.read(pawn + off.velocityModifier, vm) && std::isfinite(vm) && vm > 0.0f &&
                vm < kTaggedVelocity) {
                p.tagged = true;
            }
        }
        if (off.havePawnScoped) {
            uint8_t scoped = 0;
            proc.read(pawn + off.pawnScoped, scoped);
            p.scoped = scoped != 0;
        }
        // 1.41.0: rescope, health shot boost and hostage chips.
        if (off.haveResumeZoom) {
            uint8_t resume = 0;
            if (proc.read(pawn + off.resumeZoom, resume)) p.resume_zoom = resume != 0;
        }
        if (off.haveHealthShotBoost && out.curtime > 0.0f) {
            float boost_end = 0.0f;
            if (proc.read(pawn + off.healthShotBoost, boost_end) && std::isfinite(boost_end)) {
                const float left = boost_end - out.curtime;
                if (left > 0.05f && left <= 20.0f) p.boost_remaining = left;
            }
        }
        if (off.haveGrabbingHostage) {
            uint8_t grabbing = 0;
            if (proc.read(pawn + off.grabbingHostage, grabbing)) {
                p.grabbing_hostage = grabbing != 0;
            }
        }
        // 1.42.0: burning, gun game immunity, bot tag and domination chips.
        if (off.haveMolotovDamage && out.curtime > 0.0f) {
            float burn = 0.0f;
            if (proc.read(pawn + off.molotovDamage, burn) && std::isfinite(burn) && burn > 0.0f) {
                const float age = out.curtime - burn;
                if (age >= -1.0f && age <= kBurnSeconds) p.burning = true;
            }
        }
        if (off.haveGunGameImmunity) {
            uint8_t immune = 0;
            if (proc.read(pawn + off.gunGameImmunity, immune)) p.gun_game_immunity = immune != 0;
        }
        if (off.haveSteamId) {
            uint64_t sid = 0;
            if (proc.read(controller + off.steamId, sid)) p.is_bot = sid == 0;
        }
        if (out.have_domination && p.index >= 0 && p.index < 64) {
            p.dominated = ((out.local_dominated >> p.index) & 1ull) != 0;
            p.dominating_me = ((out.local_dominating_me >> p.index) & 1ull) != 0;
        }
        // 1.43.0: duck, buy menu and bomb zone chips.
        if (off.havePawnFlags) {
            uint32_t flags = 0;
            if (proc.read(pawn + off.pawnFlags, flags)) p.ducking = (flags & 2u) != 0;
        }
        if (off.haveBuyMenuOpen) {
            uint8_t buy_open = 0;
            if (proc.read(pawn + off.buyMenuOpen, buy_open)) p.buying = buy_open != 0;
        }
        if (off.haveWhichBombZone) {
            int zone = 0;
            if (proc.read(pawn + off.whichBombZone, zone) && zone >= 0 && zone <= 2) {
                p.bomb_zone = zone;
            }
        }
        if (off.havePawnShots) {
            int shots = 0;
            if (proc.read(pawn + off.pawnShotsFired, shots)) {
                p.shots_fired = shots;  // kept raw: the delta is the firing state
            }
        }
        if (off.havePawnEyeAngles) {
            float angles[3]{};
            if (proc.read_raw(pawn + off.pawnEyeAngles, angles, sizeof(angles)) &&
                std::isfinite(angles[0]) && std::isfinite(angles[1])) {
                p.pitch = angles[0];
                p.yaw = angles[1];
                p.has_angles = true;
                if (!p.teammate) {
                    p.aiming_at_you = aiming_at(p.head, p.pitch, p.yaw, local_eye, kAimWarnRange);
                }
            }
        }

        read_player_name(proc, controller, off, p.name, sizeof(p.name));
        read_controller_clan_tag(proc, controller, off, p.clan_tag, sizeof(p.clan_tag));

        proc.read(controller + off.controllerPing, p.ping);
        if (off.haveControllerDefuser) {
            uint8_t kit = 0;
            if (proc.read(controller + off.controllerDefuser, kit)) p.has_kit = kit != 0;
        }
        if (p.has_kit) p.utility |= kUtilKit;
        if (off.haveControllerHelmet) {
            uint8_t helmet = 0;
            if (proc.read(controller + off.controllerHelmet, helmet)) p.has_helmet = helmet != 0;
        }
        uintptr_t money_services = 0;
        if (proc.read(controller + off.controllerMoneyServices, money_services) && money_services != 0) {
            proc.read(money_services + off.moneyAccount, p.money);
            if (off.haveMoneySpent) {
                int spent = -1;
                if (proc.read(money_services + off.moneySpent, spent) && spent >= 0 && spent <= 100000) {
                    p.spent = spent;
                }
            }
        }
        int kills = -1;
        int deaths = -1;
        int assists = -1;
        int damage = -1;
        int headshots = -1;
        int utility = -1;
        int flashes = -1;
        if (read_match_stats(proc, controller, off, kills, deaths, assists, damage, headshots,
                             utility, flashes)) {
            p.kills = kills;
            p.deaths = deaths;
            p.assists = assists;
            p.damage = damage;
            p.headshots = headshots;
            p.utility_damage = utility;
            p.enemies_flashed = flashes;
        }
        if (off.haveMvps) {
            int mvp = -1;
            if (proc.read(controller + off.mvps, mvp) && mvp >= 0 && mvp <= 999) p.mvps = mvp;
        }
        if (off.haveMvpReason) {
            int reason = -1;
            if (proc.read(controller + off.mvpReason, reason) && reason >= 0 && reason <= 20) {
                p.mvp_reason = reason;
            }
        }
        // 1.39.0: player rank for the table.
        if (off.haveRanking) {
            int rank = 0;
            if (proc.read(controller + off.ranking, rank) && rank >= 0 && rank <= 100000) {
                p.ranking = rank;
            }
        }
        if (off.haveRankType) {
            int8_t rank_type = 0;
            if (proc.read(controller + off.rankType, rank_type) && rank_type >= 0 &&
                rank_type <= 20) {
                p.rank_type = rank_type;
            }
        }
        if (off.haveEquipmentValue) {
            uint16_t eq = 0;
            if (proc.read(pawn + off.equipmentValue, eq) && eq <= 20000) {
                p.equipment_value = static_cast<int>(eq);
            }
        }

        uintptr_t weapons = 0;
        if (proc.read(pawn + off.pawnWeaponServices, weapons) && weapons != 0) {
            uint32_t active_handle = 0;
            if (proc.read(weapons + off.weaponActive, active_handle)) {
                const uintptr_t weapon = resolve_handle(proc, entity_list, off, active_handle);
                if (weapon != 0) {
                    const uintptr_t item = weapon + off.econAttributeManager + off.attributeItem;
                    proc.read(item + off.itemDefinitionIndex, p.weapon_id);
                    proc.read(weapon + off.weaponClip, p.clip);
                    if (off.haveWeaponReserve) {
                        int reserve = 0;
                        if (proc.read(weapon + off.weaponReserve, reserve) && reserve >= 0 &&
                            reserve <= 999) {
                            p.reserve_ammo = reserve;
                        }
                    }
                    if (p.weapon_id == kC4ItemIndex) {
                        p.has_c4 = true;
                        p.utility |= kUtilC4;
                        p.clip = -1;  // the C4 has no clip
                        if (off.haveC4Arming) {
                            uint8_t arming = 0;
                            if (proc.read(weapon + off.c4StartedArming, arming)) {
                                p.planting = arming != 0;
                            }
                        }
                        if (p.planting && off.haveC4ArmedTime && out.curtime > 0.0f) {
                            float armed = 0.0f;
                            if (proc.read(weapon + off.c4ArmedTime, armed) &&
                                std::isfinite(armed) && armed > 0.0f) {
                                const float left = armed - out.curtime;
                                if (left > 0.0f && left <= 10.0f) p.plant_remaining = left;
                            }
                        }
                    }
                    if (off.haveWeaponReload) {
                        uint8_t reloading = 0;
                        if (proc.read(weapon + off.weaponInReload, reloading)) {
                            p.reloading = reloading != 0;
                        }
                    }
                    if (off.haveWeaponStealthReload) {
                        uint8_t stealth = 0;
                        if (proc.read(weapon + off.weaponStealthReload, stealth)) {
                            p.stealth_reload = stealth != 0;
                            if (p.stealth_reload) p.reloading = true;
                        }
                    }
                    if (off.haveWeaponPinPulled && weapon_class(p.weapon_id) == WeaponClass::Grenade) {
                        uint8_t pin = 0;
                        if (proc.read(weapon + off.weaponPinPulled, pin)) {
                            p.pin_pulled = pin != 0;
                        }
                    }
                    const char* wn = weapon_name(p.weapon_id);
                    copy_text(wn, p.weapon, sizeof(p.weapon));
                }
            }
            if (off.haveWeaponList) {
                int32_t wcount = 0;
                uintptr_t wdata = 0;
                if (proc.read(weapons + off.weaponList, wcount) && wcount > 0 && wcount <= 32 &&
                    proc.read(weapons + off.weaponList + 8, wdata) && wdata != 0) {
                    uint32_t handles[32]{};
                    const int n = static_cast<int>(wcount);
                    if (proc.read_raw(wdata, handles, static_cast<size_t>(n) * sizeof(uint32_t))) {
                        for (int k = 0; k < n; ++k) {
                            const uintptr_t w = resolve_handle(proc, entity_list, off, handles[k]);
                            if (w == 0) continue;
                            uint16_t wid = 0;
                            if (!proc.read(w + off.econAttributeManager + off.attributeItem, wid)) {
                                continue;
                            }
                            switch (wid) {
                                case 43: p.utility |= kUtilFlash; break;
                                case 44: p.utility |= kUtilHe; break;
                                case 45: p.utility |= kUtilSmoke; break;
                                case 46:
                                case 48: p.utility |= kUtilMolotov; break;
                                case 47: p.utility |= kUtilDecoy; break;
                                case 49:
                                    p.utility |= kUtilC4;
                                    p.has_c4 = true;
                                    break;
                                default: break;
                            }
                        }
                    }
                }
            }
        }

        read_bones(proc, scene, off, p);

        if (out.player_count < kMaxPlayers) {
            out.players[out.player_count++] = p;
        }
    }

    // 1.36.0: the local player's death info, for the kill feed and the event log.
    if (!out.local_alive && off.haveRagdollOrigin && off.haveDeathTime && out.curtime > 0.0f) {
        Vec3 death_origin{};
        float death_time = 0.0f;
        if (proc.read(local_pawn + off.ragdollOrigin, death_origin) && sane_vec(death_origin) &&
            proc.read(local_pawn + off.deathTime, death_time) && std::isfinite(death_time) &&
            death_time > 0.0f) {
            const float age = out.curtime - death_time;
            if (age >= -1.0f && age <= kDeathMarkerSeconds) {
                DeadEsp d{};
                d.local = true;
                d.index = local_slot;
                d.origin = death_origin;
                d.death_time = death_time;
                if (off.haveKilledByHeadshot) {
                    uint8_t hs = 0;
                    if (proc.read(local_pawn + off.killedByHeadshot, hs)) d.headshot = hs != 0;
                }
                if (off.haveRagdollWeapon) {
                    char raw_weapon[64]{};
                    if (proc.read_raw(local_pawn + off.ragdollWeapon, raw_weapon,
                                      sizeof(raw_weapon) - 1)) {
                        raw_weapon[sizeof(raw_weapon) - 1] = '\0';
                        WeaponClass wcls = WeaponClass::None;
                        const char* wl = weapon_label_from_raw(raw_weapon, &wcls);
                        if (wl != nullptr) {
                            copy_text(wl, d.weapon, sizeof(d.weapon));
                            d.weapon_cls = wcls;
                        }
                    }
                }
                copy_text(out.local_name, d.name, sizeof(d.name));
                if (off.haveKillerIndex) {
                    int ki = 0;
                    if (proc.read(local_pawn + off.killerIndex, ki) && ki >= 0 && ki <= 0x7FFF) {
                        d.killer_index = ki;
                    }
                }
                out.local_dead = d;
                out.has_local_dead = true;
            }
        }
    }
    for (int i = 0; i < out.dead_count; ++i) {
        resolve_killer(proc, entity_list, off, out, controllers, pawns, teams, local_slot,
                       local_controller, local_pawn, out.dead[i]);
    }
    if (out.has_local_dead) {
        resolve_killer(proc, entity_list, off, out, controllers, pawns, teams, local_slot,
                       local_controller, local_pawn, out.local_dead);
    }

    uintptr_t c4 = 0;
    if (proc.read(client + off.dwPlantedC4, c4) && c4 != 0) {
        BombEsp b{};
        uint8_t ticking = 0;
        uint8_t defused = 0;
        uint8_t cannot_defuse = 0;
        proc.read(c4 + off.c4Ticking, ticking);
        if (off.haveC4Defused) proc.read(c4 + off.c4Defused, defused);
        if (off.haveC4CannotBeDefused) proc.read(c4 + off.c4CannotBeDefused, cannot_defuse);
        if (ticking != 0 || defused != 0) {
            uintptr_t scene = 0;
            if (proc.read(c4 + off.pawnSceneNode, scene) && scene != 0 &&
                proc.read(scene + off.sceneOrigin, b.origin) && sane_vec(b.origin)) {
                b.valid = true;
                b.ticking = ticking != 0;
                b.defused = defused != 0 && ticking == 0;
                b.cannot_be_defused = cannot_defuse != 0;
                proc.read(c4 + off.c4Site, b.site);
                proc.read(c4 + off.c4Blow, b.blow_time);
                uint8_t defusing = 0;
                proc.read(c4 + off.c4BeingDefused, defusing);
                b.being_defused = defusing != 0;
                proc.read(c4 + off.c4DefuseCountdown, b.defuse_countdown);
                if (off.haveC4TimerLength) {
                    float len = 0.0f;
                    if (proc.read(c4 + off.c4TimerLength, len) && std::isfinite(len) && len >= 5.0f &&
                        len <= 120.0f) {
                        b.timer_length = len;
                    }
                }
                if (off.haveC4DefuseLength) {
                    float len = 0.0f;
                    if (proc.read(c4 + off.c4DefuseLength, len) && std::isfinite(len) && len >= 1.0f &&
                        len <= 30.0f) {
                        b.defuse_length = len;
                    }
                }
                out.bomb = b;
            }
        }
    }

    read_match_rules(proc, client, off, out.curtime, out);

    if (cache) {
        const auto now = std::chrono::steady_clock::now();
        if (off.world_scan_ready()) {
            if (now >= cache->next_scan) {
                scan_world_entities(proc, entity_list, off, *cache);
                cache->next_scan = now + std::chrono::milliseconds(500);
            }
            read_world_entities(proc, entity_list, off, *cache, out, controllers, pawns, teams,
                                local_pawn);
        }
        if (off.haveEntityIdentity && off.haveEntityDesignerName) {
            if (now >= cache->next_special_scan) {
                scan_special_entities(proc, entity_list, off, *cache);
                cache->next_special_scan = now + std::chrono::milliseconds(2000);
            }
        }
        read_match_extra(proc, off, *cache, out);
    }

    out.in_game = true;
    return true;
}

}  // namespace wraith
