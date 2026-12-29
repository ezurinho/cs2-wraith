#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace wraith {

struct Rgba {
    uint8_t r = 255;
    uint8_t g = 255;
    uint8_t b = 255;
    uint8_t a = 255;
};

struct Config {
    bool enabled = true;

    bool show_enemies = true;
    bool show_team = false;
    bool box = false;
    bool corner_box = true;
    bool skeleton = true;
    bool health_bar = true;
    bool armor_bar = false;
    bool ammo_bar = false;       // 1.13.0: thin clip bar under the box (Advanced)
    bool name = true;
    bool weapon = true;
    bool weapon_icons = true;    // 1.12.0: weapon group icon before the weapon name
    bool distance = true;
    bool money = false;
    bool ping = false;
    bool snapline = false;
    bool spotted_color = true;
    bool bomb = true;
    bool bomb_marker = true;     // 1.8.0: marker on the planted or dropped C4
    bool grenades = true;        // 1.8.0: grenades in the air, smoke and fire timers
    bool offscreen_arrows = true;  // 1.8.0: edge arrows for enemies outside the view
    bool radar = true;           // 1.9.0: top-right radar (Advanced mode)
    bool kits = true;            // 1.9.0: marker on a dropped defuse kit (Advanced mode)
    bool look_lines = true;      // 1.10.0: line showing where a player looks (Advanced)
    bool aim_warning = true;     // 1.10.0: AIMING chip when an enemy looks at you (Advanced)
    bool spectators = true;      // 1.10.0: list of players watching you (Advanced)
    bool radar_rotate = true;    // 1.10.0: radar turns with the player, else north up
    bool radar_names = false;    // 1.12.0: player names next to the radar dots (Advanced)
    bool radar_look = true;      // 1.12.0: short look direction tick on the radar (Advanced)
    bool weapons = true;         // 1.11.0: markers on dropped weapons (Advanced)
    bool sound_esp = true;       // 1.14.0: footstep sound rings and radar pings (Advanced)
    bool death_markers = true;   // 1.15.0: marker at the spot where a player died (Advanced)
    bool spotted_only = false;   // 1.15.0: draw only enemies the game marks as spotted
    bool area_effects = true;    // 1.16.0: smoke radius and fire shape on screen (Advanced)
    bool radar_health = false;   // 1.16.0: health number next to the radar dots (Advanced)
    bool trails = false;         // 1.17.0: ghost trail behind each player (Advanced)
    bool nade_warning = true;    // 1.17.0: red warning on a close grenade about to pop (Advanced)
    bool radar_timers = true;    // 1.17.0: seconds left under smoke, fire and bomb on the radar (Advanced)
    bool radar_last_seen = true; // 1.18.0: last seen spot for hidden enemies on the radar (Advanced)
    bool spectator_mode = true;  // 1.18.0: camera mode next to each spectator name (Advanced)
    bool radar_square = false;   // 1.19.0: square radar frame instead of a circle (Advanced)
    bool focus_target = false;   // 1.19.0: pulsing halo on the enemy nearest your crosshair (Advanced)
    bool distance_fade = false;  // 1.20.0: fade far players down to 40% near max distance (Advanced)
    bool crosshair_fade = false; // 1.21.0: fade a player's ESP near the crosshair (Advanced)
    bool far_dot = false;        // 1.21.0: small dot and name for very far players (Advanced)
    bool damage_numbers = false; // 1.22.0: floating damage number when an enemy loses health (Advanced)
    bool projectile_trails = false; // 1.22.0: fading trail behind grenades in the air (Advanced)
    bool enemy_economy = false;  // 1.23.0: enemy team money and alive count pill (Advanced)
    bool bullet_tracers = false; // 1.24.0: fading tracer streak when a player shoots (Advanced)
    bool movement_hud = false;   // 1.25.0: bottom speed digits and 3 s speed graph (Advanced)
    bool player_speed = false;   // 1.25.0: movement speed next to each player (Advanced)
    bool radar_height = false;   // 1.25.0: above/below mark next to radar dots (Advanced)
    bool hitmarker = false;      // 1.25.0: crosshair hit mark when an enemy loses health (Advanced)
    bool head_dot = false;       // 1.26.0: dot on the center of each player's head (Advanced)
    bool velocity_vectors = false;  // 1.26.0: arrow that shows where a moving player runs (Advanced)
    bool sound_arrows = false;   // 1.26.0: edge arrows only for enemies you heard (Advanced)
    bool legit_mode = false;     // 1.27.0: show enemies only when spotted or heard (Simple + Advanced)
    bool heard_list = false;     // 1.27.0: bottom-left card with enemies you just heard (Advanced)
    bool arrow_info = false;     // 1.27.0: health and weapon on edge arrow labels (Advanced)
    bool round_hud = false;      // 1.28.0: top-center round, score, alive and timer card (Advanced)
    bool radar_sites = true;     // 1.28.0: A and B site letters on the radar (Advanced)
    bool callout = false;        // 1.28.0: map callout chip for each player (Advanced)
    bool radar_fov = false;      // 1.29.0: local view cone on the radar (Advanced)
    bool event_log = false;      // 1.29.0: bottom-right card with round, bomb and death events (Advanced)
    bool reserve_ammo = false;   // 1.29.0: show clip / reserve ammo in the info pill (Advanced)
    bool equipment = false;      // 1.30.0: equipment icon row under the box (Advanced)
    bool dropped_ammo = false;   // 1.30.0: clip / reserve ammo on dropped weapon markers (Advanced)
    bool radar_enemy_fov = false;  // 1.30.0: enemy view cones on the radar (Advanced)
    bool radar_map = false;        // 1.41.0: full-map radar from the game minimap bounds (Advanced)
    bool clutch_esp = false;       // 1.31.0: show all enemies when last alive on the team (Advanced)
    bool player_stats = false;     // 1.31.0: K/D/A in the info pill (Advanced)
    bool player_table = false;     // 1.32.0: compact player table card (Advanced)
    bool nade_predict = false;     // 1.33.0: grenade landing arc and ring (Advanced)
    bool last_seen = false;        // 1.33.0: last seen marker for hidden enemies (Advanced)
    bool round_end = false;        // 1.34.0: round end banner with winner and reason (Advanced)
    bool round_history = false;    // 1.34.0: last rounds strip under the round HUD (Advanced)
    bool table_stats = false;      // 1.34.0: ADR and HS% columns in the player table (Advanced)
    bool team_utility = false;     // 1.35.0: enemy utility pill (Advanced)
    bool round_damage = false;     // 1.35.0: round damage pill and banner line (Advanced)
    bool kill_feed = false;        // 1.36.0: persistent kill feed card (Advanced)
    bool show_fps = false;         // 1.38.0: overlay FPS in the header (Advanced)
    bool table_rank = false;       // 1.39.0: rank column in the player table (Advanced)
    bool match_summary = false;    // 1.40.0: match summary card at match over (Advanced)
    bool hostages = true;          // 1.43.0: hostage markers and HOSTAGES status (Advanced)
    bool nade_thrower = true;      // 1.44.0: thrower name on grenade and fire markers (Advanced)
    bool rescue_zones = true;      // 1.45.0: hostage rescue zone markers on screen, radar and map (Advanced)
    bool status_flags = true;   // 1.1.0: flashed / scoped / defusing / C4 chips
    bool firing_dot = true;     // 1.1.0: dot that lights while shots_fired rises
    bool animations = true;     // 1.2.0: fades, bar smoothing, firing glow, pulse
    bool auto_update = true;    // 1.3.0: check GitHub releases and update itself
    bool advanced_ui = false;   // 1.8.0: false = Simple, true = Advanced (saved as ui_mode)

