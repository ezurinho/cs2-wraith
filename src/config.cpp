#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <nlohmann/json.hpp>
#include <vector>

namespace wraith {
namespace {

using json = nlohmann::json;

// config.json is a few hundred bytes; refuse anything oversized before parse.
constexpr uintmax_t kMaxConfigBytes = 1u << 20;

struct KeyName {
    const char* name;
    uint32_t vk;
};

constexpr KeyName kKeys[] = {
    {"F1", 0x70},   {"F2", 0x71},   {"F3", 0x72},   {"F4", 0x73},
    {"F5", 0x74},   {"F6", 0x75},   {"F7", 0x76},   {"F8", 0x77},
    {"F9", 0x78},   {"F10", 0x79},  {"F11", 0x7A},  {"F12", 0x7B},
    {"INSERT", 0x2D}, {"DELETE", 0x2E}, {"HOME", 0x24}, {"END", 0x23},
    {"PGUP", 0x21}, {"PGDN", 0x22}, {"PAUSE", 0x13}, {"SCROLL", 0x91},
    {"TAB", 0x09},  {"CAPSLOCK", 0x14},
};

std::string upper(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return out;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string color_to_hex(const Rgba& c) {
    char buf[10]{};
    if (c.a == 255) {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", c.r, c.g, c.b);
    } else {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
    }
    return buf;
}

bool read_bool(const json& j, const char* key, bool& out) {
    const auto it = j.find(key);
    if (it == j.end()) return true;
    if (!it->is_boolean()) return false;
    out = it->get<bool>();
    return true;
}

bool read_color(const json& j, const char* key, Rgba& out) {
    const auto it = j.find(key);
    if (it == j.end()) return true;
    if (!it->is_string()) return false;
    return parse_color(it->get<std::string>(), out);
}

// 1.8.0: "simple" or "advanced" -> advanced_ui. Missing keeps the default.
bool read_mode(const json& j, const char* key, bool& advanced) {
    const auto it = j.find(key);
    if (it == j.end()) return true;
    if (!it->is_string()) return false;
    const std::string v = it->get<std::string>();
    if (v == "simple") {
        advanced = false;
        return true;
    }
    if (v == "advanced") {
        advanced = true;
        return true;
    }
    return false;
}

bool read_key(const json& j, const char* key, std::string& out) {
    const auto it = j.find(key);
    if (it == j.end()) return true;
    if (!it->is_string()) return false;
    const std::string name = upper(it->get<std::string>());
    if (vk_from_name(name) == 0) return false;
    out = name;
    return true;
}

bool read_int(const json& j, const char* key, int lo, int hi, int& out) {
    const auto it = j.find(key);
    if (it == j.end()) return true;
    if (!it->is_number_integer()) return false;
    const long long v = it->get<long long>();
    if (v < lo || v > hi) return false;
    out = static_cast<int>(v);
    return true;
}

}  // namespace

FileStamp file_stamp(const std::filesystem::path& file) {
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(file, ec);
    if (ec) return FileStamp{};
    const uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) return FileStamp{};
    FileStamp s;
    s.exists = true;
    s.size = size;
    s.mtime = static_cast<int64_t>(mtime.time_since_epoch().count());
    return s;
}

bool ConfigWatcher::poll(const FileStamp& stamp, int64_t now_ms, int64_t settle_ms) {
    if (!started) {
        started = true;
        seen = stamp;
        return false;
    }
    if (stamp == seen) {
        has_pending = false;
        return false;
    }
    if (!has_pending || stamp != pending) {
        pending = stamp;
        pending_ms = now_ms;
        has_pending = true;
        return false;
    }
    if (now_ms - pending_ms < settle_ms) return false;
    seen = stamp;
    has_pending = false;
    return true;
}

Config merge_reloaded_config(const Config& runtime, bool old_file_enabled, const Config& fresh) {
    Config out = fresh;
    if (fresh.enabled == old_file_enabled) out.enabled = runtime.enabled;
    return out;
}

uint32_t vk_from_name(std::string_view name) {
    const std::string key = upper(name);
    for (const auto& k : kKeys) {
        if (key == k.name) return k.vk;
    }
    return 0;
}

bool parse_color(std::string_view text, Rgba& out) {
    if (text.empty() || text.front() != '#') return false;
    const std::string_view body = text.substr(1);
    if (body.size() != 6 && body.size() != 8) return false;
    int digits[8]{};
    for (size_t i = 0; i < body.size(); ++i) {
        digits[i] = hex_digit(body[i]);
        if (digits[i] < 0) return false;
    }
    out.r = static_cast<uint8_t>(digits[0] * 16 + digits[1]);
    out.g = static_cast<uint8_t>(digits[2] * 16 + digits[3]);
    out.b = static_cast<uint8_t>(digits[4] * 16 + digits[5]);
    out.a = body.size() == 8 ? static_cast<uint8_t>(digits[6] * 16 + digits[7]) : 255;
    return true;
}

bool Config::load(const std::filesystem::path& file, std::string& err) {
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) {
        err = "cannot open " + file.string();
        return false;
    }
    if (size > kMaxConfigBytes) {
        err = "config.json: file too large";
        return false;
    }

