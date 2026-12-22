#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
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

// Move current toward target for a time step. tau is the time to cover
// about 63% of the gap. No jumps, no overshoot.
inline float exp_approach(float current, float target, float dt, float tau) {
    if (dt <= 0.0f || tau <= 0.0f) return current;
    const float k = 1.0f - std::exp(-dt / tau);
    return current + (target - current) * k;
}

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

struct ChipDef {
    const wchar_t* label;
    Rgba color;
    int slot = 0;  // 0 flash, 1 scoped, 2 defusing, 3 reload (indexes PlayerAnim::chip_alpha)
};

inline int player_chips(const PlayerEsp& p, bool enabled, ChipDef out[4]) {
    if (!enabled) return 0;
    int n = 0;
    if (p.flashed) out[n++] = ChipDef{L"FLASH", Rgba{255, 190, 74, 255}, 0};
    if (p.scoped) out[n++] = ChipDef{L"SCOPED", Rgba{111, 211, 255, 255}, 1};
    if (p.defusing) out[n++] = ChipDef{L"DEFUSING", Rgba{255, 107, 94, 255}, 2};
    if (p.reloading) out[n++] = ChipDef{L"RELOAD", Rgba{186, 170, 255, 255}, 3};
    return n;
}

enum class InfoRole { Primary, Accent, Muted };

struct InfoSegment {
    std::wstring text;
    InfoRole role = InfoRole::Primary;
};

inline std::vector<InfoSegment> info_segments(const PlayerEsp& p, const Config& cfg, float dist) {
    std::vector<InfoSegment> out;
    if (cfg.weapon && p.weapon[0] != '\0') {
        out.push_back({widen_ascii(p.weapon), InfoRole::Primary});
        if (p.clip >= 0) out.push_back({std::to_wstring(p.clip), InfoRole::Accent});
    }
    if (cfg.distance) {
        wchar_t buf[32]{};
        std::swprintf(buf, 32, L"%.0fm", dist);
        out.push_back({buf, InfoRole::Muted});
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

// Part of the fuse or defuse time that is left (0..1).
inline float bomb_progress(const BombEsp& b, float curtime) {
    if (b.defused) return 1.0f;
    if (b.being_defused) return clamp01(defuse_remaining(b, curtime) / bomb_defuse_length(b));
    return clamp01(bomb_remaining(b, curtime) / bomb_timer_length(b));
}

inline std::wstring bomb_title(const BombEsp& b) {
    if (b.defused) return L"DEFUSED";
    if (b.being_defused) return L"DEFUSING";
    return b.site == 1 ? L"C4 \u00B7 SITE B" : L"C4 \u00B7 SITE A";
}

inline std::wstring bomb_time_text(const BombEsp& b, float curtime) {
    if (b.defused) return L"0.0s";
    wchar_t buf[32]{};
    const float left = b.being_defused ? defuse_remaining(b, curtime) : bomb_remaining(b, curtime);
    std::swprintf(buf, 32, L"%.1fs", left);
    return buf;
}

inline bool bomb_urgent(const BombEsp& b, float curtime) {
    if (b.defused) return false;
    if (b.being_defused) return true;
    return bomb_remaining(b, curtime) <= 5.0f;
}

// How long the DEFUSED card stays before it fades out.
inline constexpr float kBombDefusedHold = 2.5f;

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
    float chip_alpha[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float chip_slide[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    bool has_health = false;
    bool has_armor = false;
};

// Visual state for one player, keyed by controller slot. Fades players in
// and out, moves bars smoothly, blends the spotted color, fades the firing
// glow and slides chips. With cfg.animations off, every value jumps to target.
struct EspAnimator {
    std::array<PlayerAnim, kMaxPlayers> players{};
    BombEsp last_bomb{};
    float last_curtime = 0.0f;
    float bomb_alpha = 0.0f;
    float defused_hold = 0.0f;
    float time = 0.0f;

    void reset() { *this = EspAnimator{}; }

    void update(const Snapshot& snap, const Config& cfg, float W, float H, float dt) {
        const bool animate = cfg.animations;
        dt = std::clamp(dt, 0.0f, 0.1f);
        time += dt;
        std::array<bool, kMaxPlayers> seen{};
        const bool draw_enabled = snap.in_game && cfg.enabled;

        for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
            const PlayerEsp& p = snap.players[i];
            if (p.index < 0 || p.index >= kMaxPlayers) continue;
            if (!draw_enabled) continue;
            if (p.teammate && !cfg.show_team) continue;
            if (!p.teammate && !cfg.show_enemies) continue;
            const float dist = distance_3d(p.origin, snap.local_origin);
            if (dist > cfg.max_distance) continue;
            Vec2 feet{};
            Vec2 eye{};
            if (!snap.view.world_to_screen(p.origin, W, H, feet)) continue;
            if (!snap.view.world_to_screen(p.head, W, H, eye)) continue;
            const BoxGeometry box = compute_box(feet, eye, W, H);
            if (!box.visible) continue;

            seen[p.index] = true;
            PlayerAnim& a = players[p.index];
            const bool fresh = !a.active;
            a.active = true;
            a.player = p;
            a.box = box;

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

            const bool flags[4] = {p.flashed, p.scoped, p.defusing, p.reloading};
            for (int c = 0; c < 4; ++c) {
                const float target = (cfg.status_flags && flags[c]) ? 1.0f : 0.0f;
                if (!animate) {
                    a.chip_alpha[c] = target;
                    a.chip_slide[c] = target;
                } else {
                    a.chip_alpha[c] = exp_approach(a.chip_alpha[c], target, dt, 0.06f);
                    a.chip_slide[c] = exp_approach(a.chip_slide[c], target, dt, 0.07f);
                }
            }
        }

        for (int idx = 0; idx < kMaxPlayers; ++idx) {
            PlayerAnim& a = players[idx];
            if (!a.active || seen[idx]) continue;
            if (!animate) {
                a = PlayerAnim{};
                continue;
            }
            a.alpha = exp_approach(a.alpha, 0.0f, dt, 0.085f);
            a.fire_glow *= std::exp(-dt / 0.16f);
            for (int c = 0; c < 4; ++c) {
                a.chip_alpha[c] = exp_approach(a.chip_alpha[c], 0.0f, dt, 0.06f);
                a.chip_slide[c] = exp_approach(a.chip_slide[c], 0.0f, dt, 0.07f);
            }
            if (a.alpha < 0.02f) a = PlayerAnim{};
        }

        const bool bomb_on = draw_enabled && cfg.bomb && snap.bomb.valid;
        const bool bomb_live = bomb_on && !snap.bomb.defused;
        const bool bomb_defused = bomb_on && snap.bomb.defused;
        if (bomb_live) {
            last_bomb = snap.bomb;
            last_curtime = snap.curtime;
            defused_hold = 0.0f;
            bomb_alpha = animate ? exp_approach(bomb_alpha, 1.0f, dt, 0.07f) : 1.0f;
        } else if (bomb_defused && defused_hold < kBombDefusedHold) {
            last_bomb = snap.bomb;
            last_curtime = snap.curtime;
            defused_hold += dt;
            bomb_alpha = animate ? exp_approach(bomb_alpha, 1.0f, dt, 0.07f) : 1.0f;
        } else {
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

}  // namespace wraith
