#include "entities.hpp"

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

// Resolves a 32-bit entity handle through the entity-list chunks. Returns 0
// on any failed read or out-of-range index.
uintptr_t resolve_handle(const Process& proc, uintptr_t entity_list, const Offsets& off, uint32_t handle) {
    const uint32_t idx = handle & 0x7FFF;
    if (idx == 0 || idx == 0x7FFF) return 0;
    uintptr_t ptr = 0;
    if (!proc.read(entity_entry(entity_list, off, idx), ptr)) return 0;
    return ptr;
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

const char* weapon_name(uint16_t id) {
    switch (id) {
        case 1: return "DEAGLE";
        case 2: return "DUALIES";
        case 3: return "FIVE-SEVEN";
        case 4: return "GLOCK";
        case 7: return "AK-47";
        case 8: return "AUG";
        case 9: return "AWP";
        case 10: return "FAMAS";
        case 11: return "G3SG1";
        case 13: return "GALIL";
        case 14: return "M249";
        case 16: return "M4A4";
        case 17: return "MAC-10";
        case 19: return "P90";
        case 23: return "MP5-SD";
        case 24: return "UMP-45";
        case 25: return "XM1014";
        case 26: return "BIZON";
        case 27: return "MAG-7";
        case 28: return "NEGEV";
        case 29: return "SAWED-OFF";
        case 30: return "TEC-9";
        case 31: return "ZEUS";
        case 32: return "P2000";
        case 33: return "MP7";
        case 34: return "MP9";
        case 35: return "NOVA";
        case 36: return "P250";
        case 38: return "SCAR-20";
        case 39: return "SG 553";
        case 40: return "SSG 08";
        case 60: return "M4A1-S";
        case 61: return "USP-S";
        case 63: return "CZ75";
        case 64: return "R8";
        default: return "KNIFE/OTHER";
    }
}

bool read_frame(const Process& proc, uintptr_t client, const Offsets& off, Snapshot& out) {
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
    uintptr_t local_scene = 0;
    if (proc.read(local_pawn + off.pawnSceneNode, local_scene) && local_scene != 0) {
        proc.read(local_scene + off.sceneOrigin, out.local_origin);
    }

    for (int i = 0; i < kMaxPlayers; ++i) {
        const uintptr_t controller_addr = entity_entry(entity_list, off, static_cast<uint32_t>(i + 1));
        uintptr_t controller = 0;
        if (!proc.read(controller_addr, controller) || controller == 0) continue;
        if (controller == local_controller) continue;

        uint32_t pawn_handle = 0;
        if (!proc.read(controller + off.controllerPawn, pawn_handle)) continue;
        const uintptr_t pawn = resolve_handle(proc, entity_list, off, pawn_handle);
        if (pawn == 0) continue;

        PlayerEsp p{};
        p.index = i;

        int health = 0;
        uint8_t life_state = 1;
        int team = 0;
        if (!proc.read(pawn + off.pawnHealth, health)) continue;
        proc.read(pawn + off.pawnLifeState, life_state);
        proc.read(pawn + off.pawnTeam, team);
        if (life_state != 0 || health <= 0 || health > 1000) continue;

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
        }
        if (off.havePawnScoped) {
            uint8_t scoped = 0;
            proc.read(pawn + off.pawnScoped, scoped);
            p.scoped = scoped != 0;
        }
        if (off.havePawnShots) {
            int shots = 0;
            if (proc.read(pawn + off.pawnShotsFired, shots)) {
                p.shots_fired = shots;  // kept raw: the delta is the firing state
            }
        }

        char raw_name[33]{};
        proc.read_raw(controller + off.controllerSanitizedName, raw_name, 32);
        if (raw_name[0] == '\0') {
            proc.read_raw(controller + off.controllerName, raw_name, 32);
        }
        copy_text(raw_name, p.name, sizeof(p.name));

        proc.read(controller + off.controllerPing, p.ping);
        uintptr_t money_services = 0;
        if (proc.read(controller + off.controllerMoneyServices, money_services) && money_services != 0) {
            proc.read(money_services + off.moneyAccount, p.money);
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
                    if (off.haveWeaponReload) {
                        uint8_t reloading = 0;
                        if (proc.read(weapon + off.weaponInReload, reloading)) {
                            p.reloading = reloading != 0;
                        }
                    }
                    const char* wn = weapon_name(p.weapon_id);
                    copy_text(wn, p.weapon, sizeof(p.weapon));
                }
            }
        }

        read_bones(proc, scene, off, p);

        if (out.player_count < kMaxPlayers) {
            out.players[out.player_count++] = p;
        }
    }

    uintptr_t c4 = 0;
    if (proc.read(client + off.dwPlantedC4, c4) && c4 != 0) {
        BombEsp b{};
        uint8_t ticking = 0;
        uint8_t defused = 0;
        proc.read(c4 + off.c4Ticking, ticking);
        if (off.haveC4Defused) proc.read(c4 + off.c4Defused, defused);
        if (ticking != 0 || defused != 0) {
            uintptr_t scene = 0;
            if (proc.read(c4 + off.pawnSceneNode, scene) && scene != 0 &&
                proc.read(scene + off.sceneOrigin, b.origin) && sane_vec(b.origin)) {
                b.valid = true;
                b.ticking = ticking != 0;
                b.defused = defused != 0 && ticking == 0;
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

    out.in_game = true;
    return true;
}

}  // namespace wraith