    std::ifstream in(file, std::ios::binary);
    if (!in) {
        err = "cannot open " + file.string();
        return false;
    }
    json j;
    try {
        in >> j;
    } catch (const std::exception& e) {
        err = std::string("config.json parse error: ") + e.what();
        return false;
    }
    if (!j.is_object()) {
        err = "config.json: root must be an object";
        return false;
    }

    Config next = *this;
    const bool ok =
        read_bool(j, "enabled", next.enabled) &&
        read_bool(j, "show_enemies", next.show_enemies) &&
        read_bool(j, "show_team", next.show_team) &&
        read_bool(j, "box", next.box) &&
        read_bool(j, "corner_box", next.corner_box) &&
        read_bool(j, "skeleton", next.skeleton) &&
        read_bool(j, "health_bar", next.health_bar) &&
        read_bool(j, "armor_bar", next.armor_bar) &&
        read_bool(j, "ammo_bar", next.ammo_bar) &&                  // 1.13.0
        read_bool(j, "name", next.name) &&
        read_bool(j, "weapon", next.weapon) &&
        read_bool(j, "weapon_icons", next.weapon_icons) &&          // 1.12.0
        read_bool(j, "distance", next.distance) &&
        read_bool(j, "money", next.money) &&
        read_bool(j, "ping", next.ping) &&
        read_bool(j, "snapline", next.snapline) &&
        read_bool(j, "spotted_color", next.spotted_color) &&
        read_bool(j, "bomb", next.bomb) &&
        read_bool(j, "bomb_marker", next.bomb_marker) &&          // 1.8.0
        read_bool(j, "grenades", next.grenades) &&                // 1.8.0
        read_bool(j, "offscreen_arrows", next.offscreen_arrows) &&  // 1.8.0
        read_bool(j, "radar", next.radar) &&                        // 1.9.0
        read_bool(j, "kits", next.kits) &&                          // 1.9.0
        read_bool(j, "look_lines", next.look_lines) &&              // 1.10.0
        read_bool(j, "aim_warning", next.aim_warning) &&            // 1.10.0
        read_bool(j, "spectators", next.spectators) &&              // 1.10.0
        read_bool(j, "radar_rotate", next.radar_rotate) &&          // 1.10.0
        read_bool(j, "radar_names", next.radar_names) &&            // 1.12.0
        read_bool(j, "radar_look", next.radar_look) &&              // 1.12.0
        read_bool(j, "weapons", next.weapons) &&                    // 1.11.0
        read_bool(j, "sound_esp", next.sound_esp) &&                // 1.14.0
        read_bool(j, "death_markers", next.death_markers) &&        // 1.15.0
        read_bool(j, "spotted_only", next.spotted_only) &&          // 1.15.0
        read_bool(j, "area_effects", next.area_effects) &&          // 1.16.0
        read_bool(j, "radar_health", next.radar_health) &&          // 1.16.0
        read_bool(j, "trails", next.trails) &&                      // 1.17.0
        read_bool(j, "nade_warning", next.nade_warning) &&          // 1.17.0
        read_bool(j, "radar_timers", next.radar_timers) &&          // 1.17.0
        read_bool(j, "radar_last_seen", next.radar_last_seen) &&    // 1.18.0
        read_bool(j, "spectator_mode", next.spectator_mode) &&      // 1.18.0
        read_bool(j, "radar_square", next.radar_square) &&          // 1.19.0
        read_bool(j, "focus_target", next.focus_target) &&          // 1.19.0
        read_bool(j, "distance_fade", next.distance_fade) &&        // 1.20.0
        read_bool(j, "crosshair_fade", next.crosshair_fade) &&      // 1.21.0
        read_bool(j, "far_dot", next.far_dot) &&                    // 1.21.0
        read_bool(j, "damage_numbers", next.damage_numbers) &&      // 1.22.0
        read_bool(j, "projectile_trails", next.projectile_trails) &&  // 1.22.0
        read_bool(j, "enemy_economy", next.enemy_economy) &&          // 1.23.0
        read_bool(j, "bullet_tracers", next.bullet_tracers) &&        // 1.24.0
        read_bool(j, "movement_hud", next.movement_hud) &&            // 1.25.0
        read_bool(j, "player_speed", next.player_speed) &&            // 1.25.0
        read_bool(j, "radar_height", next.radar_height) &&            // 1.25.0
        read_bool(j, "hitmarker", next.hitmarker) &&                  // 1.25.0
        read_bool(j, "head_dot", next.head_dot) &&                    // 1.26.0
        read_bool(j, "velocity_vectors", next.velocity_vectors) &&    // 1.26.0
        read_bool(j, "sound_arrows", next.sound_arrows) &&            // 1.26.0
        read_bool(j, "legit_mode", next.legit_mode) &&                // 1.27.0
        read_bool(j, "heard_list", next.heard_list) &&                // 1.27.0
        read_bool(j, "arrow_info", next.arrow_info) &&                // 1.27.0
        read_bool(j, "round_hud", next.round_hud) &&                  // 1.28.0
        read_bool(j, "radar_sites", next.radar_sites) &&              // 1.28.0
        read_bool(j, "callout", next.callout) &&                      // 1.28.0
        read_bool(j, "radar_fov", next.radar_fov) &&                  // 1.29.0
        read_bool(j, "event_log", next.event_log) &&                  // 1.29.0
        read_bool(j, "reserve_ammo", next.reserve_ammo) &&            // 1.29.0
        read_bool(j, "equipment", next.equipment) &&                  // 1.30.0
        read_bool(j, "dropped_ammo", next.dropped_ammo) &&            // 1.30.0
        read_bool(j, "radar_enemy_fov", next.radar_enemy_fov) &&      // 1.30.0
        read_bool(j, "radar_map", next.radar_map) &&                  // 1.41.0
        read_bool(j, "clutch_esp", next.clutch_esp) &&                // 1.31.0
        read_bool(j, "player_stats", next.player_stats) &&            // 1.31.0
        read_bool(j, "player_table", next.player_table) &&            // 1.32.0
        read_bool(j, "nade_predict", next.nade_predict) &&            // 1.33.0
        read_bool(j, "last_seen", next.last_seen) &&                  // 1.33.0
        read_bool(j, "round_end", next.round_end) &&                  // 1.34.0
        read_bool(j, "round_history", next.round_history) &&          // 1.34.0
        read_bool(j, "table_stats", next.table_stats) &&              // 1.34.0
        read_bool(j, "team_utility", next.team_utility) &&            // 1.35.0
        read_bool(j, "round_damage", next.round_damage) &&            // 1.35.0
        read_bool(j, "kill_feed", next.kill_feed) &&                  // 1.36.0
        read_bool(j, "show_fps", next.show_fps) &&                    // 1.38.0
        read_bool(j, "table_rank", next.table_rank) &&                // 1.39.0
        read_bool(j, "match_summary", next.match_summary) &&          // 1.40.0
        read_bool(j, "hostages", next.hostages) &&                    // 1.43.0
        read_bool(j, "nade_thrower", next.nade_thrower) &&            // 1.44.0
        read_bool(j, "rescue_zones", next.rescue_zones) &&            // 1.45.0
        read_bool(j, "status_flags", next.status_flags) &&  // 1.1.0
        read_bool(j, "firing_dot", next.firing_dot) &&      // 1.1.0
        read_bool(j, "animations", next.animations) &&      // 1.2.0
        read_bool(j, "auto_update", next.auto_update) &&    // 1.3.0
        read_mode(j, "ui_mode", next.advanced_ui) &&        // 1.8.0
        read_int(j, "reader_hz", 30, 1000, next.reader_hz) &&
        read_int(j, "render_fps", 30, 360, next.render_fps) &&
        read_key(j, "toggle_key", next.toggle_key) &&
        read_key(j, "reload_key", next.reload_key) &&
        read_key(j, "exit_key", next.exit_key) &&
        read_key(j, "update_key", next.update_key) &&
        read_key(j, "mode_key", next.mode_key) &&           // 1.8.0
        read_color(j, "enemy_color", next.enemy_color) &&
        read_color(j, "team_color", next.team_color) &&
        read_color(j, "visible_color", next.visible_color) &&
        read_color(j, "text_color", next.text_color);

