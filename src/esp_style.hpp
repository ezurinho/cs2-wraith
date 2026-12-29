#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

#include "config.hpp"
#include "entities.hpp"
#include "math.hpp"

namespace wraith {

// Pure layout, colors, text and animation state for the ESP overlay.
// No Windows or GDI+ types here, so the selftest can test every rule
// without a screen. esp_render.cpp turns these values into pixels.

struct EspRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

// 1.7.0: scale the overlay UI with the game view height. 1080p = 1.0,
// 4K = 2.0, small windowed views stop at 0.8.
inline float ui_scale(float height) {
    if (!(height > 0.0f)) return 1.0f;
    return std::clamp(height / 1080.0f, 0.8f, 2.0f);
}

// 1.8.0: Simple mode keeps the core ESP clean and hides the extra elements.
// Advanced mode shows everything as configured. The config file is not
// changed: the flags come back when the user switches to Advanced.
inline Config effective_config(const Config& cfg) {
    if (cfg.advanced_ui) return cfg;
    Config out = cfg;
    out.money = false;
    out.ping = false;
    out.armor_bar = false;
    out.ammo_bar = false;
    out.snapline = false;
    out.firing_dot = false;
    out.offscreen_arrows = false;
    out.grenades = false;
    out.radar = false;
    out.kits = false;
    out.look_lines = false;
    out.aim_warning = false;
    out.spectators = false;
    out.weapons = false;
    out.sound_esp = false;
    out.head_dot = false;          // 1.26.0
    out.velocity_vectors = false;  // 1.26.0
    out.sound_arrows = false;      // 1.26.0
    out.heard_list = false;        // 1.27.0
    out.arrow_info = false;        // 1.27.0
    out.round_hud = false;         // 1.28.0
    out.radar_sites = false;       // 1.28.0
    out.callout = false;           // 1.28.0
    out.radar_fov = false;         // 1.29.0
    out.event_log = false;         // 1.29.0
    out.reserve_ammo = false;      // 1.29.0
    out.equipment = false;         // 1.30.0
    out.dropped_ammo = false;      // 1.30.0
    out.radar_enemy_fov = false;   // 1.30.0
    out.clutch_esp = false;        // 1.31.0
    out.player_stats = false;      // 1.31.0
    out.player_table = false;      // 1.32.0
    out.nade_predict = false;      // 1.33.0
    out.last_seen = false;         // 1.33.0
    out.round_end = false;         // 1.34.0
    out.round_history = false;     // 1.34.0
    out.table_stats = false;       // 1.34.0
    out.team_utility = false;      // 1.35.0
    out.round_damage = false;      // 1.35.0
    out.kill_feed = false;         // 1.36.0
    out.show_fps = false;          // 1.38.0
    out.table_rank = false;        // 1.39.0
    out.match_summary = false;     // 1.40.0
    out.radar_map = false;         // 1.41.0
    out.hostages = false;          // 1.43.0
    out.nade_thrower = false;      // 1.44.0
    out.rescue_zones = false;      // 1.45.0
    out.death_markers = false;
    out.area_effects = false;
    out.trails = false;
    out.nade_warning = false;
    out.radar_square = false;
    out.focus_target = false;
    out.distance_fade = false;
    out.crosshair_fade = false;
    out.far_dot = false;
    out.damage_numbers = false;
    out.projectile_trails = false;
    out.enemy_economy = false;
    out.bullet_tracers = false;
    out.movement_hud = false;
    out.player_speed = false;
    out.radar_height = false;
    out.hitmarker = false;
    // 1.43.0: Simple mode is just the box, health, name, weapon and distance.
    out.skeleton = false;
    out.status_flags = false;
    out.bomb_marker = false;
    return out;
}

// Move current toward target for a time step. tau is the time to cover
// about 63% of the gap. No jumps, no overshoot.
inline float exp_approach(float current, float target, float dt, float tau) {
    if (dt <= 0.0f || tau <= 0.0f) return current;
    const float k = 1.0f - std::exp(-dt / tau);
    return current + (target - current) * k;
}

// 1.20.0: fade far players down to 40% between half and full max distance.
inline constexpr float kFadeMinAlpha = 0.4f;

inline float distance_fade_alpha(float dist, float max_dist) {
    if (!(max_dist > 0.0f)) return 1.0f;
    const float start = max_dist * 0.5f;
    if (!(dist > start)) return 1.0f;
    if (dist >= max_dist) return kFadeMinAlpha;
    const float t = (dist - start) / (max_dist - start);
    return 1.0f + (kFadeMinAlpha - 1.0f) * t;
}

// 1.21.0: fade a player's ESP near the crosshair so it does not cover your aim.
inline constexpr float kCrosshairFadeRadius = 90.0f;
inline constexpr float kCrosshairMinAlpha = 0.22f;

inline float crosshair_fade_alpha(float dist, float radius = kCrosshairFadeRadius) {
    if (!(radius > 0.0f)) return 1.0f;
    if (!(dist < radius)) return 1.0f;
    if (!(dist > 0.0f)) return kCrosshairMinAlpha;
    const float t = dist / radius;
    return kCrosshairMinAlpha + (1.0f - kCrosshairMinAlpha) * t;
}

// 1.21.0: very small boxes draw as a dot and the name.
inline constexpr float kFarDotHeight = 24.0f;

// 1.22.0: floating damage numbers when an enemy loses health. The number
// holds for a moment, then fades out while it floats up.
inline constexpr float kDamagePopupSeconds = 0.9f;
inline constexpr float kDamagePopupRise = 16.0f;

inline float damage_popup_alpha(float age) {
    if (!(age >= 0.0f) || age >= kDamagePopupSeconds) return 0.0f;
    const float hold = kDamagePopupSeconds * 0.35f;
    if (age <= hold) return 1.0f;
    return 1.0f - (age - hold) / (kDamagePopupSeconds - hold);
}

inline float damage_popup_rise(float age) {
    if (!(age > 0.0f)) return 0.0f;
    const float t = std::min(age / kDamagePopupSeconds, 1.0f);
    return kDamagePopupRise * (1.0f - (1.0f - t) * (1.0f - t));
}

inline std::wstring damage_popup_label(int amount) {
    if (amount <= 0) return L"";
    return L"-" + std::to_wstring(amount);
}

// 1.23.0: bigger hits get a hotter color. Small hits stay pale gold.
inline Rgba damage_popup_color(int amount) {
    if (amount >= 75) return Rgba{255, 74, 74, 255};
    if (amount >= 50) return Rgba{255, 120, 80, 255};
    if (amount >= 25) return Rgba{255, 166, 96, 255};
    return Rgba{255, 214, 150, 255};
}

// 1.24.0: bullet tracer: a fading streak from the shooter along the aim
// direction when the shots counter rises.
inline constexpr float kTracerSeconds = 0.18f;
inline constexpr float kTracerLength = 900.0f;

inline float tracer_alpha(float age) {
    if (!(age >= 0.0f) || age >= kTracerSeconds) return 0.0f;
    return 1.0f - age / kTracerSeconds;
}

// 1.25.0: crosshair hitmarker when an enemy loses health. It snaps in fast
// and fades out over a short time. A kill uses red instead of white.
inline constexpr float kHitmarkerSeconds = 0.35f;
inline constexpr float kHitmarkerSnap = 0.08f;

inline float hitmarker_alpha(float age) {
    if (!(age >= 0.0f) || age >= kHitmarkerSeconds) return 0.0f;
    const float t = age / kHitmarkerSeconds;
    return 1.0f - t * t;
}

inline float hitmarker_spread(float age) {
    if (!(age > 0.0f)) return 1.35f;
    const float t = clamp01(age / kHitmarkerSnap);
    return 1.35f - 0.35f * t;
}

inline Rgba hitmarker_color(bool kill) {
    return kill ? Rgba{255, 90, 90, 255} : Rgba{255, 255, 255, 255};
}

// 1.26.0: sound events. Footsteps are blue, scopes amber and reloads green.
// 1.27.0: gunfire is orange. One pulse lasts 0.7 s.
inline constexpr int kSoundStep = 0;
inline constexpr int kSoundScope = 1;
inline constexpr int kSoundReload = 2;
inline constexpr int kSoundShot = 3;
inline constexpr float kSoundPulseSeconds = 0.7f;

inline Rgba sound_color(int kind) {
    if (kind == kSoundScope) return Rgba{255, 205, 74, 255};
    if (kind == kSoundReload) return Rgba{120, 235, 160, 255};
    if (kind == kSoundShot) return Rgba{255, 150, 96, 255};
    return Rgba{150, 220, 255, 255};
}

inline float sound_arrow_alpha(float pulse) {
    if (!(pulse > 0.0f) || !std::isfinite(pulse)) return 0.0f;
    return clamp01(pulse * 2.0f);
}

// 1.27.0: heard list. The card keeps the last 4 seconds of enemy sounds.
inline constexpr float kHeardListSeconds = 4.0f;
inline constexpr float kHeardListFade = 0.5f;
inline constexpr int kHeardListMaxRows = 5;

inline std::wstring heard_kind_label(int kind) {
    if (kind == kSoundScope) return L"SCOPE";
    if (kind == kSoundReload) return L"RELOAD";
    if (kind == kSoundShot) return L"SHOT";
    return L"STEP";
}

inline std::wstring heard_time_text(float age) {
    if (!(age > 0.0f) || !std::isfinite(age)) age = 0.0f;
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"%.1fs", static_cast<double>(age));
    return buf;
}

inline std::wstring heard_distance_text(float meters) {
    if (!(meters > 0.0f) || !std::isfinite(meters)) meters = 0.0f;
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"%.0fm", static_cast<double>(meters));
    return buf;
}

inline float heard_row_alpha(float age) {
    if (!(age >= 0.0f) || age >= kHeardListSeconds) return 0.0f;
    return clamp01((kHeardListSeconds - age) / kHeardListFade);
}

// 1.27.0: legit mode shows an enemy only when the game spotted them or
// they made a sound in the last pulse. Teammates are not filtered.
inline bool legit_known(const PlayerEsp& p, float sound_pulse, bool legit_mode) {
    if (!legit_mode || p.teammate) return true;
    return p.spotted || sound_pulse > 0.01f;
}

// 1.26.0: head dot position. Use the center of the two head bones when they
// are there, else the eye point from the game.
inline Vec3 head_point(const PlayerEsp& p) {
    if (p.has_bones) {
        const Vec3 a = p.bones[6];
        const Vec3 b = p.bones[7];
        if (std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z) &&
            std::isfinite(b.x) && std::isfinite(b.y) && std::isfinite(b.z) &&
            distance_3d(a, b) > 0.01f) {
            return Vec3{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
        }
    }
    return p.head;
}

// 1.25.0: movement speed from position changes. The tracker uses a short
// 0.10 s window so the 64 Hz game updates do not spike the numbers.
inline constexpr int kSpeedHistory = 16;
inline constexpr float kSpeedWindow = 0.10f;
inline constexpr float kMaxSpeedSample = 2000.0f;

inline float horizontal_speed(const Vec3& from, const Vec3& to, float dt) {
    if (!(dt > 0.0f)) return 0.0f;
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    if (!std::isfinite(dx) || !std::isfinite(dy)) return 0.0f;
    const float v = std::sqrt(dx * dx + dy * dy) / dt;
    if (!std::isfinite(v) || v > kMaxSpeedSample) return 0.0f;
    return std::max(0.0f, v);
}

struct SpeedTracker {
    Vec3 pos[kSpeedHistory]{};
    float time[kSpeedHistory]{};
    int count = 0;
    float raw = 0.0f;
    float dir_x = 0.0f;  // 1.26.0: unit direction of the last move
    float dir_y = 0.0f;

    void reset() { *this = SpeedTracker{}; }

    float push(const Vec3& p, float t) {
        if (!std::isfinite(t)) return raw;
        if (count > 0) {
            const float last_t = time[count - 1];
            if (std::fabs(t - last_t) < 0.0005f) {
                pos[count - 1] = p;
                return raw;
            }
            if (t < last_t || t - last_t > 1.0f) reset();
        }
        if (count == kSpeedHistory) {
            for (int i = 1; i < kSpeedHistory; ++i) {
                pos[i - 1] = pos[i];
                time[i - 1] = time[i];
            }
            count = kSpeedHistory - 1;
        }
        pos[count] = p;
        time[count] = t;
        ++count;
        raw = 0.0f;
        if (count < 2) return raw;
        const float newest_t = time[count - 1];
        int ref = -1;
        for (int i = 0; i < count - 1; ++i) {
            if (newest_t - time[i] >= kSpeedWindow) ref = i;
        }
        if (ref < 0) {
            ref = 0;
            if (newest_t - time[0] < 0.016f) return raw;
        }
        const float dt = newest_t - time[ref];
        const float dx = pos[count - 1].x - pos[ref].x;
        const float dy = pos[count - 1].y - pos[ref].y;
        if (!std::isfinite(dx) || !std::isfinite(dy)) return raw;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist > kMaxSpeedSample * dt) {
            reset();
            pos[0] = p;
            time[0] = t;
            count = 1;
            return raw;
        }
        if (dist > 0.01f) {
            dir_x = dx / dist;
            dir_y = dy / dist;
        }
        raw = horizontal_speed(pos[ref], pos[count - 1], dt);
        return raw;
    }
};

// 1.26.0: velocity vector length in game units. Short below 30 u/s, longer
// as the player runs faster, capped so it never covers the screen.
inline constexpr float kVelocityMinSpeed = 30.0f;
inline constexpr float kVelocityLength = 100.0f;
inline constexpr float kVelocitySpeedRef = 250.0f;

inline float velocity_len(float speed) {
    if (!(speed >= kVelocityMinSpeed) || !std::isfinite(speed)) return 0.0f;
    return kVelocityLength * std::clamp(speed / kVelocitySpeedRef, 0.45f, 1.45f);
}

// 1.25.0: movement HUD speed graph: 3 seconds at 20 samples per second.
inline constexpr int kSpeedSamples = 60;
inline constexpr float kSpeedSampleInterval = 0.05f;
inline constexpr float kSpeedGraphSeconds = kSpeedSamples * kSpeedSampleInterval;
inline constexpr float kSpeedGraphMinTop = 350.0f;

inline std::wstring speed_digits(float speed) {
    if (!(speed > 0.0f) || !std::isfinite(speed)) speed = 0.0f;
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"%.0f", static_cast<double>(speed));
    return buf;
}

inline std::wstring speed_text(float speed) {
    if (!(speed > 0.0f) || !std::isfinite(speed)) speed = 0.0f;
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%.0f u/s", static_cast<double>(speed));
    return buf;
}

inline float speed_graph_top(const float* samples, int count) {
    float peak = 0.0f;
    for (int i = 0; i < count; ++i) {
        if (std::isfinite(samples[i]) && samples[i] > peak) peak = samples[i];
    }
    const float wanted = std::max(kSpeedGraphMinTop, peak * 1.10f);
    return std::ceil(wanted / 50.0f) * 50.0f;
}

// 1.31.0: jump stats for the movement HUD. Take-off speed and air gain stay
// for 3 seconds after landing. Green for gain, red for loss.
inline constexpr float kJumpHoldSeconds = 3.0f;

inline bool jump_stats_show(bool airborne, float hold) {
    return airborne || hold > 0.0f;
}

inline std::wstring jump_takeoff_text(float speed) {
    if (!(speed > 0.0f) || !std::isfinite(speed)) speed = 0.0f;
    return L"TAKEOFF " + speed_digits(speed);
}

inline std::wstring jump_gain_text(float gain) {
    if (!std::isfinite(gain)) gain = 0.0f;
    const int g = static_cast<int>(gain >= 0.0f ? gain + 0.5f : gain - 0.5f);
    if (g > 0) return L"+" + std::to_wstring(g);
    return std::to_wstring(g);
}

inline Rgba jump_gain_color(float gain) {
    if (gain > 0.5f) return Rgba{86, 224, 122, 255};
    if (gain < -0.5f) return Rgba{255, 90, 90, 255};
    return Rgba{170, 180, 196, 255};
}

// 1.22.0: projectile trails. A grenade in the air leaves a short fading line.
inline constexpr int kMaxWorldTrails = 12;
inline constexpr int kMaxWorldTrailPoints = 8;
inline constexpr float kWorldTrailInterval = 0.06f;
inline constexpr float kWorldTrailMinMove = 8.0f;
inline constexpr float kWorldTrailHoldSeconds = 0.5f;

inline bool world_trail_kind(WorldKind kind, bool active_effect) {
    switch (kind) {
        case WorldKind::Flash:
        case WorldKind::HE:
        case WorldKind::Molotov:
        case WorldKind::Decoy: return true;
        case WorldKind::Smoke: return !active_effect;
        default: return false;
    }
}

struct WorldTrail {
    uintptr_t id = 0;
    WorldKind kind = WorldKind::HE;
    Vec3 pts[kMaxWorldTrailPoints]{};
    int count = 0;
    float timer = 0.0f;
    float hold = 0.0f;
    bool seen = false;
};

inline Rgba blend_color(const Rgba& a, const Rgba& b, float t) {
    t = clamp01(t);
    auto mix = [t](uint8_t x, uint8_t y) {
        return static_cast<uint8_t>(std::lround(x + (static_cast<float>(y) - x) * t));
    };
    return Rgba{mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

inline Rgba with_alpha(const Rgba& c, float mul) {
    const float a = clamp01((static_cast<float>(c.a) / 255.0f) * clamp01(mul));
    return Rgba{c.r, c.g, c.b, static_cast<uint8_t>(std::lround(a * 255.0f))};
}

inline Rgba lighten(const Rgba& c, float t) {
    return blend_color(c, Rgba{255, 255, 255, c.a}, t);
}

inline Rgba darken(const Rgba& c, float t) {
    return blend_color(c, Rgba{0, 0, 0, c.a}, t);
}

inline Rgba health_color(int health) {
    if (health > 60) return Rgba{86, 224, 122, 255};
    if (health > 30) return Rgba{255, 205, 74, 255};
    return Rgba{255, 74, 74, 255};
}

// 1.13.0: ammo bar fill and color. Red when the magazine is 20% or less.
inline float ammo_frac(int clip, int max_clip) {
    if (max_clip <= 0) return 0.0f;
    return clamp01(static_cast<float>(clip) / static_cast<float>(max_clip));
}

inline Rgba ammo_color(int clip, int max_clip) {
    if (max_clip > 0 && clip * 5 <= max_clip) return Rgba{255, 74, 74, 255};
    return Rgba{236, 226, 200, 255};
}

inline std::wstring widen_ascii(const std::string& s) {
    std::wstring out;
    out.reserve(s.size());
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        out.push_back(u < 128 ? static_cast<wchar_t>(u) : L'?');
    }
    return out;
}

struct BoxGeometry {
    bool visible = false;
    float left = 0.0f;
    float top = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float feet_x = 0.0f;
    float feet_y = 0.0f;
};

// Screen box from the projected feet and eye points. The eye is below
// the top of the head, so lift the top by 10% of the eye-to-feet span.
inline BoxGeometry compute_box(const Vec2& feet, const Vec2& eye, float W, float H) {
    BoxGeometry b{};
    const float eye_to_feet = feet.y - eye.y;
    if (!(eye_to_feet > 4.0f) || eye_to_feet > H * 2.0f) return b;
    const float top = eye.y - eye_to_feet * 0.10f;
    const float bottom = feet.y;
    const float height = bottom - top;
    const float width = std::clamp(height * 0.42f, 8.0f, 220.0f);
    const float left = (eye.x + feet.x) * 0.5f - width * 0.5f;
    if (left > W + width || left + width < 0.0f || top > H + height || bottom < -height) return b;
    b.visible = true;
    b.left = left;
    b.top = top;
    b.width = width;
    b.height = height;
    b.feet_x = feet.x;
    b.feet_y = feet.y;
    return b;
}

// Fill a vertical bar from the bottom up.
inline EspRect bar_fill_rect(const EspRect& track, float frac) {
    frac = clamp01(frac);
    const float h = track.h * frac;
    return EspRect{track.x, track.y + track.h - h, track.w, h};
}

// 1.14.0: FLASH chip label. Shows the blind time left when the game gives it.
inline std::wstring flash_chip_label(float remaining) {
    if (!(remaining > 0.05f)) return L"FLASH";
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"FLASH %.1fs", remaining);
    return buf;
}

