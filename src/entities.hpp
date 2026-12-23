#pragma once

#include <chrono>
#include <cstdint>
#include <cstring>

#include "math.hpp"
#include "offsets.hpp"
#include "process.hpp"
#include "window_track.hpp"

namespace wraith {

constexpr int kMaxPlayers = 64;
constexpr int kBoneCount = 24;
constexpr int kMaxWorldEsp = 32;
constexpr int kMaxSpectators = 8;
constexpr uint16_t kC4ItemIndex = 49;

struct PlayerEsp {
    int index = 0;
    bool teammate = false;
    bool spotted = false;
    bool defusing = false;
    bool flashed = false;   // 1.1.0: flash duration above 0
    bool scoped = false;    // 1.1.0: m_bIsScoped
    int shots_fired = -1;   // 1.1.0: -1 when the offsets do not carry it
    bool firing = false;    // 1.1.0: set by update_firing_state from the shots delta
    bool reloading = false; // 1.4.0: active weapon m_bInReload
    bool has_kit = false;   // 1.6.0: controller m_bPawnHasDefuser
    bool has_helmet = false;  // 1.9.0: controller m_bPawnHasHelmet
    bool has_c4 = false;    // 1.6.0: active weapon is the C4
    bool planting = false;  // 1.6.0: C4 m_bStartedArming
    bool has_angles = false;  // 1.10.0: pawn m_angEyeAngles read ok
    bool aiming_at_you = false;  // 1.10.0: enemy eye angles point at the local player
    float pitch = 0.0f;     // 1.10.0: m_angEyeAngles.x
    float yaw = 0.0f;       // 1.10.0: m_angEyeAngles.y