    if (!ok) {
        err = "config.json: malformed or out-of-range value";
        return false;
    }
    if (j.contains("max_distance")) {
        const auto& md = j["max_distance"];
        if (!md.is_number()) {
            err = "config.json: max_distance must be a number";
            return false;
        }
        const float v = md.get<float>();
        if (!(v >= 100.0f && v <= 10000.0f)) {
            err = "config.json: max_distance out of range (100..10000)";
            return false;
        }
        next.max_distance = v;
    }
    if (j.contains("radar_range")) {
        const auto& rr = j["radar_range"];
        if (!rr.is_number()) {
            err = "config.json: radar_range must be a number";
            return false;
        }
        const float v = rr.get<float>();
        if (!(v >= 600.0f && v <= 4000.0f)) {
            err = "config.json: radar_range out of range (600..4000)";
            return false;
        }
        next.radar_range = v;
    }
    if (j.contains("radar_size")) {
        const auto& rs = j["radar_size"];
        if (!rs.is_number()) {
            err = "config.json: radar_size must be a number";
            return false;
        }
        const float v = rs.get<float>();
        if (!(v >= 140.0f && v <= 260.0f)) {
            err = "config.json: radar_size out of range (140..260)";
            return false;
        }
        next.radar_size = v;
    }
    *this = next;
    return true;
}