// 1.20.0: REFIRE chip label. Shows the seconds until the gun can shoot again.
inline std::wstring refire_chip_label(float remaining) {
    if (!(remaining > 0.05f)) return L"REFIRE";
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"REFIRE %.1fs", remaining);
    return buf;
}

// 1.28.0: PLANTING chip label. Shows the seconds left to finish the plant.
inline std::wstring plant_chip_label(float remaining) {
    if (!(remaining > 0.05f)) return L"PLANTING";
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"PLANTING %.1fs", remaining);
    return buf;
}

// 1.41.0: BOOST chip label. Shows the seconds left on the health shot boost.
inline std::wstring boost_chip_label(float remaining) {
    if (!(remaining > 0.05f)) return L"BOOST";
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"BOOST %.1fs", remaining);
    return buf;
}

// 1.28.0: progress ring for the plant chip. CS2 plant time is 3.2 seconds.
inline float plant_ring_progress(float remaining) {
    if (!(remaining > 0.0f)) return -1.0f;
    return clamp01(1.0f - remaining / 3.2f);
}

// 1.28.0: map callout chip label. Uppercase and cut long names.
inline std::wstring callout_chip_label(const char* place) {
    if (place == nullptr || place[0] == '\0') return L"";
    std::wstring out = widen_ascii(place);
    for (wchar_t& ch : out) {
        if (ch >= L'a' && ch <= L'z') ch = static_cast<wchar_t>(ch - L'a' + L'A');
    }
    if (out.size() > 14) out = out.substr(0, 13) + L"\u2026";
    return out;
}

// 1.15.0: edge arrow label: player name and distance. Long names are cut.
// 1.24.0: an enemy whose crosshair is on you gets the AIMING tag.
// 1.27.0: optional health and weapon for the arrow info option.
inline std::wstring edge_arrow_label(const char* name, float dist, bool aiming = false,
                                     int health = -1, const char* weapon = nullptr) {
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"%.0fm", dist);
    std::wstring out;
    if (name != nullptr && name[0] != '\0') {
        std::wstring wname = widen_ascii(name);
        if (wname.size() > 14) wname = wname.substr(0, 13) + L"\u2026";
        out = wname + L" ";
    }
    out += buf;
    if (health >= 0) out += L" " + std::to_wstring(health) + L"hp";
    if (weapon != nullptr && weapon[0] != '\0') out += L" " + widen_ascii(weapon);
    if (aiming) out += L" AIMING";
    return out;
}

// 1.43.0: room for every status chip.
inline constexpr int kMaxChips = 32;

struct ChipDef {
    std::wstring label;
    Rgba color;
    int slot = 0;  // 0 flash, 1 scoped, 2 defusing, 3 reload/silent, 4 C4/planting, 5 kit, 6 aiming, 7 pin, 8 walk, 9 low hp, 10 smoke, 11 refire, 12 no armor, 13 callout, 14 air, 15 hurt, 16 tagged, 17 rescope, 18 boost, 19 hostage, 20 burning, 21 immune, 22 dom, 23 dom'd, 24 duck, 25 buying, 26 zone
    int icon = 0;  // 0 flash, 1 scoped, 2 defusing, 3 reload, 4 C4, 5 planting, 6 kit, 7 aiming, 8 pin, 9 walk, 10 heart, 11 cloud, 12 bullet, 13 shield slash, 14 map pin, 15 up arrow, 16 drop, 17 weight, 18 rescope, 19 bolt, 20 person, 21 flame, 22 shield check, 23 star, 24 skull, 25 duck, 26 cart, 27 zone pin
};

// 1.19.0: a player at or under this health gets the LOW chip.
inline constexpr int kLowHealth = 25;

inline int player_chips(const PlayerEsp& p, bool enabled, ChipDef out[kMaxChips],
                        bool aim_enabled = true, bool callout_enabled = false) {
    if (!enabled) return 0;
    int n = 0;
    if (p.flashed) out[n++] = ChipDef{flash_chip_label(p.flash_remaining), Rgba{255, 190, 74, 255}, 0, 0};
    if (p.scoped) out[n++] = ChipDef{L"SCOPED", Rgba{111, 211, 255, 255}, 1, 1};
    if (p.resume_zoom) out[n++] = ChipDef{L"RESCOPE", Rgba{140, 220, 255, 255}, 17, 18};
    if (p.defusing) out[n++] = ChipDef{L"DEFUSING", Rgba{255, 107, 94, 255}, 2, 2};
    if (p.stealth_reload) {
        out[n++] = ChipDef{L"SILENT", Rgba{120, 230, 180, 255}, 3, 3};
    } else if (p.reloading) {
        out[n++] = ChipDef{L"RELOAD", Rgba{186, 170, 255, 255}, 3, 3};
    }
    if (p.planting) {
        out[n++] = ChipDef{plant_chip_label(p.plant_remaining), Rgba{255, 90, 90, 255}, 4, 5};
    } else if (p.has_c4) {
        out[n++] = ChipDef{L"C4", Rgba{255, 150, 70, 255}, 4, 4};
    }
    if (p.grabbing_hostage) out[n++] = ChipDef{L"HOSTAGE", Rgba{255, 205, 74, 255}, 19, 20};
    if (p.has_kit) out[n++] = ChipDef{L"KIT", Rgba{86, 224, 200, 255}, 5, 6};
    if (p.aiming_at_you && aim_enabled) out[n++] = ChipDef{L"AIMING", Rgba{255, 90, 90, 255}, 6, 7};
    if (p.pin_pulled) out[n++] = ChipDef{L"PIN", Rgba{255, 170, 90, 255}, 7, 8};
    if (p.walking) out[n++] = ChipDef{L"WALK", Rgba{170, 220, 120, 255}, 8, 9};
    if (p.tagged) out[n++] = ChipDef{L"TAGGED", Rgba{255, 196, 110, 255}, 16, 17};
    if (p.health > 0 && p.health <= kLowHealth) {
        out[n++] = ChipDef{L"LOW", Rgba{255, 90, 90, 255}, 9, 10};
    }
    if (p.hurt) out[n++] = ChipDef{L"HURT", Rgba{255, 107, 94, 255}, 15, 16};
    if (p.burning) out[n++] = ChipDef{L"BURNING", Rgba{255, 120, 60, 255}, 20, 21};
    if (p.boost_remaining > 0.05f) {
        out[n++] = ChipDef{boost_chip_label(p.boost_remaining), Rgba{120, 230, 140, 255}, 18, 19};
    }
    if (p.gun_game_immunity) out[n++] = ChipDef{L"IMMUNE", Rgba{150, 220, 255, 255}, 21, 22};
    if (p.behind_smoke) out[n++] = ChipDef{L"SMOKE", Rgba{196, 210, 228, 255}, 10, 11};
    if (p.refire_remaining > 0.05f) {
        out[n++] = ChipDef{refire_chip_label(p.refire_remaining), Rgba{255, 196, 110, 255}, 11, 12};
    }
    if (p.armor <= 0 && p.health > 0) {
        out[n++] = ChipDef{L"NO ARMOR", Rgba{169, 199, 232, 255}, 12, 13};
    }
    if (callout_enabled && p.place[0] != '\0') {
        out[n++] = ChipDef{callout_chip_label(p.place), Rgba{150, 190, 230, 255}, 13, 14};
    }
    if (p.airborne) {
        out[n++] = ChipDef{L"AIR", Rgba{111, 211, 255, 255}, 14, 15};
    }
    if (p.dominated) out[n++] = ChipDef{L"DOM", Rgba{255, 205, 74, 255}, 22, 23};
    if (p.dominating_me) out[n++] = ChipDef{L"DOM'D", Rgba{255, 107, 94, 255}, 23, 24};
    if (p.ducking) out[n++] = ChipDef{L"DUCK", Rgba{150, 190, 230, 255}, 24, 25};
    if (p.buying) out[n++] = ChipDef{L"BUYING", Rgba{120, 230, 180, 255}, 25, 26};
    if (p.bomb_zone == 1) {
        out[n++] = ChipDef{L"ZONE A", Rgba{255, 205, 74, 255}, 26, 27};
    } else if (p.bomb_zone == 2) {
        out[n++] = ChipDef{L"ZONE B", Rgba{111, 211, 255, 255}, 26, 27};
    }
    return n;
}

enum class InfoRole { Primary, Accent, Muted };

struct InfoSegment {
    std::wstring text;
    InfoRole role = InfoRole::Primary;
    WeaponClass icon = WeaponClass::None;  // 1.12.0: icon drawn before the text
};

// 1.30.0: equipment icon row under the box.
enum class EquipKind : uint8_t { He, Flash, Smoke, Molotov, Decoy, Kit, C4 };

inline int equipment_list(uint8_t mask, EquipKind out[7]) {
    int n = 0;
    if (mask & kUtilHe) out[n++] = EquipKind::He;
    if (mask & kUtilFlash) out[n++] = EquipKind::Flash;
    if (mask & kUtilSmoke) out[n++] = EquipKind::Smoke;
    if (mask & kUtilMolotov) out[n++] = EquipKind::Molotov;
    if (mask & kUtilDecoy) out[n++] = EquipKind::Decoy;
    if (mask & kUtilKit) out[n++] = EquipKind::Kit;
    if (mask & kUtilC4) out[n++] = EquipKind::C4;
    return n;
}

inline Rgba equipment_color(EquipKind kind) {
    switch (kind) {
        case EquipKind::He: return Rgba{255, 140, 80, 255};
        case EquipKind::Flash: return Rgba{255, 220, 120, 255};
        case EquipKind::Smoke: return Rgba{196, 208, 224, 255};
        case EquipKind::Molotov: return Rgba{255, 150, 70, 255};
        case EquipKind::Decoy: return Rgba{186, 170, 255, 255};
        case EquipKind::Kit: return Rgba{86, 224, 200, 255};
        case EquipKind::C4: return Rgba{255, 120, 90, 255};
    }
    return Rgba{255, 255, 255, 255};
}

// 1.35.0: world icon for an equipment kind.
inline WorldKind equip_world_kind(EquipKind kind) {
    switch (kind) {
        case EquipKind::He: return WorldKind::HE;
        case EquipKind::Flash: return WorldKind::Flash;
        case EquipKind::Smoke: return WorldKind::Smoke;
        case EquipKind::Molotov: return WorldKind::Molotov;
        case EquipKind::Decoy: return WorldKind::Decoy;
        case EquipKind::Kit: return WorldKind::DefuseKit;
        case EquipKind::C4: return WorldKind::DroppedC4;
    }
    return WorldKind::HE;
}

inline std::wstring player_stats_text(int kills, int deaths, int assists) {
    if (kills < 0 || deaths < 0 || assists < 0) return L"";
    return L"K " + std::to_wstring(kills) + L" D " + std::to_wstring(deaths) + L" A " +
           std::to_wstring(assists);
}

// 1.32.0: compact player table card. One row per player in the match, sorted
// by team (T then CT), kills, deaths and name. The local player row is marked.
struct PlayerTableRow {
    bool local = false;
    bool teammate = false;
    int team = 0;
    char name[48]{};
    int kills = -1;
    int deaths = -1;
    int assists = -1;
    int money = 0;
    int health = 0;
    int armor = 0;
    char weapon[28]{};
    int damage = -1;     // 1.34.0: match damage dealt for ADR
    int headshots = -1;  // 1.34.0: match headshot kills for HS%
    int rounds = 0;      // 1.34.0: rounds played for ADR
    int mvps = -1;       // 1.36.0: match MVPs
    int rank_type = 0;       // 1.39.0: m_iCompetitiveRankType
    int ranking = 0;         // 1.39.0: m_iCompetitiveRanking
    int utility_damage = -1; // 1.39.0: match utility damage
    int enemies_flashed = -1;  // 1.39.0: match enemies flashed
    char clan_tag[16]{};       // 1.40.0: m_sSanitizedClanTag
    bool is_bot = false;       // 1.42.0: controller m_steamID is 0
};

inline std::vector<PlayerTableRow> player_table_rows(const Snapshot& snap) {
    std::vector<PlayerTableRow> rows;
    const int rounds =
        snap.match.valid && !snap.match.warmup ? std::max(1, snap.match.round_number) : 0;
    if (snap.has_local && snap.local_has_info) {
        PlayerTableRow r{};
        r.local = true;
        r.team = snap.local_team;
        r.teammate = true;
        std::snprintf(r.name, sizeof(r.name), "%s",
                      snap.local_name[0] != '\0' ? snap.local_name : "YOU");
        r.kills = snap.local_kills;
        r.deaths = snap.local_deaths;
        r.assists = snap.local_assists;
        r.money = snap.local_money;
        r.health = snap.local_health;
        r.armor = snap.local_armor;
        std::snprintf(r.weapon, sizeof(r.weapon), "%s", snap.local_weapon);
        r.damage = snap.local_damage;
        r.headshots = snap.local_headshots;
        r.rounds = rounds;
        r.mvps = snap.local_mvps;
        r.rank_type = snap.local_rank_type;
        r.ranking = snap.local_ranking;
        r.utility_damage = snap.local_utility_damage;
        r.enemies_flashed = snap.local_enemies_flashed;
        std::snprintf(r.clan_tag, sizeof(r.clan_tag), "%s", snap.local_clan_tag);
        rows.push_back(r);
    }
    for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
        const PlayerEsp& p = snap.players[i];
        PlayerTableRow r{};
        r.team = p.team;
        r.teammate = p.teammate;
        std::snprintf(r.name, sizeof(r.name), "%s", p.name);
        r.kills = p.kills;
        r.deaths = p.deaths;
        r.assists = p.assists;
        r.money = p.money;
        r.health = p.health;
        r.armor = p.armor;
        std::snprintf(r.weapon, sizeof(r.weapon), "%s", p.weapon);
        r.damage = p.damage;
        r.headshots = p.headshots;
        r.rounds = rounds;
        r.mvps = p.mvps;
        r.rank_type = p.rank_type;
        r.ranking = p.ranking;
        r.utility_damage = p.utility_damage;
        r.enemies_flashed = p.enemies_flashed;
        std::snprintf(r.clan_tag, sizeof(r.clan_tag), "%s", p.clan_tag);
        r.is_bot = p.is_bot;
        rows.push_back(r);
    }
    auto team_rank = [](int team) { return team == 2 ? 0 : (team == 3 ? 1 : 2); };
    std::sort(rows.begin(), rows.end(), [&](const PlayerTableRow& a, const PlayerTableRow& b) {
        const int ta = team_rank(a.team);
        const int tb = team_rank(b.team);
        if (ta != tb) return ta < tb;
        if (a.kills != b.kills) return a.kills > b.kills;
        if (a.deaths != b.deaths) return a.deaths < b.deaths;
        const int cmp = std::strcmp(a.name, b.name);
        if (cmp != 0) return cmp < 0;
        return a.local && !b.local;
    });
    return rows;
}

inline int player_table_team_count(const std::vector<PlayerTableRow>& rows) {
    int teams = 0;
    int last = -1;
    for (const PlayerTableRow& r : rows) {
        if (r.team != last) {
            ++teams;
            last = r.team;
        }
    }
    return teams;
}

inline float player_table_height(int row_count, int team_count) {
    if (row_count <= 0) return 0.0f;
    return 8.0f + 14.0f + 14.0f + static_cast<float>(row_count + team_count) * 16.0f + 8.0f;
}

inline float player_table_bottom(const Snapshot& snap, bool enabled) {
    if (!enabled) return 52.0f;
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    if (rows.empty()) return 52.0f;
    return 52.0f + player_table_height(static_cast<int>(rows.size()), player_table_team_count(rows)) +
           8.0f;
}

inline int player_table_alive(const std::vector<PlayerTableRow>& rows, int team) {
    int n = 0;
    for (const PlayerTableRow& r : rows) {
        if (r.team == team && r.health > 0) ++n;
    }
    return n;
}

inline std::wstring player_table_kda_text(int kills, int deaths, int assists) {
    if (kills < 0 || deaths < 0 || assists < 0) return L"-";
    return std::to_wstring(kills) + L"/" + std::to_wstring(deaths) + L"/" +
           std::to_wstring(assists);
}

// 1.36.0: MVP column in the player table.
inline std::wstring player_table_mvp_text(int mvps) {
    if (mvps < 0) return L"-";
    return std::to_wstring(std::min(mvps, 999));
}

// 1.39.0: stats adds UTIL and FLASH columns; rank adds the RANK column.
inline float player_table_width(bool stats, bool rank = false) {
    const float base = stats ? 580.0f : 416.0f;
    return base + (rank ? 50.0f : 0.0f);
}

inline std::wstring player_table_health_text(int health, int armor) {
    if (health <= 0) return L"DEAD";
    return std::to_wstring(health) + L"/" + std::to_wstring(std::max(0, armor));
}

inline std::wstring player_table_team_label(int team) {
    if (team == 2) return L"T";
    if (team == 3) return L"CT";
    return L"?";
}

inline Rgba player_table_team_color(int team) {
    if (team == 2) return Rgba{255, 180, 90, 255};
    if (team == 3) return Rgba{111, 211, 255, 255};
    return Rgba{170, 180, 196, 255};
}

inline std::wstring player_table_weapon_text(const char* weapon) {
    if (weapon == nullptr || weapon[0] == '\0') return L"-";
    return widen_ascii(weapon);
}

// 1.34.0: ADR (damage per round) and HS% (headshot kills / kills) for the table.
inline std::wstring player_table_adr_text(int damage, int rounds) {
    if (damage < 0 || rounds <= 0) return L"-";
    const int adr = (damage + rounds / 2) / rounds;
    return std::to_wstring(std::clamp(adr, 0, 999));
}

inline std::wstring player_table_hs_text(int kills, int headshots) {
    if (kills <= 0 || headshots < 0) return L"-";
    const int pct = (headshots * 100 + kills / 2) / kills;
    return std::to_wstring(std::clamp(pct, 0, 100)) + L"%";
}