    float max_distance = 3000.0f;
    float radar_range = 1800.0f;  // 1.10.0: radar world radius in game units
    float radar_size = 184.0f;    // 1.11.0: radar circle size in pixels
    int reader_hz = 120;
    int render_fps = 90;

    std::string toggle_key = "F8";
    std::string reload_key = "F9";
    std::string exit_key = "END";
    std::string update_key = "F10"; // 1.3.0: install a staged update and restart
    std::string mode_key = "F7";    // 1.8.0: switch Simple / Advanced

    Rgba enemy_color{255, 74, 74, 255};
    Rgba team_color{74, 168, 255, 255};
    Rgba visible_color{255, 216, 74, 255};
    Rgba text_color{242, 242, 242, 255};

    // Missing file -> written with defaults and returns true. Malformed file
    // -> false with err, leaving the caller to decide (startup refuses).
    bool load_or_create(const std::filesystem::path& file, std::string& err);
    bool load(const std::filesystem::path& file, std::string& err);
    bool save(const std::filesystem::path& file, std::string& err) const;
    // 1.46.0: config as pretty JSON text, shared by save() and the repo agent.
    std::string to_json() const;
};

// Change stamp for config.json: size and last write time.
struct FileStamp {
    bool exists = false;
    uintmax_t size = 0;
    int64_t mtime = 0;
    bool operator==(const FileStamp& other) const {
        return exists == other.exists && size == other.size && mtime == other.mtime;
    }
    bool operator!=(const FileStamp& other) const { return !(*this == other); }
};

FileStamp file_stamp(const std::filesystem::path& file);

// Waits for a changed file to stop changing before asking for a reload, so a
// half-written file is not parsed. Call poll() about every 250 ms.
struct ConfigWatcher {
    bool started = false;
    FileStamp seen{};
    FileStamp pending{};
    bool has_pending = false;
    int64_t pending_ms = 0;

    bool poll(const FileStamp& stamp, int64_t now_ms, int64_t settle_ms = 150);
};

// Keeps the F8 on/off state across a reload when the file's "enabled" value
// did not change. If the file changed "enabled", the file wins.
Config merge_reloaded_config(const Config& runtime, bool old_file_enabled, const Config& fresh);

// "F8" / "END" / "INSERT" ... -> VK code, 0 when unknown.
uint32_t vk_from_name(std::string_view name);

// "#RRGGBB" or "#RRGGBBAA" -> color. Returns false on malformed input.
bool parse_color(std::string_view text, Rgba& out);

}  // namespace wraith