std::string Config::to_json() const {
    json j = {
        {"enabled", enabled},
        {"show_enemies", show_enemies},
        {"show_team", show_team},
        {"box", box},
        {"corner_box", corner_box},
        {"skeleton", skeleton},
        {"health_bar", health_bar},
        {"armor_bar", armor_bar},
        {"ammo_bar", ammo_bar},                  // 1.13.0
        {"name", name},
        {"weapon", weapon},
        {"weapon_icons", weapon_icons},          // 1.12.0
        {"distance", distance},
        {"money", money},
        {"ping", ping},
        {"snapline", snapline},
        {"spotted_color", spotted_color},
        {"bomb", bomb},
        {"bomb_marker", bomb_marker},          // 1.8.0
        {"grenades", grenades},                // 1.8.0
        {"offscreen_arrows", offscreen_arrows},  // 1.8.0
        {"radar", radar},                        // 1.9.0
        {"kits", kits},                          // 1.9.0
        {"look_lines", look_lines},              // 1.10.0
        {"aim_warning", aim_warning},            // 1.10.0
        {"spectators", spectators},              // 1.10.0
        {"radar_rotate", radar_rotate},          // 1.10.0
        {"radar_names", radar_names},            // 1.12.0
        {"radar_look", radar_look},              // 1.12.0
        {"radar_range", radar_range},            // 1.10.0
        {"weapons", weapons},                    // 1.11.0
        {"sound_esp", sound_esp},                // 1.14.0
        {"death_markers", death_markers},        // 1.15.0
        {"spotted_only", spotted_only},          // 1.15.0
        {"area_effects", area_effects},          // 1.16.0
        {"radar_health", radar_health},          // 1.16.0
        {"trails", trails},                      // 1.17.0
        {"nade_warning", nade_warning},          // 1.17.0
        {"radar_timers", radar_timers},          // 1.17.0
        {"radar_last_seen", radar_last_seen},    // 1.18.0
        {"spectator_mode", spectator_mode},      // 1.18.0
        {"radar_square", radar_square},          // 1.19.0
        {"focus_target", focus_target},          // 1.19.0
        {"distance_fade", distance_fade},        // 1.20.0
        {"crosshair_fade", crosshair_fade},      // 1.21.0
        {"far_dot", far_dot},                    // 1.21.0
        {"damage_numbers", damage_numbers},      // 1.22.0
        {"projectile_trails", projectile_trails},  // 1.22.0
        {"enemy_economy", enemy_economy},        // 1.23.0
        {"bullet_tracers", bullet_tracers},      // 1.24.0
        {"movement_hud", movement_hud},          // 1.25.0
        {"player_speed", player_speed},          // 1.25.0
        {"radar_height", radar_height},          // 1.25.0
        {"hitmarker", hitmarker},                // 1.25.0
        {"head_dot", head_dot},                  // 1.26.0
        {"velocity_vectors", velocity_vectors},  // 1.26.0
        {"sound_arrows", sound_arrows},          // 1.26.0
        {"legit_mode", legit_mode},              // 1.27.0
        {"heard_list", heard_list},              // 1.27.0
        {"arrow_info", arrow_info},              // 1.27.0
        {"round_hud", round_hud},                // 1.28.0
        {"radar_sites", radar_sites},            // 1.28.0
        {"callout", callout},                    // 1.28.0
        {"radar_fov", radar_fov},                // 1.29.0
        {"event_log", event_log},                // 1.29.0
        {"reserve_ammo", reserve_ammo},          // 1.29.0
        {"equipment", equipment},                // 1.30.0
        {"dropped_ammo", dropped_ammo},          // 1.30.0
        {"radar_enemy_fov", radar_enemy_fov},    // 1.30.0
        {"radar_map", radar_map},                // 1.41.0
        {"clutch_esp", clutch_esp},              // 1.31.0
        {"player_stats", player_stats},          // 1.31.0
        {"player_table", player_table},          // 1.32.0
        {"nade_predict", nade_predict},          // 1.33.0
        {"last_seen", last_seen},                // 1.33.0
        {"round_end", round_end},                // 1.34.0
        {"round_history", round_history},        // 1.34.0
        {"table_stats", table_stats},            // 1.34.0
        {"team_utility", team_utility},          // 1.35.0
        {"round_damage", round_damage},          // 1.35.0
        {"kill_feed", kill_feed},                // 1.36.0
        {"show_fps", show_fps},                  // 1.38.0
        {"table_rank", table_rank},              // 1.39.0
        {"match_summary", match_summary},        // 1.40.0
        {"hostages", hostages},                  // 1.43.0
        {"nade_thrower", nade_thrower},          // 1.44.0
        {"rescue_zones", rescue_zones},          // 1.45.0
        {"radar_size", radar_size},              // 1.11.0
        {"status_flags", status_flags},  // 1.1.0
        {"firing_dot", firing_dot},      // 1.1.0
        {"animations", animations},      // 1.2.0
        {"auto_update", auto_update},    // 1.3.0
        {"ui_mode", advanced_ui ? "advanced" : "simple"},  // 1.8.0
        {"max_distance", max_distance},
        {"reader_hz", reader_hz},
        {"render_fps", render_fps},
        {"toggle_key", toggle_key},
        {"reload_key", reload_key},
        {"exit_key", exit_key},
        {"update_key", update_key},
        {"mode_key", mode_key},          // 1.8.0
        {"enemy_color", color_to_hex(enemy_color)},
        {"team_color", color_to_hex(team_color)},
        {"visible_color", color_to_hex(visible_color)},
        {"text_color", color_to_hex(text_color)},
    };
    return j.dump(2);
}

bool Config::save(const std::filesystem::path& file, std::string& err) const {
    std::error_code ec;
    if (!file.parent_path().empty()) {
        std::filesystem::create_directories(file.parent_path(), ec);
    }
    const auto tmp = file.parent_path() / (file.filename().string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            err = "cannot write " + tmp.string();
            return false;
        }
        out << to_json() << '\n';
        if (!out.good()) {
            err = "write failed for " + tmp.string();
            return false;
        }
    }
    std::filesystem::rename(tmp, file, ec);
    if (ec) {
        std::filesystem::remove(file, ec);
        std::filesystem::rename(tmp, file, ec);
    }
    if (ec) {
        err = "cannot replace " + file.string() + ": " + ec.message();
        return false;
    }
    return true;
}

bool Config::load_or_create(const std::filesystem::path& file, std::string& err) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        return save(file, err);
    }
    return load(file, err);
}

}  // namespace wraith