// 1.39.0: rank column. Premier (11) shows the rating, Competitive (12)
// shows the rank number, anything else shows a dash.
inline std::wstring player_table_rank_text(int rank_type, int ranking) {
    if (rank_type == 11 && ranking > 0 && ranking <= 100000) return std::to_wstring(ranking);
    if (rank_type == 12 && ranking >= 1 && ranking <= 18) return std::to_wstring(ranking);
    return L"-";
}

inline Rgba player_table_rank_color(int rank_type) {
    if (rank_type == 11) return Rgba{255, 205, 74, 255};
    if (rank_type == 12) return Rgba{111, 211, 255, 255};
    return Rgba{170, 180, 196, 255};
}

// 1.39.0: match utility damage and enemies flashed columns.
inline std::wstring player_table_util_text(int utility) {
    if (utility < 0) return L"-";
    return std::to_wstring(std::clamp(utility, 0, 9999));
}

inline std::wstring player_table_flash_text(int flashes) {
    if (flashes < 0) return L"-";
    return std::to_wstring(std::clamp(flashes, 0, 999));
}

// 1.40.0: clan tag prefix for the player table name column.
inline std::wstring player_table_clan_text(const char* tag) {
    if (tag == nullptr || tag[0] == '\0') return L"";
    std::string s;
    for (const char* p = tag; *p != '\0' && s.size() < 8; ++p) {
        const unsigned char u = static_cast<unsigned char>(*p);
        if (u < 32 || u > 126) continue;
        s.push_back(static_cast<char>(u));
    }
    if (s.empty()) return L"";
    return L"[" + widen_ascii(s) + L"] ";
}

inline std::vector<InfoSegment> info_segments(const PlayerEsp& p, const Config& cfg, float dist) {
    std::vector<InfoSegment> out;
    if (cfg.weapon && p.weapon[0] != '\0') {
        InfoSegment seg{widen_ascii(p.weapon), InfoRole::Primary};
        if (cfg.weapon_icons) seg.icon = weapon_class(p.weapon_id);
        out.push_back(seg);
        const WeaponClass wc = weapon_class(p.weapon_id);
        const bool has_clip = wc != WeaponClass::Grenade && wc != WeaponClass::Knife &&
                              wc != WeaponClass::C4;
        if (p.clip >= 0 && has_clip) {
            if (cfg.reserve_ammo && p.reserve_ammo > 0) {
                out.push_back({std::to_wstring(p.clip) + L"/" + std::to_wstring(p.reserve_ammo),
                               InfoRole::Accent});
            } else {
                out.push_back({std::to_wstring(p.clip), InfoRole::Accent});
            }
        }
    }
    if (cfg.distance) {
        wchar_t buf[32]{};
        std::swprintf(buf, 32, L"%.0fm", dist);
        out.push_back({buf, InfoRole::Muted});
    }
    if (cfg.player_speed) {
        out.push_back({speed_text(p.speed), InfoRole::Accent});
    }
    if (cfg.money) {
        wchar_t buf[32]{};
        std::swprintf(buf, 32, L"$%d", p.money);
        out.push_back({buf, InfoRole::Muted});
    }
    if (cfg.ping) {
        wchar_t buf[32]{};
        std::swprintf(buf, 32, L"%dms", p.ping);
        out.push_back({buf, InfoRole::Muted});
    }
    if (cfg.player_stats) {
        const std::wstring stats = player_stats_text(p.kills, p.deaths, p.assists);
        if (!stats.empty()) out.push_back({stats, InfoRole::Accent});
    }
    return out;
}

inline float bomb_remaining(const BombEsp& b, float curtime) {
    return std::max(0.0f, b.blow_time - curtime);
}

inline float defuse_remaining(const BombEsp& b, float curtime) {
    return std::max(0.0f, b.defuse_countdown - curtime);
}

// 1.4.0: total fuse and defuse lengths from the game, with safe defaults.
inline float bomb_timer_length(const BombEsp& b) {
    return (b.timer_length >= 5.0f && b.timer_length <= 120.0f) ? b.timer_length : 40.0f;
}

inline float bomb_defuse_length(const BombEsp& b) {
    return (b.defuse_length >= 1.0f && b.defuse_length <= 30.0f) ? b.defuse_length : 10.0f;
}

// 5 s defuse = defuse kit, 10 s = no kit.
inline bool bomb_has_kit(const BombEsp& b) { return bomb_defuse_length(b) <= 5.5f; }

// 1.6.0: will the defuse finish before the bomb blows?
// InTime: defuse_countdown <= blow_time. TooLate: the bomb blows first.
// Unknown: not defusing, or the game times are missing.
enum class DefuseOutcome { Unknown, InTime, TooLate };

inline DefuseOutcome bomb_defuse_outcome(const BombEsp& b) {
    if (!b.being_defused || b.defused) return DefuseOutcome::Unknown;
    if (!(b.defuse_countdown > 0.0f) || !(b.blow_time > 0.0f)) return DefuseOutcome::Unknown;
    return b.defuse_countdown <= b.blow_time ? DefuseOutcome::InTime : DefuseOutcome::TooLate;
}

// Part of the fuse or defuse time that is left (0..1). A defuse that will
// not finish in time shows the bomb fuse instead.
inline float bomb_progress(const BombEsp& b, float curtime) {
    if (b.defused) return 1.0f;
    if (b.being_defused && bomb_defuse_outcome(b) != DefuseOutcome::TooLate) {
        return clamp01(defuse_remaining(b, curtime) / bomb_defuse_length(b));
    }
    return clamp01(bomb_remaining(b, curtime) / bomb_timer_length(b));
}

// 1.22.0: elapsed defuse part (0..1) for the ring around the DEFUSING chip
// icon. -1 when nobody is defusing the bomb.
inline float defuse_ring_progress(const BombEsp& b, float curtime) {
    if (!b.valid || !b.being_defused || b.defused) return -1.0f;
    if (!(bomb_defuse_length(b) > 0.0f)) return -1.0f;
    return clamp01(1.0f - defuse_remaining(b, curtime) / bomb_defuse_length(b));
}

inline std::wstring bomb_title(const BombEsp& b) {
    if (b.defused) return L"DEFUSED";
    if (b.being_defused) {
        switch (bomb_defuse_outcome(b)) {
            case DefuseOutcome::InTime: return L"DEFUSE OK";
            case DefuseOutcome::TooLate: return L"TOO LATE";
            default: return L"DEFUSING";
        }
    }
    return b.site == 1 ? L"C4 \u00B7 SITE B" : L"C4 \u00B7 SITE A";
}

// Seconds shown on the card: defuse time while it can finish, else bomb time.
inline float bomb_time_left(const BombEsp& b, float curtime) {
    if (b.defused) return 0.0f;
    if (b.being_defused && bomb_defuse_outcome(b) != DefuseOutcome::TooLate) {
        return defuse_remaining(b, curtime);
    }
    return bomb_remaining(b, curtime);
}

inline std::wstring bomb_time_text(const BombEsp& b, float curtime) {
    if (b.defused) return L"0.0s";
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%.1fs", bomb_time_left(b, curtime));
    return buf;
}

// 1.33.0: distance from you to the planted C4, e.g. "18m".
inline std::wstring bomb_distance_text(float units) {
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"%.0fm", std::max(0.0f, units_to_meters(units)));
    return buf;
}

// 1.23.0: edge arrow text for the planted C4.
inline std::wstring bomb_arrow_label(const BombEsp& b, float curtime) {
    if (b.defused) return L"C4";
    return L"C4 " + bomb_time_text(b, curtime);
}

inline bool bomb_urgent(const BombEsp& b, float curtime) {
    if (b.defused) return false;
    if (b.being_defused) return true;
    return bomb_remaining(b, curtime) <= 5.0f;
}

// 1.6.0: small tag next to the bomb card title.
struct BombTag {
    bool show = false;
    std::wstring text;
    Rgba color{255, 255, 255, 255};
};

inline BombTag bomb_tag(const BombEsp& b) {
    if (b.defused) return {};
    if (b.cannot_be_defused) return BombTag{true, L"NO DEFUSE", Rgba{255, 90, 90, 255}};
    if (b.being_defused) {
        if (bomb_has_kit(b)) return BombTag{true, L"KIT", Rgba{111, 211, 255, 255}};
        return BombTag{true, L"NO KIT", Rgba{255, 190, 74, 255}};
    }
    return {};
}

// 1.6.0: name of the player defusing the bomb, from the current snapshot.
// "you" when the local player is the one defusing.
inline const char* find_defuser_name(const Snapshot& snap) {
    for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
        const PlayerEsp& p = snap.players[i];
        if (p.defusing && p.name[0] != '\0') return p.name;
    }
    return snap.local_defusing ? "you" : "";
}

// How long the DEFUSED card stays before it fades out.
inline constexpr float kBombDefusedHold = 2.5f;

// 1.24.0: pulsing alpha for an alert edge arrow: a dangerous grenade about
// to pop or an off-screen enemy whose crosshair is on you.
inline constexpr float kArrowPulseSpeed = 8.0f;

inline float arrow_pulse_alpha(float time, bool animate) {
    if (!animate) return 1.0f;
    return 0.72f + 0.28f * (0.5f + 0.5f * std::sin(time * kArrowPulseSpeed));
}

// 1.24.0: keep an arrow label pill inside the game view.
inline EspRect clamp_rect_to_view(const EspRect& box, float W, float H, float margin = 4.0f) {
    EspRect out = box;
    const float m = std::max(0.0f, margin);
    if (W > out.w + m * 2.0f) out.x = std::clamp(out.x, m, W - m - out.w);
    if (H > out.h + m * 2.0f) out.y = std::clamp(out.y, m, H - m - out.h);
    return out;
}

// 1.8.0: edge arrow for a point outside the view. show is false when the
// point is on screen. angle is in radians: 0 = right, +pi/2 = down.
struct ArrowPos {
    bool show = false;
    float x = 0.0f;
    float y = 0.0f;
    float angle = 0.0f;
};

inline ArrowPos offscreen_arrow(const ViewMatrix& view, float W, float H, const Vec3& p,
                                float margin) {
    ArrowPos out{};
    if (!(W > 0.0f) || !(H > 0.0f)) return out;
    const float cx = view.m[0] * p.x + view.m[1] * p.y + view.m[2] * p.z + view.m[3];
    const float cy = view.m[4] * p.x + view.m[5] * p.y + view.m[6] * p.z + view.m[7];
    const float cw = view.m[12] * p.x + view.m[13] * p.y + view.m[14] * p.z + view.m[15];
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cw)) return out;
    if (std::fabs(cx) < 1e-6f && std::fabs(cy) < 1e-6f && std::fabs(cw) < 1e-6f) return out;
    float dx = 0.0f;
    float dy = 0.0f;
    if (cw > 0.01f) {
        const float nx = cx / cw;
        const float ny = cy / cw;
        const float sx = (W * 0.5f) * (1.0f + nx);
        const float sy = (H * 0.5f) * (1.0f - ny);
        if (sx >= 0.0f && sx <= W && sy >= 0.0f && sy <= H) return out;
        dx = nx;
        dy = -ny;
    } else {
        dx = cx;
        dy = -cy;
    }
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f) {
        dx = 0.0f;
        dy = 1.0f;
    } else {
        dx /= len;
        dy /= len;
    }
    const float hx = std::max(1.0f, W * 0.5f - margin);
    const float hy = std::max(1.0f, H * 0.5f - margin);
    float t = 1e9f;
    if (std::fabs(dx) > 1e-4f) t = std::min(t, hx / std::fabs(dx));
    if (std::fabs(dy) > 1e-4f) t = std::min(t, hy / std::fabs(dy));
    if (!(t < 1e8f)) return out;
    out.show = true;
    out.x = W * 0.5f + dx * t;
    out.y = H * 0.5f + dy * t;
    out.angle = std::atan2(dy, dx);
    return out;
}

// 1.24.0: center of the edge arrow label, behind the arrow base with a small
// gap so a long label never covers the arrow head.
inline Vec2 edge_arrow_label_center(const ArrowPos& ap, float pill_w, float pill_h) {
    const float s = 11.0f;
    const float ca = std::cos(ap.angle);
    const float sa = std::sin(ap.angle);
    const float back =
        s * 0.62f + 6.0f + std::fabs(ca) * pill_w * 0.5f + std::fabs(sa) * pill_h * 0.5f;
    return Vec2{ap.x - ca * back, ap.y - sa * back};
}

// 1.43.0: hostage state label and color. 0 idle, 1 grabbed, 2 carried,
// 3 rescued, 4 dead.
inline const wchar_t* hostage_state_label(int state) {
    switch (state) {
        case 1: return L"GRABBED";
        case 2: return L"CARRIED";
        case 3: return L"RESCUED";
        case 4: return L"DEAD";
        default: return L"HOSTAGE";
    }
}

inline Rgba hostage_state_color(int state) {
    switch (state) {
        case 1:
        case 2: return Rgba{255, 120, 90, 255};
        case 3: return Rgba{86, 224, 122, 255};
        case 4: return Rgba{150, 160, 176, 255};
        default: return Rgba{255, 205, 74, 255};
    }
}

// 1.8.0: world entity labels, colors and timers.
inline const wchar_t* world_label(WorldKind kind) {
    switch (kind) {
        case WorldKind::Smoke: return L"SMOKE";
        case WorldKind::Flash: return L"FLASH";
        case WorldKind::HE: return L"HE";
        case WorldKind::Molotov: return L"MOLOTOV";
        case WorldKind::Decoy: return L"DECOY";
        case WorldKind::Fire: return L"FIRE";
        case WorldKind::DroppedC4: return L"C4";
        case WorldKind::DefuseKit: return L"KIT";
        case WorldKind::Weapon: return L"WEAPON";
        case WorldKind::Hostage: return L"HOSTAGE";
        case WorldKind::RescueZone: return L"RESCUE";
    }
    return L"";
}

// 1.30.0: dropped weapon marker label with clip / reserve ammo.
inline std::wstring dropped_weapon_label(const WorldEsp& w, bool show_ammo) {
    std::wstring out = widen_ascii(w.label);
    if (!show_ammo) return out;
    const bool gun = w.cls == WeaponClass::Rifle || w.cls == WeaponClass::Sniper ||
                     w.cls == WeaponClass::SMG || w.cls == WeaponClass::Shotgun ||
                     w.cls == WeaponClass::MG || w.cls == WeaponClass::Pistol;
    if (!gun || w.clip < 0) return out;
    if (w.clip == 0 && w.reserve == 0) {
        out += L" EMPTY";
    } else if (w.reserve > 0) {
        out += L" " + std::to_wstring(w.clip) + L"/" + std::to_wstring(w.reserve);
    } else {
        out += L" " + std::to_wstring(w.clip);
    }
    return out;
}

inline Rgba world_color(WorldKind kind) {
    switch (kind) {
        case WorldKind::Smoke: return Rgba{196, 208, 224, 255};
        case WorldKind::Flash: return Rgba{255, 220, 120, 255};
        case WorldKind::HE: return Rgba{255, 140, 80, 255};
        case WorldKind::Molotov: return Rgba{255, 150, 70, 255};
        case WorldKind::Decoy: return Rgba{186, 170, 255, 255};
        case WorldKind::Fire: return Rgba{255, 110, 60, 255};
        case WorldKind::DroppedC4: return Rgba{255, 150, 70, 255};
        case WorldKind::DefuseKit: return Rgba{86, 224, 200, 255};
        case WorldKind::Weapon: return Rgba{196, 208, 224, 255};
        case WorldKind::Hostage: return Rgba{255, 205, 74, 255};
        case WorldKind::RescueZone: return Rgba{86, 224, 122, 255};
    }
    return Rgba{255, 255, 255, 255};
}

// 1.44.0: thrower name for a grenade or fire marker, e.g. "by s1mple" or
// "by you". Empty when the game gives no thrower.
inline std::wstring world_thrower_text(const WorldEsp& w) {
    if (!w.has_thrower) return L"";
    if (w.thrower_local) return L"by you";
    std::wstring name = widen_ascii(w.thrower);
    if (name.empty()) return L"";
    return L"by " + name;
}

// 1.45.0: color for a linked player (thrower or hostage carrier): amber for
// you, team color for a teammate, enemy color for an enemy, muted gray when
// the team is unknown.
inline Rgba linked_player_color(const Config& cfg, bool local, int team, bool teammate) {
    if (local) return Rgba{255, 205, 74, 255};
    if (team == 2 || team == 3) {
        return teammate ? cfg.team_color : cfg.enemy_color;
    }
    return blend_color(cfg.text_color, Rgba{148, 158, 174, 255}, 0.55f);
}

// 1.44.0: thrower color: amber for you, team color for a teammate, enemy
// color for an enemy, muted gray when the team is unknown.
inline Rgba world_thrower_color(const Config& cfg, const WorldEsp& w) {
    return linked_player_color(cfg, w.thrower_local, w.thrower_team, w.thrower_teammate);
}

// 1.45.0: true when a hostage is grabbed or carried by a player.
inline bool hostage_carried(const WorldEsp& w) {
    if (w.hostage_rescued) return false;
    return w.hostage_state == 1 || w.hostage_state == 2;
}

// 1.45.0: carrier name for a hostage marker, e.g. "by s1mple" or "by you".
// Empty when the hostage is not carried or the game gives no carrier.
inline std::wstring world_hostage_grabber_text(const WorldEsp& w) {
    if (!w.has_grabber || !hostage_carried(w)) return L"";
    if (w.grabber_local) return L"by you";
    std::wstring name = widen_ascii(w.grabber);
    if (name.empty()) return L"";
    return L"by " + name;
}

inline Rgba world_hostage_grabber_color(const Config& cfg, const WorldEsp& w) {
    return linked_player_color(cfg, w.grabber_local, w.grabber_team, w.grabber_teammate);
}

inline constexpr float kSmokeLifetime = 18.0f;
inline constexpr float kGameTickRate = 64.0f;

// Seconds left for a world entity. Smoke and fire use the tick the effect
// started; projectiles use the detonate time.
inline float world_time_left(const WorldEsp& w, float curtime) {
    if (w.kind == WorldKind::DroppedC4 || w.kind == WorldKind::DefuseKit ||
        w.kind == WorldKind::Weapon || w.kind == WorldKind::Hostage ||
        w.kind == WorldKind::RescueZone) {
        return 0.0f;
    }
    if (w.kind == WorldKind::Smoke && w.active_effect && w.effect_tick > 0) {
        const float start = static_cast<float>(w.effect_tick) / kGameTickRate;
        return std::max(0.0f, kSmokeLifetime - (curtime - start));
    }
    if (w.kind == WorldKind::Fire && w.effect_tick > 0) {
        const float life = w.fire_lifetime > 0.0f ? w.fire_lifetime : 7.0f;
        const float start = static_cast<float>(w.effect_tick) / kGameTickRate;
        return std::max(0.0f, life - (curtime - start));
    }
    return std::max(0.0f, w.detonate_time - curtime);
}