    bool has_bones = false;
    int health = 0;
    int armor = 0;
    int team = 0;
    int money = 0;
    int ping = 0;
    int clip = -1;
    uint16_t weapon_id = 0;
    char name[48]{};
    char weapon[28]{};
    Vec3 origin{};
    Vec3 head{};
    Vec3 bones[kBoneCount]{};
};

struct BombEsp {
    bool valid = false;
    bool ticking = false;
    bool being_defused = false;
    bool defused = false;         // 1.4.0: m_bBombDefused
    bool cannot_be_defused = false;  // 1.6.0: m_bCannotBeDefused
    int site = 0;
    float blow_time = 0.0f;
    float defuse_countdown = 0.0f;
    float timer_length = 40.0f;   // 1.4.0: m_flTimerLength (mp_c4timer)
    float defuse_length = 10.0f;  // 1.4.0: m_flDefuseLength (5 with kit, 10 without)
    Vec3 origin{};
};

// 1.8.0: world entities drawn on the map: grenades in the air, smoke, fire
// and the dropped C4. 1.9.0 adds the dropped defuse kit. 1.11.0 adds dropped
// weapons.
enum class WorldKind : uint8_t {
    Smoke, Flash, HE, Molotov, Decoy, Fire, DroppedC4, DefuseKit, Weapon
};

struct WorldEsp {
    WorldKind kind = WorldKind::Smoke;
    Vec3 origin{};
    float detonate_time = 0.0f;  // projectile: game time when it pops
    int effect_tick = 0;         // smoke / fire tick begin
    float fire_lifetime = 0.0f;  // inferno seconds
    bool active_effect = false;  // smoke did effect / fire burning
    int fire_count = 0;
    char label[20]{};            // 1.11.0: dropped weapon short name
};

struct Snapshot {
    bool in_game = false;
    ViewMatrix view{};
    float curtime = 0.0f;
    Vec3 local_origin{};
    float local_yaw = 0.0f;  // 1.9.0: local pawn m_angEyeAngles.y for the radar
    bool has_local = false;
    bool local_defusing = false;  // 1.6.0: local pawn m_bIsDefusing
    int local_team = 0;
    WindowRect window{};  // 1.4.0: CS2 client area in virtual screen pixels
    BombEsp bomb{};
    PlayerEsp players[kMaxPlayers]{};
    int player_count = 0;
    WorldEsp world[kMaxWorldEsp]{};
    int world_count = 0;
    // 1.10.0: dead players whose observer target is the local player.
    char spectators[kMaxSpectators][33]{};
    int spectator_count = 0;
};

// 1.8.0: the entity list is a chunk array. Slot `idx` lives in chunk
// `idx >> shift`. The chunk pointer sits in the array at entityListStart,
// and the entity pointer sits inside the chunk at entityStride * (idx & mask).
inline uintptr_t entity_chunk_slot(uintptr_t entity_list, const Offsets& off, uint32_t idx) {
    return entity_list + off.entityListStart +
           static_cast<uintptr_t>(off.entityChunkStride) * (idx >> off.entityChunkShift);
}

inline uintptr_t entity_in_chunk(uintptr_t chunk, const Offsets& off, uint32_t idx) {
    const uint32_t mask = (1u << off.entityChunkShift) - 1u;
    return chunk + static_cast<uintptr_t>(off.entityStride) * (idx & mask);
}

// 1.8.0: cached addresses of world entities. The reader scans the entity
// list every 500 ms and reads only these entities on each frame.
struct WorldCache {
    struct Entry {
        uintptr_t addr = 0;
        WorldKind kind = WorldKind::Smoke;
        char label[20]{};  // 1.11.0: dropped weapon short name
    };
    Entry entries[kMaxWorldEsp]{};
    int count = 0;
    std::chrono::steady_clock::time_point next_scan{};
};

// 1.8.0: designer name -> world entity kind. 1.9.0 adds item_defuser.
inline bool classify_world(const char* name, WorldKind& kind) {
    if (std::strcmp(name, "smokegrenade_projectile") == 0) {
        kind = WorldKind::Smoke;
    } else if (std::strcmp(name, "flashbang_projectile") == 0) {
        kind = WorldKind::Flash;
    } else if (std::strcmp(name, "hegrenade_projectile") == 0) {
        kind = WorldKind::HE;
    } else if (std::strcmp(name, "molotov_projectile") == 0) {
        kind = WorldKind::Molotov;
    } else if (std::strcmp(name, "decoy_projectile") == 0) {
        kind = WorldKind::Decoy;
    } else if (std::strcmp(name, "inferno") == 0) {
        kind = WorldKind::Fire;
    } else if (std::strcmp(name, "weapon_c4") == 0) {
        kind = WorldKind::DroppedC4;
    } else if (std::strcmp(name, "item_defuser") == 0) {
        kind = WorldKind::DefuseKit;
    } else {
        return false;
    }
    return true;
}

// 1.11.0: dropped weapon designer name -> short label. nullptr when the
// entity is not a weapon we draw.
inline const char* weapon_display_name(const char* name) {
    struct Entry {
        const char* designer;
        const char* label;
    };
    static constexpr Entry kWeapons[] = {
        {"weapon_ak47", "AK-47"},        {"weapon_m4a1", "M4A4"},
        {"weapon_m4a1_silencer", "M4A1-S"}, {"weapon_awp", "AWP"},
        {"weapon_ssg08", "SSG 08"},      {"weapon_aug", "AUG"},
        {"weapon_sg556", "SG 553"},      {"weapon_famas", "FAMAS"},
        {"weapon_galilar", "GALIL"},     {"weapon_g3sg1", "G3SG1"},
        {"weapon_scar20", "SCAR-20"},    {"weapon_mp9", "MP9"},
        {"weapon_mp7", "MP7"},           {"weapon_mp5sd", "MP5-SD"},
        {"weapon_ump45", "UMP-45"},      {"weapon_p90", "P90"},
        {"weapon_bizon", "BIZON"},       {"weapon_mac10", "MAC-10"},
        {"weapon_xm1014", "XM1014"},     {"weapon_mag7", "MAG-7"},
        {"weapon_nova", "NOVA"},         {"weapon_sawedoff", "SAWED-OFF"},
        {"weapon_m249", "M249"},         {"weapon_negev", "NEGEV"},
        {"weapon_usp_silencer", "USP-S"}, {"weapon_glock", "GLOCK"},
        {"weapon_hkp2000", "P2000"},     {"weapon_p250", "P250"},
        {"weapon_fiveseven", "FIVE-SEVEN"}, {"weapon_tec9", "TEC-9"},
        {"weapon_cz75a", "CZ75"},        {"weapon_revolver", "R8"},
        {"weapon_elite", "DUALIES"},     {"weapon_taser", "ZEUS"},
        {"weapon_hegrenade", "HE"},      {"weapon_flashbang", "FLASH"},
        {"weapon_smokegrenade", "SMOKE"}, {"weapon_molotov", "MOLOTOV"},
        {"weapon_incgrenade", "INCENDIARY"}, {"weapon_decoy", "DECOY"},
    };
    for (const auto& w : kWeapons) {
        if (std::strcmp(name, w.designer) == 0) return w.label;
    }
    return nullptr;
}

// One pass over the entity list. Returns false when the player is not in a
// match yet; `out` is cleared in that case so nothing stale is drawn.
// `cache` is optional: when set, world entities (grenades, fire, dropped C4)
// are scanned and read into `out.world`.
bool read_frame(const Process& proc, uintptr_t client, const Offsets& off, Snapshot& out,
                WorldCache* cache = nullptr);

// Item definition index -> short weapon name ("AK-47", "AWP", ...).
inline const char* weapon_name(uint16_t id) {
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
        case 49: return "C4";
        case 60: return "M4A1-S";
        case 61: return "USP-S";
        case 63: return "CZ75";
        case 64: return "R8";
        default: return "KNIFE/OTHER";
    }
}

}  // namespace wraith
