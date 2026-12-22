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
    bool name = true;
    bool weapon = true;
    bool distance = true;
    bool money = false;
    bool ping = false;
    bool snapline = false;
    bool spotted_color = true;
    bool bomb = true;
    bool status_flags = true;   // 1.1.0: flashed / scoped / defusing / C4 chips
    bool firing_dot = true;     // 1.1.0: dot that lights while shots_fired rises
    bool animations = true;     // 1.2.0: fades, bar smoothing, firing glow, pulse
    bool auto_update = true;    // 1.3.0: check GitHub releases and update itself

    float max_distance = 3000.0f;
    int reader_hz = 120;
    int render_fps = 90;

    std::string toggle_key = "F8";
    std::string reload_key = "F9";
    std::string exit_key = "END";
    std::string update_key = "F10"; // 1.3.0: install a staged update and restart

    Rgba enemy_color{255, 74, 74, 255};
    Rgba team_color{74, 168, 255, 255};
    Rgba visible_color{255, 216, 74, 255};
    Rgba text_color{242, 242, 242, 255};

    // Missing file -> written with defaults and returns true. Malformed file
    // -> false with err, leaving the caller to decide (startup refuses).
    bool load_or_create(const std::filesystem::path& file, std::string& err);
    bool load(const std::filesystem::path& file, std::string& err);
    bool save(const std::filesystem::path& file, std::string& err) const;
};

// "F8" / "END" / "INSERT" ... -> VK code, 0 when unknown.
uint32_t vk_from_name(std::string_view name);

// "#RRGGBB" or "#RRGGBBAA" -> color. Returns false on malformed input.
bool parse_color(std::string_view text, Rgba& out);

}  // namespace wraith