// 1.20.0: true when an active smoke sits on the enemy or on the line from
// the local player to the enemy (2D, in game units).
inline bool smoke_between(const Snapshot& snap, const Vec3& from, const Vec3& to) {
    const float r2 = kSmokeRadius * kSmokeRadius;
    for (int i = 0; i < snap.world_count && i < kMaxWorldEsp; ++i) {
        const WorldEsp& w = snap.world[i];
        if (w.kind != WorldKind::Smoke) continue;
        if (!w.active_effect) continue;
        if (world_time_left(w, snap.curtime) <= 0.0f) continue;
        const float ex = to.x - w.origin.x;
        const float ey = to.y - w.origin.y;
        if (ex * ex + ey * ey <= r2) return true;
        const float tx = to.x - from.x;
        const float ty = to.y - from.y;
        const float len2 = tx * tx + ty * ty;
        if (len2 <= 0.0001f) continue;
        const float t = ((w.origin.x - from.x) * tx + (w.origin.y - from.y) * ty) / len2;
        if (t <= 0.0f || t >= 1.0f) continue;
        const float px = from.x + tx * t;
        const float py = from.y + ty * t;
        const float dx = w.origin.x - px;
        const float dy = w.origin.y - py;
        if (dx * dx + dy * dy <= r2) return true;
    }
    return false;
}

inline std::wstring world_time_text(const WorldEsp& w, float curtime) {
    if (w.kind == WorldKind::DroppedC4 || w.kind == WorldKind::DefuseKit ||
        w.kind == WorldKind::Weapon || w.kind == WorldKind::Hostage ||
        w.kind == WorldKind::RescueZone) {
        return L"";
    }
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%.1fs", world_time_left(w, curtime));
    return buf;
}

// 1.23.0: edge arrow text for a grenade or effect outside the view.
// 1.44.0: adds the thrower name when show_thrower is on.
inline std::wstring world_arrow_label(const WorldEsp& w, float curtime,
                                      bool show_thrower = false) {
    std::wstring out = world_label(w.kind);
    const std::wstring t = world_time_text(w, curtime);
    if (!t.empty()) {
        if (!out.empty()) out += L" ";
        out += t;
    }
    if (show_thrower && w.has_thrower) {
        const std::wstring who = w.thrower_local ? L"you" : widen_ascii(w.thrower);
        if (!who.empty()) {
            if (!out.empty()) out += L" \u00B7 ";
            out += who;
        }
    }
    return out;
}

// 1.17.0: a damaging grenade close to the local player and about to pop.
// HE blast range is 350 units (weapon file), the fire radius is 150 units,
// and a flash reaches far, so each kind gets its own warning range.
inline float nade_warn_range(WorldKind kind) {
    switch (kind) {
        case WorldKind::HE: return 350.0f;
        case WorldKind::Flash: return 600.0f;
        case WorldKind::Molotov: return 300.0f;
        case WorldKind::Fire: return 300.0f;
        default: return 0.0f;
    }
}

inline constexpr float kNadeWarnSeconds = 3.0f;

inline bool nade_danger(const WorldEsp& w, const Vec3& local, float curtime) {
    const float range = nade_warn_range(w.kind);
    if (!(range > 0.0f)) return false;
    if (w.kind == WorldKind::Fire) {
        if (!w.active_effect) return false;
        if (distance_3d(w.origin, local) <= range) return true;
        for (int c = 0; c < w.fire_cells && c < kMaxFireCells; ++c) {
            if (w.fire_burning[c] == 0) continue;
            if (distance_3d(w.fire_pos[c], local) <= range) return true;
        }
        return false;
    }
    if (distance_3d(w.origin, local) > range) return false;
    const float left = world_time_left(w, curtime);
    return left > 0.0f && left <= kNadeWarnSeconds;
}

// 1.33.0: grenade landing prediction. A simple arc with gravity and no wall
// bounce: it starts at the grenade and stops at the local floor or at the
// fuse time, whichever comes first.
inline constexpr int kNadePathPoints = 81;
inline constexpr float kNadeGravity = 800.0f;
inline constexpr float kNadeMinSpeed = 40.0f;
inline constexpr float kNadeMaxPredictSeconds = 4.0f;
inline constexpr float kNadeLandingRadius = 26.0f;

struct NadeLanding {
    bool valid = false;
    Vec3 point{};
    float time = 0.0f;
    int count = 0;
    Vec3 path[kNadePathPoints]{};
};

inline bool nade_predict_kind(WorldKind kind) {
    return kind == WorldKind::Smoke || kind == WorldKind::Flash || kind == WorldKind::HE ||
           kind == WorldKind::Molotov || kind == WorldKind::Decoy;
}

// 1.33.0: area the grenade covers where it lands. Smoke and molotov draw
// their real radius; HE uses its 350 unit blast range; flash and decoy get
// only the landing ring.
inline float nade_effect_radius(WorldKind kind) {
    switch (kind) {
        case WorldKind::Smoke: return kSmokeRadius;
        case WorldKind::Molotov: return fire_radius(0);
        case WorldKind::HE: return 350.0f;
        default: return 0.0f;
    }
}

inline float nade_ground_z(const Snapshot& snap, const WorldEsp& w) {
    return snap.has_local ? snap.local_origin.z : w.origin.z - 64.0f;
}

inline NadeLanding predict_nade_landing(const Vec3& origin, const Vec3& velocity, float ground_z,
                                        float max_time, float gravity = kNadeGravity) {
    NadeLanding out{};
    const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y +
                                  velocity.z * velocity.z);
    if (!(speed >= kNadeMinSpeed)) return out;
    if (!(max_time > 0.0f)) return out;
    if (origin.z <= ground_z + 4.0f && velocity.z <= 0.0f) return out;
    max_time = std::min(max_time, kNadeMaxPredictSeconds);
    const float dt = 0.05f;
    Vec3 p = origin;
    Vec3 v = velocity;
    out.path[out.count++] = p;
    float t = 0.0f;
    while (t < max_time - 1e-4f && out.count < kNadePathPoints) {
        const float step = std::min(dt, max_time - t);
        Vec3 np = p;
        np.x += v.x * step;
        np.y += v.y * step;
        np.z += v.z * step - 0.5f * gravity * step * step;
        Vec3 nv = v;
        nv.z -= gravity * step;
        if (np.z <= ground_z && nv.z < 0.0f) {
            const float fall = p.z - np.z;
            const float f = fall > 1e-4f ? std::clamp((p.z - ground_z) / fall, 0.0f, 1.0f) : 1.0f;
            const Vec3 hit{p.x + (np.x - p.x) * f, p.y + (np.y - p.y) * f, ground_z};
            out.path[out.count++] = hit;
            out.point = hit;
            out.time = t + step * f;
            out.valid = true;
            return out;
        }
        p = np;
        v = nv;
        t += step;
        out.path[out.count++] = p;
    }
    out.point = p;
    out.time = t;
    out.valid = true;
    return out;
}

inline std::wstring nade_landing_text(float seconds) {
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"LANDS %.1fs", std::max(0.0f, seconds));
    return buf;
}

// 1.17.0: short seconds text under a radar icon ("13s", "4.2s").
inline std::wstring radar_timer_text(float seconds) {
    wchar_t buf[16]{};
    if (seconds >= 9.95f) {
        std::swprintf(buf, 16, L"%.0fs", seconds);
    } else {
        std::swprintf(buf, 16, L"%.1fs", seconds);
    }
    return buf;
}

// 1.18.0: spectator camera mode text. 0 none, 1 fixed, 2 in eye, 3 chase, 4 roaming.
inline std::wstring spectator_mode_text(uint8_t mode) {
    switch (mode) {
        case 1: return L"fixed";
        case 2: return L"eye";
        case 3: return L"chase";
        case 4: return L"free";
        default: return L"";
    }
}

// 1.23.0: enemy team economy: total money of the enemies still alive, and
// how many of them are alive (the header count only sees on-screen players).
struct EnemyEconomy {
    int alive = 0;
    int money = 0;
    int gear = 0;         // 1.36.0: equipment value of the alive enemies
    bool have_gear = false;  // 1.36.0: at least one enemy has a gear value
    int spent = 0;        // 1.37.0: cash spent this round by the alive enemies
    bool have_spent = false;  // 1.37.0: at least one enemy has a spent value
};

inline EnemyEconomy enemy_economy(const Snapshot& snap) {
    EnemyEconomy out{};
    for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
        const PlayerEsp& p = snap.players[i];
        if (p.teammate) continue;
        if (p.health <= 0) continue;
        ++out.alive;
        out.money += std::max(0, p.money);
        if (p.equipment_value >= 0) {
            out.gear += p.equipment_value;
            out.have_gear = true;
        }
        if (p.spent >= 0) {
            out.spent += p.spent;
            out.have_spent = true;
        }
    }
    return out;
}

inline std::wstring money_text(int money) {
    return L"$" + std::to_wstring(std::max(0, money));
}

// 1.36.0: total gear value of the enemies still alive.
inline std::wstring enemy_gear_text(int gear, bool have) {
    if (!have) return L"";
    return L"GEAR " + money_text(std::max(0, gear));
}

// 1.37.0: cash the enemy team spent this round.
inline std::wstring enemy_spent_text(int spent, bool have) {
    if (!have) return L"";
    return L"SPENT " + money_text(std::max(0, spent));
}

// 1.24.0: likely next buy of the enemy team from the money per alive player.
// 4000+ full buy, 2000+ force or half buy, 1000+ eco, less is a save.
struct EnemyBuy {
    bool show = false;
    std::wstring label;
    Rgba color{255, 255, 255, 255};
};

inline EnemyBuy enemy_buy(int money, int alive) {
    if (alive <= 0) return {};
    const float avg = static_cast<float>(std::max(0, money)) / static_cast<float>(alive);
    if (avg >= 4000.0f) return EnemyBuy{true, L"FULL", Rgba{120, 235, 160, 255}};
    if (avg >= 2000.0f) return EnemyBuy{true, L"FORCE", Rgba{255, 205, 74, 255}};
    if (avg >= 1000.0f) return EnemyBuy{true, L"ECO", Rgba{255, 166, 96, 255}};
    return EnemyBuy{true, L"SAVE", Rgba{169, 199, 232, 255}};
}

// 1.35.0: enemy utility summary: grenades held by the enemies still alive.
struct TeamUtility {
    int alive = 0;
    int he = 0;
    int flash = 0;
    int smoke = 0;
    int molotov = 0;
    int decoy = 0;
    int total = 0;
};

inline TeamUtility team_utility(const Snapshot& snap) {
    TeamUtility out{};
    for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
        const PlayerEsp& p = snap.players[i];
        if (p.teammate) continue;
        if (p.health <= 0) continue;
        ++out.alive;
        if (p.utility & kUtilHe) ++out.he;
        if (p.utility & kUtilFlash) ++out.flash;
        if (p.utility & kUtilSmoke) ++out.smoke;
        if (p.utility & kUtilMolotov) ++out.molotov;
        if (p.utility & kUtilDecoy) ++out.decoy;
    }
    out.total = out.he + out.flash + out.smoke + out.molotov + out.decoy;
    return out;
}

inline bool team_utility_visible(const Snapshot& snap) {
    return team_utility(snap).alive > 0;
}

// 1.35.0: kinds with a count above zero, in the equipment row order.
inline int team_utility_items(const TeamUtility& u, EquipKind out[5], int counts[5]) {
    int n = 0;
    if (u.he > 0) { out[n] = EquipKind::He; counts[n++] = u.he; }
    if (u.flash > 0) { out[n] = EquipKind::Flash; counts[n++] = u.flash; }
    if (u.smoke > 0) { out[n] = EquipKind::Smoke; counts[n++] = u.smoke; }
    if (u.molotov > 0) { out[n] = EquipKind::Molotov; counts[n++] = u.molotov; }
    if (u.decoy > 0) { out[n] = EquipKind::Decoy; counts[n++] = u.decoy; }
    return n;
}

inline std::wstring team_utility_count_text(int count) {
    if (count <= 0) return L"";
    return L"x" + std::to_wstring(count);
}

// 1.35.0: loss bonus for the next lost round. Competitive config: 1400 base
// plus 500 per loss counter step, capped at 4 steps (3400). The counter
// starts at 1 each half, so the pistol round loss pays 1900.
inline int loss_bonus_money(int losses) {
    if (losses < 0) return -1;
    return 1400 + 500 * std::min(losses, 4);
}

inline std::wstring loss_bonus_text(int losses) {
    const int money = loss_bonus_money(losses);
    if (money < 0) return L"";
    return L"LOSS " + money_text(money);
}

inline int enemy_loss_counter(const Snapshot& snap) {
    if (!snap.match.valid || snap.match.warmup) return -1;
    if (snap.local_team == 2) return snap.match.ct_losses;
    if (snap.local_team == 3) return snap.match.t_losses;
    return -1;
}

// 1.23.0: the spectator card moves down when the economy pill is shown.
inline float spectators_card_top(bool economy_pill) { return economy_pill ? 88.0f : 52.0f; }

// 1.18.0: how long the radar keeps the last seen spot of a hidden enemy.
inline constexpr float kLastSeenSeconds = 5.0f;

// 1.33.0: label and fade for the on-screen last seen marker.
inline std::wstring last_seen_label(const char* name, float age) {
    std::wstring out = widen_ascii(name ? name : "");
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L" \u00B7 %.1fs", std::max(0.0f, age));
    out += buf;
    return out;
}

inline float last_seen_alpha(float age, bool animate) {
    if (!animate) return 1.0f;
    return clamp01((kLastSeenSeconds - age) / 1.5f);
}

// 1.9.0: radar layout and world -> radar mapping. The radar turns with the
// local player: the player faces up and north (+Y) is marked on the rim.
inline constexpr float kRadarSize = 184.0f;
inline constexpr float kRadarRange = 1800.0f;

inline EspRect radar_rect(float W, float size = kRadarSize) {
    const float s = size > 0.0f ? size : kRadarSize;
    const float x = std::max(14.0f, W - 14.0f - s);
    return EspRect{x, 12.0f, s, s};
}

struct RadarPoint {
    bool show = false;
    bool clamped = false;
    float x = 0.0f;
    float y = 0.0f;
};

inline RadarPoint radar_point(const EspRect& r, const Vec3& local, float yaw_deg, const Vec3& pos,
                              float range, bool square = false) {
    RadarPoint out{};
    if (!(r.w > 0.0f) || !(r.h > 0.0f) || !(range > 0.0f)) return out;
    const float radius = r.w * 0.5f - 6.0f;
    if (!(radius > 0.0f)) return out;
    const float dx = pos.x - local.x;
    const float dy = pos.y - local.y;
    if (!std::isfinite(dx) || !std::isfinite(dy)) return out;
    const float dist = std::sqrt(dx * dx + dy * dy);
    const float scale = radius / range;
    const float world_angle = std::atan2(dy, dx);
    const float yaw = yaw_deg * kDeg2Rad;
    const float rel = yaw - world_angle;
    float px = std::sin(rel) * dist * scale;
    float py = -std::cos(rel) * dist * scale;
    if (square) {
        // 1.19.0: square radar clamps to the square rim, not the circle.
        if (px > radius) {
            px = radius;
            out.clamped = true;
        } else if (px < -radius) {
            px = -radius;
            out.clamped = true;
        }
        if (py > radius) {
            py = radius;
            out.clamped = true;
        } else if (py < -radius) {
            py = -radius;
            out.clamped = true;
        }
    } else {
        const float len = std::sqrt(px * px + py * py);
        if (len > radius) {
            px = px / len * radius;
            py = py / len * radius;
            out.clamped = true;
        }
    }
    out.show = true;
    out.x = r.x + r.w * 0.5f + px;
    out.y = r.y + r.h * 0.5f + py;
    return out;
}

// 1.41.0: full-map radar. The game gives the world-space minimap bounds
// in C_CSGameRules::m_vMinimapMins / m_vMinimapMaxs. North (+Y) is up.
struct MinimapBounds {
    bool valid = false;
    float min_x = 0.0f;
    float min_y = 0.0f;
    float max_x = 0.0f;
    float max_y = 0.0f;
};

inline MinimapBounds minimap_bounds(const MatchInfo& m) {
    MinimapBounds b;
    if (!m.have_minimap) return b;
    if (!minimap_bounds_valid(m.minimap_min_x, m.minimap_min_y, m.minimap_max_x,
                              m.minimap_max_y)) {
        return b;
    }
    b.valid = true;
    b.min_x = m.minimap_min_x;
    b.min_y = m.minimap_min_y;
    b.max_x = m.minimap_max_x;
    b.max_y = m.minimap_max_y;
    return b;
}

// Inner map rect inside the radar panel, keeping the map aspect ratio.
inline EspRect radar_map_rect(const EspRect& panel, const MinimapBounds& b,
                              float pad = 8.0f) {
    const float iw = std::max(1.0f, panel.w - pad * 2.0f);
    const float ih = std::max(1.0f, panel.h - pad * 2.0f);
    const float mw = b.max_x - b.min_x;
    const float mh = b.max_y - b.min_y;
    if (!(mw > 0.0f) || !(mh > 0.0f)) return EspRect{panel.x + pad, panel.y + pad, iw, ih};
    const float scale = std::min(iw / mw, ih / mh);
    const float w = mw * scale;
    const float h = mh * scale;
    return EspRect{panel.x + pad + (iw - w) * 0.5f, panel.y + pad + (ih - h) * 0.5f, w, h};
}

// World position -> point on the full-map radar. North (+Y) is up.
inline RadarPoint radar_map_point(const EspRect& map, const MinimapBounds& b,
                                  const Vec3& pos) {
    RadarPoint out{};
    if (!b.valid || !(map.w > 0.0f) || !(map.h > 0.0f)) return out;
    const float mw = b.max_x - b.min_x;
    const float mh = b.max_y - b.min_y;
    if (!(mw > 0.0f) || !(mh > 0.0f)) return out;
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y)) return out;
    float u = (pos.x - b.min_x) / mw;
    float v = (b.max_y - pos.y) / mh;
    if (u < 0.0f) {
        u = 0.0f;
        out.clamped = true;
    } else if (u > 1.0f) {
        u = 1.0f;
        out.clamped = true;
    }
    if (v < 0.0f) {
        v = 0.0f;
        out.clamped = true;
    } else if (v > 1.0f) {
        v = 1.0f;
        out.clamped = true;
    }
    out.show = true;
    out.x = map.x + u * map.w;
    out.y = map.y + v * map.h;
    return out;
}

// World units -> pixels on the full-map radar (for smoke and fire radii).
inline float radar_map_scale(const EspRect& map, const MinimapBounds& b) {
    if (!b.valid || !(map.w > 0.0f) || !(b.max_x > b.min_x)) return 0.0f;
    return map.w / (b.max_x - b.min_x);
}

// 1.41.0: radar view. Circular radar around the local player, or the
// full-map radar when radar_map is on and the game gives the bounds.
struct RadarView {
    EspRect panel{};
    EspRect map{};
    bool map_mode = false;
    MinimapBounds bounds{};
    Vec3 local{};
    float yaw_used = 90.0f;
    float range = 1800.0f;
    bool square = false;
};

inline RadarPoint radar_view_point(const RadarView& v, const Vec3& pos) {
    if (v.map_mode) return radar_map_point(v.map, v.bounds, pos);
    return radar_point(v.panel, v.local, v.yaw_used, pos, v.range, v.square);
}

// 1.24.0: outward arrowhead for a radar dot clamped to the rim, so a far
// enemy reads as "beyond range this way".
struct RadarArrow {
    bool show = false;
    Vec2 tip{};
    Vec2 left{};
    Vec2 right{};
};

