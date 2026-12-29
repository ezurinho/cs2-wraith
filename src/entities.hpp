#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "math.hpp"
#include "offsets.hpp"
#include "process.hpp"
#include "window_track.hpp"

namespace wraith {

constexpr int kMaxPlayers = 64;
constexpr int kBoneCount = 24;
constexpr int kMaxWorldEsp = 32;
constexpr int kMaxRescueZones = 4;  // 1.45.0: C_CSPlayerResource rescue zone slots
constexpr int kMaxSpectators = 8;
constexpr uint16_t kC4ItemIndex = 49;
// 1.30.0: equipment bits for the icon row under the box.
constexpr uint8_t kUtilHe = 1u << 0;
constexpr uint8_t kUtilFlash = 1u << 1;
constexpr uint8_t kUtilSmoke = 1u << 2;
constexpr uint8_t kUtilMolotov = 1u << 3;
constexpr uint8_t kUtilDecoy = 1u << 4;
constexpr uint8_t kUtilKit = 1u << 5;
constexpr uint8_t kUtilC4 = 1u << 6;
constexpr float kDeathMarkerSeconds = 10.0f;  // 1.15.0: how long a death marker stays
constexpr float kHurtSeconds = 2.0f;          // 1.38.0: HURT chip window after an injury
constexpr float kBurnSeconds = 0.75f;         // 1.42.0: BURNING chip window after fire damage
constexpr float kTaggedVelocity = 0.9f;       // 1.38.0: TAGGED chip below this speed modifier

// 1.40.0: CUtlString is an 8-byte pointer to the text (m_pString). Read the
// pointer first, then the string. Returns false when the pointer is null, the
// read fails or the text is empty. Falls back to smaller reads when the full
// size crosses into unreadable memory.
template <typename ReadRaw>
bool read_utf8_at(ReadRaw&& read_raw, uintptr_t object, char* out, size_t size) {
    if (size == 0) return false;
    out[0] = '\0';
    uintptr_t str = 0;
    if (!read_raw(object, &str, sizeof(str)) || str == 0) return false;
    for (size_t want = size; want >= 2; want /= 2) {
        if (read_raw(str, out, want)) {
            out[want - 1] = '\0';
            if (out[0] != '\0') return true;
            out[0] = '\0';
            return false;
        }
    }
    out[0] = '\0';
    return false;
}
// 1.41.0: world-space minimap bounds from C_CSGameRules::m_vMinimapMins / Maxs.
inline bool minimap_bounds_valid(float min_x, float min_y, float max_x, float max_y) {
    if (!std::isfinite(min_x) || !std::isfinite(min_y) || !std::isfinite(max_x) ||
        !std::isfinite(max_y)) {
        return false;
    }
    const float w = max_x - min_x;
    const float h = max_y - min_y;
    return w >= 100.0f && w <= 20000.0f && h >= 100.0f && h <= 20000.0f;
}
constexpr int kMaxFireCells = 16;             // 1.16.0: fire cells read from m_firePositions
constexpr float kSmokeRadius = 144.0f;        // 1.16.0: smoke sphere radius in game units

// 1.16.0: fire radius in game units. 0 = molotov, 1 = incendiary.
inline float fire_radius(int type) { return type == 1 ? 110.0f : 150.0f; }

// 1.45.0: hostage rescue zone center from the player manager int32[4] arrays.
// Unused slots are all zero; out-of-range values are ignored.
inline bool rescue_zone_valid(int32_t x, int32_t y, int32_t z, Vec3& out) {
    if (x == 0 && y == 0 && z == 0) return false;
    const Vec3 p{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
        std::fabs(p.x) > 100000.0f || std::fabs(p.y) > 100000.0f ||
        std::fabs(p.z) > 100000.0f) {
        return false;
    }
    out = p;
    return true;
}

// 1.12.0: weapon group for the small icons in the info pill and on dropped
// weapon markers.
enum class WeaponClass : uint8_t {
    None, Rifle, Sniper, SMG, Shotgun, MG, Pistol, Knife, C4, Taser, Grenade
};

struct PlayerEsp {
    int index = 0;
    bool teammate = false;
    bool spotted = false;
    bool defusing = false;
    bool flashed = false;   // 1.1.0: flash duration above 0
    float flash_remaining = 0.0f;  // 1.14.0: seconds of blind left (m_flFlashBangTime - curtime)
    bool walking = false;   // 1.14.0: m_bIsWalking (shift-walk)
    float emit_sound_time = 0.0f;  // 1.14.0: m_flEmitSoundTime, changes on each footstep
    bool scoped = false;    // 1.1.0: m_bIsScoped
    int shots_fired = -1;   // 1.1.0: -1 when the offsets do not carry it
    bool firing = false;    // 1.1.0: set by update_firing_state from the shots delta
    bool reloading = false; // 1.4.0: active weapon m_bInReload
    bool stealth_reload = false;  // 1.13.0: active weapon m_bIsInStealthReload (silent reload)
    bool pin_pulled = false;      // 1.13.0: held grenade m_bPinPulled
    bool has_kit = false;   // 1.6.0: controller m_bPawnHasDefuser
    bool has_helmet = false;  // 1.9.0: controller m_bPawnHasHelmet
    bool has_c4 = false;    // 1.6.0: holds the C4 (active weapon or inventory)
    bool planting = false;  // 1.6.0: C4 m_bStartedArming
    bool has_angles = false;  // 1.10.0: pawn m_angEyeAngles read ok
    bool aiming_at_you = false;  // 1.10.0: enemy eye angles point at the local player
    float pitch = 0.0f;     // 1.10.0: m_angEyeAngles.x
    float yaw = 0.0f;       // 1.10.0: m_angEyeAngles.y
    bool behind_smoke = false;      // 1.20.0: inside a smoke or behind one from you
    float refire_remaining = 0.0f;  // 1.20.0: seconds until the gun can shoot again
    float speed = 0.0f;             // 1.25.0: horizontal speed in u/s, set by the animator
    bool airborne = false;          // 1.28.0: m_bOnGroundLastTick is false
    float plant_remaining = 0.0f;   // 1.28.0: seconds left to finish planting
    char place[20]{};               // 1.28.0: m_szLastPlaceName map callout
    int reserve_ammo = 0;           // 1.29.0: m_pReserveAmmo[0] for the info pill
    uint8_t utility = 0;            // 1.30.0: kUtil* bits from the weapon inventory
    int kills = -1;                 // 1.31.0: match kills from action tracking
    int deaths = -1;                // 1.31.0: match deaths
    int assists = -1;               // 1.31.0: match assists
    int damage = -1;                // 1.34.0: match damage dealt for ADR
    int headshots = -1;             // 1.34.0: match headshot kills for HS%
    int equipment_value = -1;       // 1.36.0: m_unCurrentEquipmentValue, -1 unknown
    int mvps = -1;                  // 1.36.0: match MVPs from the controller
    int spent = -1;                 // 1.37.0: m_iCashSpentThisRound, -1 unknown
    int mvp_reason = -1;            // 1.37.0: m_eMvpReason, -1 unknown
    bool hurt = false;              // 1.38.0: m_flTimeOfLastInjury within the last 2 seconds
    bool tagged = false;            // 1.38.0: m_flVelocityModifier below 0.9 (slowed)
    int rank_type = 0;              // 1.39.0: m_iCompetitiveRankType (11 Premier, 12 Competitive)
    int ranking = 0;                // 1.39.0: m_iCompetitiveRanking (rating or rank)
    int utility_damage = -1;        // 1.39.0: match utility damage, -1 unknown
    int enemies_flashed = -1;       // 1.39.0: match enemies flashed, -1 unknown
    char clan_tag[16]{};            // 1.40.0: m_sSanitizedClanTag
    bool resume_zoom = false;       // 1.41.0: m_bResumeZoom
    float boost_remaining = 0.0f;   // 1.41.0: health shot boost seconds left
    bool grabbing_hostage = false;  // 1.41.0: m_bIsGrabbingHostage
    bool burning = false;           // 1.42.0: m_fMolotovDamageTime within the last 0.75s
    bool gun_game_immunity = false; // 1.42.0: m_bGunGameImmunity
    bool is_bot = false;            // 1.42.0: controller m_steamID is 0
    bool dominated = false;         // 1.42.0: the local player dominates this player
    bool dominating_me = false;     // 1.42.0: this player dominates the local player
    bool ducking = false;           // 1.43.0: m_fFlags FL_DUCKING
    bool buying = false;            // 1.43.0: m_bIsBuyMenuOpen
    int bomb_zone = 0;              // 1.43.0: m_nWhichBombZone: 0 none, 1 A, 2 B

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
// weapons. 1.43.0 adds hostages.
enum class WorldKind : uint8_t {
    Smoke, Flash, HE, Molotov, Decoy, Fire, DroppedC4, DefuseKit, Weapon, Hostage, RescueZone
};

struct WorldEsp {
    WorldKind kind = WorldKind::Smoke;
    uintptr_t id = 0;  // 1.22.0: entity address, used to follow a grenade trail
    Vec3 origin{};
    float detonate_time = 0.0f;  // projectile: game time when it pops
    int effect_tick = 0;         // smoke / fire tick begin
    float fire_lifetime = 0.0f;  // inferno seconds
    bool active_effect = false;  // smoke did effect / fire burning
    int fire_count = 0;
    Vec3 fire_pos[kMaxFireCells]{};  // 1.16.0: burning cell positions
    uint8_t fire_burning[kMaxFireCells]{};  // 1.17.0: 1 when the cell is burning
    int fire_cells = 0;              // 1.16.0: valid cells in fire_pos
    int fire_type = 0;               // 1.16.0: m_nInfernoType, 0 molotov, 1 incendiary
    char label[20]{};            // 1.11.0: dropped weapon short name
    WeaponClass cls = WeaponClass::None;  // 1.12.0: dropped weapon group
    int clip = -1;               // 1.30.0: dropped weapon clip ammo
    int reserve = 0;             // 1.30.0: dropped weapon reserve ammo
    Vec3 velocity{};             // 1.33.0: grenade velocity for landing prediction
    bool has_velocity = false;   // 1.33.0: velocity read ok
    int hostage_state = 0;       // 1.43.0: m_nHostageState: 0 idle, 1 grabbed, 2 carried, 3 rescued, 4 dead
    // 1.44.0: thrower name and team for grenade and fire markers.
    bool has_thrower = false;
    bool thrower_local = false;
    bool thrower_teammate = false;
    int thrower_team = 0;
    char thrower[48]{};
    // 1.45.0: hostage rescued flag and carrier for hostage markers.
    bool hostage_rescued = false;
    bool has_grabber = false;
    bool grabber_local = false;
    bool grabber_teammate = false;
    int grabber_team = 0;
    char grabber[48]{};
};

// 1.45.0: hostage rescue zone centers from C_CSPlayerResource. The game
// stores up to four rescue zones as int world coordinates.
struct RescueZones {
    int count = 0;
    Vec3 pos[kMaxRescueZones]{};
};

// 1.15.0: a dead player marker at the spot where they died.
struct DeadEsp {
    Vec3 origin{};
    float death_time = 0.0f;
    bool headshot = false;
    bool teammate = false;
    bool local = false;      // 1.36.0: the local player died
    int index = 0;  // 1.29.0: player slot for the event log
    int killer_index = 0;    // 1.36.0: raw m_nLastKillerIndex
    int killer_slot = -1;    // 1.36.0: killer player slot, -1 unknown
    bool killer_local = false;     // 1.36.0: the local player is the killer
    bool killer_teammate = false;  // 1.36.0: the killer is on the local team
    char name[48]{};
    char killer[48]{};       // 1.36.0: killer name, empty when unknown
    char weapon[20]{};  // 1.30.0: m_szRagdollDamageWeaponName mapped to a short name
    WeaponClass weapon_cls = WeaponClass::None;  // 1.36.0: weapon group for the kill feed icon
    float killer_distance = -1.0f;  // 1.38.0: meters from the death spot to the killer, -1 unknown
    int killer_health = -1;         // 1.38.0: killer health after the kill, -1 unknown
};

// 1.28.0: match state from the game rules, team managers and player manager.
struct MatchInfo {
    bool valid = false;
    bool freeze = false;
    bool warmup = false;
    int round_number = 0;
    int score_t = 0;
    int score_ct = 0;
    bool have_scores = false;
    int round_time = 0;
    float round_start = 0.0f;
    float freeze_time = 0.0f;
    // 1.34.0: round end banner and round history.
    int win_status = 0;        // m_iRoundWinStatus: 0 none, 1 draw, 2 T, 3 CT
    int win_reason = 0;        // m_eRoundWinReason
    int winner_team = 0;       // m_iRoundEndWinnerTeam: 2 T, 3 CT
    int end_reason = 0;        // m_eRoundEndReason
    bool have_round_end = false;
    int round_results[30]{};   // m_iMatchStats_RoundResults
    bool have_round_results = false;
    // 1.35.0: loss counter per team for the loss bonus (-1 unknown).
    int ct_losses = -1;
    int t_losses = -1;
    // 1.37.0: overtime index (0 regulation, 1+ overtime) and bomb dropped.
    int overtime = 0;
    bool bomb_dropped = false;
    bool have_bomb_dropped = false;
    // 1.38.0: game phase, pause and timeouts for the match status pill.
    int game_phase = 0;        // m_gamePhase: 5 = game over
    bool have_game_phase = false;
    bool paused = false;       // m_bMatchWaitingForResume
    bool tech_pause = false;   // m_bTechnicalTimeOut
    int timeout_team = 0;      // 2 T, 3 CT, 0 none
    float timeout_remaining = 0.0f;
    // 1.40.0: timeouts left and half scores from the team entities.
    bool have_timeouts_t = false;
    int timeouts_t = 0;
    bool have_timeouts_ct = false;
    int timeouts_ct = 0;
    bool have_half_scores = false;
    int first_half_t = 0;
    int first_half_ct = 0;
    int second_half_t = 0;
    int second_half_ct = 0;
    int overtime_t = 0;
    int overtime_ct = 0;
    // 1.41.0: world-space minimap bounds for the full-map radar.
    bool have_minimap = false;
    float minimap_min_x = 0.0f;
    float minimap_min_y = 0.0f;
    float minimap_max_x = 0.0f;
    float minimap_max_y = 0.0f;
    // 1.42.0: match start time for the match summary card.
    bool have_game_start = false;
    float game_start_time = 0.0f;   // m_flGameStartTime
    // 1.43.0: hostage count, rescue zone and warmup end.
    bool have_hostages = false;
    int hostages_remaining = 0;
    bool map_has_rescue_zone = false;
    bool have_warmup_end = false;
    float warmup_end = 0.0f;        // m_fWarmupPeriodEnd
};

// 1.38.0: the round number. m_totalRoundsPlayed counts completed rounds, so
// during the round end period it already includes the round that just ended;
// add one only while a round is running.
inline int match_round_number(int total_rounds, bool warmup, bool round_over) {
    if (warmup) return 0;
    if (round_over && total_rounds > 0) return total_rounds;
    return total_rounds + 1;
}

struct MapSites {
    bool have_a = false;
    bool have_b = false;
    Vec3 a{};
    Vec3 b{};
};

struct Snapshot {
    bool in_game = false;
    ViewMatrix view{};
    float curtime = 0.0f;
    Vec3 local_origin{};
    float local_yaw = 0.0f;  // 1.9.0: local pawn m_angEyeAngles.y for the radar
    bool has_local = false;
    bool local_alive = false;     // 1.28.0: local pawn life state is alive
    bool local_defusing = false;  // 1.6.0: local pawn m_bIsDefusing
    bool local_on_ground = true;  // 1.31.0: local pawn m_bOnGroundLastTick
    // 1.32.0: local player info for the player table card.
    bool local_has_info = false;
    char local_name[48]{};
    int local_health = 0;
    int local_armor = 0;
    int local_money = 0;
    int local_ping = 0;
    int local_kills = -1;
    int local_deaths = -1;
    int local_assists = -1;
    int local_damage = -1;    // 1.34.0: match damage dealt for ADR
    int local_headshots = -1; // 1.34.0: match headshot kills for HS%
    int local_mvps = -1;      // 1.36.0: match MVPs for the player table
    int local_mvp_reason = -1;  // 1.37.0: m_eMvpReason for the local player
    int local_rank_type = 0;        // 1.39.0: local player rank type
    int local_ranking = 0;          // 1.39.0: local player rating or rank
    int local_utility_damage = -1;  // 1.39.0: local match utility damage
    int local_enemies_flashed = -1; // 1.39.0: local match enemies flashed
    char local_clan_tag[16]{};      // 1.40.0: local player clan tag
    bool have_pred_rating = false;  // 1.41.0: predicted rating deltas
    int pred_win = 0;               // 1.41.0: m_iCompetitiveRankingPredicted_Win
    int pred_loss = 0;              // 1.41.0: m_iCompetitiveRankingPredicted_Loss
    int pred_tie = 0;               // 1.41.0: m_iCompetitiveRankingPredicted_Tie
    bool have_domination = false;   // 1.42.0: local controller domination masks
    uint64_t local_dominated = 0;   // 1.42.0: m_nPlayerDominated
    uint64_t local_dominating_me = 0;  // 1.42.0: m_nPlayerDominatingMe
    bool have_competitive_wins = false;  // 1.42.0: m_iCompetitiveWins read ok
    int local_competitive_wins = 0;      // 1.42.0: m_iCompetitiveWins
    float local_round_damage = -1.0f;  // 1.35.0: damage dealt this round
    int local_round_kills = -1;        // 1.35.0: kills this round
    int local_round_hs = -1;           // 1.35.0: headshot kills this round
    char local_weapon[28]{};
    int local_team = 0;
    MatchInfo match{};            // 1.28.0: round HUD state
    MapSites sites{};             // 1.28.0: bombsite centers for the radar
    RescueZones rescue{};         // 1.45.0: hostage rescue zone centers
    WindowRect window{};  // 1.4.0: CS2 client area in virtual screen pixels
    BombEsp bomb{};
    PlayerEsp players[kMaxPlayers]{};
    int player_count = 0;
    WorldEsp world[kMaxWorldEsp]{};
    int world_count = 0;
    // 1.10.0: dead players whose observer target is the local player.
    char spectators[kMaxSpectators][33]{};
    uint8_t spectator_mode[kMaxSpectators]{};  // 1.18.0: m_iObserverMode per spectator
    int spectator_count = 0;
    // 1.15.0: recent death spots.
    DeadEsp dead[kMaxPlayers]{};
    int dead_count = 0;
    // 1.36.0: the local player's death info for the kill feed and event log.
    DeadEsp local_dead{};
    bool has_local_dead = false;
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
        WeaponClass cls = WeaponClass::None;  // 1.12.0: dropped weapon group
    };
    Entry entries[kMaxWorldEsp]{};
    int count = 0;
    std::chrono::steady_clock::time_point next_scan{};
    // 1.28.0: special entities for the round HUD and radar sites.
    uintptr_t player_manager = 0;
    uintptr_t team_t = 0;
    uintptr_t team_ct = 0;
    std::chrono::steady_clock::time_point next_special_scan{};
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
    } else if (std::strcmp(name, "hostage_entity") == 0) {
        kind = WorldKind::Hostage;
    } else {
        return false;
    }
    return true;
}

