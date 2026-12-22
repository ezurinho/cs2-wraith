#pragma once

#include <cstdint>

#include "math.hpp"
#include "offsets.hpp"
#include "process.hpp"

namespace wraith {

constexpr int kMaxPlayers = 64;
constexpr int kBoneCount = 24;

struct PlayerEsp {
    int index = 0;
    bool teammate = false;
    bool spotted = false;
    bool defusing = false;
    bool flashed = false;   // 1.1.0: flash duration above 0
    bool scoped = false;    // 1.1.0: m_bIsScoped
    int shots_fired = -1;   // 1.1.0: -1 when the offsets do not carry it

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
    int site = 0;
    float blow_time = 0.0f;
    float defuse_countdown = 0.0f;
    Vec3 origin{};
};

struct Snapshot {
    bool in_game = false;
    ViewMatrix view{};
    float curtime = 0.0f;
    Vec3 local_origin{};
    bool has_local = false;
    int local_team = 0;
    BombEsp bomb{};
    PlayerEsp players[kMaxPlayers]{};
    int player_count = 0;
};

// One pass over the entity list. Returns false when the player is not in a
// match yet; `out` is cleared in that case so nothing stale is drawn.
bool read_frame(const Process& proc, uintptr_t client, const Offsets& off, Snapshot& out);

// Item definition index -> short weapon name ("AK-47", "AWP", ...).
const char* weapon_name(uint16_t def_index);

}  // namespace wraith