inline RadarArrow radar_edge_arrow(const RadarPoint& rp, float cx, float cy, float size = 4.6f) {
    RadarArrow out{};
    if (!rp.show || !rp.clamped) return out;
    const float dx = rp.x - cx;
    const float dy = rp.y - cy;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (!(len > 0.01f)) return out;
    const float ux = dx / len;
    const float uy = dy / len;
    const float half_w = size * 0.72f;
    out.show = true;
    out.tip = Vec2{rp.x + ux * size, rp.y + uy * size};
    out.left = Vec2{rp.x - ux * size * 0.8f - uy * half_w, rp.y - uy * size * 0.8f + ux * half_w};
    out.right = Vec2{rp.x - ux * size * 0.8f + uy * half_w, rp.y - uy * size * 0.8f - ux * half_w};
    return out;
}

// 1.25.0: radar height mark. +1 means the player is above you, -1 below,
// 0 on about the same level. 120 game units is about 3 meters.
inline constexpr float kRadarHeightDiff = 120.0f;

inline int radar_height_mark(float z, float local_z, float min_diff = kRadarHeightDiff) {
    if (!(min_diff > 0.0f)) return 0;
    const float dz = z - local_z;
    if (!std::isfinite(dz)) return 0;
    if (dz >= min_diff) return 1;
    if (dz <= -min_diff) return -1;
    return 0;
}

// 1.25.0: small chevron next to a radar dot: up for above, down for below.
struct RadarHeightArrow {
    bool show = false;
    bool up = false;
    Vec2 tip{};
    Vec2 left{};
    Vec2 right{};
};

inline RadarHeightArrow radar_height_arrow(const RadarPoint& rp, int mark, float dot_r,
                                           float size = 3.4f) {
    RadarHeightArrow out{};
    if (!rp.show || mark == 0) return out;
    const float gap = 2.5f;
    const float half_w = size * 0.88f;
    if (mark > 0) {
        const float base_y = rp.y - dot_r - gap;
        out.tip = Vec2{rp.x, base_y - size};
        out.left = Vec2{rp.x - half_w, base_y};
        out.right = Vec2{rp.x + half_w, base_y};
    } else {
        const float base_y = rp.y + dot_r + gap;
        out.tip = Vec2{rp.x, base_y + size};
        out.left = Vec2{rp.x - half_w, base_y};
        out.right = Vec2{rp.x + half_w, base_y};
    }
    out.show = true;
    out.up = mark > 0;
    return out;
}

// 1.10.0: radar options. Fixed north-up maps the world with yaw 90 (north
// is +Y). The local arrow turns by (90 - yaw) degrees clockwise from up.
inline constexpr float kLookLineLen = 90.0f;

inline float radar_yaw(float local_yaw, bool rotate) {
    return rotate ? local_yaw : 90.0f;
}

inline float radar_arrow_rot(float local_yaw, bool rotate) {
    return rotate ? 0.0f : (90.0f - local_yaw);
}

// 1.29.0: local view cone on the radar. GDI+ angle: 0 is right, clockwise.
inline constexpr float kRadarFovHalfDeg = 45.0f;
inline float radar_fov_center_deg(float yaw_deg, bool rotate) {
    return radar_arrow_rot(yaw_deg, rotate) - 90.0f;
}
inline float radar_fov_start_deg(float yaw_deg, bool rotate) {
    return radar_fov_center_deg(yaw_deg, rotate) - kRadarFovHalfDeg;
}

// 1.30.0: enemy view cone on the radar. yaw_used is the radar world yaw
// (local yaw when rotating, 90 when north-up).
inline constexpr float kRadarEnemyFovHalfDeg = 30.0f;
inline float radar_cone_center_deg(float yaw_used, float player_yaw) {
    return (yaw_used - player_yaw) - 90.0f;
}

// 1.11.0: radar markers follow the same config gates as the world markers.
inline bool radar_world_visible(const WorldEsp& w, const Config& cfg, bool bomb_planted) {
    switch (w.kind) {
        case WorldKind::DefuseKit: return cfg.kits;
        case WorldKind::DroppedC4: return cfg.bomb && cfg.bomb_marker && !bomb_planted;
        case WorldKind::Weapon: return cfg.weapons;
        case WorldKind::Hostage: return cfg.hostages;
        case WorldKind::RescueZone: return cfg.rescue_zones;
        default: return cfg.grenades;
    }
}

// 1.11.0: ring around a radar player dot. 0 none, 1 holds the C4, 2 defusing.
inline int radar_player_ring(const PlayerEsp& p) {
    if (p.defusing) return 2;
    if (p.aiming_at_you) return 3;
    if (p.has_c4) return 1;
    return 0;
}

// 1.16.0: point on a ground circle around center, radius in game units.
inline Vec3 ground_circle_point(const Vec3& center, float radius, float angle) {
    return Vec3{center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius, center.z};
}

// 1.16.0: radar label text: name, health number or both ("Name 100").
inline std::wstring radar_label_text(const PlayerEsp& p, bool names, bool health) {
    std::wstring out;
    if (names && p.name[0] != '\0') out = widen_ascii(p.name);
    if (health) {
        if (!out.empty()) out += L" ";
        out += std::to_wstring(p.health);
    }
    return out;
}

// 1.28.0: round HUD helpers. The timer counts down from m_iRoundTime after
// the freeze time ends. Freeze time shows its own countdown.
inline float match_round_remaining(const MatchInfo& m, float curtime) {
    if (!m.valid || m.warmup || m.freeze) return 0.0f;
    if (!(m.round_time > 0) || !(m.round_start > 0.0f)) return 0.0f;
    const float elapsed = curtime - m.round_start;
    return std::clamp(static_cast<float>(m.round_time) - elapsed, 0.0f,
                      static_cast<float>(m.round_time));
}

inline float match_freeze_remaining(const MatchInfo& m, float curtime) {
    if (!m.valid || !m.freeze) return 0.0f;
    if (m.round_start > curtime) return std::clamp(m.round_start - curtime, 0.0f, 60.0f);
    if (m.freeze_time > 0.0f && m.round_start > 0.0f) {
        const float left = m.round_start + m.freeze_time - curtime;
        if (left > 0.0f) return std::clamp(left, 0.0f, 60.0f);
    }
    return 0.0f;
}

inline bool match_time_is_clock(const MatchInfo& m) {
    return m.valid && !m.warmup && !m.freeze && m.round_time > 0 && m.round_start > 0.0f;
}

inline bool match_urgent(const MatchInfo& m, float curtime) {
    return match_time_is_clock(m) && match_round_remaining(m, curtime) <= 10.0f;
}

inline std::wstring match_time_text(const MatchInfo& m, float curtime) {
    if (!m.valid) return L"--:--";
    if (m.warmup) {
        // 1.43.0: warmup countdown from m_fWarmupPeriodEnd.
        if (m.have_warmup_end && curtime > 0.0f) {
            const float left = m.warmup_end - curtime;
            if (std::isfinite(left) && left > 0.05f && left <= 3600.0f) {
                const int secs = std::max(0, static_cast<int>(std::ceil(left - 0.001f)));
                wchar_t buf[24]{};
                std::swprintf(buf, 24, L"WARMUP %d:%02d", secs / 60, secs % 60);
                return buf;
            }
        }
        return L"WARMUP";
    }
    if (m.freeze) {
        const float left = match_freeze_remaining(m, curtime);
        if (left > 0.05f) {
            wchar_t buf[24]{};
            std::swprintf(buf, 24, L"FREEZE %.1fs", left);
            return buf;
        }
        return L"FREEZE";
    }
    if (!(m.round_time > 0) || !(m.round_start > 0.0f)) return L"--:--";
    const float left = match_round_remaining(m, curtime);
    const int secs = std::max(0, static_cast<int>(std::ceil(left - 0.001f)));
    wchar_t buf[16]{};
    std::swprintf(buf, 16, L"%d:%02d", secs / 60, secs % 60);
    return buf;
}

inline Rgba match_time_color(const MatchInfo& m, float curtime) {
    if (!m.valid || m.warmup) return Rgba{170, 180, 196, 255};
    if (m.freeze) return Rgba{111, 211, 255, 255};
    if (!match_time_is_clock(m)) return Rgba{170, 180, 196, 255};
    const float left = match_round_remaining(m, curtime);
    if (left <= 5.0f) return Rgba{255, 90, 90, 255};
    if (left <= 10.0f) return Rgba{255, 205, 74, 255};
    return Rgba{245, 247, 250, 255};
}

inline std::wstring match_round_text(const MatchInfo& m) {
    if (!m.valid || m.warmup || m.round_number <= 0) return L"ROUND --";
    return L"ROUND " + std::to_wstring(m.round_number);
}

// 1.28.0: alive players per team from the snapshot plus the local player.
inline void match_alive_counts(const Snapshot& snap, int& t, int& ct) {
    t = 0;
    ct = 0;
    if (snap.local_alive) {
        if (snap.local_team == 2) ++t;
        else if (snap.local_team == 3) ++ct;
    }
    for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
        const PlayerEsp& p = snap.players[i];
        if (p.health <= 0) continue;
        if (p.team == 2) ++t;
        else if (p.team == 3) ++ct;
    }
}

// 1.34.0: round end banner. Winner: 2 T, 3 CT, 1 draw, 0 none.
inline constexpr float kRoundEndSeconds = 5.0f;

inline int round_end_reason_code(const MatchInfo& m) {
    if (m.win_reason > 0) return m.win_reason;
    return m.end_reason;
}

inline int round_end_winner(const MatchInfo& m) {
    if (!m.valid || m.warmup) return 0;
    switch (round_end_reason_code(m)) {
        case 1: return 2;   // bomb exploded
        case 7: return 3;   // bomb defused
        case 8: return 3;   // T eliminated
        case 9: return 2;   // CT eliminated
        case 10: return 1;  // draw
        case 11: return 3;  // hostages rescued
        case 12: return 3;  // time ran out, bomb not planted
        case 13: return 2;  // time ran out, hostages not rescued
        case 14: return 3;  // terrorists not escaped
        case 17: return 3;  // T surrendered
        case 18: return 2;  // CT surrendered
        case 20: return 3;  // CT reached hostage
        default: break;
    }
    if (m.winner_team == 2 || m.winner_team == 3) return m.winner_team;
    if (m.win_status == 2) return 2;
    if (m.win_status == 3) return 3;
    if (m.win_status == 1) return 1;
    return 0;
}

inline bool round_end_active(const MatchInfo& m) {
    return m.valid && !m.warmup && !m.freeze && round_end_winner(m) != 0;
}

inline std::wstring round_end_title(int winner) {
    if (winner == 2) return L"T WIN";
    if (winner == 3) return L"CT WIN";
    if (winner == 1) return L"DRAW";
    return L"";
}

inline std::wstring round_end_reason_text(int reason) {
    switch (reason) {
        case 1: return L"BOMB EXPLODED";
        case 7: return L"BOMB DEFUSED";
        case 8: return L"T ELIMINATED";
        case 9: return L"CT ELIMINATED";
        case 10: return L"ROUND DRAW";
        case 11: return L"HOSTAGES RESCUED";
        case 12: return L"TIME RAN OUT";
        case 13: return L"TIME RAN OUT";
        case 14: return L"TIME RAN OUT";
        case 17: return L"T SURRENDERED";
        case 18: return L"CT SURRENDERED";
        case 20: return L"HOSTAGE REACHED";
        default: return L"ROUND OVER";
    }
}

// 1.36.0: score line under the round end reason.
inline bool round_end_score_visible(const MatchInfo& m) {
    return m.valid && !m.warmup && m.have_scores && m.score_t >= 0 && m.score_ct >= 0;
}

inline std::wstring round_end_score_text(int score_t, int score_ct) {
    return L"T " + std::to_wstring(std::max(0, score_t)) + L" - " +
           std::to_wstring(std::max(0, score_ct)) + L" CT";
}

// 1.37.0: overtime and match point. Regulation is first to 13; overtime k
// is first to 13 + 3 * k (OT1 first to 16, OT2 first to 19).
inline int match_target_wins(int overtime) {
    return 13 + 3 * std::max(0, overtime);
}

inline int match_point_team(const MatchInfo& m) {
    if (!m.valid || m.warmup || !m.have_scores) return 0;
    const int target = match_target_wins(m.overtime);
    if (m.score_t == target - 1 && m.score_ct < target - 1) return 2;
    if (m.score_ct == target - 1 && m.score_t < target - 1) return 3;
    return 0;
}

inline std::wstring match_overtime_text(int overtime) {
    if (overtime <= 0) return L"";
    return L"OT " + std::to_wstring(std::min(overtime, 20));
}

// 1.38.0: match over. 0 not over, 1 draw, 2 T win, 3 CT win.
inline int match_over_team(const MatchInfo& m) {
    if (!m.valid || m.warmup) return 0;
    const bool phase_over = m.have_game_phase && m.game_phase == 5;
    if (m.have_scores) {
        const int target = match_target_wins(m.overtime);
        if (m.score_t >= target) return 2;
        if (m.score_ct >= target) return 3;
        if (m.overtime > 0 && m.score_t == target - 1 && m.score_ct == target - 1) return 1;
    }
    if (phase_over) {
        if (m.have_scores) {
            if (m.score_t > m.score_ct) return 2;
            if (m.score_ct > m.score_t) return 3;
            return 1;
        }
        return 0;
    }
    return 0;
}

inline bool match_over_visible(const MatchInfo& m) {
    if (!m.valid || m.warmup) return false;
    if (match_over_team(m) != 0) return true;
    return m.have_game_phase && m.game_phase == 5;
}

inline std::wstring match_clock_text(float seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0f) seconds = 0.0f;
    const int secs = std::max(0, static_cast<int>(std::ceil(seconds - 0.001f)));
    wchar_t buf[16]{};
    std::swprintf(buf, 16, L"%d:%02d", secs / 60, secs % 60);
    return buf;
}

struct MatchStatusPart {
    std::wstring text;
    Rgba color;
    bool pulse = false;
};

// 1.38.0: match status pill parts. Priority: timeout, pause, match over,
// overtime and match point.
inline int match_status_parts(const MatchInfo& m, MatchStatusPart out[4]) {
    if (!m.valid || m.warmup) return 0;
    const Rgba cyan{111, 211, 255, 255};
    const Rgba amber{255, 205, 74, 255};
    const Rgba white{245, 247, 250, 255};
    const Rgba muted{170, 180, 196, 255};
    int n = 0;
    if (m.timeout_team == 2 || m.timeout_team == 3) {
        const bool t = m.timeout_team == 2;
        std::wstring text = t ? L"T TIMEOUT" : L"CT TIMEOUT";
        if (m.timeout_remaining > 0.05f) text += L" " + match_clock_text(m.timeout_remaining);
        // 1.40.0: timeouts left after this one.
        if (t && m.have_timeouts_t) {
            text += L" \u00B7 " + std::to_wstring(std::clamp(m.timeouts_t, 0, 20)) + L" left";
        } else if (!t && m.have_timeouts_ct) {
            text += L" \u00B7 " + std::to_wstring(std::clamp(m.timeouts_ct, 0, 20)) + L" left";
        }
        out[n++] = MatchStatusPart{text, t ? amber : cyan, false};
        return n;
    }
    if (m.paused || m.tech_pause) {
        out[n++] = MatchStatusPart{L"PAUSED", amber, false};
        return n;
    }
    if (match_over_visible(m)) {
        out[n++] = MatchStatusPart{L"MATCH OVER", white, false};
        const int w = match_over_team(m);
        if (w == 2) out[n++] = MatchStatusPart{L"T WIN", amber, false};
        else if (w == 3) out[n++] = MatchStatusPart{L"CT WIN", cyan, false};
        else if (w == 1) out[n++] = MatchStatusPart{L"DRAW", muted, false};
        return n;
    }
    const std::wstring ot = match_overtime_text(m.overtime);
    if (!ot.empty()) out[n++] = MatchStatusPart{ot, cyan, false};
    if (match_point_team(m) != 0) out[n++] = MatchStatusPart{L"MATCH POINT", amber, true};
    // 1.43.0: hostages left on a hostage map.
    if (m.have_hostages && m.map_has_rescue_zone) {
        out[n++] = MatchStatusPart{
            L"HOSTAGES " + std::to_wstring(std::clamp(m.hostages_remaining, 0, 12)), amber, false};
    }
    return n;
}

inline bool match_status_visible(const MatchInfo& m) {
    MatchStatusPart parts[4];
    return match_status_parts(m, parts) > 0;
}

inline std::wstring match_status_text(const MatchInfo& m) {
    MatchStatusPart parts[4];
    const int n = match_status_parts(m, parts);
    std::wstring out;
    for (int i = 0; i < n; ++i) {
        if (i > 0) out += L" \u00B7 ";
        out += parts[i].text;
    }
    return out;
}

// 1.40.0: match summary card at match over.
inline std::wstring match_summary_winner_text(const MatchInfo& m) {
    const int w = match_over_team(m);
    if (w == 2) return L"T WIN";
    if (w == 3) return L"CT WIN";
    if (w == 1) return L"DRAW";
    return L"";
}

inline Rgba match_summary_accent(const MatchInfo& m) {
    const int w = match_over_team(m);
    if (w == 2) return Rgba{255, 170, 90, 255};
    if (w == 3) return Rgba{111, 211, 255, 255};
    return Rgba{200, 206, 216, 255};
}

inline int match_summary_top_index(const std::vector<PlayerTableRow>& rows) {
    int best = -1;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const PlayerTableRow& r = rows[i];
        if (r.kills < 0) continue;
        if (best < 0 || r.kills > rows[best].kills ||
            (r.kills == rows[best].kills && r.deaths < rows[best].deaths)) {
            best = i;
        }
    }
    return best;
}

inline std::wstring match_summary_name(const char* name) {
    std::wstring out = widen_ascii(name == nullptr ? "" : name);
    if (out.size() > 14) {
        out.resize(13);
        out += L"\u2026";
    }
    return out;
}

inline std::wstring match_summary_top_text(const PlayerTableRow& r) {
    if (r.kills < 0 || r.deaths < 0 || r.assists < 0) return L"";
    std::wstring out = player_table_kda_text(r.kills, r.deaths, r.assists);
    const std::wstring adr = player_table_adr_text(r.damage, r.rounds);
    if (adr != L"-") out += L" \u00B7 " + adr + L" ADR";
    return out;
}

inline std::wstring match_summary_local_text(const Snapshot& snap, int rounds) {
    if (!snap.has_local || snap.local_kills < 0 || snap.local_deaths < 0 ||
        snap.local_assists < 0) {
        return L"";
    }
    std::wstring out = player_table_kda_text(snap.local_kills, snap.local_deaths,
                                             snap.local_assists);
    const std::wstring adr = player_table_adr_text(snap.local_damage, rounds);
    if (adr != L"-") out += L" \u00B7 " + adr + L" ADR";
    const std::wstring hs = player_table_hs_text(snap.local_kills, snap.local_headshots);
    if (hs != L"-") out += L" \u00B7 " + hs + L" HS";
    if (snap.local_mvps >= 0) {
        out += L" \u00B7 " + std::to_wstring(std::min(snap.local_mvps, 999)) + L" MVP";
    }
    return out;
}