// 1.11.0: dropped weapon designer name -> short label. nullptr when the
// entity is not a weapon we draw. 1.12.0 adds the weapon group for the icon.
struct DroppedWeapon {
    const char* designer;
    const char* label;
    WeaponClass cls;
};

inline const DroppedWeapon* find_dropped_weapon(const char* name) {
    static constexpr DroppedWeapon kWeapons[] = {
        {"weapon_ak47", "AK-47", WeaponClass::Rifle},
        {"weapon_m4a1", "M4A4", WeaponClass::Rifle},
        {"weapon_m4a1_silencer", "M4A1-S", WeaponClass::Rifle},
        {"weapon_aug", "AUG", WeaponClass::Rifle},
        {"weapon_sg556", "SG 553", WeaponClass::Rifle},
        {"weapon_famas", "FAMAS", WeaponClass::Rifle},
        {"weapon_galilar", "GALIL", WeaponClass::Rifle},
        {"weapon_awp", "AWP", WeaponClass::Sniper},
        {"weapon_ssg08", "SSG 08", WeaponClass::Sniper},
        {"weapon_g3sg1", "G3SG1", WeaponClass::Sniper},
        {"weapon_scar20", "SCAR-20", WeaponClass::Sniper},
        {"weapon_mp9", "MP9", WeaponClass::SMG},
        {"weapon_mp7", "MP7", WeaponClass::SMG},
        {"weapon_mp5sd", "MP5-SD", WeaponClass::SMG},
        {"weapon_ump45", "UMP-45", WeaponClass::SMG},
        {"weapon_p90", "P90", WeaponClass::SMG},
        {"weapon_bizon", "BIZON", WeaponClass::SMG},
        {"weapon_mac10", "MAC-10", WeaponClass::SMG},
        {"weapon_xm1014", "XM1014", WeaponClass::Shotgun},
        {"weapon_mag7", "MAG-7", WeaponClass::Shotgun},
        {"weapon_nova", "NOVA", WeaponClass::Shotgun},
        {"weapon_sawedoff", "SAWED-OFF", WeaponClass::Shotgun},
        {"weapon_m249", "M249", WeaponClass::MG},
        {"weapon_negev", "NEGEV", WeaponClass::MG},
        {"weapon_usp_silencer", "USP-S", WeaponClass::Pistol},
        {"weapon_glock", "GLOCK", WeaponClass::Pistol},
        {"weapon_hkp2000", "P2000", WeaponClass::Pistol},
        {"weapon_p250", "P250", WeaponClass::Pistol},
        {"weapon_fiveseven", "FIVE-SEVEN", WeaponClass::Pistol},
        {"weapon_tec9", "TEC-9", WeaponClass::Pistol},
        {"weapon_cz75a", "CZ75", WeaponClass::Pistol},
        {"weapon_revolver", "R8", WeaponClass::Pistol},
        {"weapon_elite", "DUALIES", WeaponClass::Pistol},
        {"weapon_taser", "ZEUS", WeaponClass::Taser},
        {"weapon_hegrenade", "HE", WeaponClass::Grenade},
        {"weapon_flashbang", "FLASH", WeaponClass::Grenade},
        {"weapon_smokegrenade", "SMOKE", WeaponClass::Grenade},
        {"weapon_molotov", "MOLOTOV", WeaponClass::Grenade},
        {"weapon_incgrenade", "INCENDIARY", WeaponClass::Grenade},
        {"weapon_decoy", "DECOY", WeaponClass::Grenade},
    };
    for (const auto& w : kWeapons) {
        if (std::strcmp(name, w.designer) == 0) return &w;
    }
    return nullptr;
}

