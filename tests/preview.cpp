// Preview tool: draws a fake scene with the same esp_render code as the live
// overlay and saves it as a PNG. No game, no window.

#include <windows.h>

#include <objidl.h>
#include <gdiplus.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "esp_render.hpp"
#include "esp_style.hpp"
#include "update.hpp"

using namespace Gdiplus;
using namespace wraith;

namespace {

constexpr float kW = 1920.0f;
constexpr float kH = 1080.0f;

int get_encoder_clsid(const WCHAR* format, CLSID* clsid) {
    UINT num = 0;
    UINT size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    std::vector<BYTE> buf(size);
    auto* info = reinterpret_cast<ImageCodecInfo*>(buf.data());
    GetImageEncoders(num, size, info);
    for (UINT i = 0; i < num; ++i) {
        if (wcscmp(info[i].MimeType, format) == 0) {
            *clsid = info[i].Clsid;
            return static_cast<int>(i);
        }
    }
    return -1;
}

Vec3 world_at(float sx, float sy, float z) {
    return Vec3{2.0f * sx / kW - 1.0f, 1.0f - 2.0f * sy / kH, z * kUnitsPerMeter};
}

void draw_mock_background(Graphics& g) {
    LinearGradientBrush sky(PointF(0, 0), PointF(0, kH * 0.55f), Color(255, 118, 158, 205),
                            Color(255, 222, 208, 182));
    g.FillRectangle(&sky, 0.0f, 0.0f, kW, kH * 0.55f);
    LinearGradientBrush ground(PointF(0, kH * 0.55f), PointF(0, kH), Color(255, 190, 164, 118),
                               Color(255, 96, 80, 58));
    g.FillRectangle(&ground, 0.0f, kH * 0.55f, kW, kH * 0.45f);

    SolidBrush white(Color(255, 240, 238, 230));
    g.FillRectangle(&white, kW * 0.06f, kH * 0.34f, kW * 0.18f, kH * 0.30f);
    SolidBrush dark(Color(255, 26, 24, 24));
    g.FillRectangle(&dark, kW * 0.58f, kH * 0.30f, kW * 0.16f, kH * 0.42f);
    SolidBrush crate(Color(255, 122, 92, 54));
    g.FillRectangle(&crate, kW * 0.30f, kH * 0.62f, kW * 0.12f, kH * 0.16f);
    SolidBrush crate2(Color(255, 78, 62, 42));
    g.FillRectangle(&crate2, kW * 0.78f, kH * 0.58f, kW * 0.14f, kH * 0.22f);
    SolidBrush sun(Color(255, 255, 250, 230));
    g.FillEllipse(&sun, kW * 0.40f, kH * 0.08f, 90.0f, 90.0f);
}

void set_text(char* dst, std::size_t size, const char* text) {
    std::snprintf(dst, size, "%s", text);
}

PlayerEsp make_player(int index, const char* name, const char* weapon, int clip, int health, int armor,
                      int team, bool teammate, float cx, float top, float bottom, float dist) {
    PlayerEsp p{};
    p.index = index;
    set_text(p.name, sizeof(p.name), name);
    set_text(p.weapon, sizeof(p.weapon), weapon);
    p.clip = clip;
    p.health = health;
    p.armor = armor;
    p.team = team;
    p.teammate = teammate;
    p.ping = 12 + index * 7;
    p.money = 800 + index * 650;

    const float eye_to_feet = (bottom - top) / 1.1f;
    const float eye_y = top + eye_to_feet * 0.10f;
    p.origin = world_at(cx, bottom, dist);
    p.head = world_at(cx, eye_y, dist);

    const float width = std::clamp((bottom - top) * 0.42f, 8.0f, 220.0f);
    const float left = cx - width * 0.5f;
    struct BonePt {
        int id;
        float nx;
        float ny;
    };
    const BonePt layout[] = {
        {1, 0.50f, 0.52f},  {3, 0.50f, 0.44f},  {4, 0.50f, 0.36f},  {23, 0.50f, 0.28f},
        {6, 0.50f, 0.22f},  {7, 0.50f, 0.13f},  {9, 0.36f, 0.25f},  {10, 0.28f, 0.38f},
        {11, 0.24f, 0.50f}, {13, 0.64f, 0.25f}, {14, 0.72f, 0.38f}, {15, 0.76f, 0.50f},
        {17, 0.42f, 0.55f}, {18, 0.40f, 0.74f}, {19, 0.38f, 0.94f}, {20, 0.58f, 0.55f},
        {21, 0.60f, 0.74f}, {22, 0.62f, 0.94f},
    };
    for (const auto& bp : layout) {
        p.bones[bp.id] = world_at(left + bp.nx * width, top + bp.ny * (bottom - top), dist);
    }
    p.has_bones = true;
    return p;
}

Snapshot make_scene(bool alt, bool with_team = false) {
    Snapshot snap;
    snap.in_game = true;
    snap.view.m[0] = snap.view.m[5] = snap.view.m[10] = snap.view.m[15] = 1.0f;
    snap.curtime = 100.0f;
    snap.local_team = 2;
    snap.has_local = true;
    snap.local_alive = true;
    snap.local_origin = Vec3{0.0f, 0.0f, 0.0f};
    snap.local_has_info = true;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "YOU");
    snap.local_health = 100;
    snap.local_armor = 100;
    snap.local_money = 4750;
    snap.local_ping = 12;
    snap.local_kills = 10;
    snap.local_deaths = 6;
    snap.local_assists = 4;
    std::snprintf(snap.local_weapon, sizeof(snap.local_weapon), "AK-47");

    auto add = [&](PlayerEsp p) {
        p.shots_fired = 0;
        snap.players[snap.player_count++] = p;
    };

    PlayerEsp p1 = make_player(0, "Vitaliy", "AK-47", 30, 100, 100, 3, false, 300.0f, 250.0f, 640.0f, 24.0f);
    p1.weapon_id = 7;
    p1.reserve_ammo = 90;
    p1.has_kit = true;
    p1.has_helmet = true;
    p1.utility = kUtilHe | kUtilFlash | kUtilSmoke | kUtilKit;
    p1.kills = 12;
    p1.deaths = 8;
    p1.assists = 3;
    add(p1);
    PlayerEsp p2 = make_player(1, "s1mple", "AWP", 5, 60, 80, 3, false, 760.0f, 330.0f, 600.0f, 41.0f);
    p2.weapon_id = 9;
    p2.reserve_ammo = 30;
    p2.spotted = true;
    p2.scoped = true;
    p2.utility = kUtilFlash | kUtilSmoke;
    p2.kills = 9;
    p2.deaths = 5;
    p2.assists = 2;
    add(p2);
    PlayerEsp p3 = make_player(2, "device", "M4A1-S", 20, 64, 100, 3, false, 1180.0f, 300.0f, 700.0f, 12.0f);
    p3.weapon_id = 60;
    p3.reserve_ammo = 80;
    p3.defusing = true;
    p3.has_kit = true;
    p3.utility = kUtilSmoke | kUtilMolotov | kUtilKit;
    p3.kills = 7;
    p3.deaths = 6;
    p3.assists = 4;
    add(p3);
    PlayerEsp p4 = make_player(3, "NiKo", "DEAGLE", 7, 45, 0, 3, false, 1620.0f, 420.0f, 620.0f, 33.0f);
    p4.weapon_id = 1;
    p4.reserve_ammo = 35;
    p4.flashed = true;
    p4.utility = kUtilHe | kUtilFlash;
    p4.kills = 4;
    p4.deaths = 9;
    p4.assists = 1;
    add(p4);
    PlayerEsp p5 = make_player(4, "ropz", "C4", -1, 100, 0, 3, false, 980.0f, 520.0f, 590.0f, 52.0f);
    p5.weapon_id = 49;
    p5.has_c4 = true;
    p5.planting = true;
    p5.utility = kUtilC4 | kUtilSmoke;
    p5.kills = 2;
    p5.deaths = 7;
    p5.assists = 0;
    add(p5);

    if (alt || with_team) {
        PlayerEsp tm = make_player(5, "rofl", "M4A4", 25, 100, 100, 2, true, 520.0f, 420.0f, 760.0f, 9.0f);
        tm.weapon_id = 16;
        tm.reserve_ammo = 100;
        tm.has_kit = true;
        tm.utility = kUtilFlash | kUtilSmoke | kUtilKit;
        tm.kills = 6;
        tm.deaths = 6;
        tm.assists = 5;
        add(tm);
    }

    snap.bomb.valid = true;
    snap.bomb.ticking = true;
    snap.bomb.site = 0;
    snap.bomb.origin = world_at(1300.0f, 780.0f, 20.0f);
    if (alt) {
        snap.bomb.being_defused = true;
        snap.bomb.defuse_countdown = snap.curtime + 4.2f;
        snap.bomb.defuse_length = 5.0f;
        snap.bomb.blow_time = snap.curtime + 6.1f;
    } else {
        snap.bomb.blow_time = snap.curtime + 12.4f;
    }
    return snap;
}

// 1.9.0: spread the scene over the radar range (1800 units) and keep the
// same screen view by dividing the view matrix x/y scale.
void scale_scene(Snapshot& snap, float k) {
    auto scale_xy = [k](Vec3& v) {
        v.x *= k;
        v.y *= k;
    };
    for (int i = 0; i < snap.player_count; ++i) {
        PlayerEsp& p = snap.players[i];
        scale_xy(p.origin);
        scale_xy(p.head);
        for (int b = 0; b < kBoneCount; ++b) scale_xy(p.bones[b]);
    }
    scale_xy(snap.local_origin);
    scale_xy(snap.bomb.origin);
    if (snap.sites.have_a) scale_xy(snap.sites.a);
    if (snap.sites.have_b) scale_xy(snap.sites.b);
    for (int i = 0; i < snap.world_count; ++i) {
        scale_xy(snap.world[i].origin);
        for (int c = 0; c < snap.world[i].fire_cells && c < kMaxFireCells; ++c) {
            scale_xy(snap.world[i].fire_pos[c]);
        }
    }
    for (int i = 0; i < snap.dead_count; ++i) scale_xy(snap.dead[i].origin);
    for (int i = 0; i < snap.rescue.count && i < kMaxRescueZones; ++i) scale_xy(snap.rescue.pos[i]);
    snap.view.m[0] /= k;
    snap.view.m[5] /= k;
}