// 1.41.0: predicted rating delta for the local player at match over.
inline int match_summary_rating_delta(const Snapshot& snap, const MatchInfo& m) {
    if (!snap.have_pred_rating) return 0;
    const int w = match_over_team(m);
    if (w == 0) return 0;
    if (w == 1) return snap.pred_tie;
    if (snap.local_team != 2 && snap.local_team != 3) return 0;
    return w == snap.local_team ? snap.pred_win : snap.pred_loss;
}

inline std::wstring match_summary_rating_text(const Snapshot& snap, const MatchInfo& m) {
    if (!snap.have_pred_rating) return L"";
    const int w = match_over_team(m);
    if (w == 0) return L"";
    if (w != 1 && snap.local_team != 2 && snap.local_team != 3) return L"";
    const int d = match_summary_rating_delta(snap, m);
    if (d > 0) return L"+" + std::to_wstring(d);
    return std::to_wstring(d);
}

// 1.42.0: match duration from m_flGameStartTime and curtime.
inline std::wstring match_summary_time_text(const Snapshot& snap, const MatchInfo& m) {
    if (!m.have_game_start || snap.curtime <= 0.0f) return L"";
    const float elapsed = snap.curtime - m.game_start_time;
    if (!std::isfinite(elapsed) || elapsed < 0.0f || elapsed > 4.0f * 3600.0f) return L"";
    const int total = static_cast<int>(elapsed);
    const int mins = total / 60;
    const int secs = total % 60;
    std::wstring out = std::to_wstring(mins) + L":";
    if (secs < 10) out += L"0";
    out += std::to_wstring(secs);
    return out;
}

// 1.42.0: domination counts from the local controller masks.
inline void match_summary_domination_counts(const Snapshot& snap, int& dominating, int& dominated) {
    dominating = 0;
    dominated = 0;
    if (!snap.have_domination) return;
    uint64_t a = snap.local_dominated;
    uint64_t b = snap.local_dominating_me;
    while (a != 0) {
        a &= a - 1;
        ++dominating;
    }
    while (b != 0) {
        b &= b - 1;
        ++dominated;
    }
}

inline std::wstring match_summary_domination_text(const Snapshot& snap) {
    int dominating = 0;
    int dominated = 0;
    match_summary_domination_counts(snap, dominating, dominated);
    std::wstring out;
    if (dominating > 0) out += L"DOMINATING " + std::to_wstring(dominating);
    if (dominated > 0) {
        if (!out.empty()) out += L" \u00B7 ";
        out += L"DOMINATED " + std::to_wstring(dominated);
    }
    return out;
}

// 1.42.0: ranked wins on the local account.
inline std::wstring match_summary_wins_text(const Snapshot& snap) {
    if (!snap.have_competitive_wins) return L"";
    return std::to_wstring(std::clamp(snap.local_competitive_wins, 0, 99999)) + L" WINS";
}

// 1.38.0: overlay FPS for the header.
inline std::wstring fps_header_text(float fps) {
    if (!std::isfinite(fps) || fps <= 0.5f) return L"";
    const int v = std::clamp(static_cast<int>(std::lround(fps)), 1, 999);
    return std::to_wstring(v) + L" fps";
}

inline std::wstring header_status_with_fps(const std::wstring& status, float fps, bool show) {
    if (!show) return status;
    const std::wstring text = fps_header_text(fps);
    if (text.empty()) return status;
    if (status.empty()) return text;
    return status + L" \u00B7 " + text;
}

// 1.37.0: round MVP reason from m_eMvpReason (1 most kills, 2 bomb
// defused, 3 bomb planted).
inline std::wstring mvp_reason_text(int reason) {
    switch (reason) {
        case 1: return L"MOST KILLS";
        case 2: return L"BOMB DEFUSED";
        case 3: return L"BOMB PLANTED";
        default: return L"";
    }
}

inline std::wstring round_end_mvp_text(const char* name, int reason) {
    if (name == nullptr || name[0] == '\0') return L"";
    std::wstring out = L"MVP " + widen_ascii(name);
    const std::wstring r = mvp_reason_text(reason);
    if (!r.empty()) out += L" \u00B7 " + r;
    return out;
}

// 1.34.0: round history strip. Codes from m_iMatchStats_RoundResults:
// 1 CT elimination, 3 bomb defused, 4 time ran out (CT), 5 T elimination,
// 6 bomb exploded. Winner: 2 T, 3 CT, 1 draw, 0 unknown.
inline constexpr int kRoundHistoryMax = 10;

struct RoundHistoryItem {
    int round = 0;   // 1-based round number
    int winner = 0;  // 2 T, 3 CT, 1 draw, 0 unknown
};

inline int round_result_winner(int code) {
    switch (code) {
        case 1: return 3;   // CT elimination
        case 2: return 3;   // CT hostage rescue
        case 3: return 3;   // bomb defused
        case 4: return 3;   // time ran out (CT)
        case 5: return 2;   // T elimination
        case 6: return 2;   // bomb exploded
        case 7: return 2;   // time ran out (T, hostages not rescued)
        case 10: return 1;  // draw
        default: return 0;
    }
}

inline std::vector<RoundHistoryItem> round_history_items(const MatchInfo& m) {
    std::vector<RoundHistoryItem> out;
    if (!m.valid || m.warmup || !m.have_round_results) return out;
    std::vector<RoundHistoryItem> all;
    for (int i = 0; i < 30; ++i) {
        if (m.round_results[i] == 0) continue;
        all.push_back(RoundHistoryItem{i + 1, round_result_winner(m.round_results[i])});
    }
    const int start = std::max(0, static_cast<int>(all.size()) - kRoundHistoryMax);
    for (int i = start; i < static_cast<int>(all.size()); ++i) out.push_back(all[i]);
    return out;
}

inline std::wstring round_history_letter(int winner) {
    if (winner == 2) return L"T";
    if (winner == 3) return L"CT";
    return L"-";
}

inline Rgba round_history_color(int winner) {
    if (winner == 2) return Rgba{255, 180, 90, 255};
    if (winner == 3) return Rgba{111, 211, 255, 255};
    return Rgba{170, 180, 196, 255};
}

// 1.39.0: half scores from the round results. First half is rounds 1..12,
// second half is rounds 13..24.
struct HalfScore {
    int t = 0;
    int ct = 0;
    int played = 0;
};

inline HalfScore round_half_score(const MatchInfo& m, int first_round, int last_round) {
    HalfScore s;
    if (!m.valid || m.warmup || !m.have_round_results) return s;
    for (int r = first_round; r <= last_round && r <= 30; ++r) {
        const int code = m.round_results[r - 1];
        if (code == 0) continue;
        ++s.played;
        const int w = round_result_winner(code);
        if (w == 2) ++s.t;
        else if (w == 3) ++s.ct;
    }
    return s;
}

// 1.40.0: half scores. Use the game team fields when they have values,
// else count the round results.
inline std::wstring round_half_score_text(const MatchInfo& m) {
    if (!m.valid || m.warmup) return L"";
    if (!m.have_round_results && !m.have_half_scores) return L"";
    std::wstring out;
    const HalfScore h1 = round_half_score(m, 1, 12);
    const bool game_h1 = m.have_half_scores && m.first_half_t + m.first_half_ct > 0;
    if (h1.played >= 12 || m.round_number > 12 || (game_h1 && m.round_number >= 12)) {
        const int t = game_h1 ? m.first_half_t : h1.t;
        const int ct = game_h1 ? m.first_half_ct : h1.ct;
        out = L"H1 " + std::to_wstring(t) + L"-" + std::to_wstring(ct);
    }
    const HalfScore h2 = round_half_score(m, 13, 24);
    const bool game_h2 = m.have_half_scores && m.second_half_t + m.second_half_ct > 0;
    if (h2.played >= 12 || m.round_number > 24 || (game_h2 && m.round_number >= 24)) {
        const int t = game_h2 ? m.second_half_t : h2.t;
        const int ct = game_h2 ? m.second_half_ct : h2.ct;
        if (!out.empty()) out += L" \u00B7 ";
        out += L"H2 " + std::to_wstring(t) + L"-" + std::to_wstring(ct);
    }
    return out;
}

// 1.40.0: half scores for the match summary card, with the overtime score.
inline std::wstring match_summary_halves_text(const MatchInfo& m) {
    std::wstring out = round_half_score_text(m);
    if (m.overtime > 0 && m.have_half_scores && m.overtime_t + m.overtime_ct > 0) {
        if (!out.empty()) out += L" \u00B7 ";
        out += L"OT " + std::to_wstring(m.overtime_t) + L"-" + std::to_wstring(m.overtime_ct);
    }
    return out;
}

// 1.35.0: round damage for the local player: pill and round end banner line.
inline std::wstring round_damage_value_text(float damage) {
    if (!(damage > 0.0f) || !std::isfinite(damage)) damage = 0.0f;
    const int v = std::clamp(static_cast<int>(std::lround(damage)), 0, 9999);
    return std::to_wstring(v);
}

inline std::wstring round_damage_kills_text(int kills) {
    if (kills <= 0) return L"";
    return std::to_wstring(std::min(kills, 99)) + L"K";
}

inline std::wstring round_damage_hs_text(int kills, int headshots) {
    if (kills <= 0 || headshots <= 0) return L"";
    return std::to_wstring(std::min(headshots, kills)) + L" HS";
}

inline std::wstring round_damage_text(float damage, int kills, int headshots) {
    std::wstring out = round_damage_value_text(damage) + L" DMG";
    const std::wstring k = round_damage_kills_text(kills);
    if (!k.empty()) out += L" \u00B7 " + k;
    const std::wstring h = round_damage_hs_text(kills, headshots);
    if (!h.empty()) out += L" \u00B7 " + h;
    return out;
}

inline std::wstring round_damage_banner_text(float damage, int kills, int headshots) {
    return L"YOU " + round_damage_text(damage, kills, headshots);
}

inline bool round_damage_visible(const Snapshot& snap) {
    return snap.has_local && snap.local_round_damage >= 0.0f && !snap.match.freeze &&
           !snap.match.warmup;
}

// 1.31.0: clutch ESP. True when the local player is alive and is the last
// alive player on their team, with at least one enemy alive.
inline bool is_clutch(const Snapshot& snap) {
    if (!snap.local_alive) return false;
    int t = 0;
    int ct = 0;
    match_alive_counts(snap, t, ct);
    if (snap.local_team == 2) return t == 1 && ct >= 1;
    if (snap.local_team == 3) return ct == 1 && t >= 1;
    return false;
}

// 1.29.0: event log card. Keeps the last 6 seconds of round, bomb and death
// events, newest first, up to 5 rows.
inline constexpr int kEventLogMax = 5;
inline constexpr float kEventLogSeconds = 6.0f;
inline constexpr float kEventLogFade = 1.0f;

struct LogEvent {
    std::wstring text;
    Rgba color{255, 255, 255, 255};
    float age = 0.0f;
};

inline float event_row_alpha(float age) {
    if (!(age >= 0.0f) || age >= kEventLogSeconds) return 0.0f;
    if (age <= kEventLogSeconds - kEventLogFade) return 1.0f;
    return clamp01((kEventLogSeconds - age) / kEventLogFade);
}

inline std::wstring event_age_text(float age) {
    if (!(age > 0.0f)) return L"0s";
    return std::to_wstring(static_cast<int>(age)) + L"s";
}

inline std::wstring round_event_text(int round) {
    if (round <= 0) return L"ROUND --";
    return L"ROUND " + std::to_wstring(round);
}

inline std::wstring bomb_planted_text(int site) {
    return site == 1 ? L"C4 PLANTED B" : L"C4 PLANTED A";
}

inline std::wstring death_event_text(const char* name, bool headshot, const char* weapon = nullptr,
                                     float killer_dist = -1.0f, int killer_health = -1) {
    std::wstring out;
    if (name != nullptr && name[0] != '\0') {
        out = widen_ascii(name);
        if (out.size() > 14) out = out.substr(0, 13) + L"\u2026";
    } else {
        out = L"PLAYER";
    }
    out += L" DIED";
    if (headshot) out += L" HS";
    if (weapon != nullptr && weapon[0] != '\0') {
        out += L" ";
        out += widen_ascii(weapon);
    }
    // 1.38.0: killer distance and health for the local death info.
    if (std::isfinite(killer_dist) && killer_dist >= 0.0f) {
        wchar_t buf[24]{};
        std::swprintf(buf, 24, L"%.0fm", killer_dist);
        out += L" \u00B7 ";
        out += buf;
    }
    if (killer_health > 0) {
        out += L" \u00B7 " + std::to_wstring(killer_health) + L"hp";
    }
    return out;
}

inline std::wstring death_marker_text(const DeadEsp& d, float dist) {
    std::wstring label = widen_ascii(d.name);
    if (d.headshot) label += label.empty() ? L"HS" : L" HS";
    if (d.weapon[0] != '\0') {
        if (!label.empty()) label += L" ";
        label += widen_ascii(d.weapon);
    }
    wchar_t buf[24]{};
    std::swprintf(buf, 24, L"%.0fm", dist);
    if (!label.empty()) label += L" ";
    label += buf;
    return label;
}

// 1.36.0: persistent kill feed. One row per kill of the round, newest first.
inline constexpr int kKillFeedMax = 5;

struct KillFeedEntry {
    std::wstring killer;
    std::wstring victim;
    std::wstring weapon;
    WeaponClass weapon_cls = WeaponClass::None;
    bool killer_known = false;
    bool killer_local = false;
    bool killer_teammate = false;
    bool victim_local = false;
    bool victim_teammate = false;
    bool headshot = false;
    int killer_slot = -1;
    int streak = 0;
    float age = 0.0f;
};

inline std::wstring kill_feed_name(const char* name, bool local) {
    if (local) return L"YOU";
    std::wstring out = widen_ascii(name != nullptr ? name : "");
    if (out.empty()) return L"?";
    if (out.size() > 12) out = out.substr(0, 11) + L"\u2026";
    return out;
}

inline std::wstring kill_feed_streak_text(int streak) {
    if (streak < 2) return L"";
    return L"x" + std::to_wstring(std::min(streak, 99));
}

inline std::wstring kill_feed_age_text(float age) {
    if (!(age > 0.0f) || !std::isfinite(age)) return L"0s";
    const int s = static_cast<int>(age);
    if (s < 60) return std::to_wstring(s) + L"s";
    return std::to_wstring(s / 60) + L"m";
}

inline Rgba kill_feed_killer_color(const Config& cfg, const KillFeedEntry& e) {
    if (!e.killer_known) return blend_color(cfg.text_color, Rgba{148, 158, 174, 255}, 0.55f);
    if (e.killer_local) return Rgba{255, 205, 74, 255};
    return e.killer_teammate ? cfg.team_color : cfg.enemy_color;
}

inline Rgba kill_feed_victim_color(const Config& cfg, const KillFeedEntry& e) {
    if (e.victim_local) return Rgba{255, 205, 74, 255};
    return e.victim_teammate ? cfg.team_color : cfg.enemy_color;
}

// 1.36.0: the kill feed sits under the radar, or in the top right corner
// when the radar is off.
inline float kill_feed_top(bool radar_on, float radar_size) {
    if (!radar_on) return 12.0f;
    const float s = radar_size > 0.0f ? radar_size : kRadarSize;
    return 12.0f + s + 10.0f;
}

// 1.12.0: radar name label side. The label goes toward the center so it
// stays inside the circle: -1 = left of the dot, +1 = right of the dot.
inline int radar_name_side(const EspRect& r, float x) {
    return x >= r.x + r.w * 0.5f ? -1 : 1;
}

// Names show only for dots with room inside the circle: not clamped to the
// rim and inside 72% of the radar radius.
inline constexpr float kRadarNameRange = 0.72f;

inline bool radar_name_visible(const EspRect& r, const RadarPoint& dot, bool square = false) {
    if (!dot.show || dot.clamped) return false;
    const float radius = r.w * 0.5f - 6.0f;
    if (!(radius > 0.0f)) return false;
    const float dx = dot.x - (r.x + r.w * 0.5f);
    const float dy = dot.y - (r.y + r.h * 0.5f);
    const float limit = radius * kRadarNameRange;
    if (square) return std::fabs(dx) <= limit && std::fabs(dy) <= limit;
    return dx * dx + dy * dy <= limit * limit;
}

inline EspRect radar_name_rect_side(float dot_x, float dot_y, float dot_r, float text_w,
                                    int side) {
    const float h = 14.0f;
    const float gap = 3.0f;
    const float x = side < 0 ? dot_x - dot_r - gap - text_w : dot_x + dot_r + gap;
    return EspRect{x, dot_y - h * 0.5f, text_w, h};
}

inline EspRect radar_name_rect(const EspRect& r, float dot_x, float dot_y, float dot_r,
                               float text_w) {
    return radar_name_rect_side(dot_x, dot_y, dot_r, text_w, radar_name_side(r, dot_x));
}

// 1.12.0: true when two radar label boxes overlap (with a small gap).
inline bool radar_label_overlap(const EspRect& a, const EspRect& b) {
    const float gap = 1.0f;
    return a.x < b.x + b.w + gap && a.x + a.w + gap > b.x &&
           a.y < b.y + b.h + gap && a.y + a.h + gap > b.y;
}

// 1.21.0: radar timer text box under the icon, or above it when it would
// overlap another label.
inline EspRect radar_timer_rect(float dot_x, float dot_y, float icon_r, float text_w,
                                bool above) {
    const float y = above ? dot_y - icon_r - 13.0f : dot_y + icon_r + 1.0f;
    return EspRect{dot_x - text_w * 0.5f, y, text_w, 12.0f};
}

// 1.12.0: tip of the short look tick on the radar. The tick points the way
// the player faces, using the same rotation as radar_point.
inline RadarPoint radar_look_tip(const RadarPoint& dot, float yaw_used, float player_yaw,
                                 float len) {
    RadarPoint out{};
    if (!dot.show) return out;
    const float rel = (yaw_used - player_yaw) * kDeg2Rad;
    out.show = true;
    out.x = dot.x + std::sin(rel) * len;
    out.y = dot.y - std::cos(rel) * len;
    return out;
}

// 1.17.0: ghost trail points kept per player.
inline constexpr int kMaxTrailPoints = 8;
inline constexpr float kTrailInterval = 0.25f;
inline constexpr float kTrailMinMove = 24.0f;

struct PlayerAnim {
    bool active = false;
    PlayerEsp player{};
    BoxGeometry box{};
    float alpha = 0.0f;
    float health_frac = 1.0f;
    float health_trail = 1.0f;  // slow bar that follows health_frac on damage
    float armor_frac = 0.0f;
    float spotted_mix = 0.0f;
    float fire_glow = 0.0f;
    float chip_alpha[kMaxChips] = {};
    float chip_slide[kMaxChips] = {};
    float refire_until = -1000.0f;  // 1.20.0: game time when the gun can shoot again
    float sound_pulse = 0.0f;  // 1.14.0: sound ring, 1 -> 0
    int sound_kind = 0;        // 1.26.0: sound source for the ring color
    bool has_health = false;
    bool has_armor = false;
    Vec3 trail[kMaxTrailPoints]{};  // 1.17.0: recent feet spots, newest first
    int trail_count = 0;
    float trail_timer = 0.0f;
    int damage_amount = 0;  // 1.22.0: damage number on the last health drop
    float damage_age = 0.0f;
    bool damage_show = false;
    int last_health = 0;
    bool has_last_health = false;
    int last_shots_fired = -1;  // 1.24.0: last raw shots counter for the bullet tracer
    bool has_last_shots = false;
    bool tracer_show = false;
    float tracer_age = 0.0f;
    Vec3 tracer_origin{};
    Vec3 tracer_dir{};
    SpeedTracker speed_tracker;  // 1.25.0: position history for the player speed
    float speed = 0.0f;          // 1.25.0: horizontal speed in u/s
};