inline const char* weapon_display_name(const char* name) {
    const DroppedWeapon* w = find_dropped_weapon(name);
    return w != nullptr ? w->label : nullptr;
}

inline WeaponClass weapon_display_class(const char* name) {
    const DroppedWeapon* w = find_dropped_weapon(name);
    return w != nullptr ? w->cls : WeaponClass::None;
}

// 1.30.0: the game may store "weapon_awp" or just "awp" in the ragdoll
// weapon name. Try both and return the short label.
inline const char* weapon_label_from_raw(const char* raw, WeaponClass* cls = nullptr) {
    if (cls != nullptr) *cls = WeaponClass::None;
    if (raw == nullptr || raw[0] == '\0') return nullptr;
    if (const DroppedWeapon* w = find_dropped_weapon(raw)) {
        if (cls != nullptr) *cls = w->cls;
        return w->label;
    }
    char prefixed[48]{};
    std::snprintf(prefixed, sizeof(prefixed), "weapon_%s", raw);
    if (const DroppedWeapon* w = find_dropped_weapon(prefixed)) {
        if (cls != nullptr) *cls = w->cls;
        return w->label;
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
// 1.12.0: knives, grenades and an empty slot get their own names instead of
// "KNIFE/OTHER".
inline const char* weapon_name(uint16_t id) {
    switch (id) {
        case 0: return "";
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
        case 42: return "KNIFE";
        case 43: return "FLASH";
        case 44: return "HE";
        case 45: return "SMOKE";
        case 46: return "MOLOTOV";
        case 47: return "DECOY";
        case 48: return "INCENDIARY";
        case 49: return "C4";
        case 59: return "KNIFE";
        case 60: return "M4A1-S";
        case 61: return "USP-S";
        case 63: return "CZ75";
        case 64: return "R8";
        default: return "OTHER";
    }
}

// 1.12.0: item definition index -> weapon group for the small icon.
inline WeaponClass weapon_class(uint16_t id) {
    switch (id) {
        case 7: case 8: case 10: case 13: case 16: case 39: case 60:
            return WeaponClass::Rifle;
        case 9: case 11: case 38: case 40:
            return WeaponClass::Sniper;
        case 17: case 19: case 23: case 24: case 26: case 33: case 34:
            return WeaponClass::SMG;
        case 25: case 27: case 29: case 35:
            return WeaponClass::Shotgun;
        case 14: case 28:
            return WeaponClass::MG;
        case 1: case 2: case 3: case 4: case 30: case 32: case 36: case 61: case 63: case 64:
            return WeaponClass::Pistol;
        case 31: return WeaponClass::Taser;
        case 42: case 59: return WeaponClass::Knife;
        case 49: return WeaponClass::C4;
        case 43: case 44: case 45: case 46: case 47: case 48:
            return WeaponClass::Grenade;
        default: return WeaponClass::None;
    }
}

// 1.13.0: max magazine size for the ammo bar. Values from the CS2 weapon
// data after the March 2026 reload update (magazine sizes did not change).
// 0 means no ammo bar (knife, C4, grenades, unknown).
inline int weapon_max_clip(uint16_t id) {
    switch (id) {
        case 7: case 8: case 16: case 39: return 30;    // AK-47, AUG, M4A4, SG 553
        case 10: return 25;                             // FAMAS
        case 13: return 35;                             // GALIL
        case 60: return 20;                             // M4A1-S
        case 9: return 5;                               // AWP
        case 40: return 10;                             // SSG 08
        case 11: case 38: return 20;                    // G3SG1, SCAR-20
        case 17: case 23: case 33: case 34: return 30;  // MAC-10, MP5-SD, MP7, MP9
        case 19: return 50;                             // P90
        case 24: return 25;                             // UMP-45
        case 26: return 64;                             // BIZON
        case 25: return 7;                              // XM1014
        case 27: return 5;                              // MAG-7
        case 29: return 7;                              // SAWED-OFF
        case 35: return 8;                              // NOVA
        case 14: return 100;                            // M249
        case 28: return 150;                            // NEGEV
        case 1: return 7;                               // DEAGLE
        case 2: return 30;                              // DUALIES
        case 3: return 20;                              // FIVE-SEVEN
        case 4: return 20;                              // GLOCK
        case 30: return 18;                             // TEC-9
        case 32: return 13;                             // P2000
        case 36: return 13;                             // P250
        case 61: return 12;                             // USP-S
        case 63: return 12;                             // CZ75
        case 64: return 8;                              // R8
        case 31: return 1;                              // ZEUS
        default: return 0;
    }
}

// 1.20.0: seconds until a gun can shoot again after a shot. Only the slow
// guns from the CS2 weapon data: AWP, SSG 08, Deagle, R8 and shotguns.
// 0 means no re-fire timer (fast guns and unknown items).
inline float refire_delay(uint16_t id) {
    switch (id) {
        case 9: return 1.455f;   // AWP
        case 40: return 1.25f;   // SSG 08
        case 1: return 0.225f;   // Desert Eagle
        case 64: return 0.5f;    // R8 Revolver
        case 35: return 0.88f;   // Nova
        case 25: return 0.35f;   // XM1014
        case 29: return 0.85f;   // Sawed-Off
        case 27: return 0.85f;   // MAG-7
        default: return 0.0f;
    }
}

}  // namespace wraith