void aim_player_at_local(PlayerEsp& p, const Vec3& local_eye) {
    const float dx = local_eye.x - p.head.x;
    const float dy = local_eye.y - p.head.y;
    const float dz = local_eye.z - p.head.z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(len > 0.01f)) return;
    p.pitch = -std::asin(dz / len) * 180.0f / 3.14159265f;
    p.yaw = std::atan2(dy, dx) * 180.0f / 3.14159265f;
    p.has_angles = true;
    p.aiming_at_you = true;
}

}  // namespace

int main(int argc, char** argv) {
    std::filesystem::path out_path = "preview.png";
    bool alt = false;
    bool no_bg = false;
    bool idle = false;
    bool update = false;
    bool defused = false;
    bool late = false;
    bool four_k = false;
    bool paused = false;
    bool world = false;
    bool dropped = false;
    bool advanced = false;
    bool radar = false;
    bool radar_fixed = false;
    bool radar_names = false;
    bool kit = false;
    bool look = false;
    bool spectators = false;
    bool weapons = false;
    bool ammo = false;
    bool chips = false;
    bool flash_timer = false;
    bool walk = false;
    bool sound = false;
    bool death = false;
    bool spotted = false;
    bool areas = false;
    bool radar_health = false;
    bool trails = false;
    bool nade_warning = false;
    bool last_seen = false;
    bool radar_square = false;
    bool focus_target = false;
    bool smoke_chip = false;
    bool refire = false;
    bool distance_fade = false;
    bool crosshair_fade = false;
    bool far_dot = false;
    bool damage_numbers = false;
    bool projectile_trails = false;
    bool economy = false;
    bool bomb_arrow = false;
    bool bullet_tracers = false;
    bool speed = false;
    bool hitmarker = false;
    bool radar_height = false;
    bool head_dot = false;
    bool velocity = false;
    bool sound_arrows = false;
    bool legit_mode = false;
    bool heard_list = false;
    bool arrow_info = false;
    bool round_hud = false;
    bool round_freeze = false;
    bool radar_sites = false;
    bool callout = false;
    bool air = false;
    bool plant_timer = false;
    bool radar_fov = false;
    bool event_log = false;
    bool reserve_ammo = false;
    bool equipment = false;
    bool dropped_ammo = false;
    bool death_weapon = false;
    bool radar_enemy_fov = false;
    bool radar_map = false;
    bool state_chips = false;
    bool burning = false;
    bool immune = false;
    bool bot_tag = false;
    bool domination = false;
    bool jump = false;
    bool clutch = false;
    bool stats = false;
    bool table = false;
    bool nade_predict = false;
    bool last_seen_screen = false;
    bool round_end = false;
    bool round_history = false;
    bool table_stats = false;
    bool table_rank = false;
    bool match_summary = false;
    bool table_clan = false;
    bool round_history_halves = false;
    bool team_utility = false;
    bool team_utility_none = false;
    bool round_damage = false;
    bool round_damage_speed = false;
    bool round_end_damage = false;
    bool utility_stack = false;
    bool kill_feed = false;
    bool kill_feed_radar = false;
    bool you_died = false;
    bool match_point = false;
    bool overtime = false;
    bool round_end_mvp = false;
    bool bomb_events = false;
    bool radar_aim = false;
    bool match_over = false;
    bool match_paused = false;
    bool timeout = false;
    bool hurt = false;
    bool tagged = false;
    bool fps = false;
    bool duck = false;
    bool buying = false;
    bool zone = false;
    bool hostages = false;
    bool warmup = false;
    bool nade_thrower = false;
    bool rescue_zones = false;
    bool agent = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--alt") alt = true;
        else if (a == "--no-bg") no_bg = true;
        else if (a == "--idle") idle = true;
        else if (a == "--update") update = true;
        else if (a == "--defused") defused = true;
        else if (a == "--late") late = true;
        else if (a == "--4k") four_k = true;
        else if (a == "--paused") paused = true;
        else if (a == "--world") world = true;
        else if (a == "--dropped") dropped = true;
        else if (a == "--advanced") advanced = true;
        else if (a == "--radar") radar = true;
        else if (a == "--radar-fixed") radar_fixed = true;
        else if (a == "--radar-names") {
            radar = true;
            radar_names = true;
        }
        else if (a == "--kit") kit = true;
        else if (a == "--look") look = true;
        else if (a == "--spectators") spectators = true;
        else if (a == "--weapons") weapons = true;
        else if (a == "--ammo") ammo = true;
        else if (a == "--chips") chips = true;
        else if (a == "--flash") flash_timer = true;
        else if (a == "--walk") walk = true;
        else if (a == "--sound") sound = true;
        else if (a == "--death") death = true;
        else if (a == "--spotted") spotted = true;
        else if (a == "--areas") areas = true;
        else if (a == "--radar-health") {
            radar = true;
            radar_names = true;
            radar_health = true;
        }
        else if (a == "--trails") trails = true;
        else if (a == "--nade-warning") {
            radar = true;
            nade_warning = true;
        }
        else if (a == "--last-seen") {
            radar = true;
            spotted = true;
            last_seen = true;
        }
        else if (a == "--radar-square") {
            radar = true;
            radar_square = true;
        }
        else if (a == "--focus") focus_target = true;
        else if (a == "--smoke") smoke_chip = true;
        else if (a == "--refire") refire = true;
        else if (a == "--distance-fade") distance_fade = true;
        else if (a == "--crosshair-fade") crosshair_fade = true;
        else if (a == "--far-dot") far_dot = true;
        else if (a == "--damage-numbers") damage_numbers = true;
        else if (a == "--projectile-trails") projectile_trails = true;
        else if (a == "--economy") economy = true;
        else if (a == "--bomb-arrow") bomb_arrow = true;
        else if (a == "--bullet-tracers") bullet_tracers = true;
        else if (a == "--speed") speed = true;
        else if (a == "--hitmarker") hitmarker = true;
        else if (a == "--radar-height") radar_height = true;
        else if (a == "--head-dot") head_dot = true;
        else if (a == "--velocity") velocity = true;
        else if (a == "--sound-arrows") sound_arrows = true;
        else if (a == "--legit") legit_mode = true;
        else if (a == "--heard-list") heard_list = true;
        else if (a == "--arrow-info") arrow_info = true;
        else if (a == "--round-hud") round_hud = true;
        else if (a == "--round-freeze") round_freeze = true;
        else if (a == "--radar-sites") {
            radar = true;
            radar_sites = true;
        }
        else if (a == "--callout") callout = true;
        else if (a == "--air") air = true;
        else if (a == "--plant-timer") plant_timer = true;
        else if (a == "--radar-fov") {
            radar = true;
            radar_fixed = true;
            radar_fov = true;
        }
        else if (a == "--event-log") event_log = true;
        else if (a == "--reserve-ammo") reserve_ammo = true;
        else if (a == "--equipment") equipment = true;
        else if (a == "--dropped-ammo") {
            weapons = true;
            dropped_ammo = true;
        }
        else if (a == "--death-weapon") {
            death = true;
            event_log = true;
            death_weapon = true;
        }
        else if (a == "--radar-enemy-fov") {
            radar = true;
            radar_fixed = true;
            radar_enemy_fov = true;
        }
        else if (a == "--radar-map") {
            radar = true;
            radar_map = true;
            radar_names = true;
            radar_sites = true;
            radar_fov = true;
        }
        else if (a == "--state-chips") state_chips = true;
        else if (a == "--burning") burning = true;
        else if (a == "--immune") immune = true;
        else if (a == "--bot-tag") bot_tag = true;
        else if (a == "--domination") domination = true;
        else if (a == "--jump") jump = true;
        else if (a == "--clutch") clutch = true;
        else if (a == "--stats") stats = true;
        else if (a == "--table") table = true;
        else if (a == "--nade-predict") nade_predict = true;
        else if (a == "--radar-nade-predict") {
            radar = true;
            nade_predict = true;
        }
        else if (a == "--last-seen-screen") last_seen_screen = true;
        else if (a == "--round-end") round_end = true;
        else if (a == "--round-history") round_history = true;
        else if (a == "--table-stats") table_stats = true;
        else if (a == "--table-rank") table_rank = true;
        else if (a == "--match-summary") match_summary = true;
        else if (a == "--table-clan") table_clan = true;
        else if (a == "--round-history-halves") round_history_halves = true;
        else if (a == "--team-utility") team_utility = true;
        else if (a == "--team-utility-none") team_utility_none = true;
        else if (a == "--round-damage") round_damage = true;
        else if (a == "--round-damage-speed") round_damage_speed = true;
        else if (a == "--round-end-damage") round_end_damage = true;
        else if (a == "--utility-stack") utility_stack = true;
        else if (a == "--kill-feed") kill_feed = true;
        else if (a == "--kill-feed-radar") {
            radar = true;
            kill_feed_radar = true;
        }
        else if (a == "--you-died") you_died = true;
        else if (a == "--match-point") match_point = true;
        else if (a == "--overtime") overtime = true;
        else if (a == "--round-end-mvp") round_end_mvp = true;
        else if (a == "--bomb-events") bomb_events = true;
        else if (a == "--radar-aim") {
            radar = true;
            radar_aim = true;
        }
        else if (a == "--match-over") match_over = true;
        else if (a == "--match-paused") match_paused = true;
        else if (a == "--timeout") timeout = true;
        else if (a == "--hurt") hurt = true;
        else if (a == "--tagged") tagged = true;
        else if (a == "--fps") fps = true;
        else if (a == "--duck") duck = true;
        else if (a == "--buying") buying = true;
        else if (a == "--zone") zone = true;
        else if (a == "--hostages") {
            hostages = true;
            radar = true;
            radar_map = true;
            radar_names = true;
            radar_sites = true;
            radar_fov = true;
        }
        else if (a == "--warmup") warmup = true;
        else if (a == "--nade-thrower") {
            nade_thrower = true;
            radar = true;
        }
        else if (a == "--rescue-zones") {
            // 1.45.0: hostage rescue zones and hostage carriers.
            rescue_zones = true;
            hostages = true;
            radar = true;
            radar_map = true;
            radar_names = true;
            radar_sites = true;
            radar_fov = true;
        }
        else if (a == "--agent") {
            // 1.46.0: repo agent line under the header (Advanced mode).
            agent = true;
        }
        else out_path = a;
    }

    GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &input, nullptr) != Ok) {
        std::printf("GdiplusStartup failed\n");
        return 1;
    }

    Config cfg;
    if (alt) {
        cfg.box = true;
        cfg.corner_box = false;
        cfg.armor_bar = true;
        cfg.money = true;
        cfg.ping = true;
        cfg.snapline = true;
        cfg.show_team = true;
    }
    if (advanced) {
        // 1.43.0: Advanced mode shows the full set of extras.
        cfg.equipment = true;
        cfg.armor_bar = true;
        cfg.ammo_bar = true;
        cfg.money = true;
        cfg.ping = true;
        cfg.show_team = true;
    }
    if (alt || world || advanced || radar || radar_fixed || kit || look || spectators || weapons ||
        ammo || chips || flash_timer || walk || sound || death || spotted || areas || radar_health ||
        trails || nade_warning || last_seen || radar_square || focus_target || smoke_chip || refire ||
        distance_fade || crosshair_fade || far_dot || damage_numbers || projectile_trails || economy ||
        bomb_arrow || bullet_tracers || speed || hitmarker || radar_height || head_dot || velocity ||
        sound_arrows || legit_mode || heard_list || arrow_info || round_hud || round_freeze ||
        radar_sites || callout || air || plant_timer || radar_fov || event_log || reserve_ammo ||
        equipment || dropped_ammo || death_weapon || radar_enemy_fov || radar_map || state_chips ||
        jump || clutch || stats ||
        table || nade_predict || last_seen_screen || round_end || round_history || table_stats ||
        table_rank || table_clan || match_summary || round_history_halves ||
        team_utility || team_utility_none || round_damage || round_damage_speed ||
        round_end_damage || utility_stack || kill_feed || kill_feed_radar || you_died ||
        match_point || overtime || round_end_mvp || bomb_events || match_over || match_paused ||
        timeout || hurt || tagged || fps || burning || immune || bot_tag || domination || dropped ||
        duck || buying || zone || hostages || warmup || nade_thrower || rescue_zones || agent) {
        cfg.advanced_ui = true;
    }
    if (paused) cfg.enabled = false;
    if (radar || radar_fixed || radar_height) {
        cfg.radar = true;
        cfg.radar_rotate = !radar_fixed;
        cfg.kits = false;
        cfg.grenades = true;
        cfg.distance = false;
        cfg.offscreen_arrows = false;
        cfg.armor_bar = true;
        cfg.show_team = true;
        cfg.max_distance = 60000.0f;
    } else {
        cfg.radar = false;
        cfg.kits = kit;
    }
    if (radar_names) cfg.radar_names = true;
    if (radar_health) cfg.radar_health = true;
    if (radar_height) cfg.radar_height = true;
    if (speed || jump || round_damage_speed) {
        cfg.movement_hud = true;
        cfg.player_speed = true;
    }
    if (hitmarker) cfg.hitmarker = true;
    if (head_dot) {
        cfg.head_dot = true;
        cfg.skeleton = false;
    }
    if (velocity) cfg.velocity_vectors = true;
    if (sound_arrows) {
        cfg.sound_arrows = true;
        cfg.offscreen_arrows = false;
    }
    if (legit_mode) cfg.legit_mode = true;
    if (heard_list) cfg.heard_list = true;
    if (arrow_info) cfg.arrow_info = true;
    if (round_hud || round_freeze) cfg.round_hud = true;
    if (radar_sites) cfg.radar_sites = true;
    if (callout) cfg.callout = true;
    if (radar_fov) cfg.radar_fov = true;
    if (event_log) cfg.event_log = true;
    if (reserve_ammo) cfg.reserve_ammo = true;
    if (equipment) cfg.equipment = true;
    if (dropped_ammo) cfg.dropped_ammo = true;
    if (radar_enemy_fov) cfg.radar_enemy_fov = true;
    if (radar_map) {
        // 1.41.0: full-map radar from the game minimap bounds.
        cfg.radar_map = true;
        cfg.radar_rotate = false;
    }
    if (state_chips) cfg.status_flags = true;
    if (burning || immune || domination) cfg.status_flags = true;
    if (bot_tag) {
        // 1.42.0: BOT tag in the name pill and the player table.
        cfg.player_table = true;
        cfg.show_team = true;
    }
    if (clutch) {
        cfg.clutch_esp = true;
        cfg.legit_mode = true;
        cfg.spotted_only = true;
    }
    if (stats) cfg.player_stats = true;
    if (table) {
        cfg.player_table = true;
        cfg.show_team = true;
    }
    if (nade_predict) {
        cfg.nade_predict = true;
        cfg.grenades = true;
    }
    if (last_seen_screen) {
        cfg.last_seen = true;
        cfg.spotted_only = true;
    }
    if (round_end) {
        cfg.round_end = true;
        cfg.round_hud = true;
    }
    if (round_history || round_history_halves) {
        cfg.round_history = true;
        cfg.round_hud = true;
    }
    if (table_stats) {
        cfg.table_stats = true;
        cfg.player_table = true;
        cfg.show_team = true;
    }
    if (table_rank) {
        // 1.39.0: RANK column with Premier and Competitive values.
        cfg.table_rank = true;
        cfg.table_stats = true;
        cfg.player_table = true;
        cfg.show_team = true;
    }
    if (table_clan) {
        // 1.40.0: clan tag prefix in the player table.
        cfg.table_rank = true;
        cfg.table_stats = true;
        cfg.player_table = true;
        cfg.show_team = true;
    }
    if (match_summary) {
        // 1.40.0: match summary card at match over.
        cfg.match_summary = true;
        cfg.round_hud = true;
    }
    if (team_utility || team_utility_none || utility_stack) cfg.team_utility = true;
    if (utility_stack) cfg.enemy_economy = true;
    if (kill_feed || kill_feed_radar || you_died) cfg.kill_feed = true;
    if (you_died) cfg.event_log = true;
    if (round_damage || round_damage_speed || round_end_damage) cfg.round_damage = true;
    if (round_end_damage) {
        cfg.round_end = true;
        cfg.round_hud = true;
    }
    if (match_point || overtime) cfg.round_hud = true;
    if (match_over || match_paused || timeout) cfg.round_hud = true;
    if (hurt || tagged) cfg.status_flags = true;
    if (fps) cfg.show_fps = true;
    if (duck || buying || zone) cfg.status_flags = true;
    if (hostages) {
        cfg.hostages = true;
        cfg.round_hud = true;
    }
    if (warmup) cfg.round_hud = true;
    if (nade_thrower) {
        cfg.nade_thrower = true;
        cfg.grenades = true;
        cfg.offscreen_arrows = true;
    }
    if (rescue_zones) cfg.rescue_zones = true;
    if (round_end_mvp) {
        cfg.round_end = true;
        cfg.round_hud = true;
        cfg.round_damage = true;
    }
    if (bomb_events) {
        cfg.event_log = true;
        cfg.bomb = false;
    }
    if (areas) cfg.distance = false;
    if (trails) cfg.trails = true;
    if (nade_warning) cfg.nade_warning = true;
    if (last_seen) cfg.radar_last_seen = true;
    if (radar_square) cfg.radar_square = true;
    if (focus_target) cfg.focus_target = true;
    if (distance_fade) {
        cfg.distance_fade = true;
        cfg.max_distance = 2200.0f;
    }
    if (smoke_chip) {
        cfg.distance = false;
        cfg.area_effects = false;
    }
    if (crosshair_fade) cfg.crosshair_fade = true;
    if (far_dot) cfg.far_dot = true;
    if (damage_numbers) cfg.damage_numbers = true;
    if (projectile_trails) cfg.projectile_trails = true;
    if (economy) cfg.enemy_economy = true;
    if (bomb_arrow) cfg.offscreen_arrows = true;
    if (bullet_tracers) {
        cfg.bullet_tracers = true;
        cfg.look_lines = false;
        cfg.sound_esp = false;
    }
    if (kit) {
        cfg.grenades = false;
    }
    if (look) {
        cfg.look_lines = true;
        cfg.aim_warning = true;
        cfg.distance = false;
        cfg.offscreen_arrows = false;
        cfg.max_distance = 60000.0f;
    }
    if (spectators) {
        cfg.spectators = true;
    }
    if (weapons) {
        cfg.weapons = true;
        cfg.grenades = false;
        cfg.kits = false;
    }
    if (ammo) {
        cfg.ammo_bar = true;
        cfg.armor_bar = true;
    }
    if (chips) {
        cfg.status_flags = true;
    }
    if (sound) {
        cfg.radar = true;
        cfg.distance = false;
    }
    if (death) {
        cfg.radar = true;
        cfg.distance = false;
    }
    if (spotted) cfg.spotted_only = true;

    Snapshot snap =
        idle ? Snapshot{} : make_scene(alt || radar || radar_fixed || radar_sites,
                                       table || table_stats || table_rank || table_clan ||
                                           advanced);
    if (defused) {
        snap.bomb.being_defused = false;
        snap.bomb.defused = true;
        snap.bomb.ticking = false;
    }
    if (late) {
        snap.bomb.being_defused = true;
        snap.bomb.defused = false;
        snap.bomb.ticking = true;
        snap.bomb.defuse_length = 10.0f;
        snap.bomb.defuse_countdown = snap.curtime + 8.0f;
        snap.bomb.blow_time = snap.curtime + 2.1f;
    }
    if (bomb_arrow) {
        // 1.23.0: the planted bomb sits off screen to the left.
        snap.bomb.origin = world_at(-140.0f, 620.0f, 20.0f);
    }
    if (world) {
        WorldEsp smoke{};
        smoke.kind = WorldKind::Smoke;
        smoke.origin = world_at(520.0f, 760.0f, 30.0f);
        smoke.active_effect = true;
        smoke.effect_tick = static_cast<int>((snap.curtime - 5.0f) * kGameTickRate);
        snap.world[snap.world_count++] = smoke;
        WorldEsp fire{};
        fire.kind = WorldKind::Fire;
        fire.origin = world_at(1450.0f, 820.0f, 30.0f);
        fire.effect_tick = static_cast<int>((snap.curtime - 2.0f) * kGameTickRate);
        fire.fire_lifetime = 7.0f;
        fire.fire_count = 4;
        fire.active_effect = true;
        snap.world[snap.world_count++] = fire;
        WorldEsp he{};
        he.kind = WorldKind::HE;
        he.origin = world_at(900.0f, 420.0f, 30.0f);
        he.detonate_time = snap.curtime + 1.4f;
        snap.world[snap.world_count++] = he;
        WorldEsp flash{};
        flash.kind = WorldKind::Flash;
        flash.origin = world_at(1700.0f, 300.0f, 30.0f);
        flash.detonate_time = snap.curtime + 0.8f;
        snap.world[snap.world_count++] = flash;
        // 1.23.0: grenades off screen get edge arrows with their timer.
        WorldEsp off_he{};
        off_he.kind = WorldKind::HE;
        off_he.origin = world_at(-60.0f, 420.0f, 30.0f);
        off_he.detonate_time = snap.curtime + 1.8f;
        snap.world[snap.world_count++] = off_he;
        WorldEsp off_smoke{};
        off_smoke.kind = WorldKind::Smoke;
        off_smoke.origin = world_at(700.0f, 1120.0f, 25.0f);
        off_smoke.detonate_time = snap.curtime + 4.0f;
        snap.world[snap.world_count++] = off_smoke;
        PlayerEsp off = make_player(6, "off-screen", "AK-47", 30, 80, 100, 3, false, 2100.0f, 380.0f,
                                    620.0f, 28.0f);
        off.aiming_at_you = true;  // 1.24.0: pulsing red arrow with AIMING
        snap.players[snap.player_count++] = off;
    }
    if (areas) {
        WorldEsp smoke{};
        smoke.kind = WorldKind::Smoke;
        smoke.origin = world_at(520.0f, 760.0f, 30.0f);
        smoke.active_effect = true;
        smoke.effect_tick = static_cast<int>((snap.curtime - 5.0f) * kGameTickRate);
        snap.world[snap.world_count++] = smoke;
        WorldEsp fire{};
        fire.kind = WorldKind::Fire;
        fire.origin = world_at(1450.0f, 820.0f, 30.0f);
        fire.effect_tick = static_cast<int>((snap.curtime - 2.0f) * kGameTickRate);
        fire.fire_lifetime = 7.0f;
        fire.fire_count = 4;
        fire.fire_type = 0;
        fire.active_effect = true;
        const float dx = 48.0f / 1500.0f;
        fire.fire_pos[0] = Vec3{fire.origin.x, fire.origin.y, fire.origin.z};
        fire.fire_pos[1] = Vec3{fire.origin.x + dx, fire.origin.y, fire.origin.z};
        fire.fire_pos[2] = Vec3{fire.origin.x - dx * 0.5f, fire.origin.y + dx * 0.86f, fire.origin.z};
        fire.fire_pos[3] = Vec3{fire.origin.x - dx * 0.5f, fire.origin.y - dx * 0.86f, fire.origin.z};
        for (int c = 0; c < 4; ++c) fire.fire_burning[c] = 1;
        fire.fire_cells = 4;
        snap.world[snap.world_count++] = fire;
    }
    if (dropped) {
        snap.bomb = BombEsp{};
        WorldEsp c4{};
        c4.kind = WorldKind::DroppedC4;
        c4.origin = world_at(1300.0f, 780.0f, 20.0f);
        snap.world[snap.world_count++] = c4;
    }
    if (kit) {
        snap.bomb = BombEsp{};
        WorldEsp k{};
        k.kind = WorldKind::DefuseKit;
        k.origin = world_at(900.0f, 500.0f, 20.0f);
        snap.world[snap.world_count++] = k;
    }
    if (weapons) {
        WorldEsp ak{};
        ak.kind = WorldKind::Weapon;
        ak.cls = WeaponClass::Rifle;
        ak.origin = world_at(560.0f, 780.0f, 20.0f);
        std::snprintf(ak.label, sizeof(ak.label), "AK-47");
        ak.clip = 30;
        ak.reserve = 90;
        snap.world[snap.world_count++] = ak;
        WorldEsp awp{};
        awp.kind = WorldKind::Weapon;
        awp.cls = WeaponClass::Sniper;
        awp.origin = world_at(1380.0f, 800.0f, 20.0f);
        std::snprintf(awp.label, sizeof(awp.label), "AWP");
        awp.clip = 5;
        awp.reserve = 30;
        snap.world[snap.world_count++] = awp;
        WorldEsp he{};
        he.kind = WorldKind::Weapon;
        he.cls = WeaponClass::Grenade;
        he.origin = world_at(1000.0f, 430.0f, 20.0f);
        std::snprintf(he.label, sizeof(he.label), "HE");
        snap.world[snap.world_count++] = he;
        WorldEsp usp{};
        usp.kind = WorldKind::Weapon;
        usp.cls = WeaponClass::Pistol;
        usp.origin = world_at(1250.0f, 470.0f, 20.0f);
        std::snprintf(usp.label, sizeof(usp.label), "USP-S");
        usp.clip = 0;
        usp.reserve = 0;
        snap.world[snap.world_count++] = usp;
    }
    if (table || table_stats || table_rank || table_clan) {
        const int money[6] = {4750, 5200, 3900, 2100, 800, 4300};
        for (int i = 0; i < 6 && i < snap.player_count; ++i) snap.players[i].money = money[i];
        // 1.36.0: MVPs for the MVP column.
        const int mvps[6] = {3, 2, 1, 0, 0, 1};
        for (int i = 0; i < 6 && i < snap.player_count; ++i) snap.players[i].mvps = mvps[i];
        snap.local_mvps = 2;
    }
    if (team_utility || utility_stack) {
        // 1.35.0: one decoy so the pill shows all five utility kinds.
        snap.players[3].utility |= kUtilDecoy;
    }
    if (team_utility_none) {
        for (int i = 0; i < snap.player_count; ++i) snap.players[i].utility = 0;
    }
    if (round_damage || round_damage_speed || round_end_damage) {
        snap.local_round_damage = 145.0f;
        snap.local_round_kills = 2;
        snap.local_round_hs = 1;
    }
    if (round_end_damage) {
        // 1.35.0: round end banner with the round damage line.
        snap.match.valid = true;
        snap.match.round_number = 5;
        snap.match.score_t = 2;
        snap.match.score_ct = 4;
        snap.match.have_scores = true;
        snap.match.round_time = 99;
        snap.match.round_start = 1.0f;
        snap.match.win_status = 3;
        snap.match.win_reason = 7;
        snap.match.winner_team = 3;
        snap.match.end_reason = 7;
        snap.match.have_round_end = true;
    }
    if (economy || utility_stack) {
        // 1.36.0: gear values for the GEAR segment.
        const int gear[5] = {4200, 4750, 3900, 2100, 800};
        for (int i = 0; i < 5 && i < snap.player_count; ++i) {
            snap.players[i].equipment_value = gear[i];
        }
        // 1.37.0: cash spent this round for the SPENT segment.
        const int spent[5] = {4700, 5200, 4300, 2500, 800};
        for (int i = 0; i < 5 && i < snap.player_count; ++i) {
            snap.players[i].spent = spent[i];
        }
        // 1.35.0: loss counters for the loss bonus segment.
        snap.match.valid = true;
        snap.match.round_number = 5;
        snap.match.score_t = 2;
        snap.match.score_ct = 3;
        snap.match.have_scores = true;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
        snap.match.ct_losses = 3;
        snap.match.t_losses = 1;
    }
    if (table_stats || table_rank || table_clan) {
        // 1.34.0: damage and headshot kills for the ADR and HS% columns.
        const int damage[6] = {1180, 940, 760, 410, 260, 690};
        const int headshots[6] = {7, 5, 2, 1, 0, 3};
        for (int i = 0; i < 6 && i < snap.player_count; ++i) {
            snap.players[i].damage = damage[i];
            snap.players[i].headshots = headshots[i];
        }
        snap.local_damage = 1240;
        snap.local_headshots = 6;
        // 1.39.0: match utility damage and enemies flashed for UTIL and FLASH.
        const int utility[6] = {320, 180, 90, 40, 0, 120};
        const int flashes[6] = {4, 3, 1, 0, 0, 2};
        for (int i = 0; i < 6 && i < snap.player_count; ++i) {
            snap.players[i].utility_damage = utility[i];
            snap.players[i].enemies_flashed = flashes[i];
        }
        snap.local_utility_damage = 260;
        snap.local_enemies_flashed = 3;
        snap.match.valid = true;
        snap.match.round_number = 11;
        snap.match.score_t = 5;
        snap.match.score_ct = 5;
        snap.match.have_scores = true;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
    }
    if (table_rank || table_clan) {
        // 1.39.0: rank values for the RANK column.
        snap.local_rank_type = 11;
        snap.local_ranking = 18500;
        const int rank_types[6] = {11, 11, 12, 11, 11, 0};
        const int rankings[6] = {15200, 12100, 12, 9800, 7500, 0};
        for (int i = 0; i < 6 && i < snap.player_count; ++i) {
            snap.players[i].rank_type = rank_types[i];
            snap.players[i].ranking = rankings[i];
        }
    }
    if (table_clan) {
        // 1.40.0: clan tag prefix in the player table.
        set_text(snap.local_clan_tag, sizeof(snap.local_clan_tag), "HOME");
        const char* tags[6] = {"EZ", "NAVI", "AST", "G2", "FAZE", ""};
        for (int i = 0; i < 6 && i < snap.player_count; ++i) {
            set_text(snap.players[i].clan_tag, sizeof(snap.players[i].clan_tag), tags[i]);
        }
    }
    if (ammo) {
        snap.players[0].clip = 6;   // AK-47: 6 of 30, low
        snap.players[1].clip = 1;   // AWP: 1 of 5, low
        snap.players[2].clip = 12;  // M4A1-S: 12 of 20
    }
    if (state_chips) {
        // 1.41.0: rescope, health shot boost and hostage chips.
        snap.players[0].resume_zoom = true;
        snap.players[1].boost_remaining = 3.2f;
        snap.players[3].grabbing_hostage = true;
    }
    if (burning) {
        // 1.42.0: burning chip.
        snap.players[1].burning = true;
    }
    if (immune) {
        // 1.42.0: gun game immunity chip.
        snap.players[2].gun_game_immunity = true;
    }
    if (bot_tag) {
        // 1.42.0: bot tag in the name pill and the player table.
        snap.players[0].is_bot = true;
        snap.players[2].is_bot = true;
        snap.players[4].is_bot = true;
    }
    if (domination) {
        // 1.42.0: domination chips.
        snap.players[0].dominated = true;
        snap.players[1].dominating_me = true;
        snap.players[3].dominated = true;
    }
    if (duck) {
        // 1.43.0: duck chip.
        snap.players[0].ducking = true;
        snap.players[2].ducking = true;
    }
    if (buying) {
        // 1.43.0: buying chip.
        snap.players[1].buying = true;
        snap.players[3].buying = true;
    }
    if (zone) {
        // 1.43.0: bomb zone chips.
        snap.players[0].bomb_zone = 1;
        snap.players[3].bomb_zone = 2;
    }
    if (chips) {
        snap.players[1].stealth_reload = true;
        snap.players[2].reloading = true;
        PlayerEsp& gp = snap.players[4];
        set_text(gp.weapon, sizeof(gp.weapon), "HE");
        gp.weapon_id = 44;
        gp.clip = 1;
        gp.has_c4 = false;
        gp.planting = false;
        gp.pin_pulled = true;
    }
    if (flash_timer) {
        snap.players[3].flashed = true;
        snap.players[3].flash_remaining = 2.4f;
        snap.players[4].flashed = true;
        snap.players[4].flash_remaining = 0.0f;
    }
    if (walk) {
        snap.players[0].walking = true;
        snap.players[2].walking = true;
    }
    if (sound) {
        snap.players[0].emit_sound_time = 99.0f;
        snap.players[1].scoped = false;
    }
    if (sound_arrows) {
        // 1.26.0: off-screen enemies. 1.27.0: the bottom one shoots and a
        // fifth silent enemy shows that only heard enemies get an arrow.
        PlayerEsp left = make_player(5, "sh1ro", "AK-47", 30, 100, 100, 3, false, -260.0f, 380.0f,
                                     700.0f, 26.0f);
        left.emit_sound_time = 99.0f;
        snap.players[snap.player_count++] = left;
        PlayerEsp right = make_player(6, "b1t", "M4A1-S", 20, 100, 100, 3, false, 2180.0f, 380.0f,
                                      680.0f, 29.0f);
        snap.players[snap.player_count++] = right;
        PlayerEsp top = make_player(7, "donk", "AWP", 5, 100, 100, 3, false, 2200.0f, -560.0f,
                                    -300.0f, 32.0f);
        snap.players[snap.player_count++] = top;
        PlayerEsp bottom = make_player(8, "m0NESY", "DEAGLE", 7, 100, 0, 3, false, 780.0f, 1400.0f,
                                       1680.0f, 35.0f);
        bottom.shots_fired = 10;
        snap.players[snap.player_count++] = bottom;
        PlayerEsp silent = make_player(9, "karrigan", "M4A1-S", 20, 100, 100, 3, false, 260.0f,
                                       1400.0f, 1680.0f, 38.0f);
        snap.players[snap.player_count++] = silent;
    }
    if (heard_list) {
        // 1.27.0: four enemies make a sound at different times in the loop.
        snap.players[1].scoped = false;
        PlayerEsp& shooter = snap.players[4];
        set_text(shooter.weapon, sizeof(shooter.weapon), "AK-47");
        shooter.weapon_id = 7;
        shooter.clip = 30;
        shooter.has_c4 = false;
        shooter.planting = false;
    }
    if (arrow_info) {
        // 1.27.0: two off-screen enemies with health and weapon on the arrow.
        PlayerEsp left = make_player(5, "sh1ro", "AK-47", 30, 100, 100, 3, false, -260.0f, 380.0f,
                                     700.0f, 26.0f);
        snap.players[snap.player_count++] = left;
        PlayerEsp right = make_player(6, "m0NESY", "AWP", 5, 23, 80, 3, false, 2180.0f, 380.0f,
                                      680.0f, 35.0f);
        right.aiming_at_you = true;
        snap.players[snap.player_count++] = right;
    }
    if (spotted) {
        snap.players[0].spotted = true;
    }
    if (death) {
        DeadEsp d1{};
        d1.origin = world_at(560.0f, 700.0f, 20.0f);
        d1.death_time = snap.curtime - 2.5f;
        d1.headshot = true;
        set_text(d1.name, sizeof(d1.name), "s1mple");
        if (death_weapon) set_text(d1.weapon, sizeof(d1.weapon), "AWP");
        snap.dead[snap.dead_count++] = d1;
        DeadEsp d2{};
        d2.origin = world_at(1450.0f, 640.0f, 20.0f);
        d2.death_time = snap.curtime - 6.0f;
        set_text(d2.name, sizeof(d2.name), "NiKo");
        if (death_weapon) set_text(d2.weapon, sizeof(d2.weapon), "AK-47");
        snap.dead[snap.dead_count++] = d2;
    }
    if (nade_warning) {
        WorldEsp he{};
        he.kind = WorldKind::HE;
        he.origin = world_at(880.0f, 640.0f, 1.0f);
        he.detonate_time = snap.curtime + 1.2f;
        snap.world[snap.world_count++] = he;
        WorldEsp molotov{};
        molotov.kind = WorldKind::Molotov;
        molotov.origin = world_at(900.0f, 470.0f, 1.0f);
        molotov.detonate_time = snap.curtime + 2.0f;
        snap.world[snap.world_count++] = molotov;
        WorldEsp far_he{};
        far_he.kind = WorldKind::HE;
        far_he.origin = world_at(1500.0f, 420.0f, 30.0f);
        far_he.detonate_time = snap.curtime + 1.5f;
        snap.world[snap.world_count++] = far_he;
    }
    if (radar || radar_fixed || radar_sites) {
        WorldEsp smoke{};
        smoke.kind = WorldKind::Smoke;
        smoke.origin = world_at(520.0f, 760.0f, 30.0f);
        smoke.active_effect = true;
        smoke.effect_tick = static_cast<int>((snap.curtime - 5.0f) * kGameTickRate);
        snap.world[snap.world_count++] = smoke;
        WorldEsp fire{};
        fire.kind = WorldKind::Fire;
        fire.origin = world_at(1450.0f, 820.0f, 30.0f);
        fire.effect_tick = static_cast<int>((snap.curtime - 2.0f) * kGameTickRate);
        fire.fire_lifetime = 7.0f;
        fire.fire_count = 4;
        fire.active_effect = true;
        snap.world[snap.world_count++] = fire;
        WorldEsp radar_kit{};
        radar_kit.kind = WorldKind::DefuseKit;
        radar_kit.origin = world_at(400.0f, 300.0f, 20.0f);
        snap.world[snap.world_count++] = radar_kit;
        WorldEsp radar_ak{};
        radar_ak.kind = WorldKind::Weapon;
        radar_ak.origin = world_at(2500.0f, 1500.0f, 20.0f);
        std::snprintf(radar_ak.label, sizeof(radar_ak.label), "AK-47");
        snap.world[snap.world_count++] = radar_ak;
        // 1.24.0: beyond the radar range, so it draws as a rim arrowhead.
        PlayerEsp far_player = make_player(7, "far-away", "AK-47", 30, 100, 100, 3, false, 2600.0f,
                                           380.0f, 620.0f, 28.0f);
        snap.players[snap.player_count++] = far_player;
    }
    if (projectile_trails) {
        // 1.22.0: two grenades in the air, each with an entity id for its trail.
        WorldEsp he{};
        he.kind = WorldKind::HE;
        he.id = 1001;
        he.origin = world_at(900.0f, 420.0f, 30.0f);
        he.detonate_time = snap.curtime + 1.4f;
        snap.world[snap.world_count++] = he;
        WorldEsp flash{};
        flash.kind = WorldKind::Flash;
        flash.id = 1002;
        flash.origin = world_at(1650.0f, 300.0f, 30.0f);
        flash.detonate_time = snap.curtime + 0.8f;
        snap.world[snap.world_count++] = flash;
    }
    if (nade_predict) {
        // 1.33.0: two grenades in the air with velocity for the landing arc.
        WorldEsp he{};
        he.kind = WorldKind::HE;
        he.id = 2001;
        he.origin = world_at(620.0f, 760.0f, 30.0f);
        he.detonate_time = snap.curtime + 1.8f;
        he.velocity = Vec3{327.0f, -226.0f, 0.0f};
        he.has_velocity = true;
        snap.world[snap.world_count++] = he;
        WorldEsp smoke{};
        smoke.kind = WorldKind::Smoke;
        smoke.id = 2002;
        smoke.origin = world_at(1380.0f, 180.0f, 30.0f);
        smoke.detonate_time = snap.curtime + 1.8f;
        smoke.velocity = Vec3{291.0f, -194.0f, 0.0f};
        smoke.has_velocity = true;
        snap.world[snap.world_count++] = smoke;
    }
    if (radar_sites) {
        snap.sites.have_a = true;
        snap.sites.a = world_at(300.0f, 300.0f, 30.0f);
        snap.sites.have_b = true;
        snap.sites.b = world_at(1300.0f, 1050.0f, 30.0f);
    }
    if (radar_map) {
        // 1.41.0: world-space minimap bounds that cover the whole scene.
        snap.match.have_minimap = true;
        snap.match.minimap_min_x = -1500.0f;
        snap.match.minimap_min_y = -3000.0f;
        snap.match.minimap_max_x = 3000.0f;
        snap.match.minimap_max_y = 1000.0f;
    }
    if (hostages) {
        // 1.43.0: three hostages with different states.
        WorldEsp h1{};
        h1.kind = WorldKind::Hostage;
        h1.hostage_state = 0;
        h1.origin = world_at(1450.0f, 560.0f, 20.0f);
        snap.world[snap.world_count++] = h1;
        WorldEsp h2{};
        h2.kind = WorldKind::Hostage;
        h2.hostage_state = 2;
        h2.origin = world_at(1150.0f, 760.0f, 20.0f);
        // 1.45.0: the carried hostage shows who holds it.
        h2.has_grabber = true;
        h2.grabber_team = 3;
        std::snprintf(h2.grabber, sizeof(h2.grabber), "Vitaliy");
        snap.world[snap.world_count++] = h2;
        WorldEsp h3{};
        h3.kind = WorldKind::Hostage;
        h3.hostage_state = 3;
        h3.origin = world_at(420.0f, 860.0f, 20.0f);
        snap.world[snap.world_count++] = h3;
        snap.match.have_hostages = true;
        snap.match.hostages_remaining = 2;
        snap.match.map_has_rescue_zone = true;
    }
    if (rescue_zones) {
        // 1.45.0: two hostage rescue zone centers from the player manager.
        snap.rescue.count = 2;
        snap.rescue.pos[0] = world_at(640.0f, 460.0f, 30.0f);
        snap.rescue.pos[1] = world_at(1580.0f, 880.0f, 30.0f);
    }
    if (nade_thrower) {
        // 1.44.0: grenades and fire with thrower names and team colors.
        WorldEsp he{};
        he.kind = WorldKind::HE;
        he.origin = world_at(900.0f, 420.0f, 30.0f);
        he.detonate_time = snap.curtime + 1.4f;
        he.has_thrower = true;
        he.thrower_team = 3;
        std::snprintf(he.thrower, sizeof(he.thrower), "Vitaliy");
        snap.world[snap.world_count++] = he;
        WorldEsp flash{};
        flash.kind = WorldKind::Flash;
        flash.origin = world_at(1650.0f, 300.0f, 30.0f);
        flash.detonate_time = snap.curtime + 0.8f;
        flash.has_thrower = true;
        flash.thrower_team = 2;
        flash.thrower_teammate = true;
        std::snprintf(flash.thrower, sizeof(flash.thrower), "ropz");
        snap.world[snap.world_count++] = flash;
        WorldEsp smoke{};
        smoke.kind = WorldKind::Smoke;
        smoke.origin = world_at(700.0f, 620.0f, 30.0f);
        smoke.active_effect = true;
        smoke.effect_tick = static_cast<int>((snap.curtime - 5.0f) * kGameTickRate);
        smoke.has_thrower = true;
        smoke.thrower_local = true;
        smoke.thrower_team = 2;
        std::snprintf(smoke.thrower, sizeof(smoke.thrower), "YOU");
        snap.world[snap.world_count++] = smoke;
        WorldEsp fire{};
        fire.kind = WorldKind::Fire;
        fire.origin = world_at(1250.0f, 700.0f, 30.0f);
        fire.effect_tick = static_cast<int>((snap.curtime - 2.0f) * kGameTickRate);
        fire.fire_lifetime = 7.0f;
        fire.fire_count = 4;
        fire.active_effect = true;
        fire.has_thrower = true;
        fire.thrower_team = 3;
        std::snprintf(fire.thrower, sizeof(fire.thrower), "NiKo");
        snap.world[snap.world_count++] = fire;
        WorldEsp off_he{};
        off_he.kind = WorldKind::HE;
        off_he.origin = world_at(-60.0f, 420.0f, 30.0f);
        off_he.detonate_time = snap.curtime + 1.8f;
        off_he.has_thrower = true;
        off_he.thrower_team = 3;
        std::snprintf(off_he.thrower, sizeof(off_he.thrower), "s1mple");
        snap.world[snap.world_count++] = off_he;
    }
    if (radar || radar_fixed || radar_height || radar_sites || look || sound || death || areas ||
        smoke_chip || world || bullet_tracers || velocity || nade_predict) {
        scale_scene(snap, 1500.0f);
        snap.local_yaw = 35.0f;
    }
    if (radar_height) {
        // 1.25.0: stand 30 m up, so the scene players sit above, below and
        // near the same level.
        snap.local_origin.z = 30.0f * kUnitsPerMeter;
    }
    if ((radar || radar_fixed || radar_height || radar_sites) && !look) {
        for (int i = 0; i < snap.player_count; ++i) {
            snap.players[i].yaw = 20.0f + 55.0f * static_cast<float>(i);
            snap.players[i].has_angles = true;
        }
    }
    if (look) {
        const Vec3 local_eye{snap.local_origin.x, snap.local_origin.y, snap.local_origin.z + 64.0f};
        aim_player_at_local(snap.players[0], local_eye);
        aim_player_at_local(snap.players[2], local_eye);
        snap.players[1].pitch = 0.0f;
        snap.players[1].yaw = 180.0f;
        snap.players[1].has_angles = true;
        snap.players[3].pitch = 10.0f;
        snap.players[3].yaw = 90.0f;
        snap.players[3].has_angles = true;
        snap.players[4].pitch = 15.0f;
        snap.players[4].yaw = 270.0f;
        snap.players[4].has_angles = true;
    }
    if (radar_aim) {
        // 1.37.0: one enemy aims at you, so the radar dot gets the aim ring.
        const Vec3 local_eye{snap.local_origin.x, snap.local_origin.y, snap.local_origin.z + 64.0f};
        aim_player_at_local(snap.players[0], local_eye);
    }
    if (spectators) {
        const char* names[] = {"Vitaliy", "s1mple", "device", "NiKo", "ropz", "rofl"};
        const uint8_t modes[] = {2, 3, 2, 4, 3, 2};
        for (int i = 0; i < 6; ++i) {
            std::snprintf(snap.spectators[snap.spectator_count], 33, "%s", names[i]);
            snap.spectator_mode[snap.spectator_count] = modes[i];
            ++snap.spectator_count;
        }
    }
    if (smoke_chip) {
        // 1.20.0: a smoke between you and NiKo gives the SMOKE chip.
        WorldEsp s{};
        s.kind = WorldKind::Smoke;
        const Vec3 o = snap.players[3].origin;
        s.origin = Vec3{o.x * 0.55f, o.y * 0.55f, o.z * 0.55f};
        s.active_effect = true;
        s.effect_tick = static_cast<int>((snap.curtime - 5.0f) * kGameTickRate);
        snap.world[snap.world_count++] = s;
    }
    if (refire) snap.players[1].firing = true;
    if (hitmarker) {
        // 1.25.0: drop the center player so the crosshair hitmarker reads on its own.
        if (snap.player_count > 0 && snap.players[snap.player_count - 1].index == 4) {
            --snap.player_count;
        }
    }
    if (far_dot) {
        // 1.21.0: a far player with a tiny box draws as a dot and the name.
        PlayerEsp tiny_player = make_player(8, "far-away", "AK-47", 30, 100, 100, 3, false,
                                            1420.0f, 470.0f, 490.0f, 70.0f);
        snap.players[snap.player_count++] = tiny_player;
    }
    if (bullet_tracers) {
        // 1.24.0: three shooters with eye angles; the shots counter rises
        // in the anim loop below.
        const int shooters[3] = {0, 3, 4};
        const float shooter_yaws[3] = {25.0f, 160.0f, -18.0f};
        for (int k = 0; k < 3; ++k) {
            PlayerEsp& p = snap.players[shooters[k]];
            p.has_angles = true;
            p.pitch = 0.0f;
            p.yaw = shooter_yaws[k];
            p.shots_fired = 5;
        }
    }
    if (round_hud || round_freeze || warmup || hostages) {
        snap.match.valid = true;
        snap.match.round_number = 5;
        snap.match.score_t = 2;
        snap.match.score_ct = 3;
        snap.match.have_scores = true;
        snap.match.round_time = 115;
        snap.match.freeze_time = 15.0f;
        if (round_freeze) {
            snap.match.freeze = true;
            snap.match.round_start = snap.curtime + 3.2f;
        } else {
            snap.match.round_start = snap.curtime - 33.0f;
        }
    }
    if (warmup) {
        // 1.43.0: warmup countdown in the round HUD.
        snap.match.warmup = true;
        snap.match.round_number = 0;
        snap.match.have_warmup_end = true;
        snap.match.warmup_end = snap.curtime + 42.0f;
        snap.match.have_scores = true;
        snap.match.score_t = 0;
        snap.match.score_ct = 0;
    }
    if (round_end) {
        // 1.34.0: CT win by defuse, timer at 0:00.
        snap.match.valid = true;
        snap.match.round_number = 5;
        snap.match.score_t = 2;
        snap.match.score_ct = 4;
        snap.match.have_scores = true;
        snap.match.round_time = 99;
        snap.match.round_start = 1.0f;
        snap.match.win_status = 3;
        snap.match.win_reason = 7;
        snap.match.winner_team = 3;
        snap.match.end_reason = 7;
        snap.match.have_round_end = true;
    }
    if (match_point || overtime) {
        // 1.37.0: match point and overtime pill under the round HUD.
        snap.match.valid = true;
        snap.match.round_number = overtime ? 29 : 22;
        snap.match.score_t = overtime ? 15 : 12;
        snap.match.score_ct = overtime ? 14 : 9;
        snap.match.have_scores = true;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
        snap.match.overtime = overtime ? 1 : 0;
    }
    if (match_over) {
        // 1.38.0: match over pill under the round HUD.
        snap.match.valid = true;
        snap.match.round_number = 24;
        snap.match.score_t = 13;
        snap.match.score_ct = 11;
        snap.match.have_scores = true;
        snap.match.round_time = 99;
        snap.match.round_start = 1.0f;
        snap.match.have_game_phase = true;
        snap.match.game_phase = 5;
    }
    if (match_summary) {
        // 1.40.0: match summary card at match over.
        snap.match.valid = true;
        snap.match.round_number = 24;
        snap.match.score_t = 13;
        snap.match.score_ct = 11;
        snap.match.have_scores = true;
        snap.match.round_time = 0;
        snap.match.round_start = snap.curtime - 115.0f;
        snap.match.have_game_phase = true;
        snap.match.game_phase = 5;
        const int results[24] = {6, 1, 5, 3, 4, 5, 6, 1, 3, 5, 6, 5,
                                 1, 5, 1, 6, 1, 5, 1, 6, 1, 5, 1, 6};
        for (int i = 0; i < 24; ++i) snap.match.round_results[i] = results[i];
        snap.match.have_round_results = true;
        snap.match.have_half_scores = true;
        snap.match.first_half_t = 7;
        snap.match.first_half_ct = 5;
        snap.match.second_half_t = 6;
        snap.match.second_half_ct = 6;
        snap.local_kills = 18;
        snap.local_deaths = 12;
        snap.local_assists = 5;
        snap.local_damage = 2712;
        snap.local_headshots = 11;
        snap.local_mvps = 3;
        snap.have_pred_rating = true;
        snap.pred_win = 24;
        snap.pred_loss = -18;
        snap.pred_tie = 0;
        snap.have_competitive_wins = true;
        snap.local_competitive_wins = 120;
        snap.match.have_game_start = true;
        snap.match.game_start_time = snap.curtime - 2535.0f;
        snap.have_domination = true;
        snap.local_dominated = (1ull << 1) | (1ull << 3);
        snap.local_dominating_me = (1ull << 4);
        const int kills[6] = {24, 21, 17, 14, 9, 12};
        const int deaths[6] = {15, 14, 13, 16, 17, 15};
        const int assists[6] = {4, 6, 5, 3, 4, 6};
        const int damage[6] = {2900, 2500, 2100, 1700, 1100, 1500};
        const int headshots[6] = {14, 9, 7, 6, 3, 5};
        const int mvps[6] = {4, 2, 1, 0, 0, 1};
        for (int i = 0; i < 6 && i < snap.player_count; ++i) {
            snap.players[i].kills = kills[i];
            snap.players[i].deaths = deaths[i];
            snap.players[i].assists = assists[i];
            snap.players[i].damage = damage[i];
            snap.players[i].headshots = headshots[i];
            snap.players[i].mvps = mvps[i];
        }
        snap.bomb.valid = false;
    }
    if (match_paused) {
        // 1.38.0: match paused pill.
        snap.match.valid = true;
        snap.match.round_number = 12;
        snap.match.score_t = 7;
        snap.match.score_ct = 5;
        snap.match.have_scores = true;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
        snap.match.paused = true;
    }
    if (timeout) {
        // 1.38.0: T timeout pill with the remaining time.
        snap.match.valid = true;
        snap.match.round_number = 8;
        snap.match.score_t = 4;
        snap.match.score_ct = 3;
        snap.match.have_scores = true;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
        snap.match.timeout_team = 2;
        snap.match.timeout_remaining = 45.0f;
        snap.match.have_timeouts_t = true;
        snap.match.timeouts_t = 3;
    }
    if (hurt) snap.players[1].hurt = true;
    if (tagged) snap.players[3].tagged = true;
    if (round_end_mvp) {
        // 1.37.0: round end banner with score, damage and the MVP line.
        snap.match.valid = true;
        snap.match.round_number = 5;
        snap.match.score_t = 2;
        snap.match.score_ct = 4;
        snap.match.have_scores = true;
        snap.match.round_time = 99;
        snap.match.round_start = 1.0f;
        snap.match.win_status = 3;
        snap.match.win_reason = 7;
        snap.match.winner_team = 3;
        snap.match.end_reason = 7;
        snap.match.have_round_end = true;
        snap.local_round_damage = 145.0f;
        snap.local_round_kills = 2;
        snap.local_round_hs = 1;
        snap.players[1].mvps = 2;
    }
    if (bomb_events) {
        // 1.37.0: round 5 with the bomb dropped, picked up and planted.
        snap.match.valid = true;
        snap.match.round_number = 5;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
        snap.match.have_bomb_dropped = true;
        snap.match.bomb_dropped = false;
        snap.bomb.valid = false;
    }
    if (you_died) {
        // 1.36.0: round 8 is running when the local player dies.
        snap.match.valid = true;
        snap.match.round_number = 8;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
    }
    if (round_history) {
        // 1.34.0: ten past rounds, five for each side.
        snap.match.valid = true;
        snap.match.round_number = 11;
        snap.match.score_t = 5;
        snap.match.score_ct = 5;
        snap.match.have_scores = true;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
        const int results[10] = {6, 1, 5, 3, 4, 5, 6, 1, 3, 5};
        for (int i = 0; i < 10; ++i) snap.match.round_results[i] = results[i];
        snap.match.have_round_results = true;
    }
    if (round_history_halves) {
        // 1.39.0: full first half and part of the second half for the half scores.
        snap.match.valid = true;
        snap.match.round_number = 25;
        snap.match.score_t = 12;
        snap.match.score_ct = 12;
        snap.match.have_scores = true;
        snap.match.round_time = 115;
        snap.match.round_start = snap.curtime - 33.0f;
        const int results[24] = {6, 1, 5, 3, 4, 5, 6, 1, 3, 5, 6, 5,
                                 1, 5, 1, 6, 1, 1, 5, 1, 6, 1, 5, 1};
        for (int i = 0; i < 24; ++i) snap.match.round_results[i] = results[i];
        snap.match.have_round_results = true;
    }
    if (callout) {
        set_text(snap.players[0].place, sizeof(snap.players[0].place), "Bombsite A");
        set_text(snap.players[1].place, sizeof(snap.players[1].place), "Mid");
        set_text(snap.players[2].place, sizeof(snap.players[2].place), "CT Spawn");
        set_text(snap.players[3].place, sizeof(snap.players[3].place), "Long A");
        set_text(snap.players[4].place, sizeof(snap.players[4].place), "Bombsite B");
    }
    if (air) {
        snap.players[0].airborne = true;
        snap.players[3].airborne = true;
    }
    if (plant_timer) {
        snap.players[4].plant_remaining = 1.2f;
    }
    EspAnimator anim;
    const Config eff = effective_config(cfg);
    if (idle) {
        for (int i = 0; i < 20; ++i) anim.update(snap, eff, kW, kH, 0.05f);
    } else {
        for (int i = 0; i < 40; ++i) anim.update(snap, eff, kW, kH, 0.05f);
        if (round_end_mvp) {
            snap.players[1].mvps = 3;
            snap.players[1].mvp_reason = 1;
            for (int i = 0; i < 2; ++i) anim.update(snap, eff, kW, kH, 0.05f);
        }
        if (bomb_events) {
            snap.match.bomb_dropped = true;
            for (int i = 0; i < 2; ++i) anim.update(snap, eff, kW, kH, 0.05f);
            snap.match.bomb_dropped = false;
            for (int i = 0; i < 2; ++i) anim.update(snap, eff, kW, kH, 0.05f);
            snap.bomb.valid = true;
            snap.bomb.site = 0;
            snap.bomb.blow_time = snap.curtime + 35.0f;
            snap.bomb.timer_length = 40.0f;
            for (int i = 0; i < 2; ++i) anim.update(snap, eff, kW, kH, 0.05f);
        }
        if (bullet_tracers) {
            const int shooters[3] = {0, 3, 4};
            for (int k = 0; k < 3; ++k) snap.players[shooters[k]].shots_fired = 6;
        }
        if (sound) {
            snap.players[0].emit_sound_time = 100.0f;
            for (int i = 0; i < 3; ++i) anim.update(snap, eff, kW, kH, 0.05f);
            snap.players[1].scoped = true;
            for (int i = 0; i < 2; ++i) anim.update(snap, eff, kW, kH, 0.05f);
            snap.players[3].reloading = true;
            anim.update(snap, eff, kW, kH, 0.016f);
        }
        if (sound_arrows) {
            snap.players[5].emit_sound_time = 100.0f;
            snap.players[6].scoped = true;
            snap.players[7].reloading = true;
            snap.players[8].shots_fired = 11;
            for (int i = 0; i < 3; ++i) anim.update(snap, eff, kW, kH, 0.016f);
        }
        if (heard_list) {
            snap.players[0].emit_sound_time = 1.0f;
            for (int i = 0; i < 6; ++i) anim.update(snap, eff, kW, kH, 0.05f);
            snap.players[1].scoped = true;
            for (int i = 0; i < 6; ++i) anim.update(snap, eff, kW, kH, 0.05f);
            snap.players[3].reloading = true;
            for (int i = 0; i < 6; ++i) anim.update(snap, eff, kW, kH, 0.05f);
            snap.players[4].shots_fired = 1;
            for (int i = 0; i < 2; ++i) anim.update(snap, eff, kW, kH, 0.05f);
        }
        if (legit_mode) {
            snap.players[0].emit_sound_time = 1.0f;
            for (int i = 0; i < 3; ++i) anim.update(snap, eff, kW, kH, 0.05f);
        }
        snap.players[1].health = 23;  // a hit just landed: show the damage trail
        for (int i = 0; i < 3; ++i) anim.update(snap, eff, kW, kH, 0.016f);
        snap.players[0].firing = true;
        anim.update(snap, eff, kW, kH, 0.016f);
    }
    if (speed || jump || round_damage_speed) {
        // 1.25.0: a 3 s speed graph and a few player speeds for the preview.
        anim.local_speed = jump ? 263.0f : 247.0f;
        anim.speed_graph_count = kSpeedSamples;
        for (int i = 0; i < kSpeedSamples; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kSpeedSamples - 1);
            anim.speed_graph[i] =
                168.0f + 86.0f * t + 17.0f * std::sin(t * 3.14159265f * 4.0f);
        }
        anim.speed_graph[kSpeedSamples - 1] = anim.local_speed;
        const float player_speeds[5] = {247.0f, 0.0f, 0.0f, 262.0f, 190.0f};
        for (int i = 0; i < 5 && i < snap.player_count; ++i) {
            PlayerAnim& a = anim.players[snap.players[i].index];
            a.speed = player_speeds[i];
            a.player.speed = player_speeds[i];
        }
        if (jump) {
            anim.jump_initialized = true;
            anim.jump_airborne = false;
            anim.jump_takeoff_speed = 247.0f;
            anim.jump_gain = 16.0f;
            anim.jump_hold = 2.0f;
        }
    }
    if (kill_feed || kill_feed_radar) {
        // 1.36.0: four kills this round for the persistent kill feed.
        auto make_kill = [](const wchar_t* killer, const wchar_t* weapon, WeaponClass cls,
                            const wchar_t* victim, bool killer_local, bool killer_teammate,
                            bool victim_local, bool victim_teammate, bool hs, int slot, int streak,
                            float age) {
            KillFeedEntry e{};
            e.killer = killer;
            e.killer_known = killer != nullptr && killer[0] != L'?';
            e.killer_local = killer_local;
            e.killer_teammate = killer_teammate;
            e.victim = victim;
            e.victim_local = victim_local;
            e.victim_teammate = victim_teammate;
            e.weapon = weapon;
            e.weapon_cls = cls;
            e.headshot = hs;
            e.killer_slot = slot;
            e.streak = streak;
            e.age = age;
            return e;
        };
        anim.kill_count = 4;
        anim.kills[0] = make_kill(L"Vitaliy", L"M4A1-S", WeaponClass::Rifle, L"rofl", false, false,
                                  false, true, true, 1, 2, 1.4f);
        anim.kills[1] = make_kill(L"Vitaliy", L"M4A1-S", WeaponClass::Rifle, L"YOU", false, false,
                                  true, false, false, 1, 1, 9.0f);
        anim.kills[2] = make_kill(L"YOU", L"AK-47", WeaponClass::Rifle, L"NiKo", true, false, false,
                                  false, true, 5, 1, 24.0f);
        anim.kills[3] = make_kill(L"?", L"HE", WeaponClass::Grenade, L"device", false, false, false,
                                  false, false, -1, 0, 71.0f);
        anim.kill_feed_alpha = 1.0f;
    }
    if (you_died) {
        // 1.36.0: the local player just died. The animator adds the kill feed
        // row and the event log row from local_dead.
        snap.local_alive = false;
        snap.has_local_dead = true;
        DeadEsp d{};
        d.local = true;
        d.index = 5;
        d.death_time = snap.curtime - 0.3f;
        d.headshot = true;
        set_text(d.name, sizeof(d.name), "YOU");
        set_text(d.killer, sizeof(d.killer), "Vitaliy");
        d.killer_slot = 0;
        set_text(d.weapon, sizeof(d.weapon), "AWP");
        d.weapon_cls = WeaponClass::Sniper;
        d.killer_distance = 24.0f;
        d.killer_health = 41;
        snap.local_dead = d;
        for (int i = 0; i < 10; ++i) anim.update(snap, eff, kW, kH, 0.05f);
    }
    if (event_log) {
        anim.event_count = 5;
        anim.events[0] = LogEvent{L"C4 PLANTED A", Rgba{255, 150, 70, 255}, 0.4f};
        anim.events[1] = LogEvent{death_weapon ? L"s1mple DIED HS AWP" : L"s1mple DIED HS",
                                  Rgba{255, 90, 90, 255}, 1.2f};
        anim.events[2] = LogEvent{L"C4 DEFUSED", Rgba{86, 224, 122, 255}, 2.0f};
        anim.events[3] = LogEvent{L"ROUND 5", Rgba{245, 247, 250, 255}, 3.0f};
        anim.events[4] = LogEvent{death_weapon ? L"NiKo DIED AK-47" : L"YOU DIED",
                                  Rgba{255, 90, 90, 255}, 4.0f};
        anim.event_alpha = 1.0f;
    }
    if (velocity) {
        // 1.26.0: movement heading arrows for the moving players.
        const float speeds[5] = {260.0f, 0.0f, 0.0f, 210.0f, 180.0f};
        const float dirs[5][2] = {{0.86f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f},
                                  {-0.94f, 0.34f}, {0.5f, 0.86f}};
        for (int i = 0; i < 5 && i < snap.player_count; ++i) {
            PlayerAnim& a = anim.players[snap.players[i].index];
            a.speed = speeds[i];
            a.player.speed = speeds[i];
            a.speed_tracker.dir_x = dirs[i][0];
            a.speed_tracker.dir_y = dirs[i][1];
        }
    }
    if (trails) {
        for (int i = 0; i < 3 && i < snap.player_count; ++i) {
            PlayerAnim& a = anim.players[snap.players[i].index];
            const Vec3 o = snap.players[i].origin;
            a.trail_count = 6;
            for (int t = 0; t < 6; ++t) {
                a.trail[t] = Vec3{o.x - 0.035f * static_cast<float>(t),
                                  o.y - 0.010f * static_cast<float>(t), o.z};
            }
        }
    }
    // 1.19.0: s1mple has 23 health, so show the low HP chip fully faded in.
    anim.players[1].chip_alpha[9] = 1.0f;
    anim.players[1].chip_slide[9] = 1.0f;
    if (damage_numbers) {
        // 1.22.0: s1mple just took 37 damage; freeze the number mid-float.
        anim.players[1].damage_age = 0.4f;
        // 1.23.0: device took 55; bigger hits use a hotter color.
        anim.players[2].damage_show = true;
        anim.players[2].damage_amount = 55;
        anim.players[2].damage_age = 0.4f;
    }
    if (projectile_trails) {
        // 1.22.0: trails behind the two grenades, newest point first.
        WorldTrail& ht = anim.world_trails[0];
        ht.id = 1001;
        ht.kind = WorldKind::HE;
        ht.count = 6;
        ht.timer = 0.0f;
        for (int t = 0; t < 6; ++t) {
            const float s = static_cast<float>(t) / 5.0f;
            const float px = 560.0f + 340.0f * s;
            const float py = 580.0f - 160.0f * s - 120.0f * std::sin(3.14159265f * s);
            ht.pts[t] = world_at(px, py, 20.0f);
        }
        WorldTrail& ft = anim.world_trails[1];
        ft.id = 1002;
        ft.kind = WorldKind::Flash;
        ft.count = 5;
        ft.timer = 0.0f;
        for (int t = 0; t < 5; ++t) {
            const float s = static_cast<float>(t) / 4.0f;
            const float px = 1440.0f + 210.0f * s;
            const float py = 460.0f - 160.0f * s - 80.0f * std::sin(3.14159265f * s);
            ft.pts[t] = world_at(px, py, 20.0f);
        }
    }
    if (last_seen_screen) {
        // 1.33.0: two hidden enemies keep a fading last seen box.
        const int hidden[2] = {0, 3};
        const float ages[2] = {1.2f, 2.8f};
        for (int k = 0; k < 2; ++k) {
            const PlayerEsp& p = snap.players[hidden[k]];
            LastSeen& ls = anim.last_seen[p.index];
            ls.pos = p.origin;
            ls.head = p.head;
            ls.time = snap.curtime - ages[k];
            ls.valid = true;
        }
    }
    if (last_seen) {
        for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
            const PlayerEsp& p = snap.players[i];
            if (p.spotted || p.teammate) continue;
            if (p.index < 0 || p.index >= kMaxPlayers) continue;
            LastSeen& ls = anim.last_seen[p.index];
            ls.pos = Vec3{p.origin.x + 150.0f, p.origin.y - 100.0f, p.origin.z};
            ls.time = snap.curtime - 1.5f - 0.6f * static_cast<float>(i % 3);
            ls.valid = true;
        }
    }

    int rc = 0;
    {
        // Fonts live in this block so they are destroyed before GdiplusShutdown.
        RenderFonts fonts;
        const int canvas_w = four_k ? static_cast<int>(kW) * 2 : static_cast<int>(kW);
        const int canvas_h = four_k ? static_cast<int>(kH) * 2 : static_cast<int>(kH);
        Bitmap canvas(canvas_w, canvas_h, PixelFormat32bppPARGB);
        Graphics g(&canvas);
        g.Clear(Color(0, 0, 0, 0));
        if (four_k) g.ScaleTransform(2.0f, 2.0f);
        if (!no_bg) draw_mock_background(g);

        RenderOptions opt;
        opt.width = kW;
        opt.height = kH;
        opt.dt = 0.0f;
        opt.draw_header = true;
        opt.status = idle ? L"waiting for cs2.exe" : L"";
        opt.status_color = Rgba{255, 205, 74, 220};
        if (update) {
            opt.update_note = L"update " + widen_ascii(kWraithVersion) + L" ready";
            opt.update_ready = true;
        }
        if (fps) opt.fps = 60.0f;
        if (agent) {
            opt.agent_line =
                L"agent: sync_readme_config \u00B7 hit rate 67% (4/6) \u00B7 1 blocked";
        }
        render_scene(g, snap, eff, anim, opt, fonts);

        CLSID png{};
        if (get_encoder_clsid(L"image/png", &png) < 0) {
            std::printf("PNG encoder not found\n");
            rc = 1;
        } else {
            const std::wstring wpath = out_path.wstring();
            if (canvas.Save(wpath.c_str(), &png, nullptr) != Ok) {
                std::printf("failed to save %s\n", out_path.string().c_str());
                rc = 1;
            }
        }
    }

    if (rc == 0) {
        std::error_code ec;
        const auto bytes = std::filesystem::file_size(out_path, ec);
        if (ec || bytes < 5000) {
            std::printf("output missing or too small: %s\n", out_path.string().c_str());
            rc = 1;
        } else {
            std::printf("wrote %s (%d bytes)\n", out_path.string().c_str(),
                        static_cast<int>(bytes));
        }
    }

    GdiplusShutdown(token);
    return rc;
}