// 1.18.0: last spotted spot of an enemy, kept for the radar.
// 1.33.0: the eye point is kept too for the on-screen last seen box.
struct LastSeen {
    Vec3 pos{};
    Vec3 head{};
    float time = -1000.0f;
    bool valid = false;
};

// Visual state for one player, keyed by controller slot. Fades players in
// and out, moves bars smoothly, blends the spotted color, fades the firing
// glow and slides chips. With cfg.animations off, every value jumps to target.
struct EspAnimator {
    std::array<PlayerAnim, kMaxPlayers> players{};
    std::array<LastSeen, kMaxPlayers> last_seen{};  // 1.18.0: last spotted spot per enemy
    BombEsp last_bomb{};
    float last_curtime = 0.0f;
    char defuser_name[48]{};  // 1.6.0: shown on the bomb card while defusing
    float bomb_alpha = 0.0f;
    float defused_hold = 0.0f;
    float paused_alpha = 0.0f;  // 1.7.0: centered "paused" pill when F8 turns it off
    float arrow_alpha[kMaxPlayers]{};  // 1.8.0: edge arrow fade for off-screen enemies
    float radar_alpha = 0.0f;  // 1.9.0: radar fade in and out
    float spectator_alpha = 0.0f;  // 1.10.0: spectator card fade in and out
    float economy_alpha = 0.0f;  // 1.23.0: enemy economy pill fade in and out
    float table_alpha = 0.0f;    // 1.32.0: player table card fade in and out
    float match_alpha = 0.0f;    // 1.28.0: round HUD card fade in and out
    // 1.34.0: round end banner and round history strip.
    float round_end_alpha = 0.0f;
    float round_end_age = 0.0f;
    int round_end_key = 0;
    bool round_end_active = false;
    float history_alpha = 0.0f;
    // 1.35.0: enemy utility pill and round damage pill.
    float utility_alpha = 0.0f;
    float round_damage_alpha = 0.0f;
    // 1.36.0: persistent kill feed card.
    std::array<KillFeedEntry, kKillFeedMax> kills{};
    int kill_count = 0;
    float kill_feed_alpha = 0.0f;
    float last_local_death_time = 0.0f;
    // 1.37.0: match point pill, round MVP and bomb dropped events.
    float match_status_alpha = 0.0f;
    float summary_alpha = 0.0f;  // 1.40.0: match summary card
    bool mvp_valid = false;
    int mvp_round = 0;
    char mvp_name[48]{};
    int mvp_reason = -1;
    std::array<int, kMaxPlayers> prev_mvps{};
    std::array<bool, kMaxPlayers> mvps_seen{};
    int prev_local_mvps = 0;
    bool local_mvps_seen = false;
    bool event_bomb_dropped = false;
    bool has_event_bomb_dropped = false;
    // 1.29.0: event log card and transition state.
    std::array<LogEvent, kEventLogMax> events{};
    int event_count = 0;
    float event_alpha = 0.0f;
    bool has_last_round = false;
    int last_round = 0;
    bool event_bomb_valid = false;
    bool event_bomb_defused = false;
    float event_bomb_blow = 0.0f;
    bool has_last_local_alive = false;
    bool last_local_alive = false;
    std::array<float, kMaxPlayers> last_death_time{};
    // 1.25.0: movement HUD speed and the 3 s speed graph for the local player.
    SpeedTracker local_speed_tracker{};
    float local_speed = 0.0f;
    float speed_hud_alpha = 0.0f;
    float speed_graph[kSpeedSamples]{};
    int speed_graph_count = 0;
    float speed_sample_timer = 0.0f;
    // 1.31.0: jump stats for the movement HUD.
    bool jump_airborne = false;
    bool jump_initialized = false;
    float jump_takeoff_speed = 0.0f;
    float jump_gain = 0.0f;
    float jump_hold = 0.0f;
    // 1.25.0: crosshair hitmarker for the last hit on an enemy.
    bool hitmarker_show = false;
    float hitmarker_age = 0.0f;
    bool hitmarker_kill = false;
    // 1.26.0: sound events for every enemy, also off-screen. These drive the
    // sound rings, the radar pings and the sound arrows.
    float sound_last_emit[kMaxPlayers]{};
    bool sound_has_emit[kMaxPlayers]{};
    bool sound_last_scoped[kMaxPlayers]{};
    bool sound_has_scoped[kMaxPlayers]{};
    bool sound_last_reloading[kMaxPlayers]{};
    bool sound_has_reloading[kMaxPlayers]{};
    int sound_last_shots[kMaxPlayers]{};
    bool sound_has_shots[kMaxPlayers]{};
    float sound_pulse[kMaxPlayers]{};
    int sound_kind[kMaxPlayers]{};
    // 1.27.0: heard list entries and card fade.
    bool heard_active[kMaxPlayers]{};
    float heard_age[kMaxPlayers]{};
    int heard_kind[kMaxPlayers]{};
    float heard_dist[kMaxPlayers]{};
    char heard_name[kMaxPlayers][48]{};
    float heard_alpha = 0.0f;
    std::array<WorldTrail, kMaxWorldTrails> world_trails{};  // 1.22.0: grenade trails
    float time = 0.0f;

    void add_event(const std::wstring& text, Rgba color) {
        for (int i = kEventLogMax - 1; i > 0; --i) events[i] = events[i - 1];
        events[0] = LogEvent{text, color, 0.0f};
        if (event_count < kEventLogMax) ++event_count;
    }

    // 1.36.0: add one kill to the feed, newest first. The streak counts
    // the kills of the same killer in the feed.
    void add_kill(const DeadEsp& d) {
        KillFeedEntry e{};
        e.killer_known = d.killer_local || d.killer[0] != '\0';
        e.killer = kill_feed_name(d.killer, d.killer_local);
        e.killer_local = d.killer_local;
        e.killer_teammate = d.killer_teammate;
        e.victim_local = d.local;
        e.victim_teammate = d.teammate;
        e.victim = kill_feed_name(d.name, d.local);
        e.weapon = widen_ascii(d.weapon);
        e.weapon_cls = d.weapon_cls;
        e.headshot = d.headshot;
        e.killer_slot = d.killer_slot;
        int streak = 1;
        if (d.killer_slot >= 0) {
            for (int i = 0; i < kill_count; ++i) {
                if (kills[i].killer_slot == d.killer_slot) ++streak;
            }
        }
        e.streak = d.killer_slot >= 0 ? streak : 0;
        for (int i = kKillFeedMax - 1; i > 0; --i) kills[i] = kills[i - 1];
        kills[0] = e;
        if (kill_count < kKillFeedMax) ++kill_count;
    }

    void reset() { *this = EspAnimator{}; }

    void update(const Snapshot& snap, const Config& cfg, float W, float H, float dt) {
        const bool animate = cfg.animations;
        dt = std::clamp(dt, 0.0f, 0.1f);
        time += dt;
        std::array<bool, kMaxPlayers> seen{};
        const bool draw_enabled = snap.in_game && cfg.enabled;
        const bool clutch = cfg.clutch_esp && is_clutch(snap);
        const bool paused = snap.in_game && !cfg.enabled;
        paused_alpha = animate ? exp_approach(paused_alpha, paused ? 1.0f : 0.0f, dt, 0.08f)
                               : (paused ? 1.0f : 0.0f);
        const bool radar_on = draw_enabled && cfg.radar;
        radar_alpha = animate ? exp_approach(radar_alpha, radar_on ? 1.0f : 0.0f, dt, 0.10f)
                              : (radar_on ? 1.0f : 0.0f);
        const bool spectators_on = draw_enabled && cfg.spectators && snap.spectator_count > 0;
        spectator_alpha = animate ? exp_approach(spectator_alpha, spectators_on ? 1.0f : 0.0f, dt, 0.10f)
                                  : (spectators_on ? 1.0f : 0.0f);
        const bool economy_on = draw_enabled && cfg.enemy_economy;
        economy_alpha = animate ? exp_approach(economy_alpha, economy_on ? 1.0f : 0.0f, dt, 0.10f)
                                : (economy_on ? 1.0f : 0.0f);
        const bool table_on = draw_enabled && cfg.player_table && !player_table_rows(snap).empty();
        table_alpha = animate ? exp_approach(table_alpha, table_on ? 1.0f : 0.0f, dt, 0.10f)
                              : (table_on ? 1.0f : 0.0f);
        const bool match_on = draw_enabled && cfg.round_hud && snap.match.valid;
        match_alpha = animate ? exp_approach(match_alpha, match_on ? 1.0f : 0.0f, dt, 0.10f)
                              : (match_on ? 1.0f : 0.0f);
        const bool match_status_on = draw_enabled && cfg.round_hud && match_status_visible(snap.match);
        match_status_alpha = animate
                                 ? exp_approach(match_status_alpha, match_status_on ? 1.0f : 0.0f, dt, 0.10f)
                                 : (match_status_on ? 1.0f : 0.0f);
        const bool summary_on = draw_enabled && cfg.match_summary && match_over_visible(snap.match);
        summary_alpha = animate ? exp_approach(summary_alpha, summary_on ? 1.0f : 0.0f, dt, 0.10f)
                                : (summary_on ? 1.0f : 0.0f);
        const int re_winner = round_end_winner(snap.match);
        const bool re_on = draw_enabled && cfg.round_end && re_winner != 0 &&
                           !snap.match.freeze && !snap.match.warmup;
        if (re_on) {
            const int key = snap.match.round_number * 8 + re_winner;
            if (!round_end_active || round_end_key != key) {
                round_end_age = 0.0f;
                round_end_key = key;
            }
            round_end_age += dt;
            round_end_active = true;
        } else {
            round_end_active = false;
            round_end_age = 0.0f;
        }
        const bool re_show = re_on && round_end_age < kRoundEndSeconds;
        round_end_alpha = animate ? exp_approach(round_end_alpha, re_show ? 1.0f : 0.0f, dt, 0.08f)
                                  : (re_show ? 1.0f : 0.0f);
        // 1.37.0: round MVP from the MVP count going up at round end.
        if (snap.match.valid && !snap.match.warmup && snap.match.round_number > 0) {
            if (mvp_valid && mvp_round != snap.match.round_number) {
                mvp_valid = false;
                mvp_name[0] = '\0';
                mvp_reason = -1;
            }
            for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
                const PlayerEsp& p = snap.players[i];
                if (p.mvps < 0) continue;
                if (mvps_seen[i] && p.mvps > prev_mvps[i]) {
                    std::snprintf(mvp_name, sizeof(mvp_name), "%s", p.name);
                    mvp_reason = p.mvp_reason;
                    mvp_round = snap.match.round_number;
                    mvp_valid = mvp_name[0] != '\0';
                }
                prev_mvps[i] = p.mvps;
                mvps_seen[i] = true;
            }
            if (snap.local_mvps >= 0) {
                if (local_mvps_seen && snap.local_mvps > prev_local_mvps) {
                    std::snprintf(mvp_name, sizeof(mvp_name), "%s", snap.local_name);
                    mvp_reason = snap.local_mvp_reason;
                    mvp_round = snap.match.round_number;
                    mvp_valid = mvp_name[0] != '\0';
                }
                prev_local_mvps = snap.local_mvps;
                local_mvps_seen = true;
            }
        } else {
            mvp_valid = false;
            mvp_name[0] = '\0';
            mvp_reason = -1;
        }
        const bool history_on =
            draw_enabled && cfg.round_history && !round_history_items(snap.match).empty();
        history_alpha = animate ? exp_approach(history_alpha, history_on ? 1.0f : 0.0f, dt, 0.10f)
                                : (history_on ? 1.0f : 0.0f);
        const bool utility_on = draw_enabled && cfg.team_utility && team_utility_visible(snap);
        utility_alpha = animate ? exp_approach(utility_alpha, utility_on ? 1.0f : 0.0f, dt, 0.10f)
                                : (utility_on ? 1.0f : 0.0f);
        const bool round_damage_on = draw_enabled && cfg.round_damage && round_damage_visible(snap);
        round_damage_alpha = animate
                                 ? exp_approach(round_damage_alpha, round_damage_on ? 1.0f : 0.0f, dt, 0.10f)
                                 : (round_damage_on ? 1.0f : 0.0f);
        const bool speed_on = draw_enabled && cfg.movement_hud && snap.has_local;
        speed_hud_alpha = animate ? exp_approach(speed_hud_alpha, speed_on ? 1.0f : 0.0f, dt, 0.10f)
                                  : (speed_on ? 1.0f : 0.0f);
        if (!draw_enabled) {
            hitmarker_show = false;
            hitmarker_age = 0.0f;
            hitmarker_kill = false;
            heard_alpha = 0.0f;
            for (int i = 0; i < kMaxPlayers; ++i) {
                sound_pulse[i] = 0.0f;
                sound_kind[i] = kSoundStep;
                sound_has_emit[i] = false;
                sound_has_scoped[i] = false;
                sound_has_reloading[i] = false;
                sound_has_shots[i] = false;
                heard_active[i] = false;
            }
        } else {
            for (int i = 0; i < kMaxPlayers; ++i) {
                if (sound_pulse[i] > 0.0f) {
                    sound_pulse[i] = std::max(0.0f, sound_pulse[i] - dt / kSoundPulseSeconds);
                }
                if (heard_active[i]) {
                    heard_age[i] += dt;
                    if (heard_age[i] >= kHeardListSeconds) heard_active[i] = false;
                }
            }
        }

        // 1.29.0: event log transitions and aging.
        if (!draw_enabled) {
            event_count = 0;
            event_alpha = 0.0f;
            has_last_round = false;
            last_round = 0;
            event_bomb_valid = false;
            event_bomb_defused = false;
            event_bomb_blow = 0.0f;
            has_last_local_alive = false;
            last_local_alive = false;
            last_death_time.fill(0.0f);
            kill_count = 0;
            kill_feed_alpha = 0.0f;
            last_local_death_time = 0.0f;
            event_bomb_dropped = false;
            has_event_bomb_dropped = false;
        } else {
            int keep = 0;
            for (int i = 0; i < event_count; ++i) {
                events[i].age += dt;
                if (events[i].age < kEventLogSeconds) {
                    if (keep != i) events[keep] = events[i];
                    ++keep;
                }
            }
            event_count = keep;
            for (int i = 0; i < kill_count; ++i) kills[i].age += dt;
            if (snap.match.valid && snap.match.round_number > 0) {
                if (!has_last_round || snap.match.round_number != last_round) {
                    if (has_last_round) {
                        event_count = 0;
                        last_death_time.fill(0.0f);
                        kill_count = 0;
                        last_local_death_time = 0.0f;
                        event_bomb_dropped = false;
                        has_event_bomb_dropped = false;
                    }
                    last_round = snap.match.round_number;
                    has_last_round = true;
                    add_event(round_event_text(last_round), Rgba{245, 247, 250, 255});
                }
            }
            if (snap.bomb.valid && !event_bomb_valid) {
                add_event(bomb_planted_text(snap.bomb.site), Rgba{255, 150, 70, 255});
            }
            if (snap.bomb.defused && !event_bomb_defused) {
                add_event(L"C4 DEFUSED", Rgba{86, 224, 122, 255});
            }
            if (!snap.bomb.valid && event_bomb_valid && !event_bomb_defused &&
                snap.curtime >= event_bomb_blow - 0.05f) {
                add_event(L"C4 EXPLODED", Rgba{255, 90, 90, 255});
            }
            event_bomb_valid = snap.bomb.valid;
            event_bomb_defused = snap.bomb.defused;
            event_bomb_blow = snap.bomb.blow_time;
            // 1.37.0: C4 dropped and picked up rows from m_bBombDropped.
            if (snap.match.have_bomb_dropped && snap.match.valid && !snap.match.warmup) {
                if (!has_event_bomb_dropped) {
                    event_bomb_dropped = snap.match.bomb_dropped;
                    has_event_bomb_dropped = true;
                } else if (snap.match.bomb_dropped && !event_bomb_dropped) {
                    add_event(L"C4 DROPPED", Rgba{255, 150, 70, 255});
                    event_bomb_dropped = true;
                } else if (!snap.match.bomb_dropped && event_bomb_dropped) {
                    if (!snap.bomb.valid) add_event(L"C4 PICKED UP", Rgba{255, 150, 70, 255});
                    event_bomb_dropped = false;
                }
            } else {
                has_event_bomb_dropped = false;
                event_bomb_dropped = false;
            }
            if (has_last_local_alive && last_local_alive && !snap.local_alive) {
                if (snap.has_local_dead) {
                    add_event(death_event_text("YOU", snap.local_dead.headshot,
                                               snap.local_dead.weapon,
                                               snap.local_dead.killer_distance,
                                               snap.local_dead.killer_health),
                              Rgba{255, 90, 90, 255});
                } else {
                    add_event(L"YOU DIED", Rgba{255, 90, 90, 255});
                }
            }
            last_local_alive = snap.local_alive;
            has_last_local_alive = true;
            for (int i = 0; i < snap.dead_count && i < kMaxPlayers; ++i) {
                const DeadEsp& d = snap.dead[i];
                if (d.index < 0 || d.index >= kMaxPlayers) continue;
                if (d.death_time > last_death_time[d.index] + 0.01f &&
                    snap.curtime - d.death_time <= 1.5f) {
                    last_death_time[d.index] = d.death_time;
                    add_event(death_event_text(d.name, d.headshot, d.weapon),
                              d.teammate ? Rgba{111, 211, 255, 255} : Rgba{255, 90, 90, 255});
                    add_kill(d);
                }
            }
            if (snap.has_local_dead &&
                snap.local_dead.death_time > last_local_death_time + 0.01f &&
                snap.curtime - snap.local_dead.death_time <= 1.5f) {
                last_local_death_time = snap.local_dead.death_time;
                add_kill(snap.local_dead);
            }
        }
        const bool events_on = draw_enabled && cfg.event_log && event_count > 0;
        event_alpha = animate ? exp_approach(event_alpha, events_on ? 1.0f : 0.0f, dt, 0.08f)
                              : (events_on ? 1.0f : 0.0f);
        const bool kills_on = draw_enabled && cfg.kill_feed && kill_count > 0;
        kill_feed_alpha = animate ? exp_approach(kill_feed_alpha, kills_on ? 1.0f : 0.0f, dt, 0.08f)
                                  : (kills_on ? 1.0f : 0.0f);

        std::array<bool, kMaxPlayers> arrow_seen{};
        std::array<bool, kMaxPlayers> sound_in_snap{};
        for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
            const PlayerEsp& p = snap.players[i];
            if (p.index < 0 || p.index >= kMaxPlayers) continue;
            const int idx = p.index;
            sound_in_snap[idx] = true;
            // 1.26.0: sound events for every enemy, also off-screen.
            // 1.27.0: gunfire is a sound too, and events feed the heard list.
            if (draw_enabled && !p.teammate && p.health > 0) {
                auto sound_event = [&](int kind) {
                    sound_pulse[idx] = 1.0f;
                    sound_kind[idx] = kind;
                    heard_active[idx] = true;
                    heard_age[idx] = 0.0f;
                    heard_kind[idx] = kind;
                    heard_dist[idx] = units_to_meters(distance_3d(p.origin, snap.local_origin));
                    std::snprintf(heard_name[idx], sizeof(heard_name[idx]), "%s", p.name);
                };
                if (p.emit_sound_time > 0.0f) {
                    if (sound_has_emit[idx] && p.emit_sound_time != sound_last_emit[idx]) {
                        sound_event(kSoundStep);
                    }
                    sound_last_emit[idx] = p.emit_sound_time;
                    sound_has_emit[idx] = true;
                } else if (!sound_has_emit[idx]) {
                    sound_last_emit[idx] = 0.0f;
                    sound_has_emit[idx] = true;
                }
                if (p.scoped) {
                    if (sound_has_scoped[idx] && !sound_last_scoped[idx]) sound_event(kSoundScope);
                    sound_last_scoped[idx] = true;
                    sound_has_scoped[idx] = true;
                } else {
                    sound_last_scoped[idx] = false;
                    sound_has_scoped[idx] = true;
                }
                const bool reload_sound = p.reloading && !p.stealth_reload;
                if (reload_sound) {
                    if (sound_has_reloading[idx] && !sound_last_reloading[idx]) sound_event(kSoundReload);
                    sound_last_reloading[idx] = true;
                    sound_has_reloading[idx] = true;
                } else {
                    sound_last_reloading[idx] = false;
                    sound_has_reloading[idx] = true;
                }
                if (p.shots_fired >= 0) {
                    if (sound_has_shots[idx] && p.shots_fired > sound_last_shots[idx]) {
                        sound_event(kSoundShot);
                    }
                    sound_last_shots[idx] = p.shots_fired;
                    sound_has_shots[idx] = true;
                }
            } else if (p.health <= 0) {
                heard_active[idx] = false;
            }
            // 1.18.0: remember the last spotted spot of each enemy for the radar.
            if (p.spotted && !p.teammate) {
                last_seen[p.index].pos = p.origin;
                last_seen[p.index].head = p.head;
                last_seen[p.index].time = snap.curtime;
                last_seen[p.index].valid = true;
            }
            const float dist = distance_3d(p.origin, snap.local_origin);
            const bool in_range = dist <= cfg.max_distance;
            Vec2 feet{};
            Vec2 eye{};
            const bool projected = snap.view.world_to_screen(p.origin, W, H, feet) &&
                                   snap.view.world_to_screen(p.head, W, H, eye);
            const BoxGeometry box = projected ? compute_box(feet, eye, W, H) : BoxGeometry{};
            const bool heard = cfg.sound_arrows && sound_pulse[idx] > 0.01f;
            const bool known = legit_known(p, sound_pulse[idx], cfg.legit_mode && !clutch);
            const bool arrow_wanted = draw_enabled && in_range && !p.teammate && cfg.show_enemies &&
                                      known && (!cfg.spotted_only || clutch || p.spotted || heard) &&
                                      !box.visible;
            arrow_seen[p.index] = true;
            if (!animate) {
                arrow_alpha[p.index] = arrow_wanted ? 1.0f : 0.0f;
            } else {
                arrow_alpha[p.index] =
                    exp_approach(arrow_alpha[p.index], arrow_wanted ? 1.0f : 0.0f, dt, 0.08f);
            }
            if (!draw_enabled) continue;
            if (p.teammate && !cfg.show_team) continue;
            if (!p.teammate && !cfg.show_enemies) continue;
            if (!in_range) continue;
            if (cfg.spotted_only && !p.teammate && !p.spotted && !clutch) continue;
            if (!known) continue;
            if (!projected || !box.visible) continue;

            seen[p.index] = true;
            PlayerAnim& a = players[p.index];
            const bool fresh = !a.active;
            a.active = true;
            a.player = p;
            a.box = box;
            a.sound_pulse = sound_pulse[p.index];
            a.sound_kind = sound_kind[p.index];

            // 1.22.0: floating damage number when an enemy loses health.
            // 1.25.0: teammates never show damage numbers or hitmarkers.
            if (!p.teammate && a.has_last_health && p.health < a.last_health) {
                a.damage_amount = a.last_health - p.health;
                a.damage_age = 0.0f;
                a.damage_show = true;
                const bool kill = p.health <= 0;
                if (kill || !hitmarker_show || !hitmarker_kill) {
                    hitmarker_show = true;
                    hitmarker_age = 0.0f;
                    hitmarker_kill = kill;
                }
            }
            a.last_health = p.health;
            a.has_last_health = true;
            if (a.damage_show) {
                a.damage_age += dt;
                if (a.damage_age >= kDamagePopupSeconds) a.damage_show = false;
            }

            // 1.24.0: bullet tracer when the shots counter rises.
            if (p.shots_fired >= 0) {
                if (a.has_last_shots && p.shots_fired > a.last_shots_fired && p.has_angles) {
                    a.tracer_origin = p.head;
                    a.tracer_dir = look_dir(p.pitch, p.yaw);
                    a.tracer_age = 0.0f;
                    a.tracer_show = true;
                }
                a.last_shots_fired = p.shots_fired;
                a.has_last_shots = true;
            }
            if (a.tracer_show) {
                a.tracer_age += dt;
                if (a.tracer_age >= kTracerSeconds) a.tracer_show = false;
            }

            // 1.25.0: movement speed from the position history.
            const float raw_speed = a.speed_tracker.push(p.origin, snap.curtime);
            a.speed = animate ? exp_approach(a.speed, raw_speed, dt, 0.05f) : raw_speed;
            a.player.speed = a.speed;

            // 1.20.0: smoke between you and the enemy, and the re-fire timer.
            a.player.behind_smoke = smoke_between(snap, snap.local_origin, p.origin);
            if (p.firing) {
                const float delay = refire_delay(p.weapon_id);
                if (delay > 0.0f) a.refire_until = snap.curtime + delay;
            }
            a.player.refire_remaining = std::max(0.0f, a.refire_until - snap.curtime);

            const float target_health = clamp01(static_cast<float>(p.health) / 100.0f);
            const float target_armor = clamp01(static_cast<float>(p.armor) / 100.0f);
            const float target_spotted = (cfg.spotted_color && !p.teammate && p.spotted) ? 1.0f : 0.0f;
            if (!animate) {
                a.alpha = 1.0f;
                a.health_frac = target_health;
                a.health_trail = target_health;
                a.armor_frac = target_armor;
                a.spotted_mix = target_spotted;
                a.fire_glow = p.firing ? 1.0f : 0.0f;
            } else {
                a.alpha = exp_approach(fresh ? 0.0f : a.alpha, 1.0f, dt, 0.055f);
                if (fresh || !a.has_health || std::fabs(target_health - a.health_frac) > 0.5f) {
                    a.health_frac = target_health;
                    a.health_trail = target_health;
                } else {
                    a.health_frac = exp_approach(a.health_frac, target_health, dt, 0.09f);
                    if (target_health >= a.health_trail) {
                        a.health_trail = target_health;
                    } else {
                        a.health_trail = exp_approach(a.health_trail, target_health, dt, 0.35f);
                    }
                }
                if (fresh || !a.has_armor || std::fabs(target_armor - a.armor_frac) > 0.5f) {
                    a.armor_frac = target_armor;
                } else {
                    a.armor_frac = exp_approach(a.armor_frac, target_armor, dt, 0.09f);
                }
                a.spotted_mix = fresh ? target_spotted : exp_approach(a.spotted_mix, target_spotted, dt, 0.08f);
                a.fire_glow = p.firing ? 1.0f : a.fire_glow * std::exp(-dt / 0.16f);
            }
            a.has_health = true;
            a.has_armor = true;

            // 1.17.0: ghost trail: keep the last 8 feet spots, one every 0.25 s.
            if (cfg.trails) {
                if (a.trail_count == 0) {
                    a.trail[0] = p.origin;
                    a.trail_count = 1;
                    a.trail_timer = 0.0f;
                } else {
                    a.trail_timer += dt;
                    if (a.trail_timer >= kTrailInterval &&
                        distance_3d(a.trail[0], p.origin) > kTrailMinMove) {
                        const int n = std::min(a.trail_count, kMaxTrailPoints - 1);
                        for (int t = n; t > 0; --t) a.trail[t] = a.trail[t - 1];
                        a.trail[0] = p.origin;
                        if (a.trail_count < kMaxTrailPoints) ++a.trail_count;
                        a.trail_timer = 0.0f;
                    }
                }
            } else {
                a.trail_count = 0;
                a.trail_timer = 0.0f;
            }

            const bool flags[kMaxChips] = {p.flashed, p.scoped, p.defusing,
                                           p.reloading || p.stealth_reload, p.has_c4 || p.planting,
                                           p.has_kit, p.aiming_at_you, p.pin_pulled, p.walking,
                                           p.health > 0 && p.health <= kLowHealth,
                                           a.player.behind_smoke, a.player.refire_remaining > 0.05f,
                                           p.armor <= 0 && p.health > 0,
                                           cfg.callout && p.place[0] != '\0', p.airborne,
                                           p.hurt, p.tagged, p.resume_zoom,
                                           p.boost_remaining > 0.05f, p.grabbing_hostage,
                                           p.burning, p.gun_game_immunity, p.dominated,
                                           p.dominating_me, p.ducking, p.buying,
                                           p.bomb_zone != 0};
            for (int c = 0; c < kMaxChips; ++c) {
                const bool on = c == 6 ? (cfg.status_flags && cfg.aim_warning && flags[c])
                                       : (cfg.status_flags && flags[c]);
                const float target = on ? 1.0f : 0.0f;
                if (!animate) {
                    a.chip_alpha[c] = target;
                    a.chip_slide[c] = target;
                } else {
                    a.chip_alpha[c] = exp_approach(a.chip_alpha[c], target, dt, 0.06f);
                    a.chip_slide[c] = exp_approach(a.chip_slide[c], target, dt, 0.07f);
                }
            }
        }

        bool any_heard = false;
        for (int idx = 0; idx < kMaxPlayers; ++idx) {
            if (!sound_in_snap[idx]) {
                sound_has_emit[idx] = false;
                sound_has_scoped[idx] = false;
                sound_has_reloading[idx] = false;
                sound_has_shots[idx] = false;
                heard_active[idx] = false;
            }
            if (heard_active[idx]) any_heard = true;
            if (!arrow_seen[idx]) {
                if (!animate) {
                    arrow_alpha[idx] = 0.0f;
                } else {
                    arrow_alpha[idx] = exp_approach(arrow_alpha[idx], 0.0f, dt, 0.08f);
                }
            }
            PlayerAnim& a = players[idx];
            if (!a.active || seen[idx]) continue;
            if (!animate) {
                a = PlayerAnim{};
                continue;
            }
            a.alpha = exp_approach(a.alpha, 0.0f, dt, 0.085f);
            a.fire_glow *= std::exp(-dt / 0.16f);
            a.sound_pulse = std::max(0.0f, a.sound_pulse - dt / kSoundPulseSeconds);
            a.has_last_health = false;
            a.damage_show = false;
            a.has_last_shots = false;
            a.tracer_show = false;
            a.speed_tracker.reset();
            a.speed = 0.0f;
            a.player.speed = 0.0f;
            for (int c = 0; c < kMaxChips; ++c) {
                a.chip_alpha[c] = exp_approach(a.chip_alpha[c], 0.0f, dt, 0.06f);
                a.chip_slide[c] = exp_approach(a.chip_slide[c], 0.0f, dt, 0.07f);
            }
            if (a.alpha < 0.02f) a = PlayerAnim{};
        }

        // 1.27.0: heard list card fade.
        const bool heard_on = draw_enabled && cfg.heard_list && any_heard;
        heard_alpha = animate ? exp_approach(heard_alpha, heard_on ? 1.0f : 0.0f, dt, 0.08f)
                              : (heard_on ? 1.0f : 0.0f);

        // 1.25.0: age the hitmarker. A kill stays red until a new hit.
        if (hitmarker_show) {
            hitmarker_age += dt;
            if (hitmarker_age >= kHitmarkerSeconds) {
                hitmarker_show = false;
                hitmarker_age = 0.0f;
                hitmarker_kill = false;
            }
        }

        // 1.25.0: local player speed and the 3 s graph for the movement HUD.
        // 1.31.0: jump take-off speed, air gain and the 3 s hold after landing.
        if (draw_enabled && snap.has_local) {
            const float raw_speed = local_speed_tracker.push(snap.local_origin, snap.curtime);
            local_speed = animate ? exp_approach(local_speed, raw_speed, dt, 0.05f) : raw_speed;
            speed_sample_timer += dt;
            while (speed_sample_timer >= kSpeedSampleInterval) {
                speed_sample_timer -= kSpeedSampleInterval;
                if (speed_graph_count < kSpeedSamples) {
                    speed_graph[speed_graph_count++] = local_speed;
                } else {
                    for (int i = 1; i < kSpeedSamples; ++i) speed_graph[i - 1] = speed_graph[i];
                    speed_graph[kSpeedSamples - 1] = local_speed;
                }
            }
            if (!snap.local_alive) {
                jump_airborne = false;
                jump_initialized = false;
                jump_takeoff_speed = 0.0f;
                jump_gain = 0.0f;
                jump_hold = 0.0f;
            } else if (!jump_initialized) {
                jump_initialized = true;
                jump_airborne = !snap.local_on_ground;
                if (jump_airborne) jump_takeoff_speed = local_speed;
                jump_gain = 0.0f;
                jump_hold = 0.0f;
            } else if (jump_airborne && snap.local_on_ground) {
                jump_airborne = false;
                jump_hold = kJumpHoldSeconds;
            } else if (!jump_airborne && !snap.local_on_ground) {
                jump_airborne = true;
                jump_takeoff_speed = local_speed;
                jump_gain = 0.0f;
                jump_hold = 0.0f;
            }
            if (jump_airborne) {
                jump_gain = local_speed - jump_takeoff_speed;
            } else if (jump_hold > 0.0f) {
                jump_hold = std::max(0.0f, jump_hold - dt);
            }
        } else {
            local_speed_tracker.reset();
            local_speed = 0.0f;
            speed_graph_count = 0;
            speed_sample_timer = 0.0f;
            jump_airborne = false;
            jump_initialized = false;
            jump_takeoff_speed = 0.0f;
            jump_gain = 0.0f;
            jump_hold = 0.0f;
        }

        // 1.22.0: projectile trails follow grenades in the air.
        for (WorldTrail& wt : world_trails) wt.seen = false;
        if (draw_enabled && cfg.projectile_trails) {
            for (int i = 0; i < snap.world_count && i < kMaxWorldEsp; ++i) {
                const WorldEsp& w = snap.world[i];
                if (w.id == 0 || !world_trail_kind(w.kind, w.active_effect)) continue;
                WorldTrail* trail = nullptr;
                for (WorldTrail& wt : world_trails) {
                    if (wt.id == w.id) {
                        trail = &wt;
                        break;
                    }
                }
                if (trail == nullptr) {
                    for (WorldTrail& wt : world_trails) {
                        if (wt.id == 0) {
                            wt = WorldTrail{};
                            wt.id = w.id;
                            wt.kind = w.kind;
                            trail = &wt;
                            break;
                        }
                    }
                }
                if (trail == nullptr) continue;
                trail->seen = true;
                trail->hold = 0.0f;
                trail->kind = w.kind;
                if (trail->count == 0) {
                    trail->pts[0] = w.origin;
                    trail->count = 1;
                    trail->timer = 0.0f;
                } else {
                    trail->timer += dt;
                    if (trail->timer >= kWorldTrailInterval &&
                        distance_3d(trail->pts[0], w.origin) > kWorldTrailMinMove) {
                        const int n = std::min(trail->count, kMaxWorldTrailPoints - 1);
                        for (int p = n; p > 0; --p) trail->pts[p] = trail->pts[p - 1];
                        trail->pts[0] = w.origin;
                        if (trail->count < kMaxWorldTrailPoints) ++trail->count;
                        trail->timer = 0.0f;
                    }
                }
            }
        }
        for (WorldTrail& wt : world_trails) {
            if (wt.id == 0 || wt.seen) continue;
            wt.hold += dt;
            if (wt.hold > kWorldTrailHoldSeconds) wt = WorldTrail{};
        }

        const bool bomb_on = draw_enabled && cfg.bomb && snap.bomb.valid;
        const bool bomb_live = bomb_on && !snap.bomb.defused;
        const bool bomb_defused = bomb_on && snap.bomb.defused;
        if (bomb_live) {
            last_bomb = snap.bomb;
            last_curtime = snap.curtime;
            const char* dn = snap.bomb.being_defused ? find_defuser_name(snap) : "";
            std::snprintf(defuser_name, sizeof(defuser_name), "%s", dn);
            defused_hold = 0.0f;
            bomb_alpha = animate ? exp_approach(bomb_alpha, 1.0f, dt, 0.07f) : 1.0f;
        } else if (bomb_defused && defused_hold < kBombDefusedHold) {
            last_bomb = snap.bomb;
            last_curtime = snap.curtime;
            defuser_name[0] = '\0';
            defused_hold += dt;
            bomb_alpha = animate ? exp_approach(bomb_alpha, 1.0f, dt, 0.07f) : 1.0f;
        } else {
            defuser_name[0] = '\0';
            if (!bomb_defused) defused_hold = 0.0f;
            if (!animate) {
                bomb_alpha = 0.0f;
            } else {
                bomb_alpha = exp_approach(bomb_alpha, 0.0f, dt, 0.09f);
                if (bomb_alpha < 0.02f) bomb_alpha = 0.0f;
            }
        }
    }
};

// 1.11.0: header target count. Teammates are not targets.
inline int count_targets(const EspAnimator& anim) {
    int n = 0;
    for (int i = 0; i < kMaxPlayers; ++i) {
        const PlayerAnim& a = anim.players[i];
        if (a.active && a.alpha > 0.5f && !a.player.teammate) ++n;
    }
    return n;
}

// 1.19.0: focus target: the enemy whose box center is nearest the crosshair.
inline constexpr float kFocusRange = 260.0f;

inline int focus_target_index(const EspAnimator& anim, float W, float H,
                              float max_dist = kFocusRange) {
    if (!(W > 0.0f) || !(H > 0.0f) || !(max_dist > 0.0f)) return -1;
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;
    int best = -1;
    float best_d = max_dist;
    for (int i = 0; i < kMaxPlayers; ++i) {
        const PlayerAnim& a = anim.players[i];
        if (!a.active || a.alpha <= 0.01f) continue;
        if (a.player.teammate) continue;
        if (!a.box.visible) continue;
        const float bx = a.box.left + a.box.width * 0.5f;
        const float by = a.box.top + a.box.height * 0.5f;
        const float dx = bx - cx;
        const float dy = by - cy;
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d <= max_dist && (best < 0 || d < best_d)) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

}  // namespace wraith
