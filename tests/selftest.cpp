#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent.hpp"
#include "config.hpp"
#include "entities.hpp"
#include "esp_style.hpp"
#include "firing.hpp"
#include "frame_pace.hpp"
#include "game_window.hpp"
#include "math.hpp"
#include "offsets.hpp"
#include "toast.hpp"
#include "update.hpp"
#include "window_track.hpp"

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool cond, const char* what) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}


class MockServer {
public:
    struct Reply {
        int status = 200;
        std::string body;
        std::string location;
    };

    ~MockServer() { stop(); }

    void route(const std::string& path, Reply reply) {
        std::lock_guard<std::mutex> lock(mu_);
        routes_[path] = std::move(reply);
    }

    bool start() {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
        wsa_started_ = true;
        listen_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listen_ == INVALID_SOCKET) return false;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(listen_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) return false;
        int len = sizeof(addr);
        if (getsockname(listen_, reinterpret_cast<sockaddr*>(&addr), &len) != 0) return false;
        port_ = ntohs(addr.sin_port);
        if (listen(listen_, 16) != 0) return false;
        thread_ = std::thread([this] { serve(); });
        return true;
    }

    void stop() {
        if (listen_ != INVALID_SOCKET) {
            closesocket(listen_);
            listen_ = INVALID_SOCKET;
        }
        if (thread_.joinable()) thread_.join();
        if (wsa_started_) {
            WSACleanup();
            wsa_started_ = false;
        }
    }

    int port() const { return port_; }
    std::string base() const { return "http://127.0.0.1:" + std::to_string(port_); }

private:
    void serve() {
        for (;;) {
            SOCKET client = accept(listen_, nullptr, nullptr);
            if (client == INVALID_SOCKET) break;
            handle(client);
            closesocket(client);
        }
    }

    void handle(SOCKET client) {
        std::string req;
        char buf[2048];
        while (req.find("\r\n\r\n") == std::string::npos) {
            const int n = recv(client, buf, sizeof(buf), 0);
            if (n <= 0) return;
            req.append(buf, static_cast<size_t>(n));
            if (req.size() > 65536) return;
        }
        const std::size_t sp1 = req.find(' ');
        const std::size_t sp2 = sp1 == std::string::npos ? std::string::npos : req.find(' ', sp1 + 1);
        const std::string path = (sp1 != std::string::npos && sp2 != std::string::npos)
                                     ? req.substr(sp1 + 1, sp2 - sp1 - 1)
                                     : std::string("/");
        Reply reply;
        bool found = false;
        {
            std::lock_guard<std::mutex> lock(mu_);
            const auto it = routes_.find(path);
            if (it != routes_.end()) {
                reply = it->second;
                found = true;
            }
        }
        if (!found) reply = Reply{404, "not found", ""};
        std::string head = "HTTP/1.1 " + std::to_string(reply.status) + " X\r\nContent-Length: " +
                           std::to_string(reply.body.size()) + "\r\nConnection: close\r\n";
        if (!reply.location.empty()) head += "Location: " + reply.location + "\r\n";
        head += "\r\n";
        send(client, head.data(), static_cast<int>(head.size()), 0);
        if (!reply.body.empty()) send(client, reply.body.data(), static_cast<int>(reply.body.size()), 0);
    }

    SOCKET listen_ = INVALID_SOCKET;
    int port_ = 0;
    bool wsa_started_ = false;
    std::thread thread_;
    std::mutex mu_;
    std::map<std::string, Reply> routes_;
};

// 1.6.0: bomb card defuser name and animator state. Kept in its own function
// so the large Snapshot locals do not grow main()'s stack frame.
__declspec(noinline) void test_bomb_extras() {
    using namespace wraith;
    Snapshot ds;
    check(std::string(find_defuser_name(ds)).empty(), "no defuser gives empty name");
    PlayerEsp d1{};
    d1.index = 1;
    d1.defusing = true;
    std::snprintf(d1.name, sizeof(d1.name), "device");
    ds.players[ds.player_count++] = d1;
    check(std::string(find_defuser_name(ds)) == "device", "finds the defusing player name");
    ds.local_defusing = true;
    check(std::string(find_defuser_name(ds)) == "device", "player name wins over local defusing");
    Snapshot ds2;
    ds2.local_defusing = true;
    check(std::string(find_defuser_name(ds2)) == "you", "local defuser shows you");

    Config acfg;
    Snapshot sdef;
    sdef.in_game = true;
    sdef.view.m[0] = sdef.view.m[5] = sdef.view.m[10] = sdef.view.m[15] = 1.0f;
    sdef.bomb.valid = true;
    sdef.bomb.ticking = true;
    sdef.bomb.being_defused = true;
    sdef.bomb.blow_time = 106.0f;
    sdef.bomb.defuse_countdown = 104.0f;
    sdef.bomb.defuse_length = 5.0f;
    sdef.curtime = 100.0f;
    PlayerEsp defp{};
    defp.index = 2;
    defp.defusing = true;
    std::snprintf(defp.name, sizeof(defp.name), "device");
    sdef.players[sdef.player_count++] = defp;
    EspAnimator defanim;
    defanim.update(sdef, acfg, 1920.0f, 1080.0f, 0.016f);
    check(std::string(defanim.defuser_name) == "device", "animator keeps the defuser name");
    check(defanim.last_bomb.being_defused && bomb_title(defanim.last_bomb) == L"DEFUSE OK",
          "animator keeps the defusing bomb state");

    Snapshot sstop;
    sstop.in_game = true;
    sstop.view.m[0] = sstop.view.m[5] = sstop.view.m[10] = sstop.view.m[15] = 1.0f;
    sstop.bomb.valid = true;
    sstop.bomb.ticking = true;
    sstop.bomb.blow_time = 106.0f;
    sstop.curtime = 100.0f;
    defanim.update(sstop, acfg, 1920.0f, 1080.0f, 0.016f);
    check(defanim.defuser_name[0] == '\0', "defuser name clears when defusing stops");
}

// 1.7.0: UI round rules: responsive scale, paused pill fade and chip icons.
__declspec(noinline) void test_ui_round() {
    using namespace wraith;
    check(std::fabs(ui_scale(1080.0f) - 1.0f) < 0.0001f, "ui_scale 1080p is 1.0");
    check(std::fabs(ui_scale(2160.0f) - 2.0f) < 0.0001f, "ui_scale 4K is 2.0");
    check(std::fabs(ui_scale(1440.0f) - 4.0f / 3.0f) < 0.001f, "ui_scale 1440p is 1.33");
    check(std::fabs(ui_scale(720.0f) - 0.8f) < 0.0001f, "ui_scale small view stops at 0.8");
    check(std::fabs(ui_scale(4320.0f) - 2.0f) < 0.0001f, "ui_scale huge view stops at 2.0");
    check(std::fabs(ui_scale(0.0f) - 1.0f) < 0.0001f, "ui_scale zero height is 1.0");
    check(std::fabs(ui_scale(-100.0f) - 1.0f) < 0.0001f, "ui_scale bad height is 1.0");

    Config cfg;
    Snapshot snap;
    snap.in_game = true;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.paused_alpha == 0.0f, "paused pill hidden while enabled");
    cfg.enabled = false;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.paused_alpha > 0.95f, "paused pill fades in when disabled in game");
    cfg.enabled = true;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.paused_alpha < 0.05f, "paused pill fades out when enabled again");
    cfg.enabled = false;
    cfg.animations = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.paused_alpha == 1.0f, "paused pill jumps in with animations off");
    cfg.enabled = true;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.paused_alpha == 0.0f, "paused pill jumps out with animations off");
    cfg.animations = true;
    cfg.enabled = false;
    snap.in_game = false;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.paused_alpha < 0.05f, "paused pill hidden outside a match");

    PlayerEsp p{};
    ChipDef chips[32];
    p.flashed = true;
    check(player_chips(p, true, chips) == 1 && chips[0].icon == 0, "flash chip has the star icon");
    p.flashed = false;
    p.scoped = true;
    check(player_chips(p, true, chips) == 1 && chips[0].icon == 1, "scoped chip has the crosshair icon");
    p.scoped = false;
    p.defusing = true;
    check(player_chips(p, true, chips) == 1 && chips[0].icon == 2, "defusing chip has the clock icon");
    p.defusing = false;
    p.reloading = true;
    check(player_chips(p, true, chips) == 1 && chips[0].icon == 3, "reload chip has the arrow icon");
    p.reloading = false;
    p.has_c4 = true;
    check(player_chips(p, true, chips) == 1 && chips[0].icon == 4, "C4 chip has the bomb icon");
    p.planting = true;
    check(player_chips(p, true, chips) == 1 && chips[0].icon == 5, "planting chip has the ring icon");
    p.planting = false;
    p.has_c4 = false;
    p.has_kit = true;
    check(player_chips(p, true, chips) == 1 && chips[0].icon == 6, "kit chip has the plus icon");
}

// 1.8.0: off-screen arrows, world timers and the world scan rules.
__declspec(noinline) void test_world_round() {
    using namespace wraith;
    ViewMatrix view;
    view.m[0] = view.m[5] = view.m[10] = view.m[15] = 1.0f;
    const float W = 1920.0f;
    const float H = 1080.0f;
    const float margin = 46.0f;
    check(!offscreen_arrow(view, W, H, Vec3{0.0f, 0.0f, 1.0f}, margin).show, "center point has no arrow");
    const ArrowPos right = offscreen_arrow(view, W, H, Vec3{2.0f, 0.0f, 1.0f}, margin);
    check(right.show && std::fabs(right.x - (W - margin)) < 0.5f &&
              std::fabs(right.y - H * 0.5f) < 0.5f && std::fabs(right.angle) < 0.01f,
          "point to the right gives a right edge arrow");
    const ArrowPos left = offscreen_arrow(view, W, H, Vec3{-2.0f, 0.0f, 1.0f}, margin);
    check(left.show && std::fabs(left.x - margin) < 0.5f &&
              std::fabs(std::fabs(left.angle) - 3.14159265f) < 0.01f,
          "point to the left gives a left edge arrow");
    const ArrowPos top = offscreen_arrow(view, W, H, Vec3{0.0f, 2.0f, 1.0f}, margin);
    check(top.show && std::fabs(top.y - margin) < 0.5f && std::fabs(top.angle + 1.5707963f) < 0.01f,
          "point above gives a top edge arrow");
    const ArrowPos bottom = offscreen_arrow(view, W, H, Vec3{0.0f, -2.0f, 1.0f}, margin);
    check(bottom.show && std::fabs(bottom.y - (H - margin)) < 0.5f &&
              std::fabs(bottom.angle - 1.5707963f) < 0.01f,
          "point below gives a bottom edge arrow");
    ViewMatrix persp;
    persp.m[0] = persp.m[5] = 1.0f;
    persp.m[14] = 1.0f;
    const ArrowPos behind = offscreen_arrow(persp, W, H, Vec3{0.0f, 0.0f, -1.0f}, margin);
    check(behind.show && std::fabs(behind.y - (H - margin)) < 0.5f, "point behind the camera points down");
    const ArrowPos behind_right = offscreen_arrow(persp, W, H, Vec3{1.0f, 0.0f, -1.0f}, margin);
    check(behind_right.show && std::fabs(behind_right.x - (W - margin)) < 0.5f,
          "point behind and right points right");
    check(!offscreen_arrow(ViewMatrix{}, W, H, Vec3{1.0f, 0.0f, 1.0f}, margin).show,
          "empty view matrix gives no arrow");

    WorldEsp smoke{};
    smoke.kind = WorldKind::Smoke;
    smoke.active_effect = true;
    smoke.effect_tick = 6400;  // 100 s
    check(std::fabs(world_time_left(smoke, 105.0f) - 13.0f) < 0.01f, "active smoke counts from its tick");
    smoke.active_effect = false;
    smoke.detonate_time = 104.0f;
    check(std::fabs(world_time_left(smoke, 100.0f) - 4.0f) < 0.01f, "smoke in the air counts to detonate");
    WorldEsp fire{};
    fire.kind = WorldKind::Fire;
    fire.effect_tick = 6400;
    fire.fire_lifetime = 7.0f;
    check(std::fabs(world_time_left(fire, 102.0f) - 5.0f) < 0.01f, "fire counts from its tick and lifetime");
    fire.fire_lifetime = 0.0f;
    check(std::fabs(world_time_left(fire, 102.0f) - 5.0f) < 0.01f, "fire without lifetime uses 7 s");
    WorldEsp he{};
    he.kind = WorldKind::HE;
    he.detonate_time = 101.5f;
    check(std::fabs(world_time_left(he, 100.0f) - 1.5f) < 0.01f, "grenade counts to detonate");
    check(world_time_text(he, 100.0f) == L"1.5s", "grenade timer text");
    WorldEsp dropped{};
    dropped.kind = WorldKind::DroppedC4;
    check(world_time_left(dropped, 100.0f) == 0.0f && world_time_text(dropped, 100.0f).empty(),
          "dropped C4 has no timer");
    check(std::wstring(world_label(WorldKind::Smoke)) == L"SMOKE" &&
              std::wstring(world_label(WorldKind::Fire)) == L"FIRE" &&
              std::wstring(world_label(WorldKind::DroppedC4)) == L"C4",
          "world labels");
    check(world_color(WorldKind::HE).a == 255 && world_color(WorldKind::Smoke).a == 255,
          "world colors are opaque");

    Config cfg;
    Snapshot snap;
    snap.in_game = true;
    snap.view = view;
    PlayerEsp on{};
    on.index = 1;
    on.origin = Vec3{-0.5f, -0.5f, 0.0f};
    on.head = Vec3{-0.5f, 0.5f, 0.0f};
    snap.players[snap.player_count++] = on;
    PlayerEsp off{};
    off.index = 2;
    off.origin = Vec3{1.5f, -0.5f, 0.0f};
    off.head = Vec3{1.5f, 0.5f, 0.0f};
    snap.players[snap.player_count++] = off;
    EspAnimator anim;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, W, H, 0.05f);
    check(anim.arrow_alpha[1] < 0.05f, "on-screen enemy has no arrow");
    check(anim.arrow_alpha[2] > 0.95f, "off-screen enemy gets an arrow");
    snap.players[1].teammate = true;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, W, H, 0.05f);
    check(anim.arrow_alpha[2] < 0.05f, "teammate off-screen has no arrow");
    snap.players[1].teammate = false;
    cfg.animations = false;
    anim.update(snap, cfg, W, H, 0.05f);
    check(anim.arrow_alpha[2] == 1.0f, "arrow jumps in with animations off");
    cfg.animations = true;
    cfg.enabled = false;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, W, H, 0.05f);
    check(anim.arrow_alpha[2] < 0.05f, "paused overlay hides arrows");
    cfg.enabled = true;
    snap.player_count = 1;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, W, H, 0.05f);
    check(anim.arrow_alpha[2] < 0.05f, "arrow fades when the player is gone");

    Config simple;
    simple.money = true;
    simple.ping = true;
    simple.armor_bar = true;
    simple.snapline = true;
    simple.firing_dot = true;
    simple.offscreen_arrows = true;
    simple.grenades = true;
    simple.bomb_marker = true;
    simple.status_flags = true;
    const Config eff_simple = effective_config(simple);
    check(!eff_simple.money && !eff_simple.ping && !eff_simple.armor_bar && !eff_simple.snapline &&
              !eff_simple.firing_dot && !eff_simple.offscreen_arrows && !eff_simple.grenades,
          "simple mode hides the extra elements");
    check(!eff_simple.bomb_marker && !eff_simple.status_flags && !eff_simple.skeleton,
          "simple mode hides bomb marker, chips and skeleton");
    simple.advanced_ui = true;
    const Config eff_adv = effective_config(simple);
    check(eff_adv.money && eff_adv.ping && eff_adv.armor_bar && eff_adv.snapline && eff_adv.firing_dot &&
              eff_adv.offscreen_arrows && eff_adv.grenades,
          "advanced mode shows everything");
}

// 1.9.0: radar math, radar fade, helmet flag, dropped defuse kit and the new
// config flags.
__declspec(noinline) void test_radar_round() {
    using namespace wraith;
    const EspRect r = radar_rect(1920.0f);
    check(std::fabs(r.x - 1722.0f) < 0.01f && std::fabs(r.y - 12.0f) < 0.01f &&
              std::fabs(r.w - 184.0f) < 0.01f && std::fabs(r.h - 184.0f) < 0.01f,
          "radar sits at the top right");
    check(std::fabs(radar_rect(200.0f).x - 14.0f) < 0.01f, "radar stays on screen when narrow");
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    const float radius = r.w * 0.5f - 6.0f;
    const Vec3 local{0.0f, 0.0f, 0.0f};

    const RadarPoint front = radar_point(r, local, 0.0f, Vec3{900.0f, 0.0f, 0.0f}, kRadarRange);
    check(front.show && !front.clamped && std::fabs(front.x - cx) < 0.01f &&
              std::fabs(front.y - (cy - 43.0f)) < 0.01f,
          "point in front of the player is up on the radar");
    const RadarPoint north = radar_point(r, local, 90.0f, Vec3{0.0f, 900.0f, 0.0f}, kRadarRange);
    check(north.show && std::fabs(north.x - cx) < 0.01f && std::fabs(north.y - (cy - 43.0f)) < 0.01f,
          "facing north puts north up");
    const RadarPoint left = radar_point(r, local, 0.0f, Vec3{0.0f, 900.0f, 0.0f}, kRadarRange);
    check(left.show && std::fabs(left.x - (cx - 43.0f)) < 0.01f && std::fabs(left.y - cy) < 0.01f,
          "facing east puts north on the left");
    const RadarPoint behind = radar_point(r, local, 180.0f, Vec3{900.0f, 0.0f, 0.0f}, kRadarRange);
    check(behind.show && std::fabs(behind.x - cx) < 0.01f && std::fabs(behind.y - (cy + 43.0f)) < 0.01f,
          "point behind the player is down on the radar");
    const RadarPoint far_pt = radar_point(r, local, 0.0f, Vec3{5000.0f, 0.0f, 0.0f}, kRadarRange);
    check(far_pt.show && far_pt.clamped && std::fabs(far_pt.x - cx) < 0.01f &&
              std::fabs(far_pt.y - (cy - radius)) < 0.01f,
          "far point clamps to the radar rim");
    const RadarPoint moved = radar_point(r, Vec3{100.0f, 100.0f, 0.0f}, 0.0f,
                                         Vec3{1000.0f, 100.0f, 0.0f}, kRadarRange);
    check(moved.show && std::fabs(moved.y - (cy - 43.0f)) < 0.01f, "radar is relative to the local player");
    check(!radar_point(r, local, 0.0f, Vec3{100.0f, 0.0f, 0.0f}, 0.0f).show, "zero range hides the point");
    check(!radar_point(EspRect{}, local, 0.0f, Vec3{100.0f, 0.0f, 0.0f}, kRadarRange).show,
          "empty radar rect hides the point");
    check(!radar_point(r, local, 0.0f, Vec3{std::nanf(""), 0.0f, 0.0f}, kRadarRange).show,
          "bad position hides the point");

    Config cfg;
    cfg.advanced_ui = true;
    Snapshot snap;
    snap.in_game = true;
    EspAnimator anim;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.radar_alpha > 0.95f, "radar fades in");
    cfg.radar = false;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.radar_alpha < 0.05f, "radar fades out when off");
    cfg.radar = true;
    cfg.animations = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.radar_alpha == 1.0f, "radar jumps in with animations off");
    cfg.animations = true;
    cfg.enabled = false;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.radar_alpha < 0.05f, "paused overlay hides the radar");
    cfg.enabled = true;
    snap.in_game = false;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.radar_alpha < 0.05f, "radar hides outside a match");

    Config simple;
    simple.radar = true;
    simple.kits = true;
    const Config eff_simple = effective_config(simple);
    check(!eff_simple.radar && !eff_simple.kits, "simple mode hides radar and kit markers");
    simple.advanced_ui = true;
    const Config eff_adv = effective_config(simple);
    check(eff_adv.radar && eff_adv.kits, "advanced mode keeps radar and kit markers");

    WorldKind kind = WorldKind::Smoke;
    check(classify_world("item_defuser", kind) && kind == WorldKind::DefuseKit,
          "item_defuser is a defuse kit");
    check(classify_world("weapon_c4", kind) && kind == WorldKind::DroppedC4, "weapon_c4 is the dropped C4");
    check(!classify_world("func_door", kind), "other entities are ignored");
    WorldEsp kit{};
    kit.kind = WorldKind::DefuseKit;
    check(std::wstring(world_label(WorldKind::DefuseKit)) == L"KIT", "kit label");
    check(world_color(WorldKind::DefuseKit).a == 255, "kit color is opaque");
    check(world_time_left(kit, 100.0f) == 0.0f && world_time_text(kit, 100.0f).empty(),
          "dropped kit has no timer");

    PlayerEsp p{};
    check(!p.has_helmet, "helmet is off by default");
    p.has_helmet = true;
    check(p.has_helmet, "helmet flag sticks");
}

// 1.10.0: look lines, aim warning, spectators, radar options and bomb zone.
__declspec(noinline) void test_aware_round() {
    using namespace wraith;
    const Vec3 dir_east = look_dir(0.0f, 0.0f);
    check(std::fabs(dir_east.x - 1.0f) < 0.001f && std::fabs(dir_east.y) < 0.001f &&
              std::fabs(dir_east.z) < 0.001f,
          "yaw 0 looks east");
    const Vec3 dir_north = look_dir(0.0f, 90.0f);
    check(std::fabs(dir_north.x) < 0.001f && std::fabs(dir_north.y - 1.0f) < 0.001f,
          "yaw 90 looks north");
    const Vec3 dir_down = look_dir(45.0f, 0.0f);
    check(std::fabs(dir_down.z + 0.7071f) < 0.01f, "positive pitch looks down");
    const Vec3 dir_up = look_dir(-45.0f, 0.0f);
    check(std::fabs(dir_up.z - 0.7071f) < 0.01f, "negative pitch looks up");

    const Vec3 eye{0.0f, 0.0f, 64.0f};
    const Vec3 target{500.0f, 0.0f, 64.0f};
    check(aiming_at(eye, 0.0f, 0.0f, target, kAimWarnRange), "looking straight at the target warns");
    check(!aiming_at(eye, 0.0f, 90.0f, target, kAimWarnRange), "looking away does not warn");
    check(!aiming_at(eye, 0.0f, 0.0f, Vec3{5000.0f, 0.0f, 64.0f}, kAimWarnRange),
          "target past the range does not warn");
    check(!aiming_at(eye, 0.0f, 0.0f, eye, kAimWarnRange), "same point does not warn");
    check(aiming_at(eye, 0.0f, 0.0f, Vec3{1000.0f, 100.0f, 64.0f}, kAimWarnRange),
          "small angle still warns");
    check(!aiming_at(eye, 0.0f, 0.0f, Vec3{1000.0f, 300.0f, 64.0f}, kAimWarnRange),
          "wide angle does not warn");
    check(aiming_at(eye, 45.0f, 0.0f, Vec3{500.0f, 0.0f, 64.0f - 500.0f}, kAimWarnRange),
          "pitch down at a lower target warns");

    ChipDef chips[32];
    PlayerEsp p{};
    p.aiming_at_you = true;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"AIMING" &&
              chips[0].slot == 6 && chips[0].icon == 7,
          "aiming chip has the bullseye icon");
    check(player_chips(p, false, chips) == 0, "status flags off hides all chips");
    check(player_chips(p, true, chips, false) == 0, "aim warning off hides the aiming chip");
    p.flashed = true;
    p.has_kit = true;
    check(player_chips(p, true, chips) == 3 && std::wstring(chips[2].label) == L"AIMING",
          "aiming chip comes after the other chips");
    check(player_chips(p, true, chips, false) == 2 && std::wstring(chips[1].label) == L"KIT",
          "aim warning off keeps the other chips");
    PlayerEsp fresh{};
    check(!fresh.has_angles && !fresh.aiming_at_you, "angles are off by default");
    Snapshot fresh_snap;
    check(fresh_snap.spectator_count == 0, "no spectators by default");

    check(radar_yaw(35.0f, true) == 35.0f && radar_yaw(35.0f, false) == 90.0f,
          "radar yaw for both modes");
    check(radar_arrow_rot(35.0f, true) == 0.0f, "rotating radar keeps the arrow up");
    check(std::fabs(radar_arrow_rot(0.0f, false) - 90.0f) < 0.001f,
          "north-up radar turns the arrow east");
    check(std::fabs(radar_arrow_rot(90.0f, false)) < 0.001f, "north-up radar keeps north facing up");
    check(std::fabs(radar_arrow_rot(180.0f, false) + 90.0f) < 0.001f,
          "north-up radar turns the arrow west");
    const EspRect r = radar_rect(1920.0f);
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    const float radius = r.w * 0.5f - 6.0f;
    const Vec3 local{0.0f, 0.0f, 0.0f};
    const RadarPoint east = radar_point(r, local, radar_yaw(0.0f, false), Vec3{900.0f, 0.0f, 0.0f}, 1800.0f);
    check(east.show && std::fabs(east.x - (cx + 43.0f)) < 0.01f && std::fabs(east.y - cy) < 0.01f,
          "north-up radar puts east on the right");
    const RadarPoint short_range = radar_point(r, local, 0.0f, Vec3{900.0f, 0.0f, 0.0f}, 900.0f);
    check(short_range.show && std::fabs(short_range.y - (cy - radius)) < 0.01f,
          "half range reaches the rim");
    check(!radar_point(EspRect{0.0f, 0.0f, 8.0f, 8.0f}, local, 0.0f, Vec3{100.0f, 0.0f, 0.0f}, 1800.0f).show,
          "tiny radar rect hides the point");
    const EspRect big = radar_rect(1920.0f, 220.0f);
    check(std::fabs(big.x - 1686.0f) < 0.01f && std::fabs(big.w - 220.0f) < 0.01f,
          "radar size is configurable");
    check(std::fabs(radar_rect(1920.0f, 0.0f).w - kRadarSize) < 0.01f, "zero radar size falls back");

    // 1.11.0: dropped weapons, radar gates, radar rings and the target count.
    check(std::strcmp(weapon_display_name("weapon_ak47"), "AK-47") == 0, "AK-47 label");
    check(std::strcmp(weapon_display_name("weapon_m4a1"), "M4A4") == 0, "M4A4 label");
    check(std::strcmp(weapon_display_name("weapon_m4a1_silencer"), "M4A1-S") == 0, "M4A1-S label");
    check(std::strcmp(weapon_display_name("weapon_awp"), "AWP") == 0, "AWP label");
    check(std::strcmp(weapon_display_name("weapon_hegrenade"), "HE") == 0, "HE label");
    check(weapon_display_name("func_door") == nullptr, "other entities are not weapons");
    WorldKind kind = WorldKind::Smoke;
    check(!classify_world("weapon_ak47", kind), "dropped weapons use their own kind");
    WorldEsp weapon{};
    weapon.kind = WorldKind::Weapon;
    check(std::wstring(world_label(WorldKind::Weapon)) == L"WEAPON", "weapon fallback label");
    check(world_color(WorldKind::Weapon).a == 255, "weapon color is opaque");
    check(world_time_left(weapon, 100.0f) == 0.0f && world_time_text(weapon, 100.0f).empty(),
          "dropped weapon has no timer");

    Config gates;
    WorldEsp smoke{};
    smoke.kind = WorldKind::Smoke;
    WorldEsp kit{};
    kit.kind = WorldKind::DefuseKit;
    WorldEsp dropped{};
    dropped.kind = WorldKind::DroppedC4;
    check(radar_world_visible(smoke, gates, false) && radar_world_visible(kit, gates, false) &&
              radar_world_visible(weapon, gates, false) && radar_world_visible(dropped, gates, false),
          "radar shows every world kind by default");
    check(!radar_world_visible(dropped, gates, true), "planted bomb hides the dropped C4 dot");
    gates.grenades = false;
    check(!radar_world_visible(smoke, gates, false), "grenades off hides smoke on the radar");
    gates.grenades = true;
    gates.kits = false;
    check(!radar_world_visible(kit, gates, false), "kits off hides the kit on the radar");
    gates.kits = true;
    gates.weapons = false;
    check(!radar_world_visible(weapon, gates, false), "weapons off hides weapons on the radar");
    gates.weapons = true;
    gates.bomb = false;
    check(!radar_world_visible(dropped, gates, false), "bomb off hides the dropped C4 on the radar");

    PlayerEsp ring_p{};
    check(radar_player_ring(ring_p) == 0, "plain player has no radar ring");
    ring_p.has_c4 = true;
    check(radar_player_ring(ring_p) == 1, "C4 carrier gets a radar ring");
    ring_p.defusing = true;
    check(radar_player_ring(ring_p) == 2, "defusing player gets the defuse ring");

    EspAnimator count_anim;
    count_anim.players[0].active = true;
    count_anim.players[0].alpha = 1.0f;
    count_anim.players[1].active = true;
    count_anim.players[1].alpha = 1.0f;
    count_anim.players[1].player.teammate = true;
    count_anim.players[2].active = true;
    count_anim.players[2].alpha = 0.2f;
    check(count_targets(count_anim) == 1, "target count skips teammates and fading players");
    count_anim.players[2].alpha = 1.0f;
    check(count_targets(count_anim) == 2, "target count adds a second enemy");

    Config cfg;
    cfg.advanced_ui = true;
    Snapshot snap;
    snap.in_game = true;
    std::snprintf(snap.spectators[0], 33, "Vitaliy");
    snap.spectator_count = 1;
    EspAnimator anim;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.spectator_alpha > 0.95f, "spectator card fades in");
    snap.spectator_count = 0;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.spectator_alpha < 0.05f, "spectator card fades out");
    snap.spectator_count = 1;
    cfg.animations = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.spectator_alpha == 1.0f, "spectator card jumps in with animations off");
    cfg.animations = true;
    cfg.enabled = false;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.spectator_alpha < 0.05f, "paused overlay hides the spectator card");
    cfg.enabled = true;
    cfg.spectators = false;
    for (int i = 0; i < 30; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.spectator_alpha < 0.05f, "spectators off hides the card");

    Config simple;
    simple.look_lines = true;
    simple.aim_warning = true;
    simple.spectators = true;
    simple.weapons = true;
    const Config eff_simple = effective_config(simple);
    check(!eff_simple.look_lines && !eff_simple.aim_warning && !eff_simple.spectators &&
              !eff_simple.weapons,
          "simple mode hides look lines, aim warning, spectators and dropped weapons");
    simple.advanced_ui = true;
    const Config eff_adv = effective_config(simple);
    check(eff_adv.look_lines && eff_adv.aim_warning && eff_adv.spectators && eff_adv.weapons,
          "advanced mode keeps look lines, aim warning, spectators and dropped weapons");
}

// 1.12.0: weapon icons, weapon names for knives and grenades, radar names
// and radar look ticks.
__declspec(noinline) void test_icons_round() {
    using namespace wraith;
    check(std::string(weapon_name(0)).empty(), "empty weapon slot has no name");
    check(std::string(weapon_name(42)) == "KNIFE" && std::string(weapon_name(59)) == "KNIFE",
          "knives have their own name");
    check(std::string(weapon_name(43)) == "FLASH" && std::string(weapon_name(44)) == "HE" &&
              std::string(weapon_name(45)) == "SMOKE" && std::string(weapon_name(46)) == "MOLOTOV" &&
              std::string(weapon_name(47)) == "DECOY" && std::string(weapon_name(48)) == "INCENDIARY",
          "grenades have their own names");
    check(std::string(weapon_name(999)) == "OTHER", "unknown item is OTHER");

    check(weapon_class(7) == WeaponClass::Rifle && weapon_class(60) == WeaponClass::Rifle,
          "AK-47 and M4A1-S are rifles");
    check(weapon_class(9) == WeaponClass::Sniper && weapon_class(40) == WeaponClass::Sniper,
          "AWP and SSG 08 are snipers");
    check(weapon_class(34) == WeaponClass::SMG && weapon_class(24) == WeaponClass::SMG,
          "MP9 and UMP-45 are SMGs");
    check(weapon_class(25) == WeaponClass::Shotgun && weapon_class(35) == WeaponClass::Shotgun,
          "XM1014 and NOVA are shotguns");
    check(weapon_class(14) == WeaponClass::MG && weapon_class(28) == WeaponClass::MG,
          "M249 and NEGEV are machine guns");
    check(weapon_class(1) == WeaponClass::Pistol && weapon_class(61) == WeaponClass::Pistol,
          "DEAGLE and USP-S are pistols");
    check(weapon_class(31) == WeaponClass::Taser, "ZEUS is a taser");
    check(weapon_class(42) == WeaponClass::Knife && weapon_class(59) == WeaponClass::Knife,
          "knives are knives");
    check(weapon_class(49) == WeaponClass::C4, "item 49 is C4");
    check(weapon_class(43) == WeaponClass::Grenade && weapon_class(48) == WeaponClass::Grenade,
          "grenades are grenades");
    check(weapon_class(0) == WeaponClass::None && weapon_class(999) == WeaponClass::None,
          "empty and unknown items have no icon");

    check(weapon_display_class("weapon_ak47") == WeaponClass::Rifle, "dropped AK-47 is a rifle");
    check(weapon_display_class("weapon_awp") == WeaponClass::Sniper, "dropped AWP is a sniper");
    check(weapon_display_class("weapon_mp9") == WeaponClass::SMG, "dropped MP9 is an SMG");
    check(weapon_display_class("weapon_xm1014") == WeaponClass::Shotgun, "dropped XM1014 is a shotgun");
    check(weapon_display_class("weapon_negev") == WeaponClass::MG, "dropped NEGEV is a machine gun");
    check(weapon_display_class("weapon_usp_silencer") == WeaponClass::Pistol,
          "dropped USP-S is a pistol");
    check(weapon_display_class("weapon_taser") == WeaponClass::Taser, "dropped ZEUS is a taser");
    check(weapon_display_class("weapon_hegrenade") == WeaponClass::Grenade,
          "dropped HE is a grenade");
    check(weapon_display_class("func_door") == WeaponClass::None, "other entities have no icon");
    check(std::string(weapon_display_name("weapon_ak47")) == "AK-47", "dropped weapon label stays");

    PlayerEsp p{};
    std::snprintf(p.weapon, sizeof(p.weapon), "AK-47");
    p.weapon_id = 7;
    p.clip = 30;
    Config cfg;
    std::vector<InfoSegment> segs = info_segments(p, cfg, 24.0f);
    check(segs.size() >= 2 && segs[0].icon == WeaponClass::Rifle && segs[1].icon == WeaponClass::None,
          "weapon icon sits on the weapon segment only");
    cfg.weapon_icons = false;
    segs = info_segments(p, cfg, 24.0f);
    check(!segs.empty() && segs[0].icon == WeaponClass::None, "weapon_icons off hides the icon");
    cfg.weapon_icons = true;
    p.weapon_id = 0;
    segs = info_segments(p, cfg, 24.0f);
    check(!segs.empty() && segs[0].icon == WeaponClass::None, "unknown weapon id has no icon");
    p.weapon_id = 49;
    std::snprintf(p.weapon, sizeof(p.weapon), "C4");
    segs = info_segments(p, cfg, 24.0f);
    check(!segs.empty() && segs[0].icon == WeaponClass::C4, "C4 gets the bomb icon");
    cfg.weapon = false;
    segs = info_segments(p, cfg, 24.0f);
    bool any_icon = false;
    for (const auto& s : segs) any_icon = any_icon || s.icon != WeaponClass::None;
    check(!any_icon, "weapon off hides the weapon icon");

    Config simple;
    simple.weapon_icons = true;
    check(effective_config(simple).weapon_icons, "simple mode keeps weapon icons");

    const EspRect rr = radar_rect(1920.0f);
    const float rcx = rr.x + rr.w * 0.5f;
    const float rcy = rr.y + rr.h * 0.5f;
    check(radar_name_side(rr, rcx + 10.0f) == -1, "name on the right side goes left");
    check(radar_name_side(rr, rcx - 10.0f) == 1, "name on the left side goes right");
    const EspRect nr = radar_name_rect(rr, rcx + 20.0f, rcy, 3.6f, 40.0f);
    check(std::fabs(nr.x - (rcx + 20.0f - 3.6f - 3.0f - 40.0f)) < 0.01f &&
              std::fabs(nr.w - 40.0f) < 0.01f,
          "name rect sits left of a right-side dot");
    const EspRect nl = radar_name_rect(rr, rcx - 20.0f, rcy, 3.6f, 40.0f);
    check(std::fabs(nl.x - (rcx - 20.0f + 3.6f + 3.0f)) < 0.01f,
          "name rect sits right of a left-side dot");
    const EspRect flipped = radar_name_rect_side(rcx + 20.0f, rcy, 3.6f, 40.0f, 1);
    check(std::fabs(flipped.x - (rcx + 20.0f + 3.6f + 3.0f)) < 0.01f,
          "name rect side can be flipped");
    check(radar_label_overlap(nr, nr), "a label overlaps itself");
    check(!radar_label_overlap(nr, flipped), "labels on different sides do not overlap");
    const EspRect far_label{rcx, rcy + 40.0f, 30.0f, 14.0f};
    check(!radar_label_overlap(nr, far_label), "labels far apart do not overlap");
    RadarPoint center_dot{};
    center_dot.show = true;
    center_dot.x = rcx + 10.0f;
    center_dot.y = rcy;
    check(radar_name_visible(rr, center_dot), "name shows for a dot near the center");
    RadarPoint rim_dot = center_dot;
    rim_dot.clamped = true;
    rim_dot.x = rcx + 80.0f;
    check(!radar_name_visible(rr, rim_dot), "name hides for a clamped dot");
    RadarPoint edge_dot = center_dot;
    edge_dot.x = rcx + 80.0f;
    check(!radar_name_visible(rr, edge_dot), "name hides near the rim");
    check(!radar_name_visible(rr, RadarPoint{}), "name hides when the dot is hidden");

    const RadarPoint dot = center_dot;
    const RadarPoint up = radar_look_tip(dot, 0.0f, 0.0f, 10.0f);
    check(up.show && std::fabs(up.x - dot.x) < 0.01f && std::fabs(up.y - (dot.y - 10.0f)) < 0.01f,
          "look tick points up when the player faces up");
    const RadarPoint right = radar_look_tip(dot, 0.0f, -90.0f, 10.0f);
    check(right.show && std::fabs(right.x - (dot.x + 10.0f)) < 0.01f &&
              std::fabs(right.y - dot.y) < 0.01f,
          "look tick turns with the player yaw");
    const RadarPoint north = radar_look_tip(dot, 90.0f, 90.0f, 10.0f);
    check(north.show && std::fabs(north.x - dot.x) < 0.01f &&
              std::fabs(north.y - (dot.y - 10.0f)) < 0.01f,
          "look tick points up on a fixed radar facing north");
    const RadarPoint east = radar_look_tip(dot, 90.0f, 0.0f, 10.0f);
    check(east.show && std::fabs(east.x - (dot.x + 10.0f)) < 0.01f &&
              std::fabs(east.y - dot.y) < 0.01f,
          "look tick points right on a fixed radar facing east");
    check(!radar_look_tip(RadarPoint{}, 0.0f, 0.0f, 10.0f).show, "no look tick for a hidden dot");
}

// 1.13.0: ammo bar, silent reload chip and grenade pin chip.
__declspec(noinline) void test_ammo_round() {
    using namespace wraith;
    check(weapon_max_clip(7) == 30 && weapon_max_clip(60) == 20 && weapon_max_clip(9) == 5,
          "AK-47, M4A1-S and AWP magazine sizes");
    check(weapon_max_clip(19) == 50 && weapon_max_clip(26) == 64, "P90 and BIZON magazine sizes");
    check(weapon_max_clip(14) == 100 && weapon_max_clip(28) == 150, "M249 and NEGEV magazine sizes");
    check(weapon_max_clip(1) == 7 && weapon_max_clip(4) == 20 && weapon_max_clip(61) == 12,
          "DEAGLE, GLOCK and USP-S magazine sizes");
    check(weapon_max_clip(31) == 1, "ZEUS has one shot");
    check(weapon_max_clip(42) == 0 && weapon_max_clip(43) == 0 && weapon_max_clip(49) == 0 &&
              weapon_max_clip(0) == 0 && weapon_max_clip(999) == 0,
          "knife, grenade, C4 and unknown items have no magazine");

    check(std::fabs(ammo_frac(15, 30) - 0.5f) < 0.001f, "half clip is half bar");
    check(ammo_frac(30, 30) == 1.0f && ammo_frac(0, 30) == 0.0f, "full and empty clip");
    check(ammo_frac(40, 30) == 1.0f && ammo_frac(-2, 30) == 0.0f, "clip is clamped");
    check(ammo_frac(5, 0) == 0.0f, "no magazine gives an empty bar");
    const Rgba low = ammo_color(6, 30);
    check(low.r == 255 && low.g == 74 && low.b == 74, "low clip is red");
    const Rgba ok = ammo_color(7, 30);
    check(ok.r == 236 && ok.g == 226 && ok.b == 200, "normal clip is warm white");
    check(ammo_color(1, 5).r == 255, "one AWP shot is red");
    check(ammo_color(2, 5).r == 236, "two AWP shots are warm white");

    PlayerEsp p{};
    p.stealth_reload = true;
    ChipDef chips[32];
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"SILENT" &&
              chips[0].slot == 3 && chips[0].icon == 3,
          "silent reload chip uses the reload slot and icon");
    check(chips[0].color.r == 120 && chips[0].color.g == 230 && chips[0].color.b == 180,
          "silent reload chip is mint green");
    p.reloading = true;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"SILENT",
          "silent reload replaces the reload chip");
    p.stealth_reload = false;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"RELOAD",
          "normal reload chip comes back");
    p.reloading = false;
    p.pin_pulled = true;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"PIN" &&
              chips[0].slot == 7 && chips[0].icon == 8,
          "pin chip uses slot 7 and the grenade icon");
    check(chips[0].color.r == 255 && chips[0].color.g == 170 && chips[0].color.b == 90,
          "pin chip is orange");
    p.flashed = true;
    p.aiming_at_you = true;
    check(player_chips(p, true, chips) == 3 && std::wstring(chips[2].label) == L"PIN",
          "pin chip comes last");
    check(player_chips(p, true, chips, false) == 2 && std::wstring(chips[1].label) == L"PIN",
          "pin chip stays when aim warning is off");
    p.flashed = false;
    p.aiming_at_you = false;
    p.pin_pulled = false;

    std::snprintf(p.weapon, sizeof(p.weapon), "HE");
    p.weapon_id = 44;
    p.clip = 1;
    Config cfg;
    std::vector<InfoSegment> segs = info_segments(p, cfg, 24.0f);
    check(segs.size() == 2 && segs[0].text == L"HE", "grenade hides the clip segment");
    std::snprintf(p.weapon, sizeof(p.weapon), "KNIFE");
    p.weapon_id = 42;
    p.clip = 0;
    segs = info_segments(p, cfg, 24.0f);
    check(segs.size() == 2 && segs[0].text == L"KNIFE", "knife hides the clip segment");
    std::snprintf(p.weapon, sizeof(p.weapon), "C4");
    p.weapon_id = 49;
    segs = info_segments(p, cfg, 24.0f);
    check(segs.size() == 2 && segs[0].text == L"C4", "C4 hides the clip segment");
    std::snprintf(p.weapon, sizeof(p.weapon), "AK-47");
    p.weapon_id = 7;
    p.clip = 30;
    segs = info_segments(p, cfg, 24.0f);
    check(segs.size() == 3 && segs[1].text == L"30", "rifle keeps the clip segment");

    Config defaults;
    check(!defaults.ammo_bar, "ammo bar is off by default");
    Config simple;
    simple.ammo_bar = true;
    check(!effective_config(simple).ammo_bar, "simple mode hides the ammo bar");
    simple.advanced_ui = true;
    check(effective_config(simple).ammo_bar, "advanced mode keeps the ammo bar");

    Snapshot snap;
    snap.in_game = true;
    snap.view.m[0] = snap.view.m[5] = snap.view.m[10] = snap.view.m[15] = 1.0f;
    PlayerEsp sp{};
    sp.index = 3;
    sp.health = 100;
    sp.origin = Vec3{0.0f, -0.5f, 0.0f};
    sp.head = Vec3{0.0f, 0.2f, 0.0f};
    sp.stealth_reload = true;
    sp.pin_pulled = true;
    snap.players[snap.player_count++] = sp;
    Config acfg;
    acfg.advanced_ui = true;
    acfg.ammo_bar = true;
    EspAnimator anim;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[3].chip_alpha[3] > 0.0f && anim.players[3].chip_alpha[3] < 1.0f,
          "silent reload chip fades in");
    check(anim.players[3].chip_alpha[7] > 0.0f && anim.players[3].chip_alpha[7] < 1.0f,
          "pin chip fades in");
}

// 1.14.0: flash timer, footstep sound rings and the walk chip.
__declspec(noinline) void test_alert_round() {
    using namespace wraith;
    check(flash_chip_label(0.0f) == L"FLASH", "no flash time keeps the plain label");
    check(flash_chip_label(0.04f) == L"FLASH", "tiny flash time keeps the plain label");
    check(flash_chip_label(2.4f) == L"FLASH 2.4s", "flash label shows the time left");
    check(flash_chip_label(0.06f) == L"FLASH 0.1s", "flash label rounds to one decimal");

    PlayerEsp p{};
    ChipDef chips[32];
    p.flashed = true;
    p.flash_remaining = 2.4f;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"FLASH 2.4s" &&
              chips[0].slot == 0 && chips[0].icon == 0,
          "flash chip shows the blind time left");
    p.flash_remaining = 0.0f;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"FLASH",
          "flash chip without a time is plain FLASH");
    p.flashed = false;

    p.walking = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"WALK" &&
              chips[0].slot == 8 && chips[0].icon == 9,
          "walk chip uses slot 8 and the footprint icon");
    check(chips[0].color.r == 170 && chips[0].color.g == 220 && chips[0].color.b == 120,
          "walk chip is soft lime");
    p.flashed = true;
    check(player_chips(p, true, chips) == 2 && chips[0].label == L"FLASH" &&
              chips[1].label == L"WALK",
          "walk chip comes after flash");
    check(player_chips(p, false, chips) == 0, "status flags off hides the walk chip");
    p.flashed = false;
    p.walking = false;

    Config defaults;
    check(defaults.sound_esp, "sound rings are on by default");
    Config simple;
    simple.sound_esp = true;
    check(!effective_config(simple).sound_esp, "simple mode hides sound rings");
    simple.advanced_ui = true;
    check(effective_config(simple).sound_esp, "advanced mode keeps sound rings");

    Snapshot snap;
    snap.in_game = true;
    snap.view.m[0] = snap.view.m[5] = snap.view.m[10] = snap.view.m[15] = 1.0f;
    PlayerEsp sp{};
    sp.index = 2;
    sp.health = 100;
    sp.origin = Vec3{0.0f, -0.5f, 0.0f};
    sp.head = Vec3{0.0f, 0.2f, 0.0f};
    sp.emit_sound_time = 10.0f;
    snap.players[snap.player_count++] = sp;
    Config acfg;
    acfg.advanced_ui = true;
    EspAnimator anim;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[2].sound_pulse == 0.0f, "first sight does not ring");
    snap.players[0].emit_sound_time = 10.5f;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[2].sound_pulse > 0.9f, "a new footstep starts the sound ring");
    for (int i = 0; i < 10; ++i) anim.update(snap, acfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.players[2].sound_pulse > 0.1f && anim.players[2].sound_pulse < 0.5f,
          "sound ring fades over time");
    for (int i = 0; i < 20; ++i) anim.update(snap, acfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.players[2].sound_pulse == 0.0f, "sound ring fades out");
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[2].sound_pulse == 0.0f, "same footstep time does not ring again");
    snap.players[0].emit_sound_time = 11.0f;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[2].sound_pulse > 0.9f, "next footstep rings again");
}

// 1.15.0: death markers, spotted-only filter and edge arrow names.
__declspec(noinline) void test_death_round() {
    using namespace wraith;
    check(std::fabs(units_to_meters(393.701f) - 10.0f) < 0.01f, "393.7 units is 10 meters");
    check(std::fabs(units_to_meters(distance_3d(Vec3{0.0f, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, 945.0f})) - 24.0f) <
              0.05f,
          "945 units is 24 meters");
    check(edge_arrow_label("Vitaliy", 24.0f) == L"Vitaliy 24m", "arrow label has name and distance");
    check(edge_arrow_label("", 24.0f) == L"24m", "arrow label without a name shows distance");
    check(edge_arrow_label(nullptr, 10.0f) == L"10m", "arrow label with a null name shows distance");
    check(edge_arrow_label("abcdefghijklmnopqrst", 10.0f) == L"abcdefghijklm\u2026 10m",
          "long arrow name is cut with an ellipsis");

    Config defaults;
    check(defaults.death_markers, "death markers are on by default");
    check(!defaults.spotted_only, "spotted-only filter is off by default");
    Config simple;
    simple.death_markers = true;
    simple.spotted_only = true;
    const Config eff_simple = effective_config(simple);
    check(!eff_simple.death_markers, "simple mode hides death markers");
    check(eff_simple.spotted_only, "simple mode keeps the spotted-only filter");
    simple.advanced_ui = true;
    check(effective_config(simple).death_markers, "advanced mode keeps death markers");

    Snapshot snap;
    snap.in_game = true;
    snap.view.m[0] = snap.view.m[5] = snap.view.m[10] = snap.view.m[15] = 1.0f;
    PlayerEsp seen{};
    seen.index = 0;
    seen.health = 100;
    seen.spotted = true;
    seen.origin = Vec3{0.0f, -0.5f, 0.0f};
    seen.head = Vec3{0.0f, 0.2f, 0.0f};
    snap.players[snap.player_count++] = seen;
    PlayerEsp hidden{};
    hidden.index = 1;
    hidden.health = 100;
    hidden.origin = Vec3{0.0f, -0.5f, 0.0f};
    hidden.head = Vec3{0.0f, 0.2f, 0.0f};
    snap.players[snap.player_count++] = hidden;
    PlayerEsp off_hidden{};
    off_hidden.index = 2;
    off_hidden.health = 100;
    off_hidden.origin = Vec3{5.0f, 0.0f, 1.0f};
    off_hidden.head = Vec3{5.0f, 0.2f, 1.0f};
    snap.players[snap.player_count++] = off_hidden;
    PlayerEsp off_seen = off_hidden;
    off_seen.index = 3;
    off_seen.spotted = true;
    snap.players[snap.player_count++] = off_seen;
    Config acfg;
    acfg.animations = false;
    acfg.spotted_only = true;
    EspAnimator anim;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].active, "spotted enemy is drawn");
    check(!anim.players[1].active, "unspotted enemy is hidden with spotted_only");
    check(anim.arrow_alpha[2] == 0.0f, "unspotted off-screen enemy gets no arrow");
    check(anim.arrow_alpha[3] == 1.0f, "spotted off-screen enemy gets an arrow");
    acfg.spotted_only = false;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[1].active, "unspotted enemy is drawn when the filter is off");

    DeadEsp d{};
    d.origin = Vec3{0.0f, -0.5f, 0.0f};
    d.death_time = 97.5f;
    d.headshot = true;
    std::snprintf(d.name, sizeof(d.name), "NiKo");
    snap.dead[snap.dead_count++] = d;
    check(snap.dead_count == 1 && snap.dead[0].headshot, "snapshot keeps the death marker");
}

// 1.16.0: smoke radius, fire shape and radar health numbers.
__declspec(noinline) void test_area_round() {
    using namespace wraith;
    check(kSmokeRadius == 144.0f, "smoke radius is 144 units");
    check(fire_radius(0) == 150.0f, "molotov radius is 150 units");
    check(fire_radius(1) == 110.0f, "incendiary radius is 110 units");
    check(fire_radius(2) == 150.0f, "unknown fire type uses the molotov radius");
    const Vec3 c{100.0f, 200.0f, 50.0f};
    const Vec3 p0 = ground_circle_point(c, 144.0f, 0.0f);
    check(std::fabs(p0.x - 244.0f) < 0.01f && std::fabs(p0.y - 200.0f) < 0.01f &&
              std::fabs(p0.z - 50.0f) < 0.01f,
          "ground circle point at angle 0");
    const Vec3 p90 = ground_circle_point(c, 144.0f, 1.5707963f);
    check(std::fabs(p90.x - 100.0f) < 0.01f && std::fabs(p90.y - 344.0f) < 0.01f,
          "ground circle point at angle 90");

    PlayerEsp p{};
    std::snprintf(p.name, sizeof(p.name), "Vitaliy");
    p.health = 100;
    check(radar_label_text(p, true, false) == L"Vitaliy", "radar label with names only");
    check(radar_label_text(p, false, true) == L"100", "radar label with health only");
    check(radar_label_text(p, true, true) == L"Vitaliy 100", "radar label with name and health");
    check(radar_label_text(p, false, false).empty(), "radar label off is empty");
    PlayerEsp anon{};
    anon.health = 23;
    check(radar_label_text(anon, true, true) == L"23", "radar label without a name shows health");
    check(radar_label_text(anon, true, false).empty(), "radar label without a name is empty");

    Config defaults;
    check(defaults.area_effects, "area effects are on by default");
    check(!defaults.radar_health, "radar health is off by default");
    Config simple;
    simple.area_effects = true;
    simple.radar_health = true;
    const Config eff_simple = effective_config(simple);
    check(!eff_simple.area_effects, "simple mode hides area effects");
    check(eff_simple.radar_health, "simple mode keeps the radar health flag");
    simple.advanced_ui = true;
    check(effective_config(simple).area_effects, "advanced mode keeps area effects");

    WorldEsp w{};
    check(w.fire_cells == 0 && w.fire_type == 0, "world entity starts with no fire cells");
    w.fire_cells = 2;
    w.fire_pos[0] = Vec3{1.0f, 2.0f, 3.0f};
    w.fire_pos[1] = Vec3{4.0f, 5.0f, 6.0f};
    check(w.fire_cells == 2 && w.fire_pos[1].z == 6.0f, "world entity keeps fire cells");
}

// 1.17.0: ghost trail, grenade warning, radar timers and burning fire cells.
__declspec(noinline) void test_trail_round() {
    using namespace wraith;
    check(nade_warn_range(WorldKind::HE) == 350.0f, "HE warning range is 350 units");
    check(nade_warn_range(WorldKind::Flash) == 600.0f, "flash warning range is 600 units");
    check(nade_warn_range(WorldKind::Molotov) == 300.0f, "molotov warning range is 300 units");
    check(nade_warn_range(WorldKind::Fire) == 300.0f, "fire warning range is 300 units");
    check(nade_warn_range(WorldKind::Smoke) == 0.0f && nade_warn_range(WorldKind::Decoy) == 0.0f,
          "smoke and decoy have no warning range");
    const Vec3 local{0.0f, 0.0f, 0.0f};
    WorldEsp w{};
    w.kind = WorldKind::HE;
    w.origin = Vec3{300.0f, 0.0f, 0.0f};
    w.detonate_time = 101.0f;
    check(nade_danger(w, local, 100.0f), "close HE about to pop warns");
    w.origin = Vec3{400.0f, 0.0f, 0.0f};
    check(!nade_danger(w, local, 100.0f), "far HE does not warn");
    w.origin = Vec3{300.0f, 0.0f, 0.0f};
    w.detonate_time = 104.0f;
    check(!nade_danger(w, local, 100.0f), "HE with time left does not warn yet");
    w.kind = WorldKind::Flash;
    w.origin = Vec3{550.0f, 0.0f, 0.0f};
    w.detonate_time = 102.0f;
    check(nade_danger(w, local, 100.0f), "close flash warns");
    w.kind = WorldKind::Molotov;
    w.origin = Vec3{250.0f, 0.0f, 0.0f};
    w.detonate_time = 101.0f;
    check(nade_danger(w, local, 100.0f), "close molotov warns");
    w.kind = WorldKind::Fire;
    w.origin = Vec3{200.0f, 0.0f, 0.0f};
    w.active_effect = true;
    check(nade_danger(w, local, 100.0f), "burning fire near you warns");
    w.active_effect = false;
    check(!nade_danger(w, local, 100.0f), "fire that is not burning does not warn");
    w.kind = WorldKind::Decoy;
    w.origin = Vec3{50.0f, 0.0f, 0.0f};
    w.detonate_time = 101.0f;
    check(!nade_danger(w, local, 100.0f), "decoy never warns");
    w.kind = WorldKind::Smoke;
    check(!nade_danger(w, local, 100.0f), "smoke never warns");

    check(radar_timer_text(13.0f) == L"13s", "radar timer over 10 seconds has no decimal");
    check(radar_timer_text(4.2f) == L"4.2s", "radar timer under 10 seconds has one decimal");
    check(radar_timer_text(0.0f) == L"0.0s", "radar timer at zero");

    Config defaults;
    check(!defaults.trails, "trails are off by default");
    check(defaults.nade_warning, "nade warning is on by default");
    check(defaults.radar_timers, "radar timers are on by default");
    Config simple;
    simple.trails = true;
    simple.nade_warning = true;
    simple.radar_timers = true;
    const Config eff_simple = effective_config(simple);
    check(!eff_simple.trails && !eff_simple.nade_warning, "simple mode hides trails and nade warning");
    check(eff_simple.radar_timers, "simple mode keeps the radar timers flag");
    simple.advanced_ui = true;
    check(effective_config(simple).trails && effective_config(simple).nade_warning,
          "advanced mode keeps trails and nade warning");

    WorldEsp fire{};
    check(fire.fire_burning[0] == 0, "fire cells start not burning");
    fire.fire_burning[0] = 1;
    fire.fire_burning[1] = 0;
    fire.fire_cells = 2;
    check(fire.fire_burning[0] == 1 && fire.fire_burning[1] == 0, "fire keeps the burning flags");

    Snapshot snap;
    snap.in_game = true;
    snap.view.m[0] = snap.view.m[5] = 1.0f / 1500.0f;
    snap.view.m[10] = snap.view.m[15] = 1.0f;
    PlayerEsp p{};
    p.index = 0;
    p.health = 100;
    p.origin = Vec3{0.0f, -750.0f, 0.0f};
    p.head = Vec3{0.0f, 300.0f, 0.0f};
    snap.players[snap.player_count++] = p;
    Config acfg;
    acfg.animations = false;
    acfg.trails = true;
    EspAnimator anim;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].active && anim.players[0].trail_count == 1, "trail starts with one point");
    check(anim.players[0].trail[0].x == 0.0f, "first trail point is the start spot");
    snap.players[0].origin.x = 30.0f;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.1f);
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.players[0].trail_count == 1, "trail waits for the interval");
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.players[0].trail_count == 2 && anim.players[0].trail[0].x == 30.0f &&
              anim.players[0].trail[1].x == 0.0f,
          "trail adds a point after moving");
    snap.players[0].origin.x = 60.0f;
    for (int i = 0; i < 3; ++i) anim.update(snap, acfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.players[0].trail_count == 3 && anim.players[0].trail[0].x == 60.0f &&
              anim.players[0].trail[1].x == 30.0f && anim.players[0].trail[2].x == 0.0f,
          "trail keeps the newest point first");
    for (int i = 0; i < 10; ++i) {
        snap.players[0].origin.x += 30.0f;
        for (int k = 0; k < 3; ++k) anim.update(snap, acfg, 1920.0f, 1080.0f, 0.1f);
    }
    check(anim.players[0].trail_count == kMaxTrailPoints, "trail stops at the max points");
    check(anim.players[0].trail[0].x == 360.0f, "trail newest point is the last spot");
    acfg.trails = false;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].trail_count == 0, "trail clears when the option is off");
    acfg.trails = true;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    snap.player_count = 0;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].trail_count == 0, "trail clears when the player is gone");
}

// 1.18.0: radar last seen, spectator camera mode and fire warning cells.
__declspec(noinline) void test_last_seen_round() {
    using namespace wraith;
    check(spectator_mode_text(0).empty(), "observer mode none has no text");
    check(spectator_mode_text(1) == L"fixed", "observer mode fixed text");
    check(spectator_mode_text(2) == L"eye", "observer mode in eye text");
    check(spectator_mode_text(3) == L"chase", "observer mode chase text");
    check(spectator_mode_text(4) == L"free", "observer mode roaming text");
    check(spectator_mode_text(5).empty(), "unknown observer mode has no text");

    Config defaults;
    check(defaults.radar_last_seen, "radar last seen is on by default");
    check(defaults.spectator_mode, "spectator mode is on by default");
    Config simple;
    simple.radar_last_seen = true;
    simple.spectator_mode = true;
    const Config eff_simple = effective_config(simple);
    check(eff_simple.radar_last_seen && eff_simple.spectator_mode,
          "simple mode keeps the radar last seen and spectator mode flags");
    simple.advanced_ui = true;
    check(effective_config(simple).radar_last_seen && effective_config(simple).spectator_mode,
          "advanced mode keeps the radar last seen and spectator mode flags");

    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    snap.view.m[0] = snap.view.m[5] = 1.0f / 1500.0f;
    snap.view.m[10] = snap.view.m[15] = 1.0f;
    PlayerEsp p{};
    p.index = 0;
    p.health = 100;
    p.origin = Vec3{0.0f, -750.0f, 0.0f};
    p.head = Vec3{0.0f, 300.0f, 0.0f};
    p.spotted = true;
    snap.players[snap.player_count++] = p;
    Config acfg;
    acfg.animations = false;
    acfg.spotted_only = true;
    EspAnimator anim;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.last_seen[0].valid && anim.last_seen[0].time == 100.0f &&
              anim.last_seen[0].pos.y == -750.0f,
          "spotted enemy records the last seen spot");
    snap.curtime = 102.0f;
    snap.players[0].spotted = false;
    snap.players[0].origin.x = 300.0f;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.last_seen[0].valid && anim.last_seen[0].pos.x == 0.0f &&
              anim.last_seen[0].time == 100.0f,
          "unspotted enemy keeps the old last seen spot");
    check(!anim.players[0].active, "unspotted enemy is hidden with spotted_only");
    snap.players[0].spotted = true;
    snap.curtime = 104.0f;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.last_seen[0].pos.x == 300.0f && anim.last_seen[0].time == 104.0f,
          "spotted enemy updates the last seen spot");

    PlayerEsp mate{};
    mate.index = 1;
    mate.teammate = true;
    mate.spotted = true;
    mate.origin = Vec3{100.0f, -750.0f, 0.0f};
    mate.head = Vec3{100.0f, 300.0f, 0.0f};
    snap.players[snap.player_count++] = mate;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(!anim.last_seen[1].valid, "teammates do not record a last seen spot");

    snap.spectators[0][0] = 'A';
    snap.spectators[0][1] = '\0';
    snap.spectator_mode[0] = 3;
    snap.spectator_count = 1;
    check(snap.spectator_count == 1 && snap.spectator_mode[0] == 3,
          "snapshot keeps the spectator mode");

    WorldEsp fire{};
    fire.kind = WorldKind::Fire;
    fire.active_effect = true;
    fire.origin = Vec3{500.0f, 0.0f, 0.0f};
    fire.fire_cells = 2;
    fire.fire_pos[0] = Vec3{500.0f, 0.0f, 0.0f};
    fire.fire_burning[0] = 1;
    fire.fire_pos[1] = Vec3{100.0f, 0.0f, 0.0f};
    fire.fire_burning[1] = 1;
    const Vec3 local{0.0f, 0.0f, 0.0f};
    check(nade_danger(fire, local, 100.0f), "fire warns when a burning cell is near you");
    fire.fire_burning[1] = 0;
    check(!nade_danger(fire, local, 100.0f), "fire cell that is out does not warn");
}

// 1.19.0: low HP chip, square radar and focus target halo.
__declspec(noinline) void test_focus_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.radar_square, "square radar is off by default");
    check(!defaults.focus_target, "focus target is off by default");
    Config simple;
    simple.radar_square = true;
    simple.focus_target = true;
    const Config eff_simple = effective_config(simple);
    check(!eff_simple.radar_square && !eff_simple.focus_target,
          "simple mode hides the square radar and focus target flags");
    simple.advanced_ui = true;
    const Config eff_adv = effective_config(simple);
    check(eff_adv.radar_square && eff_adv.focus_target,
          "advanced mode keeps the square radar and focus target flags");

    PlayerEsp p{};
    p.health = 100;
    p.armor = 100;
    ChipDef chips[32];
    check(player_chips(p, true, chips) == 0, "full health has no low chip");
    p.health = 26;
    check(player_chips(p, true, chips) == 0, "health 26 has no low chip");
    p.health = 25;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"LOW" &&
              chips[0].slot == 9 && chips[0].icon == 10,
          "low health chip has the heart icon");
    check(chips[0].color.r == 255 && chips[0].color.g == 90 && chips[0].color.b == 90,
          "low health chip is red");
    p.health = 1;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"LOW",
          "1 hp shows the low chip");
    p.health = 0;
    check(player_chips(p, true, chips) == 0, "dead player has no low chip");
    p.health = 25;
    check(player_chips(p, false, chips) == 0, "status flags off hides the low chip");
    p.health = 20;
    p.scoped = true;
    p.walking = true;
    check(player_chips(p, true, chips) == 3 && std::wstring(chips[2].label) == L"LOW",
          "low chip comes after the other chips");

    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    snap.view.m[0] = snap.view.m[5] = 1.0f / 1500.0f;
    snap.view.m[10] = snap.view.m[15] = 1.0f;
    PlayerEsp low{};
    low.index = 0;
    low.health = 20;
    low.origin = Vec3{0.0f, -750.0f, 0.0f};
    low.head = Vec3{0.0f, 300.0f, 0.0f};
    snap.players[snap.player_count++] = low;
    Config acfg;
    acfg.animations = false;
    EspAnimator anim;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].active && anim.players[0].chip_alpha[9] == 1.0f,
          "low health chip turns on in the animator");
    snap.players[0].health = 60;
    anim.update(snap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].chip_alpha[9] == 0.0f, "low health chip turns off when health is back");

    // Square radar: points clamp to the square rim and names use the square range.
    const EspRect rr = radar_rect(1920.0f);
    const float rcx = rr.x + rr.w * 0.5f;
    const float rcy = rr.y + rr.h * 0.5f;
    const float radius = rr.w * 0.5f - 6.0f;
    const Vec3 local{0.0f, 0.0f, 0.0f};
    const RadarPoint corner = radar_point(rr, local, 90.0f, Vec3{2000.0f, 2000.0f, 0.0f}, 1800.0f, true);
    check(corner.show && corner.clamped && std::fabs(corner.x - (rcx + radius)) < 0.01f &&
              std::fabs(corner.y - (rcy - radius)) < 0.01f,
          "square radar clamps a far point to the square corner");
    const RadarPoint round_corner = radar_point(rr, local, 90.0f, Vec3{2000.0f, 2000.0f, 0.0f}, 1800.0f);
    check(round_corner.show && round_corner.clamped &&
              std::fabs(round_corner.x - (rcx + radius * 0.7071f)) < 0.05f,
          "circle radar still clamps to the circle rim");
    const RadarPoint inside = radar_point(rr, local, 90.0f, Vec3{900.0f, 900.0f, 0.0f}, 1800.0f, true);
    check(inside.show && !inside.clamped && std::fabs(inside.x - (rcx + radius * 0.5f)) < 0.01f &&
              std::fabs(inside.y - (rcy - radius * 0.5f)) < 0.01f,
          "square radar keeps a near point in place");
    RadarPoint diag_dot{};
    diag_dot.show = true;
    diag_dot.x = rcx + radius * 0.60f;
    diag_dot.y = rcy + radius * 0.60f;
    check(!radar_name_visible(rr, diag_dot), "circle radar hides a name near the corner");
    check(radar_name_visible(rr, diag_dot, true), "square radar shows a name near the corner");
    check(radar_timer_text(9.96f) == L"10s", "radar timer rounds 9.96 up to 10s");
    check(radar_timer_text(9.94f) == L"9.9s", "radar timer keeps one decimal under 9.95");

    // Focus target: nearest enemy box to the crosshair, teammates and hidden boxes skipped.
    EspAnimator fanim;
    auto add_box = [&](int i, float left, float top, float w, float h, bool teammate, bool visible,
                       bool active) {
        PlayerAnim& a = fanim.players[i];
        a.active = active;
        a.alpha = active ? 1.0f : 0.0f;
        a.player.teammate = teammate;
        a.box = BoxGeometry{visible, left, top, w, h, 0.0f, 0.0f};
    };
    add_box(1, 1010.0f, 500.0f, 100.0f, 80.0f, false, true, true);
    add_box(2, 910.0f, 500.0f, 100.0f, 80.0f, true, true, true);
    add_box(3, 910.0f, 790.0f, 100.0f, 80.0f, false, true, true);
    add_box(4, 910.0f, 500.0f, 100.0f, 80.0f, false, true, false);
    add_box(5, 910.0f, 500.0f, 100.0f, 80.0f, false, false, true);
    check(focus_target_index(fanim, 1920.0f, 1080.0f) == 1,
          "focus target picks the nearest enemy box to the crosshair");
    add_box(6, 910.0f, 590.0f, 100.0f, 80.0f, false, true, true);
    check(focus_target_index(fanim, 1920.0f, 1080.0f) == 6,
          "focus target picks the closer enemy box");
    add_box(0, 910.0f, 500.0f, 100.0f, 80.0f, false, true, true);
    check(focus_target_index(fanim, 1920.0f, 1080.0f) == 0,
          "focus target picks the box on the crosshair");
    check(focus_target_index(fanim, 1920.0f, 1080.0f, 10.0f) == 0,
          "focus target respects the max distance");
    fanim.players[0].active = false;
    check(focus_target_index(fanim, 1920.0f, 1080.0f, 50.0f) == -1,
          "focus target hides when no enemy is close to the crosshair");
    check(focus_target_index(fanim, 0.0f, 1080.0f) == -1, "focus target needs a screen size");
    fanim.players[1].player.teammate = true;
    fanim.players[6].player.teammate = true;
    check(focus_target_index(fanim, 1920.0f, 1080.0f) == -1,
          "focus target ignores teammates and far enemies");
}

// 1.20.0: smoke chip, re-fire timer chip and distance fade.
__declspec(noinline) void test_smoke_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.distance_fade, "distance fade is off by default");
    Config simple;
    simple.distance_fade = true;
    check(!effective_config(simple).distance_fade, "simple mode hides distance fade");
    simple.advanced_ui = true;
    check(effective_config(simple).distance_fade, "advanced mode keeps distance fade");

    check(refire_delay(9) == 1.455f, "AWP re-fire delay");
    check(refire_delay(40) == 1.25f, "SSG 08 re-fire delay");
    check(refire_delay(1) == 0.225f, "Deagle re-fire delay");
    check(refire_delay(64) == 0.5f, "R8 re-fire delay");
    check(refire_delay(35) == 0.88f, "Nova re-fire delay");
    check(refire_delay(25) == 0.35f, "XM1014 re-fire delay");
    check(refire_delay(29) == 0.85f, "Sawed-Off re-fire delay");
    check(refire_delay(27) == 0.85f, "MAG-7 re-fire delay");
    check(refire_delay(7) == 0.0f, "AK-47 has no re-fire timer");
    check(refire_delay(42) == 0.0f, "knife has no re-fire timer");
    check(refire_delay(0) == 0.0f, "unknown weapon has no re-fire timer");
    check(refire_chip_label(1.455f) == L"REFIRE 1.5s", "re-fire label shows one decimal");
    check(refire_chip_label(0.0f) == L"REFIRE", "re-fire label at zero has no time");

    PlayerEsp p{};
    p.health = 100;
    p.armor = 100;
    ChipDef chips[32];
    check(player_chips(p, true, chips) == 0, "no smoke or refire chip by default");
    p.behind_smoke = true;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"SMOKE" &&
              chips[0].slot == 10 && chips[0].icon == 11,
          "smoke chip has the cloud icon");
    check(chips[0].color.r == 196 && chips[0].color.g == 210 && chips[0].color.b == 228,
          "smoke chip is light gray");
    check(player_chips(p, false, chips) == 0, "status flags off hides the smoke chip");
    p.behind_smoke = false;
    p.refire_remaining = 1.2f;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"REFIRE 1.2s" &&
              chips[0].slot == 11 && chips[0].icon == 12,
          "refire chip has the bullet icon");
    check(chips[0].color.r == 255 && chips[0].color.g == 196 && chips[0].color.b == 110,
          "refire chip is gold");
    p.refire_remaining = 0.04f;
    check(player_chips(p, true, chips) == 0, "refire chip hides under 0.05 seconds");
    p.refire_remaining = 0.0f;
    p.scoped = true;
    p.walking = true;
    p.health = 20;
    p.behind_smoke = true;
    p.refire_remaining = 0.9f;
    check(player_chips(p, true, chips) == 5 && std::wstring(chips[3].label) == L"SMOKE" &&
              std::wstring(chips[4].label) == L"REFIRE 0.9s",
          "smoke and refire chips come after the other chips");

    // Smoke between you and the enemy.
    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    WorldEsp sm{};
    sm.kind = WorldKind::Smoke;
    sm.origin = Vec3{500.0f, 0.0f, 0.0f};
    sm.active_effect = true;
    sm.effect_tick = static_cast<int>((snap.curtime - 5.0f) * kGameTickRate);
    snap.world[snap.world_count++] = sm;
    const Vec3 local{0.0f, 0.0f, 0.0f};
    check(smoke_between(snap, local, Vec3{1000.0f, 0.0f, 0.0f}), "smoke between you and the enemy");
    check(!smoke_between(snap, local, Vec3{100.0f, 0.0f, 0.0f}), "smoke past the enemy is ignored");
    check(smoke_between(snap, local, Vec3{500.0f, 0.0f, 0.0f}), "enemy inside the smoke");
    check(!smoke_between(snap, local, Vec3{1000.0f, 400.0f, 0.0f}),
          "smoke far from the line is ignored");
    snap.world[0].origin = Vec3{500.0f, 100.0f, 0.0f};
    check(smoke_between(snap, local, Vec3{1000.0f, 0.0f, 0.0f}), "smoke near the line still counts");
    snap.world[0].origin = Vec3{0.0f, 0.0f, 0.0f};
    check(!smoke_between(snap, local, Vec3{1000.0f, 0.0f, 0.0f}),
          "smoke on you is not behind the enemy");
    snap.world[0].origin = Vec3{-500.0f, 0.0f, 0.0f};
    check(!smoke_between(snap, local, Vec3{1000.0f, 0.0f, 0.0f}), "smoke behind you is ignored");
    snap.world[0].origin = Vec3{500.0f, 0.0f, 0.0f};
    snap.world[0].active_effect = false;
    check(!smoke_between(snap, local, Vec3{1000.0f, 0.0f, 0.0f}), "smoke in the air is ignored");
    snap.world[0].active_effect = true;
    snap.world[0].effect_tick = static_cast<int>((snap.curtime - 20.0f) * kGameTickRate);
    check(!smoke_between(snap, local, Vec3{1000.0f, 0.0f, 0.0f}), "expired smoke is ignored");
    snap.world[0].kind = WorldKind::Fire;
    snap.world[0].effect_tick = static_cast<int>((snap.curtime - 2.0f) * kGameTickRate);
    check(!smoke_between(snap, local, Vec3{1000.0f, 0.0f, 0.0f}), "fire is not a smoke");

    // Animator: smoke chip and re-fire timer.
    Snapshot asnap;
    asnap.in_game = true;
    asnap.curtime = 100.0f;
    asnap.view.m[0] = asnap.view.m[5] = 1.0f / 1500.0f;
    asnap.view.m[10] = asnap.view.m[15] = 1.0f;
    PlayerEsp ep{};
    ep.index = 0;
    ep.health = 100;
    ep.weapon_id = 9;
    ep.origin = Vec3{0.0f, -750.0f, 0.0f};
    ep.head = Vec3{0.0f, 300.0f, 0.0f};
    asnap.players[asnap.player_count++] = ep;
    WorldEsp asm_{};
    asm_.kind = WorldKind::Smoke;
    asm_.origin = Vec3{0.0f, -375.0f, 0.0f};
    asm_.active_effect = true;
    asm_.effect_tick = static_cast<int>((asnap.curtime - 5.0f) * kGameTickRate);
    asnap.world[asnap.world_count++] = asm_;
    Config acfg;
    acfg.animations = false;
    EspAnimator anim;
    anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].active && anim.players[0].player.behind_smoke &&
              anim.players[0].chip_alpha[10] == 1.0f,
          "smoke chip turns on when a smoke is between you and the enemy");
    check(anim.players[0].chip_alpha[11] == 0.0f, "no refire chip before a shot");
    asnap.players[0].firing = true;
    anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(std::fabs(anim.players[0].player.refire_remaining - 1.455f) < 0.001f &&
              anim.players[0].chip_alpha[11] == 1.0f,
          "AWP shot starts the refire timer");
    asnap.players[0].firing = false;
    asnap.curtime = 101.0f;
    anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(std::fabs(anim.players[0].player.refire_remaining - 0.455f) < 0.001f &&
              anim.players[0].chip_alpha[11] == 1.0f,
          "refire timer counts down");
    asnap.curtime = 101.5f;
    anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].player.refire_remaining == 0.0f && anim.players[0].chip_alpha[11] == 0.0f,
          "refire chip turns off when the gun can shoot again");
    asnap.players[0].weapon_id = 7;
    asnap.players[0].firing = true;
    asnap.curtime = 102.0f;
    anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].player.refire_remaining == 0.0f && anim.players[0].chip_alpha[11] == 0.0f,
          "AK-47 shot has no refire timer");

    // Distance fade.
    check(distance_fade_alpha(0.0f, 3000.0f) == 1.0f, "near player is fully visible");
    check(distance_fade_alpha(1500.0f, 3000.0f) == 1.0f, "fade starts at half max distance");
    check(std::fabs(distance_fade_alpha(2250.0f, 3000.0f) - 0.7f) < 0.001f,
          "fade is halfway at 75% of max distance");
    check(distance_fade_alpha(3000.0f, 3000.0f) == 0.4f, "fade ends at 40% at max distance");
    check(distance_fade_alpha(4000.0f, 3000.0f) == 0.4f, "fade stays at 40% past max distance");
    check(distance_fade_alpha(100.0f, 0.0f) == 1.0f, "fade needs a max distance");
}

// 1.21.0: crosshair fade, no armor chip, far dot and radar timer labels.
__declspec(noinline) void test_fade_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.crosshair_fade, "crosshair fade is off by default");
    check(!defaults.far_dot, "far dot is off by default");
    Config simple;
    simple.crosshair_fade = true;
    simple.far_dot = true;
    check(!effective_config(simple).crosshair_fade && !effective_config(simple).far_dot,
          "simple mode hides crosshair fade and far dot");
    simple.advanced_ui = true;
    check(effective_config(simple).crosshair_fade && effective_config(simple).far_dot,
          "advanced mode keeps crosshair fade and far dot");

    check(kCrosshairFadeRadius == 90.0f, "crosshair fade radius is 90 px");
    check(crosshair_fade_alpha(0.0f) == kCrosshairMinAlpha, "ESP at the crosshair is very faint");
    check(std::fabs(crosshair_fade_alpha(45.0f) - 0.61f) < 0.001f,
          "crosshair fade is halfway at half radius");
    check(crosshair_fade_alpha(90.0f) == 1.0f, "crosshair fade ends at the radius");
    check(crosshair_fade_alpha(200.0f) == 1.0f, "far from the crosshair is fully visible");
    check(crosshair_fade_alpha(10.0f, 0.0f) == 1.0f, "crosshair fade needs a radius");
    check(kFarDotHeight == 24.0f, "far dot box height is 24 px");

    PlayerEsp p{};
    p.health = 100;
    p.armor = 100;
    ChipDef chips[32];
    check(player_chips(p, true, chips) == 0, "armored player has no no-armor chip");
    p.armor = 0;
    check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"NO ARMOR" &&
              chips[0].slot == 12 && chips[0].icon == 13,
          "no armor chip has the shield slash icon");
    check(chips[0].color.r == 169 && chips[0].color.g == 199 && chips[0].color.b == 232,
          "no armor chip is light blue");
    check(player_chips(p, false, chips) == 0, "status flags off hides the no armor chip");
    p.health = 0;
    check(player_chips(p, true, chips) == 0, "dead player has no no-armor chip");
    p.health = 100;
    p.armor = 1;
    check(player_chips(p, true, chips) == 0, "one armor point hides the no armor chip");
    p.armor = 0;
    p.scoped = true;
    p.walking = true;
    p.health = 20;
    p.behind_smoke = true;
    p.refire_remaining = 0.9f;
    check(player_chips(p, true, chips) == 6 && std::wstring(chips[5].label) == L"NO ARMOR",
          "no armor chip comes after the other chips");

    // Animator: no armor chip turns on and off.
    Snapshot asnap;
    asnap.in_game = true;
    asnap.curtime = 100.0f;
    asnap.view.m[0] = asnap.view.m[5] = 1.0f / 1500.0f;
    asnap.view.m[10] = asnap.view.m[15] = 1.0f;
    PlayerEsp ep{};
    ep.index = 0;
    ep.health = 100;
    ep.armor = 0;
    ep.weapon_id = 7;
    ep.origin = Vec3{0.0f, -750.0f, 0.0f};
    ep.head = Vec3{0.0f, 300.0f, 0.0f};
    asnap.players[asnap.player_count++] = ep;
    Config acfg;
    acfg.animations = false;
    EspAnimator anim;
    anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].active && anim.players[0].chip_alpha[12] == 1.0f,
          "no armor chip turns on for a player with no armor");
    asnap.players[0].armor = 100;
    anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].chip_alpha[12] == 0.0f, "no armor chip turns off with armor");

    // Radar timer labels: under the icon, or above it when it would overlap.
    const EspRect below = radar_timer_rect(100.0f, 100.0f, 8.0f, 20.0f, false);
    check(below.x == 90.0f && below.y == 109.0f && below.w == 20.0f && below.h == 12.0f,
          "radar timer sits under the icon");
    const EspRect above = radar_timer_rect(100.0f, 100.0f, 8.0f, 20.0f, true);
    check(above.x == 90.0f && above.y == 79.0f && above.w == 20.0f && above.h == 12.0f,
          "radar timer moves above the icon");
    const EspRect dot_box{92.0f, 92.0f, 16.0f, 16.0f};
    check(!radar_label_overlap(below, dot_box), "radar timer below does not overlap its own dot");
    check(!radar_label_overlap(above, dot_box), "radar timer above does not overlap its own dot");
    const EspRect other_label{80.0f, 108.0f, 30.0f, 12.0f};
    check(radar_label_overlap(below, other_label), "radar timer below hits a label in the way");
    check(!radar_label_overlap(above, other_label), "radar timer above clears the label in the way");
}

// 1.22.0: damage numbers, projectile trails and the defusing chip ring.
__declspec(noinline) void test_feedback_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.damage_numbers, "damage numbers are off by default");
    check(!defaults.projectile_trails, "projectile trails are off by default");
    Config simple;
    simple.damage_numbers = true;
    simple.projectile_trails = true;
    check(!effective_config(simple).damage_numbers && !effective_config(simple).projectile_trails,
          "simple mode hides damage numbers and projectile trails");
    simple.advanced_ui = true;
    check(effective_config(simple).damage_numbers && effective_config(simple).projectile_trails,
          "advanced mode keeps damage numbers and projectile trails");

    check(damage_popup_alpha(0.0f) == 1.0f, "damage number starts fully visible");
    check(damage_popup_alpha(0.2f) == 1.0f, "damage number holds for a moment");
    check(std::fabs(damage_popup_alpha(0.5f) - 0.6838f) < 0.001f,
          "damage number fades out after the hold");
    check(damage_popup_alpha(0.9f) == 0.0f, "damage number ends after 0.9 seconds");
    check(damage_popup_alpha(1.5f) == 0.0f, "damage number stays hidden after it ends");
    check(damage_popup_alpha(-0.1f) == 0.0f, "negative age hides the damage number");
    check(damage_popup_rise(0.0f) == 0.0f, "damage number starts at the box");
    check(std::fabs(damage_popup_rise(0.45f) - 12.0f) < 0.01f,
          "damage number rises halfway at half time");
    check(damage_popup_rise(0.9f) == 16.0f, "damage number ends 16 px higher");
    check(damage_popup_rise(2.0f) == 16.0f, "damage rise clamps at the top");
    check(damage_popup_label(37) == L"-37", "damage number label");
    check(damage_popup_label(0).empty(), "zero damage has no label");

    check(world_trail_kind(WorldKind::HE, false), "HE grenade leaves a trail");
    check(world_trail_kind(WorldKind::Flash, false), "flashbang leaves a trail");
    check(world_trail_kind(WorldKind::Molotov, false), "molotov leaves a trail");
    check(world_trail_kind(WorldKind::Decoy, false), "decoy leaves a trail");
    check(world_trail_kind(WorldKind::Smoke, false), "smoke grenade in the air leaves a trail");
    check(!world_trail_kind(WorldKind::Smoke, true), "smoke cloud stops the trail");
    check(!world_trail_kind(WorldKind::Fire, false), "fire has no trail");
    check(!world_trail_kind(WorldKind::DroppedC4, false), "dropped C4 has no trail");
    check(!world_trail_kind(WorldKind::DefuseKit, false), "defuse kit has no trail");
    check(!world_trail_kind(WorldKind::Weapon, false), "dropped weapon has no trail");

    BombEsp bomb{};
    check(defuse_ring_progress(bomb, 100.0f) < 0.0f, "no defuse ring without a planted bomb");
    bomb.valid = true;
    bomb.being_defused = true;
    bomb.defuse_length = 5.0f;
    bomb.defuse_countdown = 104.2f;
    bomb.blow_time = 112.0f;
    check(std::fabs(defuse_ring_progress(bomb, 100.0f) - 0.16f) < 0.001f,
          "defuse ring shows the elapsed defuse part");
    check(defuse_ring_progress(bomb, 104.2f) == 1.0f, "defuse ring is full when the defuse ends");
    bomb.being_defused = false;
    check(defuse_ring_progress(bomb, 100.0f) < 0.0f, "no defuse ring when nobody is defusing");
    bomb.being_defused = true;
    bomb.defused = true;
    check(defuse_ring_progress(bomb, 100.0f) < 0.0f, "no defuse ring after the defuse");

    // Animator: damage number starts on a health drop and expires.
    Snapshot ds;
    ds.in_game = true;
    ds.curtime = 100.0f;
    ds.view.m[0] = ds.view.m[5] = 1.0f / 1500.0f;
    ds.view.m[10] = ds.view.m[15] = 1.0f;
    PlayerEsp ep{};
    ep.index = 0;
    ep.health = 100;
    ep.armor = 100;
    ep.weapon_id = 7;
    ep.origin = Vec3{0.0f, -750.0f, 0.0f};
    ep.head = Vec3{0.0f, 300.0f, 0.0f};
    ds.players[ds.player_count++] = ep;
    Config dcfg;
    dcfg.animations = false;
    dcfg.damage_numbers = true;
    EspAnimator danim;
    danim.update(ds, dcfg, 1920.0f, 1080.0f, 0.016f);
    check(danim.players[0].active && !danim.players[0].damage_show,
          "no damage number on first sight");
    ds.players[0].health = 73;
    danim.update(ds, dcfg, 1920.0f, 1080.0f, 0.016f);
    check(danim.players[0].damage_show && danim.players[0].damage_amount == 27 &&
              danim.players[0].damage_age < 0.05f,
          "damage number starts on a health drop");
    ds.players[0].health = 30;
    danim.update(ds, dcfg, 1920.0f, 1080.0f, 0.016f);
    check(danim.players[0].damage_amount == 43, "a second hit replaces the damage number");
    for (int i = 0; i < 60; ++i) danim.update(ds, dcfg, 1920.0f, 1080.0f, 0.02f);
    check(!danim.players[0].damage_show, "damage number expires");
    ds.players[0].health = 100;
    danim.update(ds, dcfg, 1920.0f, 1080.0f, 0.016f);
    check(!danim.players[0].damage_show, "healing shows no damage number");

    // Animator: projectile trail follows the grenade, caps and clears.
    Snapshot ws;
    ws.in_game = true;
    ws.curtime = 100.0f;
    ws.view.m[0] = ws.view.m[5] = 1.0f / 1500.0f;
    ws.view.m[10] = ws.view.m[15] = 1.0f;
    WorldEsp he{};
    he.kind = WorldKind::HE;
    he.id = 777;
    he.origin = Vec3{0.0f, 0.0f, 0.0f};
    he.detonate_time = 110.0f;
    ws.world[ws.world_count++] = he;
    Config wcfg;
    wcfg.animations = false;
    wcfg.projectile_trails = true;
    EspAnimator wanim;
    wanim.update(ws, wcfg, 1920.0f, 1080.0f, 0.05f);
    check(wanim.world_trails[0].id == 777 && wanim.world_trails[0].count == 1 &&
              wanim.world_trails[0].kind == WorldKind::HE,
          "projectile trail starts at the grenade");
    ws.world[0].origin = Vec3{50.0f, 0.0f, 0.0f};
    wanim.update(ws, wcfg, 1920.0f, 1080.0f, 0.03f);
    check(wanim.world_trails[0].count == 1, "trail waits for the sample interval");
    wanim.update(ws, wcfg, 1920.0f, 1080.0f, 0.04f);
    check(wanim.world_trails[0].count == 2 && wanim.world_trails[0].pts[0].x == 50.0f &&
              wanim.world_trails[0].pts[1].x == 0.0f,
          "trail adds a point after the interval");
    float px = 50.0f;
    for (int i = 0; i < 12; ++i) {
        px += 50.0f;
        ws.world[0].origin = Vec3{px, 0.0f, 0.0f};
        wanim.update(ws, wcfg, 1920.0f, 1080.0f, 0.07f);
    }
    check(wanim.world_trails[0].count == kMaxWorldTrailPoints &&
              wanim.world_trails[0].pts[0].x == px &&
              wanim.world_trails[0].pts[1].x == px - 50.0f,
          "trail keeps the last points, newest first");
    ws.world_count = 0;
    for (int i = 0; i < 3; ++i) wanim.update(ws, wcfg, 1920.0f, 1080.0f, 0.1f);
    check(wanim.world_trails[0].id == 777 && wanim.world_trails[0].count == kMaxWorldTrailPoints,
          "trail stays for a moment after the grenade is gone");
    for (int i = 0; i < 3; ++i) wanim.update(ws, wcfg, 1920.0f, 1080.0f, 0.1f);
    check(wanim.world_trails[0].id == 0 && wanim.world_trails[0].count == 0,
          "trail clears after the hold time");

    // Trails off, missing id and an active smoke cloud give no trail.
    ws.world_count = 0;
    ws.world[ws.world_count++] = he;
    Config offcfg;
    offcfg.animations = false;
    offcfg.projectile_trails = false;
    EspAnimator oanim;
    oanim.update(ws, offcfg, 1920.0f, 1080.0f, 0.05f);
    check(oanim.world_trails[0].id == 0, "projectile trails off records nothing");
    WorldEsp noid = he;
    noid.id = 0;
    ws.world[0] = noid;
    EspAnimator nanim;
    nanim.update(ws, wcfg, 1920.0f, 1080.0f, 0.05f);
    check(nanim.world_trails[0].id == 0, "world entity without an id gets no trail");
    WorldEsp cloud{};
    cloud.kind = WorldKind::Smoke;
    cloud.id = 888;
    cloud.active_effect = true;
    ws.world[0] = cloud;
    EspAnimator canim;
    canim.update(ws, wcfg, 1920.0f, 1080.0f, 0.05f);
    check(canim.world_trails[0].id == 0, "active smoke cloud gets no trail");
    ws.world[0].active_effect = false;
    canim.update(ws, wcfg, 1920.0f, 1080.0f, 0.05f);
    check(canim.world_trails[0].id == 888 && canim.world_trails[0].kind == WorldKind::Smoke,
          "smoke grenade in the air gets a trail");
}

// 1.23.0: enemy economy pill, damage color by hit and edge arrows for
// grenades and the planted C4.
__declspec(noinline) void test_economy_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.enemy_economy, "enemy economy pill is off by default");
    Config simple;
    simple.enemy_economy = true;
    check(!effective_config(simple).enemy_economy, "simple mode hides the enemy economy pill");
    simple.advanced_ui = true;
    check(effective_config(simple).enemy_economy, "advanced mode keeps the enemy economy pill");

    check(damage_popup_color(10).r == 255 && damage_popup_color(10).g == 214 &&
              damage_popup_color(10).b == 150,
          "small damage number is pale gold");
    check(damage_popup_color(24).g == 214, "damage color stays pale gold below 25");
    check(damage_popup_color(25).g == 166 && damage_popup_color(25).b == 96,
          "damage color turns orange at 25");
    check(damage_popup_color(49).g == 166, "damage color stays orange below 50");
    check(damage_popup_color(50).g == 120 && damage_popup_color(50).b == 80,
          "damage color turns orange red at 50");
    check(damage_popup_color(74).g == 120, "damage color stays orange red below 75");
    check(damage_popup_color(75).r == 255 && damage_popup_color(75).g == 74 &&
              damage_popup_color(75).b == 74,
          "big damage number is red");
    check(damage_popup_color(160).g == 74, "huge damage number stays red");

    check(money_text(10500) == L"$10500", "money text");
    check(money_text(0) == L"$0", "zero money text");
    check(money_text(-20) == L"$0", "negative money text clamps to zero");

    Snapshot es;
    es.in_game = true;
    PlayerEsp e0{};
    e0.index = 0;
    e0.health = 100;
    e0.money = 4000;
    es.players[es.player_count++] = e0;
    PlayerEsp dead{};
    dead.index = 1;
    dead.health = 0;
    dead.money = 9999;
    es.players[es.player_count++] = dead;
    PlayerEsp mate{};
    mate.index = 2;
    mate.health = 100;
    mate.money = 3000;
    mate.teammate = true;
    es.players[es.player_count++] = mate;
    PlayerEsp e1{};
    e1.index = 3;
    e1.health = 40;
    e1.money = 1200;
    es.players[es.player_count++] = e1;
    PlayerEsp e2{};
    e2.index = 4;
    e2.health = 100;
    e2.money = 800;
    es.players[es.player_count++] = e2;
    const EnemyEconomy eco = enemy_economy(es);
    check(eco.alive == 3 && eco.money == 6000, "enemy economy sums alive enemy money");
    const EnemyEconomy none = enemy_economy(Snapshot{});
    check(none.alive == 0 && none.money == 0, "empty snapshot has no enemy economy");

    check(spectators_card_top(true) == 88.0f, "spectator card moves down for the economy pill");
    check(spectators_card_top(false) == 52.0f, "spectator card sits under the header by default");

    Config ecfg;
    ecfg.animations = false;
    ecfg.enemy_economy = true;
    EspAnimator eanim;
    eanim.update(es, ecfg, 1920.0f, 1080.0f, 0.05f);
    check(eanim.economy_alpha == 1.0f, "economy pill shows while in game");
    ecfg.enemy_economy = false;
    eanim.update(es, ecfg, 1920.0f, 1080.0f, 0.05f);
    check(eanim.economy_alpha == 0.0f, "economy pill hides when the flag is off");
    ecfg.enemy_economy = true;
    ecfg.enabled = false;
    eanim.update(es, ecfg, 1920.0f, 1080.0f, 0.05f);
    check(eanim.economy_alpha == 0.0f, "economy pill hides while paused");
    ecfg.enabled = true;
    ecfg.animations = true;
    EspAnimator eanim2;
    eanim2.update(es, ecfg, 1920.0f, 1080.0f, 0.05f);
    check(eanim2.economy_alpha > 0.2f && eanim2.economy_alpha < 0.8f,
          "economy pill fades in smoothly");

    WorldEsp he{};
    he.kind = WorldKind::HE;
    he.detonate_time = 101.4f;
    check(world_arrow_label(he, 100.0f) == L"HE 1.4s", "HE arrow label has the timer");
    WorldEsp cloud{};
    cloud.kind = WorldKind::Smoke;
    cloud.active_effect = true;
    cloud.effect_tick = static_cast<int>((100.0f - 5.0f) * kGameTickRate);
    check(world_arrow_label(cloud, 100.0f) == L"SMOKE 13.0s", "smoke arrow label has the timer");
    WorldEsp fire{};
    fire.kind = WorldKind::Fire;
    fire.active_effect = true;
    fire.effect_tick = static_cast<int>((100.0f - 2.0f) * kGameTickRate);
    fire.fire_lifetime = 7.0f;
    check(world_arrow_label(fire, 100.0f) == L"FIRE 5.0s", "fire arrow label has the timer");

    BombEsp bomb{};
    bomb.valid = true;
    bomb.ticking = true;
    bomb.blow_time = 112.4f;
    check(bomb_arrow_label(bomb, 100.0f) == L"C4 12.4s", "planted C4 arrow label has the timer");
    bomb.being_defused = true;
    bomb.defuse_length = 5.0f;
    bomb.defuse_countdown = 104.2f;
    check(bomb_arrow_label(bomb, 100.0f) == L"C4 4.2s", "defusing arrow label shows the defuse time");
    bomb.defused = true;
    check(bomb_arrow_label(bomb, 100.0f) == L"C4", "defused arrow label has no timer");

    ViewMatrix view{};
    view.m[0] = view.m[5] = view.m[10] = view.m[15] = 1.0f;
    const ArrowPos on = offscreen_arrow(view, 1920.0f, 1080.0f, Vec3{0.0f, 0.0f, 1.0f}, 46.0f);
    check(!on.show, "on-screen point has no edge arrow");
    const ArrowPos left = offscreen_arrow(view, 1920.0f, 1080.0f, Vec3{-1.3f, 0.0f, 1.0f}, 46.0f);
    check(left.show && std::fabs(left.x - 46.0f) < 0.2f && std::fabs(left.y - 540.0f) < 0.2f,
          "off-screen point left of the view gets an edge arrow");
    const ArrowPos top = offscreen_arrow(view, 1920.0f, 1080.0f, Vec3{0.0f, 1.4f, 1.0f}, 46.0f);
    check(top.show && std::fabs(top.x - 960.0f) < 0.2f && std::fabs(top.y - 46.0f) < 0.2f,
          "off-screen point above the view gets an edge arrow");
    ViewMatrix behind_view{};
    behind_view.m[0] = behind_view.m[5] = behind_view.m[10] = 1.0f;
    behind_view.m[14] = 1.0f;
    const ArrowPos behind = offscreen_arrow(behind_view, 1920.0f, 1080.0f, Vec3{0.2f, 0.1f, -1.0f}, 46.0f);
    check(behind.show, "point behind the camera gets an edge arrow");
}

// 1.24.0: bullet tracers, enemy buy call, aiming arrow alert, radar rim
// arrowhead and the arrow label clamp.
__declspec(noinline) void test_trace_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.bullet_tracers, "bullet tracers are off by default");
    Config simple;
    simple.bullet_tracers = true;
    check(!effective_config(simple).bullet_tracers, "simple mode hides bullet tracers");
    simple.advanced_ui = true;
    check(effective_config(simple).bullet_tracers, "advanced mode keeps bullet tracers");

    check(tracer_alpha(0.0f) == 1.0f, "tracer starts fully visible");
    check(std::fabs(tracer_alpha(0.09f) - 0.5f) < 0.001f, "tracer fades at half time");
    check(tracer_alpha(kTracerSeconds) == 0.0f, "tracer ends after its time");
    check(tracer_alpha(1.0f) == 0.0f, "tracer stays hidden after it ends");
    check(tracer_alpha(-0.1f) == 0.0f, "negative tracer age hides the tracer");

    const EnemyBuy full = enemy_buy(20000, 5);
    check(full.show && full.label == L"FULL" && full.color.g == 235, "4000 each is a full buy");
    check(enemy_buy(19995, 5).label == L"FORCE", "just under 4000 each is a force buy");
    check(enemy_buy(10000, 5).label == L"FORCE" && enemy_buy(10000, 5).color.g == 205,
          "2000 each is a force buy");
    check(enemy_buy(9995, 5).label == L"ECO", "just under 2000 each is an eco");
    check(enemy_buy(5000, 5).label == L"ECO" && enemy_buy(5000, 5).color.b == 96,
          "1000 each is an eco");
    check(enemy_buy(4995, 5).label == L"SAVE" && enemy_buy(4995, 5).color.b == 232,
          "under 1000 each is a save");
    check(enemy_buy(0, 5).label == L"SAVE", "zero money is a save");
    check(!enemy_buy(10000, 0).show, "no buy call without alive enemies");
    check(enemy_buy(-100, 2).label == L"SAVE", "negative money is a save");

    check(edge_arrow_label("s1mple", 41.4f) == L"s1mple 41m", "arrow label name and distance");
    check(edge_arrow_label("s1mple", 41.4f, true) == L"s1mple 41m AIMING",
          "arrow label gets the AIMING tag");
    check(edge_arrow_label("", 12.0f, true) == L"12m AIMING", "arrow label without a name");

    check(arrow_pulse_alpha(0.0f, false) == 1.0f, "arrow pulse off with animations off");
    check(arrow_pulse_alpha(0.0f, true) == 0.86f, "arrow pulse starts mid range");
    const float pa = arrow_pulse_alpha(0.2f, true);
    check(pa >= 0.72f && pa <= 1.0f && std::fabs(pa - arrow_pulse_alpha(0.2f, true)) < 1e-6f,
          "arrow pulse stays in range");

    const EspRect corner = clamp_rect_to_view(EspRect{-30.0f, 100.0f, 120.0f, 16.0f}, 1920.0f, 1080.0f);
    check(corner.x == 4.0f && corner.y == 100.0f, "arrow label pulls back inside the left edge");
    const EspRect right = clamp_rect_to_view(EspRect{1900.0f, -10.0f, 120.0f, 16.0f}, 1920.0f, 1080.0f);
    check(right.x == 1796.0f && right.y == 4.0f, "arrow label pulls back inside the right and top");
    const EspRect low = clamp_rect_to_view(EspRect{500.0f, 1075.0f, 100.0f, 16.0f}, 1920.0f, 1080.0f);
    check(low.y == 1060.0f, "arrow label pulls back inside the bottom");
    const EspRect inside = clamp_rect_to_view(EspRect{100.0f, 200.0f, 80.0f, 16.0f}, 1920.0f, 1080.0f);
    check(inside.x == 100.0f && inside.y == 200.0f, "arrow label inside the view stays put");

    ArrowPos right_ap{};
    right_ap.show = true;
    right_ap.x = 1874.0f;
    right_ap.y = 498.0f;
    right_ap.angle = 0.0f;
    const Vec2 rc = edge_arrow_label_center(right_ap, 112.0f, 16.0f);
    const float arrow_base_x = right_ap.x - 0.62f * 11.0f;
    check(rc.x + 112.0f * 0.5f <= arrow_base_x - 5.9f && std::fabs(rc.y - right_ap.y) < 0.01f,
          "arrow label sits behind a right-pointing arrow");
    ArrowPos up_ap{};
    up_ap.show = true;
    up_ap.x = 960.0f;
    up_ap.y = 46.0f;
    up_ap.angle = -1.5707963f;
    const Vec2 uc = edge_arrow_label_center(up_ap, 80.0f, 16.0f);
    check(uc.y - 8.0f >= up_ap.y + 0.62f * 11.0f + 5.9f && std::fabs(uc.x - up_ap.x) < 0.01f,
          "arrow label sits behind an up-pointing arrow");
    ArrowPos left_ap{};
    left_ap.show = true;
    left_ap.x = 46.0f;
    left_ap.y = 540.0f;
    left_ap.angle = 3.14159265f;
    const Vec2 lc2 = edge_arrow_label_center(left_ap, 90.0f, 16.0f);
    check(lc2.x - 45.0f >= left_ap.x + 0.62f * 11.0f + 5.9f, "arrow label sits behind a left arrow");

    const EspRect rr = radar_rect(1920.0f, 184.0f);
    const float rcx = rr.x + rr.w * 0.5f;
    const float rcy = rr.y + rr.h * 0.5f;
    const RadarPoint near_dot = radar_point(rr, Vec3{0, 0, 0}, 0.0f, Vec3{0, 500, 0}, 1800.0f);
    check(near_dot.show && !near_dot.clamped, "near radar dot is not clamped");
    check(!radar_edge_arrow(near_dot, rcx, rcy).show, "no rim arrowhead for a near radar dot");
    const RadarPoint rim_dot = radar_point(rr, Vec3{0, 0, 0}, 0.0f, Vec3{0, 4000, 0}, 1800.0f);
    check(rim_dot.show && rim_dot.clamped, "far radar dot is clamped to the rim");
    const RadarArrow fa = radar_edge_arrow(rim_dot, rcx, rcy);
    check(fa.show, "clamped radar dot gets a rim arrowhead");
    check(fa.tip.x < rim_dot.x && std::fabs(fa.tip.y - rim_dot.y) < 0.01f,
          "rim arrowhead points outward");
    check(std::fabs(std::hypot(fa.tip.x - rim_dot.x, fa.tip.y - rim_dot.y) - 4.6f) < 0.01f,
          "rim arrowhead tip sits past the dot");
    check(std::fabs(fa.left.x - fa.right.x) < 0.01f && std::fabs(fa.left.y - fa.right.y) > 4.0f,
          "rim arrowhead has a wide base");
    RadarPoint centred{};
    centred.show = true;
    centred.clamped = true;
    centred.x = rcx;
    centred.y = rcy;
    check(!radar_edge_arrow(centred, rcx, rcy).show, "rim arrowhead needs a direction");

    Snapshot ts;
    ts.in_game = true;
    ts.curtime = 100.0f;
    ts.view.m[0] = ts.view.m[5] = 1.0f / 1500.0f;
    ts.view.m[10] = ts.view.m[15] = 1.0f;
    PlayerEsp tp{};
    tp.index = 0;
    tp.health = 100;
    tp.armor = 100;
    tp.weapon_id = 7;
    tp.origin = Vec3{0.0f, -750.0f, 0.0f};
    tp.head = Vec3{0.0f, 300.0f, 0.0f};
    tp.shots_fired = 10;
    tp.has_angles = true;
    tp.pitch = 0.0f;
    tp.yaw = 0.0f;
    ts.players[ts.player_count++] = tp;
    Config tcfg;
    tcfg.animations = false;
    tcfg.bullet_tracers = true;
    EspAnimator tanim;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.players[0].active && !tanim.players[0].tracer_show, "no tracer on first sight");
    ts.players[0].shots_fired = 11;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.players[0].tracer_show && tanim.players[0].tracer_age < 0.05f,
          "tracer starts when the shots counter rises");
    check(std::fabs(tanim.players[0].tracer_dir.x - 1.0f) < 0.001f &&
              std::fabs(tanim.players[0].tracer_origin.y - 300.0f) < 0.001f,
          "tracer follows the shooter aim");
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.players[0].tracer_show && tanim.players[0].tracer_age > 0.02f,
          "tracer stays for a moment after the shot");
    for (int i = 0; i < 12; ++i) tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.02f);
    check(!tanim.players[0].tracer_show, "tracer fades out after its time");
    ts.players[0].shots_fired = 12;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.players[0].tracer_show, "a second shot starts a new tracer");
    for (int i = 0; i < 12; ++i) tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.02f);
    check(!tanim.players[0].tracer_show, "second tracer fades out too");
    ts.players[0].has_angles = false;
    ts.players[0].shots_fired = 13;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(!tanim.players[0].tracer_show, "no tracer without eye angles");
    ts.players[0].has_angles = true;
    ts.players[0].shots_fired = -1;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(!tanim.players[0].tracer_show, "no tracer without a shots counter");
    ts.players[0].shots_fired = 20;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.players[0].tracer_show, "tracer starts again after the counter returns");
    ts.players[0].origin = Vec3{4000.0f, -750.0f, 0.0f};
    ts.players[0].head = Vec3{4000.0f, 300.0f, 0.0f};
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(!tanim.players[0].tracer_show && !tanim.players[0].has_last_shots,
          "tracer clears when the player is off screen");
    ts.players[0].origin = Vec3{0.0f, -750.0f, 0.0f};
    ts.players[0].head = Vec3{0.0f, 300.0f, 0.0f};
    ts.players[0].shots_fired = 21;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.players[0].active && !tanim.players[0].tracer_show,
          "no stale tracer when a player comes back");
}

// 1.25.0: movement speed, movement HUD, player speed, radar height marks
// and the crosshair hitmarker.
__declspec(noinline) void test_motion_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.movement_hud && !defaults.player_speed && !defaults.radar_height &&
              !defaults.hitmarker,
          "1.25.0 flags are off by default");
    Config simple;
    simple.movement_hud = true;
    simple.player_speed = true;
    simple.radar_height = true;
    simple.hitmarker = true;
    check(!effective_config(simple).movement_hud && !effective_config(simple).player_speed &&
              !effective_config(simple).radar_height && !effective_config(simple).hitmarker,
          "simple mode hides the 1.25.0 extras");
    simple.advanced_ui = true;
    const Config adv = effective_config(simple);
    check(adv.movement_hud && adv.player_speed && adv.radar_height && adv.hitmarker,
          "advanced mode keeps the 1.25.0 extras");

    check(horizontal_speed(Vec3{0, 0, 0}, Vec3{25, 0, 0}, 0.1f) == 250.0f,
          "horizontal speed from a move over time");
    check(horizontal_speed(Vec3{0, 0, 0}, Vec3{0, 0, 25}, 0.1f) == 0.0f,
          "vertical move is not horizontal speed");
    check(horizontal_speed(Vec3{0, 0, 0}, Vec3{25, 0, 0}, 0.0f) == 0.0f,
          "no speed without time");
    check(horizontal_speed(Vec3{0, 0, 0}, Vec3{25, 0, 0}, -0.1f) == 0.0f,
          "negative time has no speed");
    check(horizontal_speed(Vec3{0, 0, 0}, Vec3{5000, 0, 0}, 0.1f) == 0.0f,
          "teleport is not counted as speed");
    check(std::fabs(horizontal_speed(Vec3{0, 0, 0}, Vec3{30, 40, 0}, 0.1f) - 500.0f) < 0.01f,
          "speed uses both horizontal axes");

    check(speed_digits(247.4f) == L"247" && speed_digits(0.0f) == L"0" &&
              speed_digits(-5.0f) == L"0" && speed_digits(NAN) == L"0",
          "speed digits");
    check(speed_text(247.4f) == L"247 u/s" && speed_text(-5.0f) == L"0 u/s" &&
              speed_text(NAN) == L"0 u/s",
          "speed text with units");

    float zeros[kSpeedSamples]{};
    check(speed_graph_top(zeros, kSpeedSamples) == 350.0f, "empty speed graph top is 350");
    float sample[2] = {400.0f, 100.0f};
    check(speed_graph_top(sample, 2) == 450.0f, "speed graph top follows the peak");
    float fast[1] = {1000.0f};
    check(speed_graph_top(fast, 1) == 1100.0f, "fast speed graph top");
    check(speed_graph_top(fast, 0) == 350.0f, "no samples keep the base graph top");

    SpeedTracker tracker;
    check(tracker.push(Vec3{0, 0, 0}, 100.0f) == 0.0f && tracker.count == 1,
          "speed tracker first sample");
    const int before = tracker.count;
    tracker.push(Vec3{3, 0, 0}, 100.0f);
    check(tracker.count == before, "repeated snapshot is not a new sample");
    for (int i = 1; i <= 8; ++i) {
        const float t = 100.0f + 0.016f * static_cast<float>(i);
        tracker.push(Vec3{0.016f * 250.0f * static_cast<float>(i), 0.0f, 0.0f}, t);
    }
    check(std::fabs(tracker.raw - 250.0f) < 8.0f, "speed tracker averages over the window");
    tracker.push(Vec3{9000.0f, 0.0f, 0.0f}, 100.2f);
    check(tracker.raw == 0.0f && tracker.count == 1, "speed tracker resets on a teleport");
    for (int i = 1; i <= 8; ++i) {
        tracker.push(Vec3{9000.0f, 0.0f, 0.0f}, 100.2f + 0.016f * static_cast<float>(i));
    }
    check(tracker.raw == 0.0f, "standing still has zero speed");
    tracker.push(Vec3{0, 0, 0}, 90.0f);
    check(tracker.count == 1 && tracker.raw == 0.0f, "speed tracker resets when time goes back");
    tracker.push(Vec3{25, 0, 0}, 92.0f);
    check(tracker.count == 1 && tracker.raw == 0.0f,
          "speed tracker starts over after a long gap");

    check(hitmarker_alpha(0.0f) == 1.0f, "hitmarker starts fully visible");
    check(hitmarker_alpha(kHitmarkerSeconds) == 0.0f && hitmarker_alpha(1.0f) == 0.0f &&
              hitmarker_alpha(-0.1f) == 0.0f,
          "hitmarker hides after its time");
    check(hitmarker_alpha(0.175f) > 0.5f && hitmarker_alpha(0.175f) < 1.0f,
          "hitmarker fades out");
    check(hitmarker_spread(0.0f) == 1.35f, "hitmarker starts wide");
    check(std::fabs(hitmarker_spread(kHitmarkerSnap) - 1.0f) < 0.001f,
          "hitmarker snaps to its final size");
    check(hitmarker_spread(1.0f) == 1.0f, "hitmarker stays at its final size");
    check(hitmarker_color(false).r == 255 && hitmarker_color(false).g == 255,
          "hit is white");
    check(hitmarker_color(true).g == 90, "kill hitmarker is red");

    check(radar_height_mark(120.0f, 0.0f) == 1, "3 m above marks up");
    check(radar_height_mark(119.0f, 0.0f) == 0, "small height difference is level");
    check(radar_height_mark(-120.0f, 0.0f) == -1, "3 m below marks down");
    check(radar_height_mark(0.0f, 0.0f) == 0, "same height is level");
    check(radar_height_mark(NAN, 0.0f) == 0, "bad height is level");
    check(radar_height_mark(60.0f, 0.0f, 50.0f) == 1, "height threshold can be set");
    check(radar_height_mark(60.0f, 0.0f, 0.0f) == 0, "zero threshold marks nothing");

    RadarPoint hrp{};
    hrp.show = true;
    hrp.x = 50.0f;
    hrp.y = 50.0f;
    const RadarHeightArrow hup = radar_height_arrow(hrp, 1, 3.6f);
    check(hup.show && hup.up, "above mark has an up chevron");
    check(hup.tip.y < hup.left.y && std::fabs(hup.tip.x - hrp.x) < 0.01f,
          "up chevron tip points up");
    check(std::fabs(hup.left.y - (50.0f - 3.6f - 2.5f)) < 0.01f &&
              std::fabs(hup.left.x - hup.right.x) > 4.0f,
          "up chevron base sits above the dot");
    const RadarHeightArrow hdn = radar_height_arrow(hrp, -1, 3.6f);
    check(hdn.show && !hdn.up && hdn.tip.y > hdn.left.y && hdn.tip.y > hrp.y,
          "below mark has a down chevron");
    check(!radar_height_arrow(hrp, 0, 3.6f).show, "level mark has no chevron");
    RadarPoint hidden{};
    check(!radar_height_arrow(hidden, 1, 3.6f).show, "hidden dot has no height chevron");

    Snapshot ss;
    ss.in_game = true;
    ss.has_local = true;
    ss.curtime = 100.0f;
    ss.local_origin = Vec3{0, 0, 0};
    Config scfg;
    scfg.animations = false;
    scfg.movement_hud = true;
    EspAnimator sanim;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    check(sanim.speed_hud_alpha == 1.0f, "movement HUD shows while in game");
    check(sanim.local_speed == 0.0f, "local speed starts at zero");
    for (int i = 1; i <= 12; ++i) {
        ss.curtime = 100.0f + 0.016f * static_cast<float>(i);
        ss.local_origin = Vec3{0.016f * 250.0f * static_cast<float>(i), 0.0f, 0.0f};
        sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    }
    check(std::fabs(sanim.local_speed - 250.0f) < 8.0f, "local speed follows movement");
    check(sanim.speed_graph_count > 0 && sanim.speed_graph_count <= kSpeedSamples,
          "movement graph fills with samples");
    const float last_sample = sanim.speed_graph[sanim.speed_graph_count - 1];
    check(last_sample > 200.0f && last_sample <= sanim.local_speed + 1.0f,
          "graph newest sample is near the current speed");
    for (int i = 0; i < 15; ++i) {
        ss.curtime += 0.016f;
        sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    }
    check(sanim.local_speed == 0.0f, "local speed drops when standing still");
    scfg.movement_hud = false;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    check(sanim.speed_hud_alpha == 0.0f, "movement HUD hides when the flag is off");
    scfg.movement_hud = true;
    scfg.animations = true;
    EspAnimator sanim2;
    sanim2.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    check(sanim2.speed_hud_alpha > 0.2f && sanim2.speed_hud_alpha < 0.8f,
          "movement HUD fades in smoothly");
    ss.in_game = false;
    sanim2.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    check(sanim2.local_speed == 0.0f && sanim2.speed_graph_count == 0,
          "leaving the match clears the movement HUD");

    Snapshot ps;
    ps.in_game = true;
    ps.has_local = true;
    ps.curtime = 100.0f;
    ps.local_origin = Vec3{0, 0, 0};
    ps.view.m[0] = ps.view.m[5] = 1.0f / 1500.0f;
    ps.view.m[10] = ps.view.m[15] = 1.0f;
    PlayerEsp runner{};
    runner.index = 0;
    runner.health = 100;
    runner.armor = 100;
    std::snprintf(runner.weapon, sizeof(runner.weapon), "AK-47");
    runner.weapon_id = 7;
    runner.origin = Vec3{0.0f, -750.0f, 0.0f};
    runner.head = Vec3{0.0f, 300.0f, 0.0f};
    ps.players[ps.player_count++] = runner;
    Config pcfg;
    pcfg.animations = false;
    pcfg.player_speed = true;
    EspAnimator panim;
    panim.update(ps, pcfg, 1920.0f, 1080.0f, 0.016f);
    check(panim.players[0].active && panim.players[0].speed == 0.0f,
          "player speed starts at zero");
    for (int i = 1; i <= 10; ++i) {
        ps.curtime = 100.0f + 0.016f * static_cast<float>(i);
        ps.players[0].origin.x = 0.016f * 250.0f * static_cast<float>(i);
        ps.players[0].head.x = ps.players[0].origin.x;
        panim.update(ps, pcfg, 1920.0f, 1080.0f, 0.016f);
    }
    check(std::fabs(panim.players[0].speed - 250.0f) < 8.0f,
          "player speed follows movement");
    check(std::fabs(panim.players[0].player.speed - panim.players[0].speed) < 0.01f,
          "player speed goes into the ESP copy");
    bool speed_seg = false;
    for (const auto& s : info_segments(panim.players[0].player, pcfg, 24.0f)) {
        if (s.text == speed_text(panim.players[0].player.speed)) speed_seg = true;
    }
    check(speed_seg, "player speed shows in the info pill");
    Config nospeed = pcfg;
    nospeed.player_speed = false;
    bool speed_seg_off = false;
    for (const auto& s : info_segments(panim.players[0].player, nospeed, 24.0f)) {
        if (s.text.find(L"u/s") != std::wstring::npos) speed_seg_off = true;
    }
    check(!speed_seg_off, "player speed segment is off by default");

    Snapshot hs;
    hs.in_game = true;
    hs.curtime = 100.0f;
    hs.view.m[0] = hs.view.m[5] = 1.0f / 1500.0f;
    hs.view.m[10] = hs.view.m[15] = 1.0f;
    PlayerEsp target{};
    target.index = 0;
    target.health = 100;
    target.origin = Vec3{0.0f, -750.0f, 0.0f};
    target.head = Vec3{0.0f, 300.0f, 0.0f};
    hs.players[hs.player_count++] = target;
    Config hcfg;
    hcfg.animations = false;
    hcfg.hitmarker = true;
    hcfg.damage_numbers = true;
    EspAnimator hanim;
    hanim.update(hs, hcfg, 1920.0f, 1080.0f, 0.016f);
    check(!hanim.hitmarker_show, "no hitmarker without damage");
    hs.players[0].health = 63;
    hanim.update(hs, hcfg, 1920.0f, 1080.0f, 0.016f);
    check(hanim.hitmarker_show && !hanim.hitmarker_kill, "hit on an enemy shows the hitmarker");
    check(hanim.players[0].damage_show && hanim.players[0].damage_amount == 37,
          "hit also shows the damage number");
    check(hanim.hitmarker_age < 0.05f, "hitmarker starts fresh");
    for (int i = 0; i < 25; ++i) hanim.update(hs, hcfg, 1920.0f, 1080.0f, 0.02f);
    check(!hanim.hitmarker_show, "hitmarker fades out after its time");
    hs.players[0].health = 0;
    hanim.update(hs, hcfg, 1920.0f, 1080.0f, 0.016f);
    check(hanim.hitmarker_show && hanim.hitmarker_kill, "killing hit shows a red kill hitmarker");

    Config mate_cfg = hcfg;
    mate_cfg.show_team = true;
    EspAnimator manim;
    hs.players[0].teammate = true;
    hs.players[0].health = 100;
    manim.update(hs, mate_cfg, 1920.0f, 1080.0f, 0.016f);
    hs.players[0].health = 50;
    manim.update(hs, mate_cfg, 1920.0f, 1080.0f, 0.016f);
    check(manim.players[0].active, "teammate is drawn with show_team on");
    check(!manim.hitmarker_show && !manim.players[0].damage_show,
          "teammate damage shows no hitmarker or damage number");
}

// 1.26.0: head dot, velocity vectors, sound colors and sound arrows.
__declspec(noinline) void test_awareness_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.head_dot && !defaults.velocity_vectors && !defaults.sound_arrows,
          "1.26.0 flags are off by default");
    Config simple;
    simple.head_dot = true;
    simple.velocity_vectors = true;
    simple.sound_arrows = true;
    check(!effective_config(simple).head_dot && !effective_config(simple).velocity_vectors &&
              !effective_config(simple).sound_arrows,
          "simple mode hides the 1.26.0 extras");
    simple.advanced_ui = true;
    const Config adv = effective_config(simple);
    check(adv.head_dot && adv.velocity_vectors && adv.sound_arrows,
          "advanced mode keeps the 1.26.0 extras");

    PlayerEsp hp{};
    hp.head = Vec3{1.0f, 2.0f, 3.0f};
    const Vec3 fallback = head_point(hp);
    check(fallback.x == 1.0f && fallback.y == 2.0f && fallback.z == 3.0f,
          "head dot uses the eye point without bones");
    hp.has_bones = true;
    hp.bones[6] = Vec3{0.0f, 0.0f, 10.0f};
    hp.bones[7] = Vec3{0.0f, 0.0f, 20.0f};
    const Vec3 mid = head_point(hp);
    check(std::fabs(mid.x) < 0.001f && std::fabs(mid.y) < 0.001f && std::fabs(mid.z - 15.0f) < 0.001f,
          "head dot sits between the two head bones");
    hp.bones[7] = Vec3{NAN, 0.0f, 20.0f};
    const Vec3 bad = head_point(hp);
    check(bad.z == 3.0f, "bad head bones fall back to the eye point");
    hp.bones[7] = Vec3{0.0f, 0.0f, 10.0f};
    const Vec3 same = head_point(hp);
    check(same.z == 3.0f, "zero-length head bones fall back to the eye point");

    check(velocity_len(0.0f) == 0.0f && velocity_len(29.9f) == 0.0f,
          "velocity vector hides when standing still");
    check(std::fabs(velocity_len(30.0f) - 45.0f) < 0.01f, "velocity vector starts short");
    check(std::fabs(velocity_len(125.0f) - 50.0f) < 0.01f, "velocity vector grows with speed");
    check(std::fabs(velocity_len(250.0f) - 100.0f) < 0.01f, "velocity vector at run speed");
    check(std::fabs(velocity_len(1000.0f) - 145.0f) < 0.01f, "velocity vector has a max length");
    check(velocity_len(NAN) == 0.0f, "bad speed has no velocity vector");

    const Rgba step_c = sound_color(kSoundStep);
    const Rgba scope_c = sound_color(kSoundScope);
    const Rgba reload_c = sound_color(kSoundReload);
    check(step_c.r == 150 && step_c.g == 220 && step_c.b == 255, "footstep sound is blue");
    check(scope_c.r == 255 && scope_c.g == 205 && scope_c.b == 74, "scope sound is amber");
    check(reload_c.r == 120 && reload_c.g == 235 && reload_c.b == 160, "reload sound is green");
    check(sound_color(99).b == 255, "unknown sound kind uses the footstep color");
    check(sound_arrow_alpha(0.0f) == 0.0f && sound_arrow_alpha(-1.0f) == 0.0f &&
              sound_arrow_alpha(NAN) == 0.0f,
          "sound arrow alpha hides without a pulse");
    check(std::fabs(sound_arrow_alpha(0.25f) - 0.5f) < 0.001f &&
              sound_arrow_alpha(0.5f) == 1.0f && sound_arrow_alpha(1.0f) == 1.0f,
          "sound arrow alpha follows the pulse");

    SpeedTracker dir_tracker;
    dir_tracker.push(Vec3{0.0f, 0.0f, 0.0f}, 100.0f);
    dir_tracker.push(Vec3{6.0f, 8.0f, 0.0f}, 100.1f);
    check(std::fabs(dir_tracker.dir_x - 0.6f) < 0.001f &&
              std::fabs(dir_tracker.dir_y - 0.8f) < 0.001f,
          "speed tracker keeps the movement direction");
    dir_tracker.push(Vec3{9000.0f, 0.0f, 0.0f}, 100.2f);
    check(dir_tracker.dir_x == 0.0f && dir_tracker.dir_y == 0.0f,
          "speed tracker clears the direction on a teleport");
    dir_tracker.push(Vec3{0.0f, 0.0f, 0.0f}, 90.0f);
    check(dir_tracker.dir_x == 0.0f && dir_tracker.dir_y == 0.0f,
          "speed tracker clears the direction when time goes back");

    Snapshot ss;
    ss.in_game = true;
    ss.has_local = true;
    ss.curtime = 100.0f;
    ss.local_origin = Vec3{0.0f, 0.0f, 0.0f};
    ss.view.m[0] = ss.view.m[5] = 1.0f / 1500.0f;
    ss.view.m[10] = ss.view.m[15] = 1.0f;
    PlayerEsp sp{};
    sp.index = 2;
    sp.health = 100;
    sp.origin = Vec3{0.0f, -750.0f, 0.0f};
    sp.head = Vec3{0.0f, 300.0f, 0.0f};
    ss.players[ss.player_count++] = sp;
    Config scfg;
    scfg.animations = false;
    scfg.advanced_ui = true;
    EspAnimator sanim;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 0.0f && sanim.players[2].sound_pulse == 0.0f,
          "first sight makes no sound pulse");
    ss.players[0].emit_sound_time = 1.0f;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundStep,
          "a footstep starts a blue sound pulse");
    check(sanim.players[2].sound_pulse == 1.0f && sanim.players[2].sound_kind == kSoundStep,
          "sound pulse reaches the drawn player");
    for (int i = 0; i < 7; ++i) sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    check(sanim.sound_pulse[2] > 0.45f && sanim.sound_pulse[2] < 0.55f,
          "sound pulse fades over 0.7 s");
    for (int i = 0; i < 8; ++i) sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    check(sanim.sound_pulse[2] == 0.0f, "sound pulse fades out");

    ss.players[0].scoped = true;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundScope,
          "scoping starts an amber sound pulse");
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.1f);
    check(sanim.sound_pulse[2] < 0.95f && sanim.sound_kind[2] == kSoundScope,
          "holding the scope does not pulse again");
    ss.players[0].scoped = false;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    ss.players[0].scoped = true;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundScope,
          "scoping again starts a new pulse");

    ss.players[0].reloading = true;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundReload,
          "reloading starts a green sound pulse");
    ss.players[0].reloading = false;
    ss.players[0].stealth_reload = true;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    ss.players[0].reloading = true;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    check(sanim.sound_pulse[2] < 0.95f, "silent reload makes no sound pulse");
    ss.players[0].stealth_reload = false;
    ss.players[0].reloading = false;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    ss.players[0].reloading = true;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.05f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundReload,
          "normal reload after a silent one pulses again");

    ss.players[0].emit_sound_time = 2.0f;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    ss.in_game = false;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 0.0f && sanim.players[2].sound_pulse == 0.0f,
          "leaving the match clears sound pulses");

    Snapshot ts;
    ts.in_game = true;
    ts.has_local = true;
    ts.curtime = 100.0f;
    ts.view.m[0] = ts.view.m[5] = 1.0f / 1500.0f;
    ts.view.m[10] = ts.view.m[15] = 1.0f;
    PlayerEsp mate{};
    mate.index = 1;
    mate.health = 100;
    mate.teammate = true;
    mate.origin = Vec3{0.0f, -750.0f, 0.0f};
    mate.head = Vec3{0.0f, 300.0f, 0.0f};
    ts.players[ts.player_count++] = mate;
    Config tcfg;
    tcfg.animations = false;
    tcfg.show_team = true;
    tcfg.advanced_ui = true;
    EspAnimator tanim;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    ts.players[0].emit_sound_time = 1.0f;
    ts.players[0].scoped = true;
    ts.players[0].reloading = true;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.sound_pulse[1] == 0.0f, "teammates make no sound pulses");

    Snapshot os;
    os.in_game = true;
    os.has_local = true;
    os.curtime = 100.0f;
    os.local_origin = Vec3{0.0f, 0.0f, 0.0f};
    os.view.m[0] = os.view.m[5] = 1.0f / 1500.0f;
    os.view.m[10] = os.view.m[15] = 1.0f;
    PlayerEsp off{};
    off.index = 3;
    off.health = 100;
    off.origin = Vec3{2250.0f, -750.0f, 0.0f};
    off.head = Vec3{2250.0f, 300.0f, 0.0f};
    os.players[os.player_count++] = off;
    Config ocfg;
    ocfg.animations = false;
    ocfg.advanced_ui = true;
    ocfg.sound_arrows = true;
    ocfg.offscreen_arrows = false;
    ocfg.spotted_only = true;
    EspAnimator oanim;
    oanim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(oanim.arrow_alpha[3] == 0.0f, "unheard hidden enemy has no sound arrow");
    os.players[0].scoped = true;
    oanim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(oanim.sound_pulse[3] == 1.0f && oanim.sound_kind[3] == kSoundScope,
          "off-screen enemy sound is tracked");
    check(oanim.arrow_alpha[3] == 1.0f, "sound arrow shows a heard hidden enemy");
    ocfg.sound_arrows = false;
    EspAnimator oanim2;
    os.players[0].scoped = false;
    oanim2.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    os.players[0].scoped = true;
    oanim2.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(oanim2.sound_pulse[3] == 1.0f && oanim2.arrow_alpha[3] == 0.0f,
          "sound arrows off keeps the spotted-only filter");

    EspAnimator ranim;
    os.players[0] = off;
    os.players[0].emit_sound_time = 5.0f;
    ranim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    os.player_count = 0;
    ranim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    os.players[os.player_count++] = off;
    os.players[0].emit_sound_time = 5.0f;
    ranim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(ranim.sound_pulse[3] == 0.0f, "returning player does not pulse from an old sound");
    os.players[0].emit_sound_time = 6.0f;
    ranim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(ranim.sound_pulse[3] == 1.0f && ranim.sound_kind[3] == kSoundStep,
          "returning player pulses on the next sound");
}

// 1.27.0: heard list, arrow info, legit mode and gunfire sounds.
__declspec(noinline) void test_hearing_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.legit_mode && !defaults.heard_list && !defaults.arrow_info,
          "1.27.0 flags are off by default");
    Config simple;
    simple.legit_mode = true;
    simple.heard_list = true;
    simple.arrow_info = true;
    const Config simple_eff = effective_config(simple);
    check(simple_eff.legit_mode, "legit mode works in simple mode");
    check(!simple_eff.heard_list && !simple_eff.arrow_info,
          "simple mode hides the 1.27.0 extras");
    simple.advanced_ui = true;
    const Config adv = effective_config(simple);
    check(adv.legit_mode && adv.heard_list && adv.arrow_info,
          "advanced mode keeps the 1.27.0 extras");

    check(heard_kind_label(kSoundStep) == L"STEP" && heard_kind_label(kSoundScope) == L"SCOPE" &&
              heard_kind_label(kSoundReload) == L"RELOAD" && heard_kind_label(kSoundShot) == L"SHOT",
          "heard list sound labels");
    check(heard_kind_label(99) == L"STEP", "unknown sound label falls back to step");
    check(heard_time_text(0.0f) == L"0.0s" && heard_time_text(0.4f) == L"0.4s" &&
              heard_time_text(-1.0f) == L"0.0s" && heard_time_text(NAN) == L"0.0s",
          "heard list time text");
    check(heard_distance_text(24.2f) == L"24m" && heard_distance_text(-5.0f) == L"0m" &&
              heard_distance_text(NAN) == L"0m",
          "heard list distance text");
    check(heard_row_alpha(0.0f) == 1.0f && heard_row_alpha(3.5f) == 1.0f,
          "heard list row stays bright");
    check(std::fabs(heard_row_alpha(3.75f) - 0.5f) < 0.001f, "heard list row fades at the end");
    check(heard_row_alpha(kHeardListSeconds) == 0.0f && heard_row_alpha(5.0f) == 0.0f &&
              heard_row_alpha(-1.0f) == 0.0f,
          "heard list row hides after its time");

    const Rgba shot_c = sound_color(kSoundShot);
    check(shot_c.r == 255 && shot_c.g == 150 && shot_c.b == 96, "gunfire sound is orange");

    PlayerEsp kp{};
    kp.spotted = false;
    check(!legit_known(kp, 0.0f, true), "legit mode hides an enemy with no reason to know");
    check(legit_known(kp, 0.5f, true), "legit mode shows a heard enemy");
    kp.spotted = true;
    check(legit_known(kp, 0.0f, true), "legit mode shows a spotted enemy");
    kp.spotted = false;
    check(legit_known(kp, 0.0f, false), "legit mode off shows every enemy");
    kp.teammate = true;
    check(legit_known(kp, 0.0f, true), "legit mode keeps teammates");

    check(edge_arrow_label("s1mple", 41.0f, false, 23, "AWP") == L"s1mple 41m 23hp AWP",
          "arrow info adds health and weapon");
    check(edge_arrow_label("s1mple", 41.0f, true, 23, "AWP") == L"s1mple 41m 23hp AWP AIMING",
          "arrow info keeps the aiming tag");
    check(edge_arrow_label("NiKo", 33.0f, false, 100, nullptr) == L"NiKo 33m 100hp",
          "arrow info works without a weapon");
    check(edge_arrow_label("NiKo", 33.0f, false, -1, "AK-47") == L"NiKo 33m AK-47",
          "arrow info works without health");
    check(edge_arrow_label("NiKo", 33.0f, false, 100, "") == L"NiKo 33m 100hp",
          "arrow info skips an empty weapon");
    check(edge_arrow_label("Vitaliy", 24.0f) == L"Vitaliy 24m",
          "arrow label without info stays the same");

    Snapshot ss;
    ss.in_game = true;
    ss.has_local = true;
    ss.curtime = 100.0f;
    ss.local_origin = Vec3{0.0f, 0.0f, 0.0f};
    ss.view.m[0] = ss.view.m[5] = 1.0f / 1500.0f;
    ss.view.m[10] = ss.view.m[15] = 1.0f;
    PlayerEsp sp{};
    sp.index = 2;
    sp.health = 100;
    sp.origin = Vec3{0.0f, -750.0f, 0.0f};
    sp.head = Vec3{0.0f, 300.0f, 0.0f};
    std::snprintf(sp.name, sizeof(sp.name), "s1mple");
    std::snprintf(sp.weapon, sizeof(sp.weapon), "AWP");
    sp.shots_fired = 0;
    ss.players[ss.player_count++] = sp;
    Config scfg;
    scfg.animations = false;
    scfg.advanced_ui = true;
    scfg.legit_mode = true;
    scfg.heard_list = true;
    EspAnimator sanim;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(!sanim.players[2].active, "legit mode hides an enemy with no reason to know");
    check(!sanim.heard_active[2] && sanim.heard_alpha == 0.0f, "no heard entry without a sound");

    ss.players[0].emit_sound_time = 1.0f;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundStep,
          "footstep still starts a sound pulse");
    check(sanim.heard_active[2] && sanim.heard_kind[2] == kSoundStep && sanim.heard_age[2] == 0.0f,
          "footstep adds a heard entry");
    check(std::fabs(sanim.heard_dist[2] - 19.05f) < 0.1f, "heard entry keeps the distance");
    check(std::string(sanim.heard_name[2]) == "s1mple", "heard entry keeps the name");
    check(sanim.heard_alpha == 1.0f, "heard list card shows");
    check(sanim.players[2].active, "legit mode shows a heard enemy");

    for (int i = 0; i < 5; ++i) sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.1f);
    check(sanim.heard_age[2] > 0.49f && sanim.heard_age[2] < 0.51f, "heard entry ages");
    for (int i = 0; i < 30; ++i) sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.1f);
    check(sanim.heard_active[2], "heard entry stays for a few seconds");
    for (int i = 0; i < 6; ++i) sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.1f);
    check(!sanim.heard_active[2] && sanim.heard_alpha == 0.0f,
          "heard entry expires after four seconds");
    check(!sanim.players[2].active, "legit mode hides the enemy again after the sound fades");

    ss.players[0].scoped = true;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundScope &&
              sanim.heard_kind[2] == kSoundScope && sanim.heard_age[2] == 0.0f,
          "scope adds a heard entry");
    ss.players[0].scoped = false;
    ss.players[0].reloading = true;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_kind[2] == kSoundReload && sanim.heard_kind[2] == kSoundReload,
          "reload adds a heard entry");
    ss.players[0].reloading = false;
    ss.players[0].shots_fired = 1;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundShot &&
              sanim.heard_kind[2] == kSoundShot,
          "gunfire adds an orange heard entry");
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.1f);
    check(sanim.sound_pulse[2] < 0.95f && sanim.sound_kind[2] == kSoundShot,
          "holding fire does not pulse again without a new shot");
    ss.players[0].shots_fired = 2;
    sanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(sanim.sound_pulse[2] == 1.0f && sanim.sound_kind[2] == kSoundShot,
          "next shot pulses again");

    ss.players[0].spotted = true;
    ss.players[0].scoped = false;
    ss.players[0].reloading = false;
    EspAnimator lanim;
    lanim.update(ss, scfg, 1920.0f, 1080.0f, 0.016f);
    check(lanim.players[2].active, "legit mode shows a spotted enemy");

    Config lcfg = scfg;
    lcfg.legit_mode = false;
    ss.players[0].spotted = false;
    EspAnimator oanim;
    oanim.update(ss, lcfg, 1920.0f, 1080.0f, 0.016f);
    check(oanim.players[2].active, "legit mode off shows an unspotted enemy");

    Snapshot ts;
    ts.in_game = true;
    ts.has_local = true;
    ts.curtime = 100.0f;
    ts.view.m[0] = ts.view.m[5] = 1.0f / 1500.0f;
    ts.view.m[10] = ts.view.m[15] = 1.0f;
    PlayerEsp mate{};
    mate.index = 1;
    mate.health = 100;
    mate.teammate = true;
    mate.origin = Vec3{0.0f, -750.0f, 0.0f};
    mate.head = Vec3{0.0f, 300.0f, 0.0f};
    ts.players[ts.player_count++] = mate;
    Config tcfg;
    tcfg.animations = false;
    tcfg.advanced_ui = true;
    tcfg.show_team = true;
    tcfg.legit_mode = true;
    tcfg.heard_list = true;
    EspAnimator tanim;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.players[1].active, "legit mode keeps a teammate");
    ts.players[0].emit_sound_time = 1.0f;
    ts.players[0].scoped = true;
    ts.players[0].reloading = true;
    ts.players[0].shots_fired = 1;
    tanim.update(ts, tcfg, 1920.0f, 1080.0f, 0.016f);
    check(tanim.sound_pulse[1] == 0.0f && !tanim.heard_active[1],
          "teammates make no sound or heard entry");

    Snapshot os;
    os.in_game = true;
    os.has_local = true;
    os.curtime = 100.0f;
    os.local_origin = Vec3{0.0f, 0.0f, 0.0f};
    os.view.m[0] = os.view.m[5] = 1.0f / 1500.0f;
    os.view.m[10] = os.view.m[15] = 1.0f;
    PlayerEsp off{};
    off.index = 3;
    off.health = 100;
    off.origin = Vec3{2250.0f, -750.0f, 0.0f};
    off.head = Vec3{2250.0f, 300.0f, 0.0f};
    std::snprintf(off.name, sizeof(off.name), "NiKo");
    os.players[os.player_count++] = off;
    Config ocfg;
    ocfg.animations = false;
    ocfg.advanced_ui = true;
    ocfg.legit_mode = true;
    ocfg.heard_list = true;
    ocfg.sound_arrows = true;
    ocfg.offscreen_arrows = false;
    EspAnimator oanim2;
    oanim2.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(!oanim2.players[3].active && oanim2.arrow_alpha[3] == 0.0f,
          "legit mode hides an off-screen enemy with no reason to know");
    os.players[0].scoped = true;
    oanim2.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(oanim2.sound_pulse[3] == 1.0f && oanim2.heard_active[3] &&
              oanim2.heard_kind[3] == kSoundScope,
          "off-screen sound adds a heard entry");
    check(oanim2.arrow_alpha[3] == 1.0f, "legit mode shows a heard off-screen sound arrow");
    check(std::fabs(oanim2.heard_dist[3] - 60.2f) < 0.5f, "off-screen heard distance is kept");

    os.players[0].emit_sound_time = 1.0f;
    oanim2.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    os.in_game = false;
    oanim2.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(oanim2.sound_pulse[3] == 0.0f && !oanim2.heard_active[3] && oanim2.heard_alpha == 0.0f,
          "leaving the match clears the heard list");

    os.in_game = true;
    os.players[0] = off;
    os.players[0].emit_sound_time = 5.0f;
    os.players[0].scoped = false;
    os.players[0].reloading = false;
    os.players[0].shots_fired = 0;
    EspAnimator ranim;
    ranim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    os.players[0].emit_sound_time = 6.0f;
    ranim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(ranim.heard_active[3], "sound adds a heard entry before leaving");
    os.player_count = 0;
    ranim.update(os, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(!ranim.heard_active[3], "a player who leaves the snapshot leaves the heard list");
}

// 1.28.0: round HUD, radar sites, callout chip, air chip and plant timer.
__declspec(noinline) void test_round_hud_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.round_hud && defaults.radar_sites && !defaults.callout,
          "1.28.0 flags default");
    Config simple;
    simple.round_hud = true;
    simple.radar_sites = true;
    simple.callout = true;
    const Config simple_eff = effective_config(simple);
    check(!simple_eff.round_hud && !simple_eff.radar_sites && !simple_eff.callout,
          "simple mode hides the 1.28.0 extras");
    simple.advanced_ui = true;
    const Config adv = effective_config(simple);
    check(adv.round_hud && adv.radar_sites && adv.callout,
          "advanced mode keeps the 1.28.0 extras");

    const Rgba gray{170, 180, 196, 255};
    const Rgba white{245, 247, 250, 255};
    const Rgba amber{255, 205, 74, 255};
    const Rgba red{255, 90, 90, 255};
    const Rgba cyan{111, 211, 255, 255};
    MatchInfo m{};
    check(match_time_text(m, 100.0f) == L"--:--" && match_round_text(m) == L"ROUND --",
          "invalid match shows placeholder text");
    check(!match_time_is_clock(m) && !match_urgent(m, 100.0f) &&
              match_round_remaining(m, 100.0f) == 0.0f && match_freeze_remaining(m, 100.0f) == 0.0f,
          "invalid match has no timer");
    check(match_time_color(m, 100.0f).r == gray.r, "invalid match timer is gray");

    m.valid = true;
    m.round_number = 5;
    m.round_time = 115;
    m.round_start = 67.0f;
    check(match_round_text(m) == L"ROUND 5", "round number text");
    check(match_time_is_clock(m) && !match_urgent(m, 100.0f), "live round has a clock");
    check(std::fabs(match_round_remaining(m, 100.0f) - 82.0f) < 0.01f,
          "round timer counts down from round start");
    check(match_time_text(m, 100.0f) == L"1:22", "live round timer text");
    check(match_time_color(m, 100.0f).r == white.r, "live round timer is white");
    check(match_urgent(m, 172.0f) && match_time_text(m, 172.0f) == L"0:10",
          "ten seconds left is urgent");
    check(match_time_color(m, 172.0f).r == amber.r, "ten seconds left is amber");
    check(match_urgent(m, 177.0f) && match_time_text(m, 177.0f) == L"0:05",
          "five seconds left is urgent");
    check(match_time_color(m, 177.0f).r == red.r, "five seconds left is red");
    check(match_time_text(m, 200.0f) == L"0:00" && match_round_remaining(m, 200.0f) == 0.0f,
          "round timer stops at zero");
    check(match_time_color(m, 200.0f).r == red.r, "zero round timer is red");

    MatchInfo no_clock = m;
    no_clock.round_time = 0;
    check(match_time_text(no_clock, 100.0f) == L"--:--" && !match_time_is_clock(no_clock),
          "missing round time shows placeholder");
    check(match_time_color(no_clock, 100.0f).r == gray.r, "missing round time is gray");

    MatchInfo fz = m;
    fz.freeze = true;
    fz.freeze_time = 15.0f;
    fz.round_start = 103.2f;
    check(match_freeze_remaining(fz, 100.0f) > 3.19f && match_freeze_remaining(fz, 100.0f) < 3.21f,
          "freeze time counts down");
    check(match_time_text(fz, 100.0f) == L"FREEZE 3.2s", "freeze timer text");
    check(match_time_color(fz, 100.0f).r == cyan.r, "freeze timer is cyan");
    check(!match_time_is_clock(fz) && !match_urgent(fz, 100.0f) &&
              match_round_remaining(fz, 100.0f) == 0.0f,
          "freeze period has no round clock");
    fz.round_start = 98.0f;
    check(match_time_text(fz, 100.0f) == L"FREEZE 13.0s", "freeze timer uses freeze time fallback");
    check(match_time_text(fz, 120.0f) == L"FREEZE", "expired freeze keeps the freeze tag");

    MatchInfo warm = m;
    warm.warmup = true;
    check(match_time_text(warm, 100.0f) == L"WARMUP" && match_round_text(warm) == L"ROUND --",
          "warmup text");
    check(match_time_color(warm, 100.0f).r == gray.r && !match_time_is_clock(warm) &&
              !match_urgent(warm, 100.0f),
          "warmup has no round clock");

    Snapshot alive;
    alive.local_alive = true;
    alive.local_team = 2;
    PlayerEsp ap{};
    ap.health = 100;
    ap.team = 2;
    alive.players[alive.player_count++] = ap;
    ap.health = 0;
    ap.team = 2;
    alive.players[alive.player_count++] = ap;
    ap.health = 100;
    ap.team = 3;
    alive.players[alive.player_count++] = ap;
    ap.health = 100;
    ap.team = 1;
    alive.players[alive.player_count++] = ap;
    int t_alive = 0;
    int ct_alive = 0;
    match_alive_counts(alive, t_alive, ct_alive);
    check(t_alive == 2 && ct_alive == 1, "alive counts include the local player and skip dead");
    alive.local_alive = false;
    match_alive_counts(alive, t_alive, ct_alive);
    check(t_alive == 1 && ct_alive == 1, "dead local player is not counted");
    alive.local_alive = true;
    alive.local_team = 3;
    match_alive_counts(alive, t_alive, ct_alive);
    check(t_alive == 1 && ct_alive == 2, "local CT player counts for CT");
    alive.local_team = 0;
    match_alive_counts(alive, t_alive, ct_alive);
    check(t_alive == 1 && ct_alive == 1, "unknown local team adds no alive count");

    check(plant_chip_label(0.0f) == L"PLANTING" && plant_chip_label(0.04f) == L"PLANTING" &&
              plant_chip_label(NAN) == L"PLANTING",
          "plant chip without a timer");
    check(plant_chip_label(1.2f) == L"PLANTING 1.2s", "plant chip shows seconds left");
    check(plant_ring_progress(0.0f) == -1.0f && plant_ring_progress(-1.0f) == -1.0f &&
              plant_ring_progress(NAN) == -1.0f,
          "plant ring hides without a timer");
    check(plant_ring_progress(3.2f) == 0.0f && plant_ring_progress(5.0f) == 0.0f,
          "plant ring starts empty");
    check(std::fabs(plant_ring_progress(1.6f) - 0.5f) < 0.001f, "plant ring is half at half time");
    check(plant_ring_progress(0.1f) > 0.96f, "plant ring is almost full at the end");

    check(callout_chip_label("Bombsite A") == L"BOMBSITE A" &&
              callout_chip_label("Mid") == L"MID",
          "callout chip is uppercase");
    check(callout_chip_label("") == L"" && callout_chip_label(nullptr) == L"",
          "empty callout gives no label");
    check(callout_chip_label("Very Long Callout Name") == L"VERY LONG CAL\u2026",
          "long callout is cut");

    ChipDef chips[15]{};
    PlayerEsp cp{};
    cp.health = 100;
    cp.armor = 100;
    cp.planting = true;
    cp.plant_remaining = 1.2f;
    check(player_chips(cp, true, chips) == 1 && chips[0].label == L"PLANTING 1.2s" &&
              chips[0].slot == 4 && chips[0].icon == 5,
          "planting chip shows the plant timer");
    cp.plant_remaining = 0.0f;
    check(player_chips(cp, true, chips) == 1 && chips[0].label == L"PLANTING",
          "planting chip without a timer stays short");

    PlayerEsp place{};
    place.health = 100;
    place.armor = 100;
    std::snprintf(place.place, sizeof(place.place), "Bombsite A");
    check(player_chips(place, true, chips) == 0, "callout chip is off by default");
    check(player_chips(place, true, chips, true, true) == 1 &&
              chips[0].label == L"BOMBSITE A" && chips[0].slot == 13 && chips[0].icon == 14 &&
              chips[0].color.r == 150 && chips[0].color.g == 190 && chips[0].color.b == 230,
          "callout chip shows the place");
    place.place[0] = '\0';
    check(player_chips(place, true, chips, true, true) == 0, "empty place gives no callout chip");

    PlayerEsp air{};
    air.health = 100;
    air.armor = 100;
    air.airborne = true;
    check(player_chips(air, true, chips) == 1 && chips[0].label == L"AIR" &&
              chips[0].slot == 14 && chips[0].icon == 15 && chips[0].color.r == 111 &&
              chips[0].color.g == 211 && chips[0].color.b == 255,
          "air chip shows when the player is off the ground");
    air.airborne = false;
    check(player_chips(air, true, chips) == 0, "air chip hides on the ground");

    PlayerEsp all{};
    all.health = 100;
    all.armor = 100;
    all.planting = true;
    all.plant_remaining = 1.2f;
    all.airborne = true;
    std::snprintf(all.place, sizeof(all.place), "Bombsite A");
    check(player_chips(all, true, chips, true, true) == 3 &&
              chips[0].slot == 4 && chips[1].slot == 13 && chips[2].slot == 14,
          "plant, callout and air chips stack in order");

    MapSites sites;
    check(!sites.have_a && !sites.have_b, "radar sites are off by default");
    Snapshot rs;
    check(!rs.sites.have_a && !rs.sites.have_b, "snapshot sites are off by default");
    const EspRect rr = radar_rect(1920.0f);
    const float rcx = rr.x + rr.w * 0.5f;
    const float rcy = rr.y + rr.h * 0.5f;
    const Vec3 origin{0.0f, 0.0f, 0.0f};
    const RadarPoint sa = radar_point(rr, origin, 0.0f, Vec3{900.0f, 0.0f, 0.0f}, kRadarRange);
    check(sa.show && !sa.clamped && std::fabs(sa.x - rcx) < 0.01f && sa.y < rcy,
          "site A projects on the radar");
    const RadarPoint sb = radar_point(rr, origin, 0.0f, Vec3{0.0f, 900.0f, 0.0f}, kRadarRange);
    check(sb.show && std::fabs(sb.x - (rcx - 43.0f)) < 0.01f && std::fabs(sb.y - rcy) < 0.01f,
          "site B projects on the radar");
    const RadarPoint far_site = radar_point(rr, origin, 0.0f, Vec3{5000.0f, 0.0f, 0.0f}, kRadarRange);
    check(far_site.show && far_site.clamped, "far site clamps to the radar rim");

    Snapshot ms;
    ms.in_game = true;
    ms.has_local = true;
    ms.curtime = 100.0f;
    ms.local_origin = Vec3{0.0f, 0.0f, 0.0f};
    ms.view.m[0] = ms.view.m[5] = 1.0f / 1500.0f;
    ms.view.m[10] = ms.view.m[15] = 1.0f;
    ms.match.valid = true;
    ms.match.round_number = 5;
    ms.match.round_time = 115;
    ms.match.round_start = 67.0f;
    Config mcfg;
    mcfg.advanced_ui = true;
    mcfg.round_hud = true;
    mcfg.animations = false;
    EspAnimator manim;
    manim.update(ms, mcfg, 1920.0f, 1080.0f, 0.016f);
    check(manim.match_alpha == 1.0f, "round HUD shows with animations off");
    mcfg.round_hud = false;
    manim.update(ms, mcfg, 1920.0f, 1080.0f, 0.016f);
    check(manim.match_alpha == 0.0f, "round HUD hides when off");
    mcfg.round_hud = true;
    ms.match.valid = false;
    manim.update(ms, mcfg, 1920.0f, 1080.0f, 0.016f);
    check(manim.match_alpha == 0.0f, "round HUD hides without match data");

    ms.match.valid = true;
    Config fcfg = mcfg;
    fcfg.animations = true;
    EspAnimator fanim;
    fanim.update(ms, fcfg, 1920.0f, 1080.0f, 0.016f);
    check(fanim.match_alpha > 0.0f && fanim.match_alpha < 1.0f, "round HUD fades in");
    for (int i = 0; i < 40; ++i) fanim.update(ms, fcfg, 1920.0f, 1080.0f, 0.05f);
    check(fanim.match_alpha > 0.95f, "round HUD reaches full alpha");
    fcfg.round_hud = false;
    fanim.update(ms, fcfg, 1920.0f, 1080.0f, 0.016f);
    check(fanim.match_alpha < 1.0f, "round HUD fades out");
    for (int i = 0; i < 40; ++i) fanim.update(ms, fcfg, 1920.0f, 1080.0f, 0.05f);
    check(fanim.match_alpha < 0.05f, "round HUD fades out fully");

    Snapshot cs;
    cs.in_game = true;
    cs.has_local = true;
    cs.curtime = 100.0f;
    cs.view.m[0] = cs.view.m[5] = 1.0f / 1500.0f;
    cs.view.m[10] = cs.view.m[15] = 1.0f;
    PlayerEsp cplayer{};
    cplayer.index = 1;
    cplayer.health = 100;
    cplayer.armor = 100;
    cplayer.team = 3;
    cplayer.origin = Vec3{0.0f, -750.0f, 0.0f};
    cplayer.head = Vec3{0.0f, 300.0f, 0.0f};
    std::snprintf(cplayer.name, sizeof(cplayer.name), "s1mple");
    std::snprintf(cplayer.place, sizeof(cplayer.place), "Bombsite A");
    cplayer.planting = true;
    cplayer.plant_remaining = 1.2f;
    cplayer.airborne = true;
    cs.players[cs.player_count++] = cplayer;
    Config ccfg;
    ccfg.advanced_ui = true;
    ccfg.animations = false;
    ccfg.status_flags = true;
    ccfg.callout = true;
    EspAnimator canim;
    canim.update(cs, ccfg, 1920.0f, 1080.0f, 0.016f);
    check(canim.players[1].chip_alpha[4] == 1.0f && canim.players[1].chip_alpha[13] == 1.0f &&
              canim.players[1].chip_alpha[14] == 1.0f,
          "plant, callout and air chips show in the animator");
    ccfg.callout = false;
    canim.update(cs, ccfg, 1920.0f, 1080.0f, 0.016f);
    check(canim.players[1].chip_alpha[13] == 0.0f && canim.players[1].chip_alpha[14] == 1.0f,
          "callout chip hides when the option is off");
    ccfg.status_flags = false;
    canim.update(cs, ccfg, 1920.0f, 1080.0f, 0.016f);
    check(canim.players[1].chip_alpha[4] == 0.0f && canim.players[1].chip_alpha[14] == 0.0f,
          "status flags off hides the plant and air chips");
}

// 1.29.0: radar view cone, event log and reserve ammo.
__declspec(noinline) void test_radar_fov_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.radar_fov && !defaults.event_log && !defaults.reserve_ammo,
          "1.29.0 flags are off by default");
    Config simple;
    simple.radar_fov = true;
    simple.event_log = true;
    simple.reserve_ammo = true;
    const Config simple_eff = effective_config(simple);
    check(!simple_eff.radar_fov && !simple_eff.event_log && !simple_eff.reserve_ammo,
          "simple mode hides the 1.29.0 extras");
    simple.advanced_ui = true;
    const Config adv = effective_config(simple);
    check(adv.radar_fov && adv.event_log && adv.reserve_ammo,
          "advanced mode keeps the 1.29.0 extras");

    check(kRadarFovHalfDeg == 45.0f, "view cone is 90 degrees wide");
    check(std::fabs(radar_fov_center_deg(35.0f, true) + 90.0f) < 0.001f,
          "rotating radar view cone points up");
    check(std::fabs(radar_fov_start_deg(35.0f, true) + 135.0f) < 0.001f,
          "rotating radar view cone starts at -135");
    check(std::fabs(radar_fov_center_deg(0.0f, false)) < 0.001f,
          "north-up radar view cone points right when facing east");
    check(std::fabs(radar_fov_start_deg(0.0f, false) + 45.0f) < 0.001f,
          "north-up radar view cone starts at -45");
    check(std::fabs(radar_fov_center_deg(90.0f, false) + 90.0f) < 0.001f,
          "north-up radar view cone points up when facing north");
    check(std::fabs(radar_fov_center_deg(180.0f, false) + 180.0f) < 0.001f,
          "north-up radar view cone points left when facing west");
}

__declspec(noinline) void test_event_log_round() {
    using namespace wraith;
    check(event_row_alpha(0.0f) == 1.0f && event_row_alpha(5.0f) == 1.0f,
          "event row stays bright");
    check(std::fabs(event_row_alpha(5.5f) - 0.5f) < 0.001f, "event row fades at the end");
    check(event_row_alpha(kEventLogSeconds) == 0.0f && event_row_alpha(7.0f) == 0.0f &&
              event_row_alpha(-1.0f) == 0.0f,
          "event row hides after its time");
    check(event_age_text(0.0f) == L"0s" && event_age_text(0.9f) == L"0s" &&
              event_age_text(1.2f) == L"1s" && event_age_text(5.9f) == L"5s" &&
              event_age_text(-1.0f) == L"0s",
          "event age text");
    check(round_event_text(5) == L"ROUND 5" && round_event_text(0) == L"ROUND --" &&
              round_event_text(-2) == L"ROUND --",
          "round event text");
    check(bomb_planted_text(0) == L"C4 PLANTED A" && bomb_planted_text(1) == L"C4 PLANTED B",
          "bomb planted text");
    check(death_event_text("s1mple", false) == L"s1mple DIED" &&
              death_event_text("s1mple", true) == L"s1mple DIED HS",
          "death event text");
    check(death_event_text("", false) == L"PLAYER DIED" &&
              death_event_text(nullptr, true) == L"PLAYER DIED HS",
          "death event text without a name");
    check(death_event_text("Very Long Player Name", false) == L"Very Long Pla\u2026 DIED",
          "long death event name is cut");

    Snapshot s;
    s.in_game = true;
    s.has_local = true;
    s.curtime = 100.0f;
    s.local_alive = true;
    s.view.m[0] = s.view.m[5] = 1.0f / 1500.0f;
    s.view.m[10] = s.view.m[15] = 1.0f;
    s.match.valid = true;
    s.match.round_number = 5;
    s.bomb.valid = true;
    s.bomb.ticking = true;
    s.bomb.site = 0;
    s.bomb.blow_time = 140.0f;
    Config cfg;
    cfg.advanced_ui = true;
    cfg.event_log = true;
    cfg.animations = false;
    EspAnimator anim;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 2 && anim.events[0].text == L"C4 PLANTED A" &&
              anim.events[1].text == L"ROUND 5",
          "event log adds round and bomb planted");
    check(anim.events[0].color.r == 255 && anim.events[0].color.g == 150 &&
              anim.events[0].color.b == 70,
          "bomb planted event is orange");
    check(anim.event_alpha == 1.0f, "event log shows with animations off");

    s.bomb.defused = true;
    s.bomb.being_defused = true;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 3 && anim.events[0].text == L"C4 DEFUSED" &&
              anim.events[0].color.g == 224,
          "event log adds bomb defused");

    s.match.round_number = 6;
    s.bomb.valid = false;
    s.bomb.defused = false;
    s.bomb.being_defused = false;
    s.curtime = 101.0f;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 1 && anim.events[0].text == L"ROUND 6",
          "new round clears old events and adds the round");

    s.bomb.valid = true;
    s.bomb.site = 1;
    s.bomb.blow_time = s.curtime + 40.0f;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 2 && anim.events[0].text == L"C4 PLANTED B" &&
              anim.events[1].text == L"ROUND 6",
          "event log adds the second bomb plant");

    s.curtime = s.bomb.blow_time + 0.1f;
    s.bomb.valid = false;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 3 && anim.events[0].text == L"C4 EXPLODED",
          "event log adds bomb exploded");

    DeadEsp d{};
    d.index = 2;
    d.death_time = s.curtime;
    d.headshot = true;
    std::snprintf(d.name, sizeof(d.name), "s1mple");
    s.dead[s.dead_count++] = d;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 4 && anim.events[0].text == L"s1mple DIED HS",
          "event log adds an enemy death");
    check(anim.events[0].color.r == 255 && anim.events[0].color.g == 90,
          "enemy death event is red");

    DeadEsp mate{};
    mate.index = 3;
    mate.death_time = s.curtime;
    mate.teammate = true;
    std::snprintf(mate.name, sizeof(mate.name), "rofl");
    s.dead[s.dead_count++] = mate;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 5 && anim.events[0].text == L"rofl DIED" &&
              anim.events[0].color.b == 255,
          "event log adds a teammate death in blue");

    s.local_alive = false;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 5 && anim.events[0].text == L"YOU DIED" &&
              anim.events[4].text == L"C4 PLANTED B",
          "event log adds your death and keeps five rows");

    for (int i = 0; i < 55; ++i) anim.update(s, cfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.event_count == 5 && event_row_alpha(anim.events[0].age) > 0.4f &&
              event_row_alpha(anim.events[0].age) < 0.6f,
          "event rows age and fade near the end");
    for (int i = 0; i < 6; ++i) anim.update(s, cfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.event_count == 0 && anim.event_alpha == 0.0f,
          "event rows expire after six seconds");

    s.in_game = false;
    anim.update(s, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.event_count == 0 && anim.event_alpha == 0.0f,
          "leaving the match clears the event log");

    Snapshot off;
    off.in_game = true;
    off.has_local = true;
    off.curtime = 100.0f;
    off.match.valid = true;
    off.match.round_number = 5;
    Config ocfg;
    ocfg.advanced_ui = true;
    ocfg.event_log = false;
    ocfg.animations = false;
    EspAnimator oanim;
    oanim.update(off, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(oanim.event_count == 1 && oanim.event_alpha == 0.0f,
          "event log tracks events while the card is off");
    ocfg.event_log = true;
    oanim.update(off, ocfg, 1920.0f, 1080.0f, 0.016f);
    check(oanim.event_alpha == 1.0f, "event log card shows when turned on");
}

__declspec(noinline) void test_reserve_ammo_round() {
    using namespace wraith;
    PlayerEsp p{};
    std::snprintf(p.weapon, sizeof(p.weapon), "AK-47");
    p.weapon_id = 7;
    p.clip = 30;
    p.reserve_ammo = 90;
    Config cfg;
    cfg.weapon = true;
    cfg.weapon_icons = false;
    cfg.distance = false;
    cfg.player_speed = false;
    cfg.money = false;
    cfg.ping = false;
    cfg.reserve_ammo = false;
    auto segs = info_segments(p, cfg, 10.0f);
    check(segs.size() == 2 && segs[1].text == L"30", "clip stays alone without reserve ammo");
    cfg.reserve_ammo = true;
    segs = info_segments(p, cfg, 10.0f);
    check(segs.size() == 2 && segs[1].text == L"30/90", "reserve ammo joins the clip segment");
    p.reserve_ammo = 0;
    segs = info_segments(p, cfg, 10.0f);
    check(segs.size() == 2 && segs[1].text == L"30", "zero reserve ammo stays hidden");
    p.clip = 0;
    p.reserve_ammo = 30;
    segs = info_segments(p, cfg, 10.0f);
    check(segs.size() == 2 && segs[1].text == L"0/30", "empty clip still shows reserve ammo");
    std::snprintf(p.weapon, sizeof(p.weapon), "C4");
    p.weapon_id = 49;
    p.clip = -1;
    p.reserve_ammo = 0;
    segs = info_segments(p, cfg, 10.0f);
    check(segs.size() == 1 && segs[0].text == L"C4", "C4 has no clip or reserve segment");
}

// 1.30.0: equipment icons, dropped ammo, death weapon and radar enemy cones.
__declspec(noinline) void test_equipment_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.equipment && !defaults.dropped_ammo && !defaults.radar_enemy_fov,
          "1.30.0 flags are off by default");
    Config simple;
    simple.equipment = true;
    simple.dropped_ammo = true;
    simple.radar_enemy_fov = true;
    const Config simple_eff = effective_config(simple);
    check(!simple_eff.equipment && !simple_eff.dropped_ammo && !simple_eff.radar_enemy_fov,
          "simple mode hides the 1.30.0 extras");
    simple.advanced_ui = true;
    const Config adv = effective_config(simple);
    check(adv.equipment && adv.dropped_ammo && adv.radar_enemy_fov,
          "advanced mode keeps the 1.30.0 extras");

    EquipKind eq[7];
    check(equipment_list(0, eq) == 0, "no utility gives no icons");
    const int n = equipment_list(kUtilHe | kUtilFlash | kUtilSmoke | kUtilMolotov | kUtilDecoy |
                                     kUtilKit | kUtilC4,
                                 eq);
    check(n == 7 && eq[0] == EquipKind::He && eq[1] == EquipKind::Flash &&
              eq[2] == EquipKind::Smoke && eq[3] == EquipKind::Molotov &&
              eq[4] == EquipKind::Decoy && eq[5] == EquipKind::Kit && eq[6] == EquipKind::C4,
          "equipment icons keep a fixed order");
    check(equipment_list(kUtilKit | kUtilC4, eq) == 2 && eq[0] == EquipKind::Kit &&
              eq[1] == EquipKind::C4,
          "kit and C4 icons show without grenades");
    check(equipment_color(EquipKind::He).r == 255 && equipment_color(EquipKind::Kit).g == 224,
          "equipment icon colors");
}

__declspec(noinline) void test_dropped_ammo_round() {
    using namespace wraith;
    WorldEsp w{};
    w.kind = WorldKind::Weapon;
    w.cls = WeaponClass::Rifle;
    std::snprintf(w.label, sizeof(w.label), "AK-47");
    w.clip = 30;
    w.reserve = 90;
    check(dropped_weapon_label(w, false) == L"AK-47", "dropped label stays plain when off");
    check(dropped_weapon_label(w, true) == L"AK-47 30/90", "dropped label shows clip and reserve");
    w.reserve = 0;
    check(dropped_weapon_label(w, true) == L"AK-47 30", "dropped label shows clip only");
    w.clip = 0;
    check(dropped_weapon_label(w, true) == L"AK-47 EMPTY", "empty dropped gun reads EMPTY");
    w.clip = -1;
    check(dropped_weapon_label(w, true) == L"AK-47", "unknown clip stays hidden");
    w.cls = WeaponClass::Grenade;
    w.clip = 1;
    w.reserve = 0;
    check(dropped_weapon_label(w, true) == L"AK-47", "grenades show no ammo");
}

__declspec(noinline) void test_death_weapon_round() {
    using namespace wraith;
    check(weapon_label_from_raw("weapon_awp") != nullptr &&
              std::string(weapon_label_from_raw("weapon_awp")) == "AWP",
          "ragdoll weapon name with prefix maps to AWP");
    check(weapon_label_from_raw("ak47") != nullptr &&
              std::string(weapon_label_from_raw("ak47")) == "AK-47",
          "ragdoll weapon name without prefix maps to AK-47");
    check(weapon_label_from_raw("weapon_m4a1_silencer") != nullptr &&
              std::string(weapon_label_from_raw("weapon_m4a1_silencer")) == "M4A1-S",
          "ragdoll weapon name maps M4A1-S");
    check(weapon_label_from_raw("") == nullptr && weapon_label_from_raw(nullptr) == nullptr &&
              weapon_label_from_raw("weapon_unknown") == nullptr,
          "unknown ragdoll weapon names are ignored");
    check(death_event_text("s1mple", true, "AWP") == L"s1mple DIED HS AWP",
          "death event shows headshot and weapon");
    check(death_event_text("NiKo", false, "AK-47") == L"NiKo DIED AK-47",
          "death event shows weapon");
    check(death_event_text("s1mple", true) == L"s1mple DIED HS",
          "death event without weapon stays the same");
    DeadEsp d{};
    std::snprintf(d.name, sizeof(d.name), "s1mple");
    d.headshot = true;
    std::snprintf(d.weapon, sizeof(d.weapon), "AWP");
    check(death_marker_text(d, 28.0f) == L"s1mple HS AWP 28m",
          "death marker shows weapon and distance");
    d.headshot = false;
    d.weapon[0] = '\0';
    check(death_marker_text(d, 12.0f) == L"s1mple 12m",
          "death marker without weapon stays the same");
}

__declspec(noinline) void test_radar_enemy_fov_round() {
    using namespace wraith;
    check(kRadarEnemyFovHalfDeg == 30.0f, "enemy radar cone is 60 degrees wide");
    check(std::fabs(radar_cone_center_deg(90.0f, 0.0f)) < 0.001f,
          "north-up enemy cone points right when enemy faces east");
    check(std::fabs(radar_cone_center_deg(90.0f, 90.0f) + 90.0f) < 0.001f,
          "north-up enemy cone points up when enemy faces north");
    check(std::fabs(radar_cone_center_deg(35.0f, 35.0f) + 90.0f) < 0.001f,
          "rotating radar enemy cone points up when enemy faces the same way");
    check(std::fabs(radar_cone_center_deg(35.0f, 125.0f) + 180.0f) < 0.001f,
          "rotating radar enemy cone turns with the enemy yaw");
}

// 1.31.0: jump stats, clutch ESP and player K/D/A.
__declspec(noinline) void test_jump_stats_round() {
    using namespace wraith;
    check(kJumpHoldSeconds == 3.0f, "jump stats hold for 3 seconds");
    check(!jump_stats_show(false, 0.0f) && jump_stats_show(true, 0.0f) &&
              jump_stats_show(false, 0.1f),
          "jump stats show in the air and while the hold lasts");
    check(jump_takeoff_text(247.4f) == L"TAKEOFF 247" &&
              jump_takeoff_text(0.0f) == L"TAKEOFF 0" &&
              jump_takeoff_text(NAN) == L"TAKEOFF 0",
          "jump take-off text");
    check(jump_gain_text(16.0f) == L"+16" && jump_gain_text(-8.0f) == L"-8" &&
              jump_gain_text(0.0f) == L"0" && jump_gain_text(0.4f) == L"0" &&
              jump_gain_text(NAN) == L"0",
          "jump gain text");
    check(jump_gain_color(16.0f).g == 224 && jump_gain_color(-8.0f).r == 255 &&
              jump_gain_color(0.0f).r == 170,
          "jump gain color is green for gain and red for loss");

    Config cfg;
    cfg.movement_hud = true;
    cfg.animations = false;
    Snapshot snap;
    snap.in_game = true;
    snap.has_local = true;
    snap.local_alive = true;
    snap.local_team = 2;
    snap.curtime = 1.0f;
    snap.local_origin = Vec3{0.0f, 0.0f, 0.0f};
    snap.local_on_ground = true;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.jump_initialized && !anim.jump_airborne &&
              !jump_stats_show(anim.jump_airborne, anim.jump_hold),
          "jump stats start hidden on the ground");

    snap.curtime = 1.1f;
    snap.local_origin = Vec3{10.0f, 0.0f, 0.0f};
    snap.local_on_ground = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.jump_airborne && std::fabs(anim.jump_takeoff_speed - 100.0f) < 0.01f &&
              jump_stats_show(anim.jump_airborne, anim.jump_hold),
          "takeoff records the speed and shows the jump row");

    snap.curtime = 1.2f;
    snap.local_origin = Vec3{22.0f, 0.0f, 0.0f};
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.jump_airborne && std::fabs(anim.jump_gain - 20.0f) < 0.01f,
          "air gain is the speed change after takeoff");

    snap.curtime = 1.3f;
    snap.local_on_ground = true;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.1f);
    check(!anim.jump_airborne && std::fabs(anim.jump_hold - 2.9f) < 0.01f &&
              jump_stats_show(anim.jump_airborne, anim.jump_hold),
          "landing keeps the jump stats for 3 seconds");

    for (int i = 0; i < 30; ++i) {
        snap.curtime += 0.1f;
        anim.update(snap, cfg, 1920.0f, 1080.0f, 0.1f);
    }
    check(anim.jump_hold == 0.0f && !jump_stats_show(anim.jump_airborne, anim.jump_hold),
          "jump stats hide after the 3 second hold");

    snap.local_alive = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.1f);
    check(!anim.jump_initialized && !anim.jump_airborne && anim.jump_hold == 0.0f,
          "death resets the jump stats");
}

__declspec(noinline) void test_clutch_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.clutch_esp && !defaults.player_stats, "1.31.0 flags are off by default");
    Config simple;
    simple.clutch_esp = true;
    simple.player_stats = true;
    const Config simple_eff = effective_config(simple);
    check(!simple_eff.clutch_esp && !simple_eff.player_stats,
          "simple mode hides the 1.31.0 extras");
    simple.advanced_ui = true;
    const Config adv = effective_config(simple);
    check(adv.clutch_esp && adv.player_stats, "advanced mode keeps the 1.31.0 extras");

    Snapshot snap;
    snap.local_alive = true;
    snap.local_team = 2;
    snap.player_count = 1;
    snap.players[0].team = 3;
    snap.players[0].health = 100;
    check(is_clutch(snap), "last alive player with an enemy alive is a clutch");
    snap.players[1].team = 2;
    snap.players[1].health = 100;
    snap.player_count = 2;
    check(!is_clutch(snap), "a living teammate turns the clutch off");
    snap.player_count = 1;
    snap.local_alive = false;
    check(!is_clutch(snap), "a dead local player is not a clutch");
    snap.local_alive = true;
    snap.local_team = 3;
    snap.players[0].team = 2;
    check(is_clutch(snap), "CT last alive with a T alive is a clutch");
    snap.local_team = 2;
    snap.players[0].health = 0;
    check(!is_clutch(snap), "no living enemy means no clutch");
    snap.local_team = 0;
    snap.players[0].health = 100;
    check(!is_clutch(snap), "unknown local team means no clutch");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.show_enemies = true;
    cfg.legit_mode = true;
    cfg.spotted_only = true;
    cfg.clutch_esp = true;
    cfg.max_distance = 5000.0f;
    Snapshot scene;
    scene.in_game = true;
    scene.has_local = true;
    scene.local_alive = true;
    scene.local_team = 2;
    scene.curtime = 10.0f;
    scene.view.m[0] = scene.view.m[5] = scene.view.m[10] = scene.view.m[15] = 1.0f;
    scene.player_count = 1;
    PlayerEsp p{};
    p.index = 0;
    p.team = 3;
    p.health = 100;
    p.origin = Vec3{0.0f, 0.0f, 0.0f};
    p.head = Vec3{0.0f, 0.6f, 0.0f};
    std::snprintf(p.name, sizeof(p.name), "enemy");
    scene.players[0] = p;
    EspAnimator clutch_anim;
    clutch_anim.update(scene, cfg, 1920.0f, 1080.0f, 0.1f);
    check(clutch_anim.players[0].active && count_targets(clutch_anim) == 1,
          "clutch ESP shows an unspotted enemy with legit and spotted-only on");
    cfg.clutch_esp = false;
    EspAnimator normal_anim;
    normal_anim.update(scene, cfg, 1920.0f, 1080.0f, 0.1f);
    check(!normal_anim.players[0].active && count_targets(normal_anim) == 0,
          "without clutch ESP the same enemy stays hidden");
}

__declspec(noinline) void test_player_stats_round() {
    using namespace wraith;
    check(player_stats_text(12, 8, 3) == L"K 12 D 8 A 3", "player stats text");
    check(player_stats_text(-1, 8, 3).empty() && player_stats_text(12, -1, 3).empty() &&
              player_stats_text(12, 8, -1).empty(),
          "missing player stats stay hidden");

    PlayerEsp p{};
    std::snprintf(p.weapon, sizeof(p.weapon), "AK-47");
    p.weapon_id = 7;
    p.clip = 30;
    p.reserve_ammo = 90;
    p.kills = 12;
    p.deaths = 8;
    p.assists = 3;
    Config cfg;
    cfg.weapon = true;
    cfg.distance = true;
    cfg.player_stats = false;
    auto segs = info_segments(p, cfg, 24.0f);
    bool has_stats = false;
    for (const auto& seg : segs) {
        if (seg.text == L"K 12 D 8 A 3") has_stats = true;
    }
    check(!has_stats, "player stats stay hidden when the flag is off");
    cfg.player_stats = true;
    segs = info_segments(p, cfg, 24.0f);
    has_stats = false;
    for (const auto& seg : segs) {
        if (seg.text == L"K 12 D 8 A 3" && seg.role == InfoRole::Accent) has_stats = true;
    }
    check(has_stats, "player stats show in the info pill when the flag is on");
    p.kills = -1;
    segs = info_segments(p, cfg, 24.0f);
    has_stats = false;
    for (const auto& seg : segs) {
        if (seg.text.find(L"K ") != std::wstring::npos) has_stats = true;
    }
    check(!has_stats, "missing K/D/A hides the stats segment");
}

// 1.32.0: compact player table card.
__declspec(noinline) void test_player_table_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.player_table, "1.32.0 player table is off by default");
    Config simple;
    simple.player_table = true;
    const Config simple_eff = effective_config(simple);
    check(!simple_eff.player_table, "simple mode hides the player table");
    simple.advanced_ui = true;
    check(effective_config(simple).player_table, "advanced mode keeps the player table");

    Snapshot snap;
    snap.has_local = true;
    snap.local_has_info = true;
    snap.local_team = 2;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "you");
    snap.local_health = 100;
    snap.local_armor = 100;
    snap.local_money = 4750;
    snap.local_kills = 10;
    snap.local_deaths = 6;
    snap.local_assists = 4;
    std::snprintf(snap.local_weapon, sizeof(snap.local_weapon), "AK-47");
    snap.player_count = 3;
    PlayerEsp p0{};
    p0.team = 3;
    std::snprintf(p0.name, sizeof(p0.name), "s1mple");
    p0.kills = 9;
    p0.deaths = 5;
    p0.assists = 2;
    p0.money = 5200;
    p0.health = 23;
    p0.armor = 80;
    std::snprintf(p0.weapon, sizeof(p0.weapon), "AWP");
    snap.players[0] = p0;
    PlayerEsp p1{};
    p1.team = 2;
    p1.teammate = true;
    std::snprintf(p1.name, sizeof(p1.name), "rofl");
    p1.kills = 6;
    p1.deaths = 6;
    p1.assists = 5;
    p1.money = 4300;
    p1.health = 100;
    p1.armor = 100;
    std::snprintf(p1.weapon, sizeof(p1.weapon), "M4A4");
    snap.players[1] = p1;
    PlayerEsp p2{};
    p2.team = 3;
    std::snprintf(p2.name, sizeof(p2.name), "Vitaliy");
    p2.kills = 12;
    p2.deaths = 8;
    p2.assists = 3;
    p2.money = 4750;
    p2.health = 0;
    p2.armor = 0;
    snap.players[2] = p2;

    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    check(rows.size() == 4, "player table has one row per player");
    check(rows[0].local && std::string(rows[0].name) == "you" && rows[0].kills == 10,
          "local player row comes first in the team");
    check(std::string(rows[1].name) == "rofl" && rows[1].team == 2,
          "teammate row follows the local row");
    check(std::string(rows[2].name) == "Vitaliy" && rows[2].kills == 12 &&
              std::string(rows[3].name) == "s1mple",
          "enemy rows sort by kills");
    check(player_table_team_count(rows) == 2, "player table counts both teams");
    check(player_table_alive(rows, 2) == 2 && player_table_alive(rows, 3) == 1,
          "player table counts alive players per team");
    check(player_table_height(4, 2) == 140.0f, "player table height fits rows and team headers");
    check(player_table_bottom(snap, true) == 200.0f, "player table pushes the left cards down");
    check(player_table_bottom(snap, false) == 52.0f, "player table off keeps the left cards at 52");
    check(player_table_kda_text(12, 8, 3) == L"12/8/3" &&
              player_table_kda_text(-1, 8, 3) == L"-",
          "player table K/D/A text");
    check(player_table_health_text(100, 100) == L"100/100" &&
              player_table_health_text(23, 80) == L"23/80" &&
              player_table_health_text(0, 0) == L"DEAD",
          "player table health and armor text");
    check(player_table_team_label(2) == L"T" && player_table_team_label(3) == L"CT" &&
              player_table_team_label(0) == L"?",
          "player table team labels");
    check(player_table_team_color(2).r == 255 && player_table_team_color(3).b == 255,
          "player table team colors");
    check(player_table_weapon_text("AK-47") == L"AK-47" && player_table_weapon_text("") == L"-",
          "player table weapon text");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.player_table = true;
    Snapshot scene;
    scene.in_game = true;
    scene.has_local = true;
    scene.local_has_info = true;
    scene.local_team = 2;
    std::snprintf(scene.local_name, sizeof(scene.local_name), "you");
    scene.local_health = 100;
    EspAnimator anim;
    anim.update(scene, cfg, 1920.0f, 1080.0f, 0.1f);
    check(anim.table_alpha > 0.5f, "player table fades in when rows exist");
    cfg.player_table = false;
    EspAnimator off_anim;
    off_anim.update(scene, cfg, 1920.0f, 1080.0f, 0.1f);
    check(off_anim.table_alpha == 0.0f, "player table stays hidden when the flag is off");
}

// 1.33.0: grenade landing prediction.
__declspec(noinline) void test_nade_predict_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.nade_predict, "1.33.0 nade predict is off by default");
    Config simple;
    simple.nade_predict = true;
    check(!effective_config(simple).nade_predict, "simple mode hides nade predict");
    simple.advanced_ui = true;
    check(effective_config(simple).nade_predict, "advanced mode keeps nade predict");

    check(nade_predict_kind(WorldKind::HE) && nade_predict_kind(WorldKind::Smoke) &&
              nade_predict_kind(WorldKind::Flash) && nade_predict_kind(WorldKind::Molotov) &&
              nade_predict_kind(WorldKind::Decoy),
          "grenade kinds predict");
    check(!nade_predict_kind(WorldKind::Fire) && !nade_predict_kind(WorldKind::DroppedC4) &&
              !nade_predict_kind(WorldKind::DefuseKit) && !nade_predict_kind(WorldKind::Weapon),
          "non grenade kinds do not predict");
    check(nade_effect_radius(WorldKind::Smoke) == kSmokeRadius &&
              nade_effect_radius(WorldKind::Molotov) == fire_radius(0) &&
              nade_effect_radius(WorldKind::HE) == 350.0f &&
              nade_effect_radius(WorldKind::Flash) == 0.0f &&
              nade_effect_radius(WorldKind::Decoy) == 0.0f,
          "landing effect radius by kind");

    const NadeLanding slow = predict_nade_landing(Vec3{0, 0, 100}, Vec3{10, 0, 0}, 0.0f, 2.0f);
    check(!slow.valid, "slow grenade has no prediction");
    const NadeLanding floor = predict_nade_landing(Vec3{0, 0, 0}, Vec3{200, 0, 0}, 0.0f, 2.0f);
    check(!floor.valid, "grenade on the floor has no prediction");
    const NadeLanding land = predict_nade_landing(Vec3{0, 0, 100}, Vec3{200, 0, 0}, 0.0f, 2.0f);
    check(land.valid && land.count >= 2, "grenade in the air predicts a landing");
    check(std::fabs(land.point.z) < 0.01f && std::fabs(land.point.x - 100.0f) < 6.0f,
          "landing point is on the floor and follows the velocity");
    check(std::fabs(land.time - 0.5f) < 0.06f, "landing time follows gravity");
    const NadeLanding pop = predict_nade_landing(Vec3{0, 0, 1000}, Vec3{100, 0, 0}, 0.0f, 0.5f);
    check(pop.valid && std::fabs(pop.time - 0.5f) < 0.01f && pop.point.z > 0.0f &&
              std::fabs(pop.point.x - 50.0f) < 3.0f,
          "fuse time returns the pop point in the air");
    const NadeLanding capped =
        predict_nade_landing(Vec3{0, 0, 100000}, Vec3{100, 0, 0}, 0.0f, 30.0f);
    check(capped.valid && capped.time <= kNadeMaxPredictSeconds + 0.01f,
          "prediction time is capped");
    check(nade_landing_text(1.24f) == L"LANDS 1.2s", "landing label text");

    Snapshot snap;
    snap.has_local = true;
    snap.local_origin = Vec3{0, 0, 40};
    WorldEsp w{};
    w.origin = Vec3{0, 0, 200};
    check(nade_ground_z(snap, w) == 40.0f, "ground comes from the local player");
    snap.has_local = false;
    check(nade_ground_z(snap, w) == 136.0f, "ground falls back below the grenade");
}

// 1.33.0: last seen marker for hidden enemies and bomb distance text.
__declspec(noinline) void test_last_seen_screen_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.last_seen, "1.33.0 last seen is off by default");
    Config simple;
    simple.last_seen = true;
    check(!effective_config(simple).last_seen, "simple mode hides the last seen marker");
    simple.advanced_ui = true;
    check(effective_config(simple).last_seen, "advanced mode keeps the last seen marker");

    check(last_seen_label("s1mple", 2.1f) == L"s1mple \u00B7 2.1s", "last seen label text");
    check(last_seen_label("", 0.0f) == L" \u00B7 0.0s", "last seen label with no name");
    check(last_seen_alpha(0.0f, true) == 1.0f && last_seen_alpha(5.0f, true) == 0.0f &&
              std::fabs(last_seen_alpha(4.25f, true) - 0.5f) < 0.01f,
          "last seen fade over the last 1.5 seconds");
    check(last_seen_alpha(4.9f, false) == 1.0f, "last seen fade off keeps full alpha");
    check(bomb_distance_text(18.0f * kUnitsPerMeter) == L"18m" &&
              bomb_distance_text(0.0f) == L"0m",
          "bomb distance text");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.spotted_only = true;
    Snapshot snap;
    snap.in_game = true;
    snap.has_local = true;
    snap.curtime = 50.0f;
    snap.view.m[0] = snap.view.m[5] = snap.view.m[10] = snap.view.m[15] = 1.0f;
    snap.player_count = 1;
    PlayerEsp p{};
    p.index = 3;
    p.team = 3;
    p.health = 100;
    std::snprintf(p.name, sizeof(p.name), "s1mple");
    p.origin = Vec3{0.0f, -0.5f, 0.0f};
    p.head = Vec3{0.0f, 0.2f, 0.0f};
    p.spotted = true;
    snap.players[0] = p;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.last_seen[3].valid && anim.last_seen[3].head.y == p.head.y &&
              anim.last_seen[3].pos.y == p.origin.y,
          "animator keeps the last seen eye point");
    snap.curtime = 51.0f;
    snap.players[0].spotted = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.last_seen[3].valid &&
              std::fabs((snap.curtime - anim.last_seen[3].time) - 1.0f) < 0.01f,
          "hidden enemy keeps the last seen spot");
}

// 1.34.0: round end banner and round history strip.
__declspec(noinline) void test_round_end_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.round_end && !defaults.round_history,
          "1.34.0 round end and history off by default");
    Config simple;
    simple.round_end = true;
    simple.round_history = true;
    check(!effective_config(simple).round_end && !effective_config(simple).round_history,
          "simple mode hides round end and history");
    simple.advanced_ui = true;
    check(effective_config(simple).round_end && effective_config(simple).round_history,
          "advanced mode keeps round end and history");

    MatchInfo m;
    m.valid = true;
    m.round_number = 5;
    check(round_end_winner(m) == 0 && !round_end_active(m), "no round end without a result");
    m.win_reason = 1;
    check(round_end_winner(m) == 2 && round_end_active(m), "bomb exploded is a T win");
    m.win_reason = 7;
    check(round_end_winner(m) == 3, "bomb defused is a CT win");
    m.win_reason = 8;
    check(round_end_winner(m) == 3, "T eliminated is a CT win");
    m.win_reason = 9;
    check(round_end_winner(m) == 2, "CT eliminated is a T win");
    m.win_reason = 10;
    check(round_end_winner(m) == 1, "draw reason is a draw");
    m.win_reason = 12;
    check(round_end_winner(m) == 3, "time ran out is a CT win");
    m.win_reason = 17;
    check(round_end_winner(m) == 3, "T surrender is a CT win");
    m.win_reason = 18;
    check(round_end_winner(m) == 2, "CT surrender is a T win");
    m.win_reason = 0;
    m.winner_team = 2;
    check(round_end_winner(m) == 2, "winner team fallback");
    m.winner_team = 0;
    m.win_status = 3;
    check(round_end_winner(m) == 3, "win status fallback");
    m.win_status = 1;
    check(round_end_winner(m) == 1, "win status draw fallback");
    m.win_status = 0;
    m.end_reason = 7;
    check(round_end_winner(m) == 3, "end reason fallback");
    m.end_reason = 0;
    m.freeze = true;
    m.win_reason = 7;
    check(!round_end_active(m), "freeze time hides the round end banner");
    m.freeze = false;
    m.warmup = true;
    check(round_end_winner(m) == 0 && !round_end_active(m), "warmup has no round end");
    m.warmup = false;
    check(round_end_title(2) == L"T WIN" && round_end_title(3) == L"CT WIN" &&
              round_end_title(1) == L"DRAW" && round_end_title(0).empty(),
          "round end titles");
    check(round_end_reason_text(1) == L"BOMB EXPLODED" &&
              round_end_reason_text(7) == L"BOMB DEFUSED" &&
              round_end_reason_text(8) == L"T ELIMINATED" &&
              round_end_reason_text(9) == L"CT ELIMINATED" &&
              round_end_reason_text(10) == L"ROUND DRAW" &&
              round_end_reason_text(12) == L"TIME RAN OUT" &&
              round_end_reason_text(17) == L"T SURRENDERED" &&
              round_end_reason_text(18) == L"CT SURRENDERED" &&
              round_end_reason_text(0) == L"ROUND OVER",
          "round end reason text");

    check(round_result_winner(1) == 3 && round_result_winner(3) == 3 &&
              round_result_winner(4) == 3 && round_result_winner(5) == 2 &&
              round_result_winner(6) == 2 && round_result_winner(10) == 1 &&
              round_result_winner(2) == 3 && round_result_winner(7) == 2 &&
              round_result_winner(9) == 0,
          "round result codes");
    MatchInfo h;
    h.valid = true;
    h.round_number = 11;
    check(round_history_items(h).empty(), "no history without results");
    const int codes[12] = {6, 1, 5, 3, 4, 5, 6, 1, 3, 5, 6, 9};
    for (int i = 0; i < 12; ++i) h.round_results[i] = codes[i];
    h.have_round_results = true;
    const std::vector<RoundHistoryItem> items = round_history_items(h);
    check(items.size() == kRoundHistoryMax, "history keeps the last 10 rounds");
    check(items.front().round == 3 && items.back().round == 12, "history rounds are 1-based");
    check(items.back().winner == 0 && items[items.size() - 2].winner == 2,
          "history unknown code is gray");
    h.warmup = true;
    check(round_history_items(h).empty(), "warmup has no history");
    check(round_history_letter(2) == L"T" && round_history_letter(3) == L"CT" &&
              round_history_letter(0) == L"-",
          "history letters");
    check(round_history_color(2).r == 255 && round_history_color(3).b == 255,
          "history colors");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.round_end = true;
    cfg.round_history = true;
    Snapshot snap;
    snap.in_game = true;
    snap.match.valid = true;
    snap.match.round_number = 5;
    snap.match.win_status = 3;
    snap.match.win_reason = 7;
    snap.match.have_round_end = true;
    snap.match.round_results[0] = 6;
    snap.match.round_results[1] = 1;
    snap.match.have_round_results = true;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.round_end_alpha == 1.0f && anim.history_alpha == 1.0f,
          "animator shows the round end banner and history");
    for (int i = 0; i < 120; ++i) anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.round_end_alpha == 0.0f, "round end banner hides after 5 seconds");
    check(anim.history_alpha == 1.0f, "round history stays while results exist");
    snap.match.round_number = 6;
    snap.match.win_status = 2;
    snap.match.win_reason = 1;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.round_end_alpha == 1.0f, "new round end shows the banner again");
    snap.match.freeze = true;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.round_end_alpha == 0.0f, "freeze time hides the banner");
    cfg.round_end = false;
    cfg.round_history = false;
    snap.match.freeze = false;
    EspAnimator off_anim;
    off_anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(off_anim.round_end_alpha == 0.0f && off_anim.history_alpha == 0.0f,
          "round end and history stay hidden when the flags are off");
}

// 1.34.0: ADR and HS% columns in the player table.
__declspec(noinline) void test_table_stats_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.table_stats, "1.34.0 table stats off by default");
    Config simple;
    simple.table_stats = true;
    check(!effective_config(simple).table_stats, "simple mode hides table stats");
    simple.advanced_ui = true;
    check(effective_config(simple).table_stats, "advanced mode keeps table stats");

    check(player_table_adr_text(1240, 11) == L"113", "ADR rounds to the nearest point");
    check(player_table_adr_text(0, 5) == L"0", "ADR zero damage");
    check(player_table_adr_text(-1, 5) == L"-" && player_table_adr_text(100, 0) == L"-",
          "ADR missing damage or rounds");
    check(player_table_adr_text(999999, 1) == L"999", "ADR is capped");
    check(player_table_hs_text(10, 6) == L"60%", "HS percent");
    check(player_table_hs_text(12, 7) == L"58%", "HS percent rounds");
    check(player_table_hs_text(2, 0) == L"0%", "HS percent with no headshots");
    check(player_table_hs_text(0, 0) == L"-" && player_table_hs_text(5, -1) == L"-",
          "HS percent missing kills or headshots");
    check(player_table_hs_text(1, 5) == L"100%", "HS percent is capped");

    Snapshot snap;
    snap.has_local = true;
    snap.local_has_info = true;
    snap.local_team = 2;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "YOU");
    snap.local_kills = 10;
    snap.local_deaths = 6;
    snap.local_assists = 4;
    snap.local_damage = 1240;
    snap.local_headshots = 6;
    snap.match.valid = true;
    snap.match.round_number = 11;
    snap.player_count = 1;
    PlayerEsp p{};
    p.index = 0;
    p.team = 3;
    p.health = 100;
    std::snprintf(p.name, sizeof(p.name), "Vitaliy");
    p.kills = 12;
    p.deaths = 8;
    p.assists = 3;
    p.damage = 1180;
    p.headshots = 7;
    snap.players[0] = p;
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    check(rows.size() == 2, "table rows include the local player");
    check(rows[0].local && rows[0].damage == 1240 && rows[0].headshots == 6 &&
              rows[0].rounds == 11,
          "local row carries damage, headshots and rounds");
    check(!rows[1].local && rows[1].damage == 1180 && rows[1].headshots == 7 &&
              rows[1].rounds == 11,
          "player row carries damage, headshots and rounds");
    snap.match.warmup = true;
    const std::vector<PlayerTableRow> warm = player_table_rows(snap);
    check(warm.size() == 2 && warm[0].rounds == 0, "warmup has no rounds for ADR");
}


// 1.35.0: enemy utility pill.
__declspec(noinline) void test_team_utility_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.team_utility, "1.35.0 team utility off by default");
    Config simple;
    simple.team_utility = true;
    check(!effective_config(simple).team_utility, "simple mode hides team utility");
    simple.advanced_ui = true;
    check(effective_config(simple).team_utility, "advanced mode keeps team utility");

    check(equip_world_kind(EquipKind::He) == WorldKind::HE &&
              equip_world_kind(EquipKind::Flash) == WorldKind::Flash &&
              equip_world_kind(EquipKind::Smoke) == WorldKind::Smoke &&
              equip_world_kind(EquipKind::Molotov) == WorldKind::Molotov &&
              equip_world_kind(EquipKind::Decoy) == WorldKind::Decoy &&
              equip_world_kind(EquipKind::Kit) == WorldKind::DefuseKit &&
              equip_world_kind(EquipKind::C4) == WorldKind::DroppedC4,
          "equipment kind maps to the world icon");
    check(team_utility_count_text(2) == L"x2" && team_utility_count_text(0).empty() &&
              team_utility_count_text(-1).empty(),
          "team utility count text");

    Snapshot snap;
    snap.in_game = true;
    snap.player_count = 4;
    PlayerEsp p0{};
    p0.team = 3;
    p0.health = 100;
    p0.utility = kUtilHe | kUtilFlash | kUtilSmoke | kUtilKit;
    PlayerEsp p1{};
    p1.team = 3;
    p1.health = 60;
    p1.utility = kUtilFlash | kUtilSmoke;
    PlayerEsp p2{};
    p2.team = 3;
    p2.health = 0;  // dead enemies do not count
    p2.utility = kUtilHe | kUtilMolotov | kUtilDecoy;
    PlayerEsp p3{};
    p3.team = 2;
    p3.teammate = true;
    p3.health = 100;
    p3.utility = kUtilHe | kUtilMolotov | kUtilDecoy | kUtilC4;
    snap.players[0] = p0;
    snap.players[1] = p1;
    snap.players[2] = p2;
    snap.players[3] = p3;
    const TeamUtility u = team_utility(snap);
    check(u.alive == 2 && u.he == 1 && u.flash == 2 && u.smoke == 2 && u.molotov == 0 &&
              u.decoy == 0 && u.total == 5,
          "team utility counts alive enemies only");
    check(team_utility_visible(snap), "team utility shows with an alive enemy");
    EquipKind kinds[5];
    int counts[5]{};
    const int n = team_utility_items(u, kinds, counts);
    check(n == 3 && kinds[0] == EquipKind::He && counts[0] == 1 &&
              kinds[1] == EquipKind::Flash && counts[1] == 2 &&
              kinds[2] == EquipKind::Smoke && counts[2] == 2,
          "team utility items in equipment order");
    TeamUtility none{};
    check(team_utility_items(none, kinds, counts) == 0, "no utility items when empty");
    Snapshot empty;
    check(!team_utility_visible(empty), "team utility hidden with no enemies");
    Snapshot dead = snap;
    dead.players[0].health = 0;
    dead.players[1].health = 0;
    check(!team_utility_visible(dead), "team utility hidden when all enemies are dead");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.team_utility = true;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.utility_alpha == 1.0f, "animator shows the enemy utility pill");
    anim.update(empty, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.utility_alpha == 0.0f, "animator hides the enemy utility pill with no enemies");
    cfg.team_utility = false;
    EspAnimator off_anim;
    off_anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(off_anim.utility_alpha == 0.0f, "enemy utility pill stays hidden when the flag is off");
}

// 1.35.0: round damage pill and round end banner line.
__declspec(noinline) void test_round_damage_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.round_damage, "1.35.0 round damage off by default");
    Config simple;
    simple.round_damage = true;
    check(!effective_config(simple).round_damage, "simple mode hides round damage");
    simple.advanced_ui = true;
    check(effective_config(simple).round_damage, "advanced mode keeps round damage");

    check(round_damage_value_text(145.0f) == L"145", "round damage rounds to the nearest point");
    check(round_damage_value_text(145.4f) == L"145" && round_damage_value_text(145.6f) == L"146",
          "round damage rounds up and down");
    check(round_damage_value_text(0.0f) == L"0" && round_damage_value_text(-5.0f) == L"0" &&
              round_damage_value_text(std::nanf("")) == L"0",
          "round damage clamps bad values");
    check(round_damage_value_text(99999.0f) == L"9999", "round damage is capped");
    check(round_damage_kills_text(2) == L"2K" && round_damage_kills_text(0).empty() &&
              round_damage_kills_text(-1).empty() && round_damage_kills_text(150) == L"99K",
          "round kills text");
    check(round_damage_hs_text(2, 1) == L"1 HS" && round_damage_hs_text(2, 0).empty() &&
              round_damage_hs_text(0, 1).empty() && round_damage_hs_text(2, 5) == L"2 HS",
          "round headshot text");
    check(round_damage_text(145.0f, 2, 1) == L"145 DMG \u00B7 2K \u00B7 1 HS",
          "round damage text with kills and headshots");
    check(round_damage_text(145.0f, 2, 0) == L"145 DMG \u00B7 2K", "round damage text with kills");
    check(round_damage_text(145.0f, 0, 0) == L"145 DMG", "round damage text without kills");
    check(round_damage_text(0.0f, 0, 0) == L"0 DMG", "round damage text at zero");
    check(round_damage_banner_text(145.0f, 2, 1) == L"YOU 145 DMG \u00B7 2K \u00B7 1 HS",
          "round end banner damage line");

    Snapshot snap;
    snap.in_game = true;
    check(!round_damage_visible(snap), "round damage hidden without the local player");
    snap.has_local = true;
    check(!round_damage_visible(snap), "round damage hidden without a value");
    snap.local_round_damage = 0.0f;
    check(round_damage_visible(snap), "round damage shows at zero damage");
    snap.match.freeze = true;
    check(!round_damage_visible(snap), "freeze time hides round damage");
    snap.match.freeze = false;
    snap.match.warmup = true;
    check(!round_damage_visible(snap), "warmup hides round damage");
    snap.match.warmup = false;

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.round_damage = true;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.round_damage_alpha == 1.0f, "animator shows the round damage pill");
    snap.match.freeze = true;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.round_damage_alpha == 0.0f, "animator hides the round damage pill in freeze time");
    snap.match.freeze = false;
    cfg.round_damage = false;
    EspAnimator off_anim;
    off_anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(off_anim.round_damage_alpha == 0.0f, "round damage pill stays hidden when the flag is off");
}

// 1.35.0: loss bonus in the enemy economy pill.
__declspec(noinline) void test_loss_bonus_round() {
    using namespace wraith;
    check(loss_bonus_money(-1) == -1, "loss bonus unknown counter");
    check(loss_bonus_money(0) == 1400 && loss_bonus_money(1) == 1900 && loss_bonus_money(2) == 2400 &&
              loss_bonus_money(3) == 2900 && loss_bonus_money(4) == 3400,
          "loss bonus ladder");
    check(loss_bonus_money(5) == 3400 && loss_bonus_money(99) == 3400, "loss bonus is capped");
    check(loss_bonus_text(1) == L"LOSS $1900" && loss_bonus_text(4) == L"LOSS $3400" &&
              loss_bonus_text(-1).empty(),
          "loss bonus text");

    Snapshot snap;
    snap.match.valid = true;
    snap.match.ct_losses = 3;
    snap.match.t_losses = 1;
    snap.local_team = 2;
    check(enemy_loss_counter(snap) == 3, "T player sees the CT loss counter");
    snap.local_team = 3;
    check(enemy_loss_counter(snap) == 1, "CT player sees the T loss counter");
    snap.local_team = 0;
    check(enemy_loss_counter(snap) == -1, "unknown team has no loss counter");
    snap.local_team = 2;
    snap.match.warmup = true;
    check(enemy_loss_counter(snap) == -1, "warmup has no loss counter");
    snap.match.warmup = false;
    snap.match.valid = false;
    check(enemy_loss_counter(snap) == -1, "invalid match has no loss counter");
}

// 1.36.0: persistent kill feed card.
__declspec(noinline) void test_kill_feed_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.kill_feed, "1.36.0 kill feed off by default");
    Config simple;
    simple.kill_feed = true;
    check(!effective_config(simple).kill_feed, "simple mode hides the kill feed");
    simple.advanced_ui = true;
    check(effective_config(simple).kill_feed, "advanced mode keeps the kill feed");

    check(kill_feed_name("Vitaliy", false) == L"Vitaliy", "kill feed name");
    check(kill_feed_name("Vitaliy", true) == L"YOU", "kill feed local name is YOU");
    check(kill_feed_name("", false) == L"?", "kill feed empty name is ?");
    check(kill_feed_name(nullptr, false) == L"?", "kill feed null name is ?");
    check(kill_feed_name("Very Long Player Name", false) == L"Very Long P\u2026",
          "kill feed name is cut to 12 characters");
    check(kill_feed_streak_text(1).empty() && kill_feed_streak_text(0).empty() &&
              kill_feed_streak_text(-3).empty(),
          "no streak badge under two kills");
    check(kill_feed_streak_text(2) == L"x2" && kill_feed_streak_text(3) == L"x3" &&
              kill_feed_streak_text(150) == L"x99",
          "streak badge text");
    check(kill_feed_age_text(0.0f) == L"0s" && kill_feed_age_text(-1.0f) == L"0s" &&
              kill_feed_age_text(std::nanf("")) == L"0s",
          "kill feed age clamps bad values");
    check(kill_feed_age_text(1.4f) == L"1s" && kill_feed_age_text(59.9f) == L"59s" &&
              kill_feed_age_text(60.0f) == L"1m" && kill_feed_age_text(125.0f) == L"2m",
          "kill feed age text");
    check(kill_feed_top(false, 184.0f) == 12.0f, "kill feed top without radar");
    check(kill_feed_top(true, 184.0f) == 206.0f && kill_feed_top(true, 0.0f) == 206.0f &&
              kill_feed_top(true, 220.0f) == 242.0f,
          "kill feed top under the radar");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.kill_feed = true;
    KillFeedEntry e{};
    e.killer_known = true;
    e.killer_local = true;
    check(kill_feed_killer_color(cfg, e).r == 255 && kill_feed_killer_color(cfg, e).g == 205,
          "local killer is amber");
    e.killer_local = false;
    e.killer_teammate = true;
    check(kill_feed_killer_color(cfg, e).r == cfg.team_color.r &&
              kill_feed_killer_color(cfg, e).b == cfg.team_color.b,
          "teammate killer uses the team color");
    e.killer_teammate = false;
    check(kill_feed_killer_color(cfg, e).r == cfg.enemy_color.r, "enemy killer uses the enemy color");
    e.killer_known = false;
    const Rgba muted = kill_feed_killer_color(cfg, e);
    check(muted.r < cfg.text_color.r && muted.b > muted.r, "unknown killer is muted gray");
    e.victim_local = true;
    check(kill_feed_victim_color(cfg, e).g == 205, "local victim is amber");
    e.victim_local = false;
    e.victim_teammate = true;
    check(kill_feed_victim_color(cfg, e).r == cfg.team_color.r, "teammate victim uses the team color");
    e.victim_teammate = false;
    check(kill_feed_victim_color(cfg, e).r == cfg.enemy_color.r, "enemy victim uses the enemy color");

    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    snap.local_team = 2;
    snap.local_alive = true;
    snap.match.valid = true;
    snap.match.round_number = 8;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "me");
    DeadEsp d1{};
    d1.index = 0;
    d1.death_time = 99.5f;
    d1.headshot = true;
    d1.killer_slot = 1;
    std::snprintf(d1.name, sizeof(d1.name), "s1mple");
    std::snprintf(d1.killer, sizeof(d1.killer), "Vitaliy");
    std::snprintf(d1.weapon, sizeof(d1.weapon), "AWP");
    d1.weapon_cls = WeaponClass::Sniper;
    snap.dead[snap.dead_count++] = d1;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.kill_count == 1 && anim.kill_feed_alpha == 1.0f, "animator adds the first kill");
    check(anim.kills[0].killer == L"Vitaliy" && anim.kills[0].victim == L"s1mple" &&
              anim.kills[0].weapon == L"AWP" && anim.kills[0].headshot &&
              anim.kills[0].killer_known && anim.kills[0].streak == 1 &&
              anim.kills[0].weapon_cls == WeaponClass::Sniper,
          "kill feed row keeps killer, victim, weapon and headshot");
    check(anim.kills[0].age == 0.0f, "new kill starts at age zero");
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.kill_count == 1 && anim.kills[0].age > 0.04f, "kill row ages and does not repeat");

    DeadEsp d2{};
    d2.index = 2;
    d2.death_time = 99.8f;
    d2.killer_slot = 1;
    std::snprintf(d2.name, sizeof(d2.name), "NiKo");
    std::snprintf(d2.killer, sizeof(d2.killer), "Vitaliy");
    std::snprintf(d2.weapon, sizeof(d2.weapon), "M4A1-S");
    snap.dead[snap.dead_count++] = d2;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.kill_count == 2 && anim.kills[0].victim == L"NiKo" && anim.kills[1].victim == L"s1mple",
          "newest kill is first");
    check(anim.kills[0].streak == 2 && anim.kills[1].streak == 1, "same killer gets a streak");

    DeadEsp d3{};
    d3.index = 3;
    d3.death_time = 99.9f;
    d3.killer_local = true;
    d3.killer_slot = 5;
    std::snprintf(d3.killer, sizeof(d3.killer), "me");
    std::snprintf(d3.name, sizeof(d3.name), "device");
    snap.dead[snap.dead_count++] = d3;
    snap.local_alive = false;
    snap.has_local_dead = true;
    DeadEsp ld{};
    ld.local = true;
    ld.index = 5;
    ld.death_time = 99.9f;
    ld.headshot = true;
    ld.killer_slot = 1;
    std::snprintf(ld.name, sizeof(ld.name), "me");
    std::snprintf(ld.killer, sizeof(ld.killer), "Vitaliy");
    std::snprintf(ld.weapon, sizeof(ld.weapon), "AWP");
    snap.local_dead = ld;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.kill_count == 4 && anim.kills[0].victim == L"YOU" && anim.kills[0].victim_local &&
              anim.kills[0].killer == L"Vitaliy" && anim.kills[0].headshot,
          "local death adds a kill feed row with YOU");
    check(anim.kills[1].killer == L"YOU" && anim.kills[1].killer_local &&
              anim.kills[1].killer_known,
          "local kill shows YOU as the killer");
    check(anim.kills[0].streak == 3, "local death counts the killer streak");
    bool you_died_log = false;
    for (int i = 0; i < anim.event_count; ++i) {
        if (anim.events[i].text == L"YOU DIED HS AWP") you_died_log = true;
    }
    check(you_died_log, "event log shows YOU DIED with weapon and headshot");

    DeadEsp d4{};
    d4.index = 4;
    d4.death_time = 99.95f;
    std::snprintf(d4.name, sizeof(d4.name), "ropz");
    snap.dead[snap.dead_count++] = d4;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.kill_count == 5 && anim.kills[0].killer == L"?" && !anim.kills[0].killer_known &&
              anim.kills[0].streak == 0,
          "unknown killer shows ? without a streak");
    DeadEsp d5{};
    d5.index = 6;
    d5.death_time = 99.97f;
    d5.killer_slot = 2;
    std::snprintf(d5.name, sizeof(d5.name), "sh1ro");
    std::snprintf(d5.killer, sizeof(d5.killer), "device");
    snap.dead[snap.dead_count++] = d5;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.kill_count == 5 && anim.kills[0].victim == L"sh1ro" && anim.kills[4].victim == L"NiKo",
          "kill feed keeps the five newest kills");

    snap.curtime = 120.0f;
    snap.match.round_number = 9;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.kill_count == 0 && anim.kill_feed_alpha == 0.0f, "new round clears the kill feed");

    Config off_cfg = cfg;
    off_cfg.kill_feed = false;
    EspAnimator off_anim;
    off_anim.update(snap, off_cfg, 1920.0f, 1080.0f, 0.05f);
    check(off_anim.kill_feed_alpha == 0.0f, "kill feed card stays hidden when the flag is off");
}

// 1.36.0: enemy gear value in the economy pill.
__declspec(noinline) void test_enemy_gear_round() {
    using namespace wraith;
    Snapshot snap;
    snap.local_team = 2;
    PlayerEsp e1{};
    e1.team = 3;
    e1.health = 100;
    e1.money = 4000;
    e1.equipment_value = 4200;
    snap.players[snap.player_count++] = e1;
    PlayerEsp e2{};
    e2.team = 3;
    e2.health = 80;
    e2.money = 3000;
    e2.equipment_value = 4750;
    snap.players[snap.player_count++] = e2;
    PlayerEsp dead{};
    dead.team = 3;
    dead.health = 0;
    dead.money = 9000;
    dead.equipment_value = 5000;
    snap.players[snap.player_count++] = dead;
    PlayerEsp mate{};
    mate.team = 2;
    mate.health = 100;
    mate.money = 2000;
    mate.equipment_value = 3000;
    mate.teammate = true;
    snap.players[snap.player_count++] = mate;
    const EnemyEconomy eco = enemy_economy(snap);
    check(eco.alive == 2 && eco.money == 7000, "enemy economy counts alive enemies only");
    check(eco.have_gear && eco.gear == 8950, "enemy gear sums the alive enemies");
    check(enemy_gear_text(eco.gear, eco.have_gear) == L"GEAR $8950", "enemy gear text");
    check(enemy_gear_text(0, true) == L"GEAR $0", "enemy gear text at zero");
    check(enemy_gear_text(500, false).empty(), "enemy gear text hidden without a value");

    Snapshot unknown;
    unknown.local_team = 2;
    PlayerEsp u{};
    u.team = 3;
    u.health = 100;
    u.equipment_value = -1;
    unknown.players[unknown.player_count++] = u;
    const EnemyEconomy ueco = enemy_economy(unknown);
    check(ueco.alive == 1 && !ueco.have_gear && ueco.gear == 0,
          "enemy gear stays off without equipment values");
    check(enemy_gear_text(ueco.gear, ueco.have_gear).empty(), "no gear text without values");
}

// 1.36.0: score line under the round end reason.
__declspec(noinline) void test_round_end_score_round() {
    using namespace wraith;
    MatchInfo m;
    check(!round_end_score_visible(m), "no score line without a match");
    m.valid = true;
    check(!round_end_score_visible(m), "no score line without scores");
    m.have_scores = true;
    m.score_t = 2;
    m.score_ct = 4;
    check(round_end_score_visible(m), "score line shows with scores");
    check(round_end_score_text(2, 4) == L"T 2 - 4 CT", "score line text");
    check(round_end_score_text(0, 0) == L"T 0 - 0 CT", "score line text at zero");
    check(round_end_score_text(-3, -1) == L"T 0 - 0 CT", "score line clamps bad scores");
    m.warmup = true;
    check(!round_end_score_visible(m), "warmup hides the score line");
    m.warmup = false;
    m.score_t = -1;
    check(!round_end_score_visible(m), "negative score hides the score line");
}

// 1.36.0: MVP column in the player table.
__declspec(noinline) void test_table_mvp_round() {
    using namespace wraith;
    check(player_table_mvp_text(-1) == L"-", "unknown MVPs show a dash");
    check(player_table_mvp_text(0) == L"0" && player_table_mvp_text(7) == L"7", "MVP text");
    check(player_table_mvp_text(1500) == L"999", "MVP text is capped");
    check(player_table_width(false) == 416.0f && player_table_width(true) == 580.0f &&
              player_table_width(false, true) == 466.0f &&
              player_table_width(true, true) == 630.0f,
          "player table width with the MVP, UTIL, FLASH and RANK columns");

    Snapshot snap;
    snap.has_local = true;
    snap.local_has_info = true;
    snap.local_team = 2;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "me");
    snap.local_mvps = 4;
    PlayerEsp p{};
    p.index = 0;
    p.team = 3;
    p.health = 100;
    std::snprintf(p.name, sizeof(p.name), "Vitaliy");
    p.mvps = 2;
    snap.players[snap.player_count++] = p;
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    check(rows.size() == 2, "player table has both rows");
    bool local_ok = false;
    bool enemy_ok = false;
    for (const PlayerTableRow& r : rows) {
        if (r.local && r.mvps == 4) local_ok = true;
        if (!r.local && r.mvps == 2) enemy_ok = true;
    }
    check(local_ok && enemy_ok, "player table rows carry MVPs");
}

// 1.37.0: overtime and match point pill under the round HUD.
__declspec(noinline) void test_match_point_round() {
    using namespace wraith;
    check(match_target_wins(0) == 13 && match_target_wins(1) == 16 && match_target_wins(2) == 19,
          "match target wins by overtime");
    check(match_target_wins(-2) == 13, "negative overtime uses regulation target");

    MatchInfo m;
    check(match_point_team(m) == 0 && !match_status_visible(m), "no match point without a match");
    m.valid = true;
    check(match_point_team(m) == 0, "no match point without scores");
    m.have_scores = true;
    m.score_t = 12;
    m.score_ct = 9;
    check(match_point_team(m) == 2, "T at 12 is match point");
    check(match_status_visible(m), "match point pill shows");
    check(match_status_text(m) == L"MATCH POINT", "match point text");
    m.score_t = 9;
    m.score_ct = 12;
    check(match_point_team(m) == 3, "CT at 12 is match point");
    m.score_t = 12;
    m.score_ct = 12;
    check(match_point_team(m) == 0, "12-12 is not match point");
    check(!match_status_visible(m), "12-12 hides the pill");
    m.score_t = 13;
    m.score_ct = 9;
    check(match_point_team(m) == 0, "13 wins is not match point");
    m.score_t = 11;
    m.score_ct = 12;
    check(match_point_team(m) == 3, "CT at 12 with T 11 is match point");
    m.warmup = true;
    check(match_point_team(m) == 0 && !match_status_visible(m), "warmup hides match point");
    m.warmup = false;

    m.overtime = 1;
    m.score_t = 15;
    m.score_ct = 14;
    check(match_point_team(m) == 2, "OT1 T at 15 is match point");
    check(match_overtime_text(1) == L"OT 1" && match_overtime_text(2) == L"OT 2" &&
              match_overtime_text(0).empty() && match_overtime_text(-1).empty(),
          "overtime text");
    check(match_overtime_text(50) == L"OT 20", "overtime text is capped");
    check(match_status_text(m) == L"OT 1 \u00B7 MATCH POINT", "overtime match point text");
    m.score_t = 14;
    m.score_ct = 13;
    check(match_point_team(m) == 0 && match_status_visible(m), "OT1 without match point still shows");
    check(match_status_text(m) == L"OT 1", "overtime only text");
    m.score_t = 15;
    m.score_ct = 15;
    check(match_point_team(m) == 0, "15-15 in OT1 is not match point");
    m.overtime = 2;
    m.score_t = 18;
    m.score_ct = 17;
    check(match_point_team(m) == 2, "OT2 T at 18 is match point");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.round_hud = true;
    Snapshot snap;
    snap.in_game = true;
    snap.match.valid = true;
    snap.match.have_scores = true;
    snap.match.score_t = 12;
    snap.match.score_ct = 9;
    snap.match.round_number = 22;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.match_status_alpha == 1.0f, "animator shows the match point pill");
    snap.match.score_t = 11;
    snap.match.score_ct = 10;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.match_status_alpha == 0.0f, "animator hides the pill after match point");
    snap.match.score_t = 13;
    snap.match.score_ct = 11;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.match_status_alpha == 1.0f, "animator keeps the pill for match over");
    snap.match.score_t = 12;
    snap.match.score_ct = 9;
    cfg.round_hud = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.match_status_alpha == 0.0f, "round HUD off hides the match point pill");
}

// 1.37.0: round MVP line in the round end banner.
__declspec(noinline) void test_round_mvp_round() {
    using namespace wraith;
    check(mvp_reason_text(1) == L"MOST KILLS" && mvp_reason_text(2) == L"BOMB DEFUSED" &&
              mvp_reason_text(3) == L"BOMB PLANTED",
          "MVP reason text");
    check(mvp_reason_text(0).empty() && mvp_reason_text(9).empty(), "unknown MVP reason is empty");
    check(round_end_mvp_text("s1mple", 1) == L"MVP s1mple \u00B7 MOST KILLS", "MVP line text");
    check(round_end_mvp_text("s1mple", 0) == L"MVP s1mple", "MVP line without a reason");
    check(round_end_mvp_text("", 1).empty() && round_end_mvp_text(nullptr, 1).empty(),
          "MVP line needs a name");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.round_end = true;
    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    snap.match.valid = true;
    snap.match.round_number = 5;
    snap.match.score_t = 2;
    snap.match.score_ct = 4;
    snap.match.have_scores = true;
    snap.match.win_status = 3;
    snap.match.win_reason = 7;
    snap.match.winner_team = 3;
    snap.match.end_reason = 7;
    snap.match.have_round_end = true;
    PlayerEsp p{};
    p.index = 1;
    p.team = 3;
    p.health = 100;
    std::snprintf(p.name, sizeof(p.name), "s1mple");
    p.mvps = 2;
    p.mvp_reason = 1;
    snap.players[snap.player_count++] = p;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(!anim.mvp_valid, "first MVP count does not trigger the banner");
    snap.players[0].mvps = 3;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.mvp_valid && anim.mvp_round == 5 && std::string(anim.mvp_name) == "s1mple" &&
              anim.mvp_reason == 1,
          "MVP count going up sets the round MVP");
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.mvp_valid && std::string(anim.mvp_name) == "s1mple", "MVP stays for the round");
    snap.match.round_number = 6;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(!anim.mvp_valid, "new round clears the round MVP");
    snap.players[0].mvps = 0;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(!anim.mvp_valid, "MVP count going down does not trigger the banner");

    Snapshot local;
    local.in_game = true;
    local.curtime = 100.0f;
    local.has_local = true;
    local.local_has_info = true;
    std::snprintf(local.local_name, sizeof(local.local_name), "me");
    local.local_mvps = 4;
    local.local_mvp_reason = 2;
    local.match.valid = true;
    local.match.round_number = 7;
    local.match.have_round_end = true;
    EspAnimator lanim;
    lanim.update(local, cfg, 1920.0f, 1080.0f, 0.05f);
    local.local_mvps = 5;
    lanim.update(local, cfg, 1920.0f, 1080.0f, 0.05f);
    check(lanim.mvp_valid && std::string(lanim.mvp_name) == "me" && lanim.mvp_reason == 2 &&
              lanim.mvp_round == 7,
          "local MVP count going up sets the round MVP");
}

// 1.37.0: enemy cash spent this round in the economy pill.
__declspec(noinline) void test_enemy_spent_round() {
    using namespace wraith;
    Snapshot snap;
    snap.local_team = 2;
    PlayerEsp e1{};
    e1.team = 3;
    e1.health = 100;
    e1.money = 4000;
    e1.spent = 4700;
    snap.players[snap.player_count++] = e1;
    PlayerEsp e2{};
    e2.team = 3;
    e2.health = 80;
    e2.money = 3000;
    e2.spent = 5200;
    snap.players[snap.player_count++] = e2;
    PlayerEsp dead{};
    dead.team = 3;
    dead.health = 0;
    dead.money = 9000;
    dead.spent = 9000;
    snap.players[snap.player_count++] = dead;
    PlayerEsp mate{};
    mate.team = 2;
    mate.health = 100;
    mate.money = 2000;
    mate.spent = 3000;
    mate.teammate = true;
    snap.players[snap.player_count++] = mate;
    const EnemyEconomy eco = enemy_economy(snap);
    check(eco.alive == 2 && eco.money == 7000, "enemy economy counts alive enemies only");
    check(eco.have_spent && eco.spent == 9900, "enemy spent sums the alive enemies");
    check(enemy_spent_text(eco.spent, eco.have_spent) == L"SPENT $9900", "enemy spent text");
    check(enemy_spent_text(0, true) == L"SPENT $0", "enemy spent text at zero");
    check(enemy_spent_text(500, false).empty(), "enemy spent text hidden without a value");

    Snapshot unknown;
    unknown.local_team = 2;
    PlayerEsp u{};
    u.team = 3;
    u.health = 100;
    u.spent = -1;
    unknown.players[unknown.player_count++] = u;
    const EnemyEconomy ueco = enemy_economy(unknown);
    check(ueco.alive == 1 && !ueco.have_spent && ueco.spent == 0,
          "enemy spent stays off without spent values");
    check(enemy_spent_text(ueco.spent, ueco.have_spent).empty(), "no spent text without values");
}

// 1.37.0: radar ring for an enemy aiming at you.
__declspec(noinline) void test_radar_aim_ring() {
    using namespace wraith;
    PlayerEsp p{};
    check(radar_player_ring(p) == 0, "plain player has no radar ring");
    p.aiming_at_you = true;
    check(radar_player_ring(p) == 3, "aiming player gets the aim ring");
    p.has_c4 = true;
    check(radar_player_ring(p) == 3, "aim ring beats the C4 ring");
    p.defusing = true;
    check(radar_player_ring(p) == 2, "defuse ring beats the aim ring");
    p.defusing = false;
    p.aiming_at_you = false;
    check(radar_player_ring(p) == 1, "C4 carrier keeps the C4 ring");
}

// 1.37.0: C4 dropped and picked up rows in the event log.
__declspec(noinline) void test_bomb_events_round() {
    using namespace wraith;
    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.event_log = true;
    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    snap.match.valid = true;
    snap.match.round_number = 5;
    snap.match.have_bomb_dropped = true;
    snap.match.bomb_dropped = false;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    bool dropped = false;
    for (int i = 0; i < anim.event_count; ++i) {
        if (anim.events[i].text == L"C4 DROPPED") dropped = true;
    }
    check(!dropped, "no C4 dropped row before the bomb is dropped");
    snap.match.bomb_dropped = true;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.event_count > 0 && anim.events[0].text == L"C4 DROPPED", "C4 dropped row");
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.events[0].text == L"C4 DROPPED" && anim.events[1].text == L"ROUND 5",
          "C4 dropped row does not repeat");
    snap.match.bomb_dropped = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.events[0].text == L"C4 PICKED UP" && anim.events[1].text == L"C4 DROPPED",
          "C4 picked up row");
    snap.match.bomb_dropped = true;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    snap.bomb.valid = true;
    snap.bomb.blow_time = snap.curtime + 35.0f;
    snap.match.bomb_dropped = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.events[0].text == L"C4 PLANTED A" && anim.events[1].text == L"C4 DROPPED",
          "planted bomb does not log a pickup");
    snap.match.round_number = 6;
    snap.bomb.valid = false;
    snap.match.bomb_dropped = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.events[0].text == L"ROUND 6", "new round clears the bomb dropped state");
    snap.match.bomb_dropped = true;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.events[0].text == L"C4 DROPPED", "bomb dropped works again in the new round");

    Snapshot no_off;
    no_off.in_game = true;
    no_off.curtime = 100.0f;
    no_off.match.valid = true;
    no_off.match.round_number = 5;
    no_off.match.bomb_dropped = true;
    EspAnimator no_anim;
    no_anim.update(no_off, cfg, 1920.0f, 1080.0f, 0.05f);
    bool any_dropped = false;
    for (int i = 0; i < no_anim.event_count; ++i) {
        if (no_anim.events[i].text == L"C4 DROPPED") any_dropped = true;
    }
    check(!any_dropped, "no C4 dropped row without the offset");
}

// 1.38.0: match over pill under the round HUD.
__declspec(noinline) void test_match_over_round() {
    using namespace wraith;
    MatchInfo m;
    MatchStatusPart parts[4];
    check(match_over_team(m) == 0 && !match_over_visible(m), "no match over without a match");
    m.valid = true;
    m.have_scores = true;
    m.score_t = 12;
    m.score_ct = 9;
    check(match_over_team(m) == 0 && !match_over_visible(m), "12-9 is not match over");
    m.score_t = 13;
    m.score_ct = 11;
    check(match_over_team(m) == 2 && match_over_visible(m), "13 wins is match over for T");
    check(match_status_text(m) == L"MATCH OVER \u00B7 T WIN", "match over T text");
    int n = match_status_parts(m, parts);
    check(n == 2 && parts[0].text == L"MATCH OVER" && parts[1].text == L"T WIN" &&
              parts[1].color.r == 255 && parts[1].color.g == 205 && parts[1].color.b == 74 &&
              !parts[1].pulse,
          "match over T parts");
    m.score_t = 11;
    m.score_ct = 13;
    check(match_over_team(m) == 3, "13 wins is match over for CT");
    check(match_status_text(m) == L"MATCH OVER \u00B7 CT WIN", "match over CT text");
    n = match_status_parts(m, parts);
    check(n == 2 && parts[1].color.r == 111 && parts[1].color.g == 211 && parts[1].color.b == 255,
          "match over CT part is cyan");
    m.score_t = 12;
    m.score_ct = 12;
    check(match_over_team(m) == 0 && !match_over_visible(m), "12-12 needs the game phase");
    m.have_game_phase = true;
    m.game_phase = 5;
    check(match_over_team(m) == 1 && match_over_visible(m), "game phase 5 makes 12-12 a draw");
    check(match_status_text(m) == L"MATCH OVER \u00B7 DRAW", "match over draw text");
    m.game_phase = 4;
    check(match_over_team(m) == 0 && !match_over_visible(m), "overtime phase is not match over");
    m.have_game_phase = false;

    m.overtime = 1;
    m.score_t = 15;
    m.score_ct = 15;
    check(match_over_team(m) == 1 && match_over_visible(m), "15-15 in OT1 is a draw");
    check(match_status_text(m) == L"MATCH OVER \u00B7 DRAW", "overtime draw text");
    m.score_t = 16;
    m.score_ct = 14;
    check(match_over_team(m) == 2, "16 wins in OT1 is match over for T");
    m.overtime = 2;
    m.score_t = 18;
    m.score_ct = 18;
    check(match_over_team(m) == 1, "18-18 in OT2 is a draw");
    m.score_t = 19;
    m.score_ct = 17;
    check(match_over_team(m) == 2, "19 wins in OT2 is match over for T");

    MatchInfo no_scores;
    no_scores.valid = true;
    no_scores.have_game_phase = true;
    no_scores.game_phase = 5;
    check(match_over_team(no_scores) == 0 && match_over_visible(no_scores),
          "game phase 5 without scores still shows match over");
    check(match_status_text(no_scores) == L"MATCH OVER", "match over text without scores");
    no_scores.have_scores = true;
    no_scores.score_t = 10;
    no_scores.score_ct = 8;
    check(match_over_team(no_scores) == 2, "game phase 5 picks the higher T score");
    no_scores.score_t = 8;
    no_scores.score_ct = 10;
    check(match_over_team(no_scores) == 3, "game phase 5 picks the higher CT score");
    no_scores.score_t = 9;
    no_scores.score_ct = 9;
    check(match_over_team(no_scores) == 1, "game phase 5 with equal scores is a draw");

    m.warmup = true;
    m.have_game_phase = true;
    m.game_phase = 5;
    check(match_over_team(m) == 0 && !match_over_visible(m) && match_status_parts(m, parts) == 0,
          "warmup hides match over");
    m.warmup = false;
    m.valid = false;
    check(match_over_team(m) == 0 && !match_over_visible(m), "no match hides match over");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.round_hud = true;
    Snapshot snap;
    snap.in_game = true;
    snap.match.valid = true;
    snap.match.have_scores = true;
    snap.match.score_t = 13;
    snap.match.score_ct = 11;
    snap.match.round_number = 24;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.match_status_alpha == 1.0f, "animator shows the match over pill");
    snap.match.score_t = 11;
    snap.match.score_ct = 10;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.match_status_alpha == 0.0f, "animator hides the pill without match over");
}

// 1.38.0: timeout and pause pill under the round HUD.
__declspec(noinline) void test_match_pause_round() {
    using namespace wraith;
    check(match_clock_text(45.0f) == L"0:45" && match_clock_text(0.0f) == L"0:00" &&
              match_clock_text(125.0f) == L"2:05" && match_clock_text(-3.0f) == L"0:00" &&
              match_clock_text(59.2f) == L"1:00",
          "match clock text");
    MatchInfo m;
    MatchStatusPart parts[4];
    check(match_status_parts(m, parts) == 0, "no pause without a match");
    m.valid = true;
    m.timeout_team = 2;
    m.timeout_remaining = 45.0f;
    check(match_status_visible(m), "timeout pill shows");
    check(match_status_text(m) == L"T TIMEOUT 0:45", "T timeout text");
    int n = match_status_parts(m, parts);
    check(n == 1 && parts[0].color.r == 255 && parts[0].color.g == 205 && parts[0].color.b == 74 &&
              !parts[0].pulse,
          "T timeout part is amber");
    m.timeout_team = 3;
    m.timeout_remaining = 30.0f;
    check(match_status_text(m) == L"CT TIMEOUT 0:30", "CT timeout text");
    n = match_status_parts(m, parts);
    check(n == 1 && parts[0].color.r == 111 && parts[0].color.g == 211 && parts[0].color.b == 255,
          "CT timeout part is cyan");
    m.timeout_remaining = 0.0f;
    check(match_status_text(m) == L"CT TIMEOUT", "timeout text without time");
    m.timeout_team = 0;
    m.paused = true;
    check(match_status_text(m) == L"PAUSED", "paused text");
    n = match_status_parts(m, parts);
    check(n == 1 && parts[0].color.r == 255 && parts[0].color.g == 205 && parts[0].color.b == 74,
          "paused part is amber");
    m.paused = false;
    m.tech_pause = true;
    check(match_status_text(m) == L"PAUSED", "technical pause text");
    m.tech_pause = false;

    m.have_scores = true;
    m.score_t = 13;
    m.score_ct = 11;
    m.paused = true;
    check(match_status_text(m) == L"PAUSED", "pause wins over match over");
    m.timeout_team = 2;
    m.timeout_remaining = 12.0f;
    check(match_status_text(m) == L"T TIMEOUT 0:12", "timeout wins over pause");
    m.timeout_team = 0;
    m.paused = false;
    check(match_status_text(m) == L"MATCH OVER \u00B7 T WIN", "match over after pause clears");
    m.warmup = true;
    m.paused = true;
    check(!match_status_visible(m), "warmup hides pause");
    m.warmup = false;
    m.paused = false;
    m.valid = false;
    check(!match_status_visible(m), "no match hides pause");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.round_hud = true;
    Snapshot snap;
    snap.in_game = true;
    snap.match.valid = true;
    snap.match.paused = true;
    snap.match.round_number = 12;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.match_status_alpha == 1.0f, "animator shows the pause pill");
    snap.match.paused = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.match_status_alpha == 0.0f, "animator hides the pause pill");
}

// 1.38.0: HURT and TAGGED status chips.
__declspec(noinline) void test_hurt_tagged_round() {
    using namespace wraith;
    PlayerEsp p{};
    p.health = 100;
    p.armor = 100;
    ChipDef chips[32];
    check(player_chips(p, true, chips) == 0, "no hurt or tagged chip by default");
    p.hurt = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"HURT" &&
              chips[0].slot == 15 && chips[0].icon == 16,
          "hurt chip has the drop icon");
    check(chips[0].color.r == 255 && chips[0].color.g == 107 && chips[0].color.b == 94,
          "hurt chip is red");
    p.hurt = false;
    p.tagged = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"TAGGED" &&
              chips[0].slot == 16 && chips[0].icon == 17,
          "tagged chip has the weight icon");
    check(chips[0].color.r == 255 && chips[0].color.g == 196 && chips[0].color.b == 110,
          "tagged chip is amber");
    p.walking = true;
    p.health = 20;
    p.hurt = true;
    check(player_chips(p, true, chips) == 4 && chips[0].label == L"WALK" &&
              chips[1].label == L"TAGGED" && chips[2].label == L"LOW" &&
              chips[3].label == L"HURT",
          "tagged comes after walk and hurt comes after low");
    check(player_chips(p, false, chips) == 0, "status flags off hides hurt and tagged");

    PlayerEsp all{};
    all.flashed = true;
    all.scoped = true;
    all.defusing = true;
    all.reloading = true;
    all.has_c4 = true;
    all.has_kit = true;
    all.aiming_at_you = true;
    all.pin_pulled = true;
    all.walking = true;
    all.tagged = true;
    all.health = 20;
    all.hurt = true;
    all.behind_smoke = true;
    all.refire_remaining = 1.0f;
    all.armor = 0;
    std::snprintf(all.place, sizeof(all.place), "A");
    all.airborne = true;
    all.resume_zoom = true;
    all.boost_remaining = 3.2f;
    all.grabbing_hostage = true;
    all.burning = true;
    all.gun_game_immunity = true;
    all.dominated = true;
    all.dominating_me = true;
    all.ducking = true;
    all.buying = true;
    all.bomb_zone = 1;
    const int n = player_chips(all, true, chips, true, true);
    bool seen[32] = {};
    for (int i = 0; i < n; ++i) {
        if (chips[i].slot >= 0 && chips[i].slot < 32) seen[chips[i].slot] = true;
    }
    bool all_slots = n == 27;
    for (int i = 0; i < 27; ++i) all_slots = all_slots && seen[i];
    check(all_slots, "all 27 chips fit in the chip array");

    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    snap.view.m[0] = snap.view.m[5] = 1.0f / 1500.0f;
    snap.view.m[10] = snap.view.m[15] = 1.0f;
    PlayerEsp hurt{};
    hurt.index = 0;
    hurt.health = 100;
    hurt.armor = 100;
    hurt.hurt = true;
    hurt.tagged = true;
    hurt.origin = Vec3{0.0f, -750.0f, 0.0f};
    hurt.head = Vec3{0.0f, 300.0f, 0.0f};
    snap.players[snap.player_count++] = hurt;
    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.status_flags = true;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].active && anim.players[0].chip_alpha[15] == 1.0f &&
              anim.players[0].chip_alpha[16] == 1.0f,
          "hurt and tagged chips turn on in the animator");
    snap.players[0].hurt = false;
    snap.players[0].tagged = false;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].chip_alpha[15] == 0.0f && anim.players[0].chip_alpha[16] == 0.0f,
          "hurt and tagged chips turn off");
}

// 1.38.0: killer distance and health in the local death info.
__declspec(noinline) void test_death_info_round() {
    using namespace wraith;
    check(death_event_text("YOU", true, "AWP", 24.0f, 41) == L"YOU DIED HS AWP \u00B7 24m \u00B7 41hp",
          "local death info with distance and health");
    check(death_event_text("YOU", false, "AK-47", 12.6f, -1) == L"YOU DIED AK-47 \u00B7 13m",
          "local death info with distance only");
    check(death_event_text("YOU", false, "AK-47", -1.0f, 100) == L"YOU DIED AK-47 \u00B7 100hp",
          "local death info with health only");
    check(death_event_text("YOU", false, "AK-47", std::numeric_limits<float>::quiet_NaN(), 50) ==
              L"YOU DIED AK-47 \u00B7 50hp",
          "local death info skips a bad distance");
    check(death_event_text("YOU", false, "AK-47", 0.0f, 0) == L"YOU DIED AK-47 \u00B7 0m",
          "local death info with zero distance");
    check(death_event_text("s1mple", true, "AWP") == L"s1mple DIED HS AWP",
          "other deaths have no distance or health");
    check(death_event_text("YOU", false) == L"YOU DIED", "local death info without a weapon");

    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.event_log = true;
    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    snap.local_alive = true;
    snap.match.valid = true;
    snap.match.round_number = 8;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    snap.local_alive = false;
    snap.has_local_dead = true;
    DeadEsp d{};
    d.local = true;
    d.index = 5;
    d.death_time = snap.curtime - 0.3f;
    d.headshot = true;
    std::snprintf(d.name, sizeof(d.name), "YOU");
    std::snprintf(d.killer, sizeof(d.killer), "Vitaliy");
    d.killer_slot = 0;
    std::snprintf(d.weapon, sizeof(d.weapon), "AWP");
    d.weapon_cls = WeaponClass::Sniper;
    d.killer_distance = 24.0f;
    d.killer_health = 41;
    snap.local_dead = d;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.event_count > 0 &&
              anim.events[0].text == L"YOU DIED HS AWP \u00B7 24m \u00B7 41hp",
          "event log row shows the killer distance and health");
}

// 1.38.0: overlay FPS in the header.
__declspec(noinline) void test_fps_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.show_fps, "show_fps is off by default");
    Config simple;
    simple.show_fps = true;
    check(!effective_config(simple).show_fps, "simple mode hides the FPS");
    simple.advanced_ui = true;
    check(effective_config(simple).show_fps, "advanced mode keeps the FPS");
    check(fps_header_text(60.0f) == L"60 fps" && fps_header_text(59.6f) == L"60 fps" &&
              fps_header_text(144.0f) == L"144 fps",
          "fps header text");
    check(fps_header_text(0.0f).empty() && fps_header_text(0.4f).empty() &&
              fps_header_text(std::numeric_limits<float>::quiet_NaN()).empty() &&
              fps_header_text(-5.0f).empty(),
          "fps header text hides bad values");
    check(fps_header_text(5000.0f) == L"999 fps", "fps header text is capped");
    check(header_status_with_fps(L"in match", 60.0f, true) == L"in match \u00B7 60 fps",
          "fps joins the header status");
    check(header_status_with_fps(L"in match", 60.0f, false) == L"in match",
          "fps off keeps the header status");
    check(header_status_with_fps(L"", 60.0f, true) == L"60 fps", "fps alone in the header");
    check(header_status_with_fps(L"", 0.0f, true).empty(), "no fps text without a value");
}

// 1.38.0: round number during the round end period.
__declspec(noinline) void test_round_number_fix() {
    using namespace wraith;
    check(match_round_number(0, false, false) == 1, "round 1 before any round is done");
    check(match_round_number(5, false, false) == 6, "next round while a round is running");
    check(match_round_number(5, false, true) == 5, "round end keeps the round that just ended");
    check(match_round_number(0, false, true) == 1, "round end with no rounds done shows round 1");
    check(match_round_number(13, false, true) == 13, "match end keeps the last round number");
    check(match_round_number(5, true, false) == 0 && match_round_number(5, true, true) == 0,
          "warmup has no round number");
}

// 1.39.0: rank column in the player table.
__declspec(noinline) void test_table_rank_round() {
    using namespace wraith;
    Config defaults;
    check(!defaults.table_rank, "table_rank is off by default");
    Config simple;
    simple.table_rank = true;
    check(!effective_config(simple).table_rank, "simple mode hides the rank column");
    simple.advanced_ui = true;
    check(effective_config(simple).table_rank, "advanced mode keeps the rank column");
    check(player_table_rank_text(11, 18500) == L"18500", "Premier rank shows the rating");
    check(player_table_rank_text(11, 0) == L"-" && player_table_rank_text(11, 100001) == L"-",
          "Premier rank hides bad values");
    check(player_table_rank_text(12, 12) == L"12" && player_table_rank_text(12, 1) == L"1" &&
              player_table_rank_text(12, 18) == L"18",
          "Competitive rank shows the rank number");
    check(player_table_rank_text(12, 0) == L"-" && player_table_rank_text(12, 19) == L"-",
          "Competitive rank hides bad values");
    check(player_table_rank_text(0, 18500) == L"-" && player_table_rank_text(7, 5) == L"-",
          "other rank types show a dash");
    check(player_table_rank_color(11).r == 255 && player_table_rank_color(11).g == 205,
          "Premier rank color");
    check(player_table_rank_color(12).b == 255, "Competitive rank color");
    check(player_table_rank_color(0).r == 170, "unknown rank color is muted");

    Snapshot snap;
    snap.has_local = true;
    snap.local_has_info = true;
    snap.local_team = 2;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "me");
    snap.local_rank_type = 11;
    snap.local_ranking = 18500;
    PlayerEsp p{};
    p.index = 0;
    p.team = 3;
    p.health = 100;
    std::snprintf(p.name, sizeof(p.name), "enemy");
    p.rank_type = 12;
    p.ranking = 12;
    snap.players[snap.player_count++] = p;
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    check(rows.size() == 2, "rank rows");
    bool saw_local = false;
    bool saw_enemy = false;
    for (const PlayerTableRow& r : rows) {
        if (r.local) {
            saw_local = r.rank_type == 11 && r.ranking == 18500;
        } else {
            saw_enemy = r.rank_type == 12 && r.ranking == 12;
        }
    }
    check(saw_local && saw_enemy, "rank values reach the table rows");
}

// 1.39.0: UTIL and FLASH columns in the player table.
__declspec(noinline) void test_table_utility_round() {
    using namespace wraith;
    check(player_table_util_text(-1) == L"-", "unknown utility shows a dash");
    check(player_table_util_text(0) == L"0" && player_table_util_text(320) == L"320",
          "utility text");
    check(player_table_util_text(20000) == L"9999", "utility text is capped");
    check(player_table_flash_text(-1) == L"-", "unknown flashes show a dash");
    check(player_table_flash_text(0) == L"0" && player_table_flash_text(4) == L"4",
          "flash text");
    check(player_table_flash_text(5000) == L"999", "flash text is capped");

    Snapshot snap;
    snap.has_local = true;
    snap.local_has_info = true;
    snap.local_team = 2;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "me");
    snap.local_utility_damage = 260;
    snap.local_enemies_flashed = 3;
    PlayerEsp p{};
    p.index = 0;
    p.team = 3;
    p.health = 100;
    std::snprintf(p.name, sizeof(p.name), "enemy");
    p.utility_damage = 320;
    p.enemies_flashed = 4;
    snap.players[snap.player_count++] = p;
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    check(rows.size() == 2, "utility rows");
    bool saw_local = false;
    bool saw_enemy = false;
    for (const PlayerTableRow& r : rows) {
        if (r.local) {
            saw_local = r.utility_damage == 260 && r.enemies_flashed == 3;
        } else {
            saw_enemy = r.utility_damage == 320 && r.enemies_flashed == 4;
        }
    }
    check(saw_local && saw_enemy, "utility values reach the table rows");
}

// 1.39.0: half scores in the round history strip.
__declspec(noinline) void test_half_score_round() {
    using namespace wraith;
    MatchInfo m;
    check(round_half_score_text(m).empty(), "no half score without a match");
    m.valid = true;
    m.round_number = 11;
    m.have_round_results = true;
    const int first[10] = {6, 1, 5, 3, 4, 5, 6, 1, 3, 5};
    for (int i = 0; i < 10; ++i) m.round_results[i] = first[i];
    check(round_half_score_text(m).empty(), "no half score before 12 rounds");
    m.round_results[10] = 6;
    m.round_results[11] = 5;
    m.round_number = 12;
    check(round_half_score_text(m) == L"H1 7-5", "first half score after 12 rounds");
    const HalfScore h1 = round_half_score(m, 1, 12);
    check(h1.t == 7 && h1.ct == 5 && h1.played == 12, "first half counts");
    m.round_number = 16;
    m.round_results[12] = 5;
    m.round_results[13] = 6;
    m.round_results[14] = 1;
    check(round_half_score_text(m) == L"H1 7-5", "second half score waits for 24 rounds");
    m.round_number = 25;
    for (int i = 15; i < 24; ++i) m.round_results[i] = (i % 2 == 0) ? 5 : 1;
    check(round_half_score_text(m) == L"H1 7-5 \u00B7 H2 6-6",
          "both half scores after 24 rounds");
    m.warmup = true;
    check(round_half_score_text(m).empty(), "warmup has no half score");
    m.warmup = false;
    m.have_round_results = false;
    check(round_half_score_text(m).empty(), "no half score without results");
}

// 1.39.0: round result codes 2 and 7.
__declspec(noinline) void test_round_result_fix() {
    using namespace wraith;
    check(round_result_winner(2) == 3, "hostage rescue is a CT round win");
    check(round_result_winner(7) == 2, "time ran out with hostages is a T round win");
    MatchInfo m;
    m.valid = true;
    m.round_number = 13;
    m.have_round_results = true;
    m.round_results[0] = 2;
    m.round_results[1] = 7;
    const std::vector<RoundHistoryItem> items = round_history_items(m);
    check(items.size() == 2 && items[0].winner == 3 && items[1].winner == 2,
          "history shows rescue and time wins");
}


// 1.40.0: CUtlString name read with pointer and fallback.
__declspec(noinline) void test_name_read_round() {
    using namespace wraith;
    const uintptr_t ctrl = 0x1000;
    const uintptr_t str = 0x2000;
    std::vector<uint8_t> mem(0x3000, 0);
    auto write_u64 = [&](uintptr_t addr, uint64_t v) {
        std::memcpy(mem.data() + addr, &v, sizeof(v));
    };
    auto write_str = [&](uintptr_t addr, const char* s) {
        std::memcpy(mem.data() + addr, s, std::strlen(s) + 1);
    };
    auto reader = [&](uintptr_t addr, void* buf, size_t n) {
        if (addr + n > mem.size()) return false;
        std::memcpy(buf, mem.data() + addr, n);
        return true;
    };
    write_u64(ctrl, str);
    write_str(str, "Vitaliy");
    char out[33]{};
    check(read_utf8_at(reader, ctrl, out, 32) && std::string(out) == "Vitaliy",
          "CUtlString name reads the pointer then the text");
    write_u64(ctrl, 0);
    check(!read_utf8_at(reader, ctrl, out, 32), "null CUtlString pointer reads nothing");
    write_u64(ctrl, str);
    mem[str] = '\0';
    check(!read_utf8_at(reader, ctrl, out, 32), "empty CUtlString reads nothing");
    write_str(str, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
    check(read_utf8_at(reader, ctrl, out, 32) &&
              std::string(out) == "ABCDEFGHIJKLMNOPQRSTUVWXYZ01234",
          "long CUtlString is cut to 31 chars");
    write_str(str, "s1mple");
    auto picky = [&](uintptr_t addr, void* buf, size_t n) {
        if (addr == str && n > 8) return false;
        if (addr + n > mem.size()) return false;
        std::memcpy(buf, mem.data() + addr, n);
        return true;
    };
    check(read_utf8_at(picky, ctrl, out, 32) && std::string(out) == "s1mple",
          "CUtlString falls back to a smaller read");
}

// 1.40.0: clan tag prefix in the player table.
__declspec(noinline) void test_clan_tag_round() {
    using namespace wraith;
    check(player_table_clan_text("").empty(), "empty clan tag shows nothing");
    check(player_table_clan_text(nullptr).empty(), "null clan tag shows nothing");
    check(player_table_clan_text("EZ") == L"[EZ] ", "clan tag prefix");
    check(player_table_clan_text("ABCDEFGHIJKLMNOP") == L"[ABCDEFGH] ",
          "clan tag is cut to 8 chars");
    Snapshot snap;
    snap.in_game = true;
    snap.has_local = true;
    snap.local_has_info = true;
    snap.local_team = 2;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "YOU");
    std::snprintf(snap.local_clan_tag, sizeof(snap.local_clan_tag), "HOME");
    snap.player_count = 1;
    std::snprintf(snap.players[0].name, sizeof(snap.players[0].name), "Vitaliy");
    std::snprintf(snap.players[0].clan_tag, sizeof(snap.players[0].clan_tag), "NAVI");
    snap.players[0].team = 3;
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    bool local_ok = false;
    bool player_ok = false;
    for (const PlayerTableRow& r : rows) {
        if (r.local && std::string(r.clan_tag) == "HOME") local_ok = true;
        if (!r.local && std::string(r.clan_tag) == "NAVI") player_ok = true;
    }
    check(local_ok && player_ok, "player table rows copy the clan tag");
}

// 1.40.0: match summary card helpers.
__declspec(noinline) void test_match_summary_round() {
    using namespace wraith;
    MatchInfo m;
    check(match_summary_winner_text(m).empty(), "no summary winner without a match");
    m.valid = true;
    m.have_scores = true;
    m.score_t = 13;
    m.score_ct = 11;
    check(match_summary_winner_text(m) == L"T WIN", "summary shows the T win");
    check(match_summary_accent(m).r == 255 && match_summary_accent(m).g == 170,
          "T win accent is amber");
    m.score_t = 11;
    m.score_ct = 13;
    check(match_summary_winner_text(m) == L"CT WIN", "summary shows the CT win");
    check(match_summary_accent(m).b == 255 && match_summary_accent(m).r == 111,
          "CT win accent is cyan");
    m.overtime = 1;
    m.score_t = 15;
    m.score_ct = 15;
    check(match_summary_winner_text(m) == L"DRAW", "summary shows a draw");
    check(match_summary_accent(m).r == 200, "draw accent is muted");

    std::vector<PlayerTableRow> rows(3);
    rows[0].kills = 10;
    rows[0].deaths = 8;
    rows[0].assists = 2;
    rows[1].kills = 24;
    rows[1].deaths = 15;
    rows[1].assists = 4;
    rows[2].kills = 24;
    rows[2].deaths = 12;
    rows[2].assists = 1;
    check(match_summary_top_index(rows) == 2, "top fragger picks most kills then fewer deaths");
    rows[1].kills = -1;
    check(match_summary_top_index(rows) == 2, "top fragger skips missing kills");
    std::vector<PlayerTableRow> none(2);
    check(match_summary_top_index(none) == -1, "no top fragger without kills");

    PlayerTableRow top;
    std::snprintf(top.name, sizeof(top.name), "Vitaliy");
    top.kills = 24;
    top.deaths = 15;
    top.assists = 4;
    top.damage = 2900;
    top.rounds = 24;
    check(match_summary_name(top.name) == L"Vitaliy", "summary name");
    check(match_summary_name("ABCDEFGHIJKLMNOPQRST") == L"ABCDEFGHIJKLM\u2026",
          "summary name is cut to 14 chars");
    check(match_summary_top_text(top) == L"24/15/4 \u00B7 121 ADR", "top fragger text");
    top.damage = -1;
    check(match_summary_top_text(top) == L"24/15/4", "top fragger text without damage");
    top.kills = -1;
    check(match_summary_top_text(top).empty(), "top fragger text without kills");

    Snapshot snap;
    snap.has_local = true;
    snap.local_kills = 18;
    snap.local_deaths = 12;
    snap.local_assists = 5;
    snap.local_damage = 2712;
    snap.local_headshots = 11;
    snap.local_mvps = 3;
    check(match_summary_local_text(snap, 24) ==
              L"18/12/5 \u00B7 113 ADR \u00B7 61% HS \u00B7 3 MVP",
          "local summary text");
    snap.local_mvps = -1;
    snap.local_damage = -1;
    check(match_summary_local_text(snap, 24) == L"18/12/5 \u00B7 61% HS",
          "local summary text without ADR and MVP");
    snap.has_local = false;
    check(match_summary_local_text(snap, 24).empty(), "no local summary text without local");

    MatchInfo h;
    h.valid = true;
    h.round_number = 24;
    h.have_round_results = true;
    h.have_half_scores = true;
    h.first_half_t = 7;
    h.first_half_ct = 5;
    h.second_half_t = 6;
    h.second_half_ct = 6;
    check(match_summary_halves_text(h) == L"H1 7-5 \u00B7 H2 6-6", "summary halves");
    h.overtime = 1;
    h.overtime_t = 2;
    h.overtime_ct = 1;
    check(match_summary_halves_text(h) == L"H1 7-5 \u00B7 H2 6-6 \u00B7 OT 2-1",
          "summary halves with overtime");

    Config cfg;
    check(!cfg.match_summary, "match summary is off by default");
    Config simple = effective_config(cfg);
    check(!simple.match_summary, "simple mode hides the match summary");
    cfg.advanced_ui = true;
    cfg.match_summary = true;
    Config adv = effective_config(cfg);
    check(adv.match_summary, "advanced mode keeps the match summary");

    Snapshot asnap;
    asnap.in_game = true;
    asnap.match = m;
    asnap.match.score_t = 13;
    asnap.match.score_ct = 11;
    asnap.match.overtime = 0;
    Config acfg;
    acfg.enabled = true;
    acfg.match_summary = true;
    EspAnimator anim;
    for (int i = 0; i < 20; ++i) anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.summary_alpha > 0.9f, "match summary fades in at match over");
    acfg.match_summary = false;
    for (int i = 0; i < 20; ++i) anim.update(asnap, acfg, 1920.0f, 1080.0f, 0.05f);
    check(anim.summary_alpha < 0.1f, "match summary fades out when off");
}

// 1.40.0: timeouts left in the timeout pill.
__declspec(noinline) void test_timeout_left_round() {
    using namespace wraith;
    MatchInfo m;
    m.valid = true;
    m.timeout_team = 2;
    m.timeout_remaining = 45.0f;
    check(match_status_text(m) == L"T TIMEOUT 0:45", "timeout pill without the left count");
    m.have_timeouts_t = true;
    m.timeouts_t = 3;
    check(match_status_text(m) == L"T TIMEOUT 0:45 \u00B7 3 left",
          "timeout pill shows timeouts left");
    m.timeouts_t = 99;
    check(match_status_text(m) == L"T TIMEOUT 0:45 \u00B7 20 left", "timeouts left is clamped");
    m.timeout_team = 3;
    m.have_timeouts_ct = true;
    m.timeouts_ct = 0;
    check(match_status_text(m) == L"CT TIMEOUT 0:45 \u00B7 0 left",
          "CT timeout pill shows zero left");
    m.timeout_remaining = 0.0f;
    check(match_status_text(m) == L"CT TIMEOUT \u00B7 0 left",
          "timeout pill without remaining time");
}

// 1.40.0: half scores from the game team fields.
__declspec(noinline) void test_half_score_game_round() {
    using namespace wraith;
    MatchInfo m;
    m.valid = true;
    m.round_number = 24;
    m.have_round_results = true;
    for (int i = 0; i < 24; ++i) m.round_results[i] = (i % 2 == 0) ? 5 : 1;
    check(round_half_score_text(m) == L"H1 6-6 \u00B7 H2 6-6", "half score counts results");
    m.have_half_scores = true;
    m.first_half_t = 7;
    m.first_half_ct = 5;
    m.second_half_t = 6;
    m.second_half_ct = 6;
    check(round_half_score_text(m) == L"H1 7-5 \u00B7 H2 6-6",
          "game half scores win over counting");
    m.first_half_t = 0;
    m.first_half_ct = 0;
    check(round_half_score_text(m) == L"H1 6-6 \u00B7 H2 6-6",
          "zero game half scores fall back to counting");
    m.have_round_results = false;
    m.first_half_t = 7;
    m.first_half_ct = 5;
    m.round_number = 25;
    check(round_half_score_text(m) == L"H1 7-5 \u00B7 H2 6-6",
          "game half scores show without round results");
    m.round_number = 13;
    check(round_half_score_text(m) == L"H1 7-5", "only the first half after the half");
    m.have_half_scores = false;
    check(round_half_score_text(m).empty(), "no half score without results or game values");
}


// 1.41.0: full-map radar geometry.
__declspec(noinline) void test_minimap_round() {
    using namespace wraith;
    check(minimap_bounds_valid(-1500.0f, -3000.0f, 3000.0f, 1000.0f), "minimap bounds valid");
    check(!minimap_bounds_valid(100.0f, 0.0f, -100.0f, 100.0f), "inverted minimap bounds invalid");
    check(!minimap_bounds_valid(0.0f, 0.0f, 50.0f, 50.0f), "tiny minimap bounds invalid");
    check(!minimap_bounds_valid(0.0f, 0.0f, 30000.0f, 100.0f), "huge minimap bounds invalid");
    check(!minimap_bounds_valid(std::numeric_limits<float>::quiet_NaN(), 0.0f, 1000.0f, 1000.0f),
          "NaN minimap bounds invalid");
    MatchInfo m;
    check(!minimap_bounds(m).valid, "no minimap bounds without the game values");
    m.have_minimap = true;
    m.minimap_min_x = -2000.0f;
    m.minimap_min_y = -2000.0f;
    m.minimap_max_x = 2000.0f;
    m.minimap_max_y = 2000.0f;
    const MinimapBounds b = minimap_bounds(m);
    check(b.valid && b.min_x == -2000.0f && b.max_y == 2000.0f, "minimap bounds from the match");
    const EspRect panel{100.0f, 12.0f, 184.0f, 184.0f};
    const EspRect map = radar_map_rect(panel, b, 8.0f);
    check(std::fabs(map.x - 108.0f) < 0.01f && std::fabs(map.y - 20.0f) < 0.01f &&
              std::fabs(map.w - 168.0f) < 0.01f && std::fabs(map.h - 168.0f) < 0.01f,
          "square map fills the radar panel");
    MinimapBounds wide = b;
    wide.max_y = 0.0f;
    const EspRect wmap = radar_map_rect(panel, wide, 8.0f);
    check(std::fabs(wmap.w - 168.0f) < 0.01f && std::fabs(wmap.h - 84.0f) < 0.01f &&
              std::fabs(wmap.y - 62.0f) < 0.01f,
          "wide map keeps its aspect ratio");
    const RadarPoint center = radar_map_point(map, b, Vec3{0.0f, 0.0f, 0.0f});
    check(center.show && !center.clamped && std::fabs(center.x - 192.0f) < 0.01f &&
              std::fabs(center.y - 104.0f) < 0.01f,
          "map center maps to the map rect center");
    const RadarPoint north = radar_map_point(map, b, Vec3{0.0f, 2000.0f, 0.0f});
    check(north.show && std::fabs(north.y - 20.0f) < 0.01f, "north is up on the full map");
    const RadarPoint east = radar_map_point(map, b, Vec3{2000.0f, 0.0f, 0.0f});
    check(east.show && std::fabs(east.x - 276.0f) < 0.01f, "east is right on the full map");
    const RadarPoint outside = radar_map_point(map, b, Vec3{9000.0f, 0.0f, 0.0f});
    check(outside.show && outside.clamped && std::fabs(outside.x - 276.0f) < 0.01f,
          "far points clamp to the map edge");
    check(std::fabs(radar_map_scale(map, b) - 168.0f / 4000.0f) < 0.0001f, "map scale");
    RadarView view;
    view.panel = panel;
    view.map = map;
    view.map_mode = true;
    view.bounds = b;
    const RadarPoint vp = radar_view_point(view, Vec3{0.0f, 0.0f, 0.0f});
    check(vp.show && std::fabs(vp.x - 192.0f) < 0.01f, "radar view uses the map in map mode");
    Config cfg;
    check(!cfg.radar_map, "full-map radar is off by default");
    Config simple = effective_config(cfg);
    check(!simple.radar_map, "simple mode hides the full-map radar");
    cfg.advanced_ui = true;
    cfg.radar_map = true;
    Config adv = effective_config(cfg);
    check(adv.radar_map, "advanced mode keeps the full-map radar");
}

// 1.41.0: rescope, boost and hostage chips.
__declspec(noinline) void test_state_chips_round() {
    using namespace wraith;
    check(boost_chip_label(3.2f) == L"BOOST 3.2s", "boost chip label with seconds");
    check(boost_chip_label(0.0f) == L"BOOST", "boost chip label without seconds");
    PlayerEsp p;
    p.resume_zoom = true;
    ChipDef chips[32];
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"RESCOPE" &&
              chips[0].slot == 17 && chips[0].icon == 18,
          "rescope chip has the scope arrow icon");
    check(chips[0].color.r == 140 && chips[0].color.g == 220 && chips[0].color.b == 255,
          "rescope chip color");
    p = PlayerEsp{};
    p.boost_remaining = 3.2f;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"BOOST 3.2s" &&
              chips[0].slot == 18 && chips[0].icon == 19,
          "boost chip shows the seconds left");
    check(chips[0].color.r == 120 && chips[0].color.g == 230 && chips[0].color.b == 140,
          "boost chip color");
    p = PlayerEsp{};
    p.grabbing_hostage = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"HOSTAGE" &&
              chips[0].slot == 19 && chips[0].icon == 20,
          "hostage chip has the person icon");
    p = PlayerEsp{};
    p.scoped = true;
    p.resume_zoom = true;
    check(player_chips(p, true, chips) == 2 && chips[0].label == L"SCOPED" &&
              chips[1].label == L"RESCOPE",
          "rescope chip sits after the scoped chip");
    p = PlayerEsp{};
    p.hurt = true;
    p.boost_remaining = 1.5f;
    check(player_chips(p, true, chips) == 2 && chips[0].label == L"HURT" &&
              chips[1].label == L"BOOST 1.5s",
          "boost chip sits after the hurt chip");
    p = PlayerEsp{};
    p.planting = true;
    p.grabbing_hostage = true;
    check(player_chips(p, true, chips) == 2 && chips[0].label == L"PLANTING" &&
              chips[1].label == L"HOSTAGE",
          "hostage chip sits after the planting chip");
    p = PlayerEsp{};
    p.resume_zoom = true;
    p.boost_remaining = 3.2f;
    p.grabbing_hostage = true;
    check(player_chips(p, false, chips) == 0, "status flags off hides the new chips");
}

// 1.41.0: predicted rating delta in the match summary card.
__declspec(noinline) void test_pred_rating_round() {
    using namespace wraith;
    Snapshot snap;
    MatchInfo m;
    m.valid = true;
    m.have_scores = true;
    m.score_t = 13;
    m.score_ct = 11;
    check(match_summary_rating_text(snap, m).empty(), "no rating text without the game values");
    snap.have_pred_rating = true;
    snap.pred_win = 24;
    snap.pred_loss = -18;
    snap.pred_tie = 0;
    snap.local_team = 2;
    check(match_summary_rating_text(snap, m) == L"+24", "rating text for a win");
    check(match_summary_rating_delta(snap, m) == 24, "rating delta for a win");
    snap.local_team = 3;
    check(match_summary_rating_text(snap, m) == L"-18", "rating text for a loss");
    check(match_summary_rating_delta(snap, m) == -18, "rating delta for a loss");
    m.overtime = 1;
    m.score_t = 15;
    m.score_ct = 15;
    check(match_summary_rating_text(snap, m) == L"0", "rating text for a draw");
    m.overtime = 0;
    m.score_t = 12;
    m.score_ct = 11;
    check(match_summary_rating_text(snap, m).empty(), "no rating text before match over");
    m.score_t = 13;
    snap.local_team = 0;
    check(match_summary_rating_text(snap, m).empty(), "no rating text without a local team");
    snap.local_team = 2;
    snap.pred_win = 0;
    check(match_summary_rating_text(snap, m) == L"0", "zero rating delta shows 0");
}

// 1.42.0: burning, immune and domination chips.
__declspec(noinline) void test_burning_immune_chips_round() {
    using namespace wraith;
    PlayerEsp p;
    p.burning = true;
    ChipDef chips[32];
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"BURNING" &&
              chips[0].slot == 20 && chips[0].icon == 21,
          "burning chip has the flame icon");
    check(chips[0].color.r == 255 && chips[0].color.g == 120 && chips[0].color.b == 60,
          "burning chip is orange red");
    p = PlayerEsp{};
    p.gun_game_immunity = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"IMMUNE" &&
              chips[0].slot == 21 && chips[0].icon == 22,
          "immune chip has the shield check icon");
    p = PlayerEsp{};
    p.dominated = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"DOM" &&
              chips[0].slot == 22 && chips[0].icon == 23,
          "dom chip has the star icon");
    p = PlayerEsp{};
    p.dominating_me = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"DOM'D" &&
              chips[0].slot == 23 && chips[0].icon == 24,
          "dom'd chip has the skull icon");
    p = PlayerEsp{};
    p.hurt = true;
    p.burning = true;
    p.boost_remaining = 3.2f;
    p.gun_game_immunity = true;
    check(player_chips(p, true, chips) == 4 && chips[0].label == L"HURT" &&
              chips[1].label == L"BURNING" && chips[2].label == L"BOOST 3.2s" &&
              chips[3].label == L"IMMUNE",
          "burning sits after hurt and immune sits after boost");
    p = PlayerEsp{};
    p.airborne = true;
    p.dominated = true;
    p.dominating_me = true;
    check(player_chips(p, true, chips) == 3 && chips[0].label == L"AIR" &&
              chips[1].label == L"DOM" && chips[2].label == L"DOM'D",
          "dom chips sit after air");
    p = PlayerEsp{};
    p.burning = true;
    p.gun_game_immunity = true;
    p.dominated = true;
    p.dominating_me = true;
    check(player_chips(p, false, chips) == 0, "status flags off hides the 1.42.0 chips");
}

// 1.42.0: bot tag in the player table.
__declspec(noinline) void test_bot_domination_round() {
    using namespace wraith;
    Snapshot snap;
    snap.has_local = true;
    snap.local_has_info = true;
    std::snprintf(snap.local_name, sizeof(snap.local_name), "YOU");
    snap.local_team = 2;
    PlayerEsp bot{};
    bot.index = 1;
    bot.team = 3;
    bot.health = 100;
    std::snprintf(bot.name, sizeof(bot.name), "Carter");
    bot.is_bot = true;
    bot.kills = 3;
    bot.deaths = 2;
    bot.assists = 1;
    snap.players[snap.player_count++] = bot;
    PlayerEsp human{};
    human.index = 2;
    human.team = 3;
    human.health = 100;
    std::snprintf(human.name, sizeof(human.name), "s1mple");
    human.kills = 5;
    human.deaths = 1;
    human.assists = 0;
    snap.players[snap.player_count++] = human;
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    check(rows.size() == 3, "table rows include the local player and both enemies");
    bool bot_row = false;
    bool human_row = false;
    for (const PlayerTableRow& r : rows) {
        if (std::strcmp(r.name, "Carter") == 0) bot_row = r.is_bot;
        if (std::strcmp(r.name, "s1mple") == 0) human_row = r.is_bot;
    }
    check(bot_row, "bot row carries the bot flag");
    check(!human_row, "human row has no bot flag");
    check(!rows[0].is_bot, "local row is never a bot");
}

// 1.42.0: match duration, domination counts and ranked wins in the match summary.
__declspec(noinline) void test_match_summary_extra_round() {
    using namespace wraith;
    Snapshot snap;
    MatchInfo m;
    m.valid = true;
    m.have_scores = true;
    m.score_t = 13;
    m.score_ct = 11;
    snap.curtime = 3000.0f;
    check(match_summary_time_text(snap, m).empty(), "no match time without the game value");
    m.have_game_start = true;
    m.game_start_time = 3000.0f - 2535.0f;
    check(match_summary_time_text(snap, m) == L"42:15", "match time shows minutes and seconds");
    m.game_start_time = 3000.0f - 65.0f;
    check(match_summary_time_text(snap, m) == L"1:05", "match time pads the seconds");
    m.game_start_time = 3000.0f - 3600.0f;
    check(match_summary_time_text(snap, m) == L"60:00", "match time over one hour");
    m.game_start_time = 3000.0f + 5.0f;
    check(match_summary_time_text(snap, m).empty(), "future match start time is hidden");
    m.game_start_time = 3000.0f - 5.0f * 3600.0f;
    check(match_summary_time_text(snap, m).empty(), "match time over four hours is hidden");
    snap.curtime = 0.0f;
    m.game_start_time = 0.0f;
    check(match_summary_time_text(snap, m).empty(), "no match time without curtime");
    int dom = 0;
    int dom_me = 0;
    match_summary_domination_counts(snap, dom, dom_me);
    check(dom == 0 && dom_me == 0, "no domination counts without the masks");
    check(match_summary_domination_text(snap).empty(), "no domination text without the masks");
    snap.have_domination = true;
    snap.local_dominated = (1ull << 1) | (1ull << 3);
    snap.local_dominating_me = (1ull << 4);
    match_summary_domination_counts(snap, dom, dom_me);
    check(dom == 2 && dom_me == 1, "domination counts from the bitmasks");
    check(match_summary_domination_text(snap) == L"DOMINATING 2 \u00B7 DOMINATED 1",
          "domination text shows both counts");
    snap.local_dominating_me = 0;
    check(match_summary_domination_text(snap) == L"DOMINATING 2",
          "domination text shows only the dominating count");
    snap.local_dominated = 0;
    snap.local_dominating_me = (1ull << 4) | (1ull << 5) | (1ull << 6);
    check(match_summary_domination_text(snap) == L"DOMINATED 3",
          "domination text shows only the dominated count");
    snap.local_dominated = 0;
    snap.local_dominating_me = 0;
    check(match_summary_domination_text(snap).empty(), "no domination text with zero counts");
    snap.have_competitive_wins = false;
    check(match_summary_wins_text(snap).empty(), "no wins text without the game value");
    snap.have_competitive_wins = true;
    snap.local_competitive_wins = 120;
    check(match_summary_wins_text(snap) == L"120 WINS", "wins text");
    snap.local_competitive_wins = 0;
    check(match_summary_wins_text(snap) == L"0 WINS", "zero wins text");
    snap.local_competitive_wins = -5;
    check(match_summary_wins_text(snap) == L"0 WINS", "negative wins clamp to zero");
}

// 1.43.0: DUCK, BUYING and ZONE chips.
__declspec(noinline) void test_duck_buy_zone_chips_round() {
    using namespace wraith;
    PlayerEsp p{};
    p.health = 100;
    p.armor = 100;
    ChipDef chips[32];
    check(player_chips(p, true, chips) == 0, "no duck, buying or zone chip by default");
    p.ducking = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"DUCK" &&
              chips[0].slot == 24 && chips[0].icon == 25,
          "duck chip has the duck icon");
    check(chips[0].color.r == 150 && chips[0].color.g == 190 && chips[0].color.b == 230,
          "duck chip is blue gray");
    p.ducking = false;
    p.buying = true;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"BUYING" &&
              chips[0].slot == 25 && chips[0].icon == 26,
          "buying chip has the cart icon");
    check(chips[0].color.r == 120 && chips[0].color.g == 230 && chips[0].color.b == 180,
          "buying chip is green");
    p.buying = false;
    p.bomb_zone = 1;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"ZONE A" &&
              chips[0].slot == 26 && chips[0].icon == 27,
          "zone A chip has the pin icon");
    check(chips[0].color.r == 255 && chips[0].color.g == 205 && chips[0].color.b == 74,
          "zone A chip is amber");
    p.bomb_zone = 2;
    check(player_chips(p, true, chips) == 1 && chips[0].label == L"ZONE B" &&
              chips[0].color.r == 111 && chips[0].color.g == 211 && chips[0].color.b == 255,
          "zone B chip is cyan");
    p.bomb_zone = 0;
    check(player_chips(p, true, chips) == 0, "zone 0 shows no zone chip");
    p.ducking = true;
    p.buying = true;
    p.bomb_zone = 2;
    check(player_chips(p, false, chips) == 0, "status flags off hides the new chips");
    check(player_chips(p, true, chips) == 3 && chips[0].label == L"DUCK" &&
              chips[1].label == L"BUYING" && chips[2].label == L"ZONE B",
          "duck, buying and zone chips show together");

    Snapshot snap;
    snap.in_game = true;
    snap.curtime = 100.0f;
    snap.view.m[0] = snap.view.m[5] = 1.0f / 1500.0f;
    snap.view.m[10] = snap.view.m[15] = 1.0f;
    PlayerEsp q{};
    q.index = 0;
    q.health = 100;
    q.armor = 100;
    q.ducking = true;
    q.buying = true;
    q.bomb_zone = 1;
    q.origin = Vec3{0.0f, -750.0f, 0.0f};
    q.head = Vec3{0.0f, 300.0f, 0.0f};
    snap.players[snap.player_count++] = q;
    Config cfg;
    cfg.enabled = true;
    cfg.animations = false;
    cfg.status_flags = true;
    EspAnimator anim;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].active && anim.players[0].chip_alpha[24] == 1.0f &&
              anim.players[0].chip_alpha[25] == 1.0f && anim.players[0].chip_alpha[26] == 1.0f,
          "animator turns on the duck, buying and zone chips");
    q.ducking = false;
    q.buying = false;
    q.bomb_zone = 0;
    snap.players[0] = q;
    anim.update(snap, cfg, 1920.0f, 1080.0f, 0.016f);
    check(anim.players[0].chip_alpha[24] == 0.0f && anim.players[0].chip_alpha[25] == 0.0f &&
              anim.players[0].chip_alpha[26] == 0.0f,
          "animator turns off the duck, buying and zone chips");
}

// 1.43.0: Simple mode is just the box, health, name, weapon and distance.
__declspec(noinline) void test_simple_mode_round() {
    using namespace wraith;
    Config cfg;
    cfg.skeleton = true;
    cfg.status_flags = true;
    cfg.bomb_marker = true;
    cfg.hostages = true;
    cfg.rescue_zones = true;
    cfg.box = true;
    cfg.health_bar = true;
    cfg.name = true;
    cfg.weapon = true;
    cfg.distance = true;
    cfg.bomb = true;
    const Config simple = effective_config(cfg);
    check(!simple.advanced_ui && !simple.skeleton && !simple.status_flags &&
              !simple.bomb_marker && !simple.hostages && !simple.rescue_zones,
          "simple mode hides skeleton, chips, bomb marker, hostages and rescue zones");
    check(simple.box && simple.health_bar && simple.name && simple.weapon && simple.distance &&
              simple.bomb,
          "simple mode keeps the core box, health, name, weapon, distance and bomb card");
    check(cfg.skeleton && cfg.status_flags && cfg.bomb_marker && cfg.hostages &&
              cfg.rescue_zones,
          "simple mode does not change the config");
    cfg.advanced_ui = true;
    const Config adv = effective_config(cfg);
    check(adv.skeleton && adv.status_flags && adv.bomb_marker && adv.hostages &&
              adv.rescue_zones,
          "advanced mode keeps every flag");
}

// 1.43.0: hostage markers, hostage status and the warmup countdown.
__declspec(noinline) void test_hostage_warmup_round() {
    using namespace wraith;
    WorldKind kind = WorldKind::Smoke;
    check(classify_world("hostage_entity", kind) && kind == WorldKind::Hostage,
          "hostage_entity maps to the hostage kind");
    check(std::wstring(world_label(WorldKind::Hostage)) == L"HOSTAGE", "hostage label");
    const Rgba hc = world_color(WorldKind::Hostage);
    check(hc.r == 255 && hc.g == 205 && hc.b == 74, "hostage color is amber");
    check(std::wstring(hostage_state_label(0)) == L"HOSTAGE" &&
              std::wstring(hostage_state_label(1)) == L"GRABBED" &&
              std::wstring(hostage_state_label(2)) == L"CARRIED" &&
              std::wstring(hostage_state_label(3)) == L"RESCUED" &&
              std::wstring(hostage_state_label(4)) == L"DEAD",
          "hostage state labels");
    const Rgba idle = hostage_state_color(0);
    const Rgba grabbed = hostage_state_color(1);
    const Rgba carried = hostage_state_color(2);
    const Rgba rescued = hostage_state_color(3);
    const Rgba dead = hostage_state_color(4);
    check(idle.r == 255 && idle.g == 205 && idle.b == 74, "idle hostage is amber");
    check(grabbed.r == 255 && grabbed.g == 120 && carried.r == 255 && carried.g == 120,
          "grabbed and carried hostages are red orange");
    check(rescued.r == 86 && rescued.g == 224 && rescued.b == 122, "rescued hostage is green");
    check(dead.r == 150 && dead.g == 160 && dead.b == 176, "dead hostage is gray");
    WorldEsp w{};
    w.kind = WorldKind::Hostage;
    w.hostage_state = 2;
    check(world_time_left(w, 100.0f) == 0.0f && world_time_text(w, 100.0f).empty(),
          "hostage has no timer");
    Config cfg;
    cfg.hostages = true;
    check(radar_world_visible(w, cfg, true), "hostage shows on the radar when hostages is on");
    cfg.hostages = false;
    check(!radar_world_visible(w, cfg, true), "hostage hides on the radar when hostages is off");

    MatchInfo m;
    m.valid = true;
    m.round_number = 5;
    m.round_time = 115;
    m.round_start = 67.0f;
    m.have_hostages = true;
    m.hostages_remaining = 2;
    MatchStatusPart parts[4];
    check(match_status_parts(m, parts) == 0, "no hostage status without a rescue zone");
    m.map_has_rescue_zone = true;
    const int n = match_status_parts(m, parts);
    check(n == 1 && parts[0].text == L"HOSTAGES 2" && parts[0].color.r == 255 &&
              parts[0].color.g == 205 && parts[0].color.b == 74,
          "hostage status shows the count in amber");
    check(match_status_visible(m) && match_status_text(m) == L"HOSTAGES 2",
          "hostage status text");
    m.hostages_remaining = 0;
    check(match_status_text(m) == L"HOSTAGES 0", "zero hostages left");
    m.hostages_remaining = 99;
    check(match_status_text(m) == L"HOSTAGES 12", "hostage count is clamped");
    m.hostages_remaining = 3;
    m.overtime = 1;
    check(match_status_text(m) == L"OT 1 \u00B7 HOSTAGES 3", "overtime and hostages together");

    MatchInfo warm;
    warm.valid = true;
    warm.warmup = true;
    check(match_time_text(warm, 100.0f) == L"WARMUP", "warmup without an end time");
    warm.have_warmup_end = true;
    warm.warmup_end = 142.0f;
    check(match_time_text(warm, 100.0f) == L"WARMUP 0:42", "warmup countdown");
    check(match_time_text(warm, 101.5f) == L"WARMUP 0:41", "warmup countdown rounds up");
    check(match_time_text(warm, 142.0f) == L"WARMUP", "expired warmup keeps the tag");
    check(match_time_text(warm, 200.0f) == L"WARMUP", "past warmup end keeps the tag");
    warm.warmup_end = 165.0f;
    check(match_time_text(warm, 100.0f) == L"WARMUP 1:05", "warmup countdown over a minute");
}

// 1.44.0: grenade and fire thrower name, color, arrow label and config flag.
__declspec(noinline) void test_nade_thrower_round() {
    using namespace wraith;
    Config cfg;
    check(cfg.nade_thrower, "nade_thrower defaults on");
    cfg.nade_thrower = true;
    cfg.grenades = true;
    const Config simple = effective_config(cfg);
    check(!simple.nade_thrower && !simple.grenades, "simple mode hides the thrower name");
    cfg.advanced_ui = true;
    check(effective_config(cfg).nade_thrower, "advanced mode keeps the thrower name");

    WorldEsp w{};
    w.kind = WorldKind::HE;
    w.detonate_time = 101.4f;
    check(world_thrower_text(w).empty(), "no thrower text without a thrower");
    check(world_arrow_label(w, 100.0f) == L"HE 1.4s", "arrow label without a thrower");
    check(world_arrow_label(w, 100.0f, true) == L"HE 1.4s",
          "arrow label with thrower on but no thrower");
    w.has_thrower = true;
    w.thrower_local = true;
    std::snprintf(w.thrower, sizeof(w.thrower), "YOU");
    check(world_thrower_text(w) == L"by you", "local thrower text");
    const Rgba local_c = world_thrower_color(cfg, w);
    check(local_c.r == 255 && local_c.g == 205 && local_c.b == 74, "local thrower is amber");
    check(world_arrow_label(w, 100.0f, true) == L"HE 1.4s \u00B7 you",
          "arrow label adds you for the local thrower");
    w.thrower_local = false;
    w.thrower_team = 3;
    w.thrower_teammate = false;
    std::snprintf(w.thrower, sizeof(w.thrower), "s1mple");
    check(world_thrower_text(w) == L"by s1mple", "enemy thrower text");
    const Rgba enemy_c = world_thrower_color(cfg, w);
    check(enemy_c.r == cfg.enemy_color.r && enemy_c.g == cfg.enemy_color.g &&
              enemy_c.b == cfg.enemy_color.b,
          "enemy thrower uses the enemy color");
    check(world_arrow_label(w, 100.0f, true) == L"HE 1.4s \u00B7 s1mple",
          "arrow label adds the enemy thrower name");
    check(world_arrow_label(w, 100.0f, false) == L"HE 1.4s",
          "arrow label hides the thrower when the flag is off");
    w.thrower_team = 2;
    w.thrower_teammate = true;
    const Rgba team_c = world_thrower_color(cfg, w);
    check(team_c.r == cfg.team_color.r && team_c.g == cfg.team_color.g &&
              team_c.b == cfg.team_color.b,
          "teammate thrower uses the team color");
    w.thrower_team = 0;
    w.thrower_teammate = false;
    const Rgba unknown_c = world_thrower_color(cfg, w);
    const Rgba muted = blend_color(cfg.text_color, Rgba{148, 158, 174, 255}, 0.55f);
    check(unknown_c.r == muted.r && unknown_c.g == muted.g && unknown_c.b == muted.b,
          "unknown thrower team is muted gray");
    w.thrower[0] = '\0';
    check(world_thrower_text(w).empty(), "empty thrower name shows no text");
    check(world_arrow_label(w, 100.0f, true) == L"HE 1.4s",
          "empty thrower name adds nothing to the arrow label");

    WorldEsp fire{};
    fire.kind = WorldKind::Fire;
    fire.effect_tick = static_cast<int>((100.0f - 2.0f) * kGameTickRate);
    fire.fire_lifetime = 7.0f;
    fire.has_thrower = true;
    fire.thrower_local = true;
    check(world_thrower_text(fire) == L"by you", "fire marker shows the local thrower");
    check(world_arrow_label(fire, 100.0f, true) == L"FIRE 5.0s \u00B7 you",
          "fire arrow label adds the thrower");
    fire.thrower_local = false;
    fire.thrower_team = 3;
    std::snprintf(fire.thrower, sizeof(fire.thrower), "NiKo");
    check(world_thrower_text(fire) == L"by NiKo", "fire marker shows the enemy thrower");
}

// 1.45.0: hostage rescue zones, rescued flag and carrier name.
__declspec(noinline) void test_rescue_zones_round() {
    using namespace wraith;
    Config cfg;
    check(cfg.rescue_zones, "rescue_zones defaults on");
    cfg.rescue_zones = true;
    cfg.hostages = true;
    const Config simple = effective_config(cfg);
    check(!simple.rescue_zones && !simple.hostages, "simple mode hides rescue zones");
    cfg.advanced_ui = true;
    check(effective_config(cfg).rescue_zones, "advanced mode keeps rescue zones");

    Vec3 p{};
    check(!rescue_zone_valid(0, 0, 0, p), "zero rescue zone slot is ignored");
    check(rescue_zone_valid(-1234, 567, -80, p) && p.x == -1234.0f && p.y == 567.0f &&
              p.z == -80.0f,
          "rescue zone ints convert to world units");
    check(!rescue_zone_valid(200000, 0, 0, p), "out-of-range rescue zone is ignored");
    check(!rescue_zone_valid(0, 0, -200000, p), "out-of-range rescue zone z is ignored");

    check(std::wstring(world_label(WorldKind::RescueZone)) == L"RESCUE", "rescue zone label");
    const Rgba rz = world_color(WorldKind::RescueZone);
    check(rz.r == 86 && rz.g == 224 && rz.b == 122, "rescue zone color is green");
    WorldEsp zone{};
    zone.kind = WorldKind::RescueZone;
    check(world_time_left(zone, 100.0f) == 0.0f && world_time_text(zone, 100.0f).empty(),
          "rescue zone has no timer");
    check(radar_world_visible(zone, cfg, true),
          "rescue zone shows on the radar when rescue_zones is on");
    cfg.rescue_zones = false;
    check(!radar_world_visible(zone, cfg, true),
          "rescue zone hides on the radar when rescue_zones is off");
    cfg.rescue_zones = true;

    WorldEsp h{};
    h.kind = WorldKind::Hostage;
    h.hostage_state = 0;
    check(!hostage_carried(h), "idle hostage is not carried");
    check(world_hostage_grabber_text(h).empty(), "no carrier text without a grabber");
    h.hostage_state = 2;
    h.has_grabber = true;
    h.grabber_local = true;
    h.grabber_team = 2;
    std::snprintf(h.grabber, sizeof(h.grabber), "YOU");
    check(hostage_carried(h), "carried hostage is carried");
    check(world_hostage_grabber_text(h) == L"by you", "local carrier text");
    const Rgba local_c = world_hostage_grabber_color(cfg, h);
    check(local_c.r == 255 && local_c.g == 205 && local_c.b == 74, "local carrier is amber");
    h.grabber_local = false;
    h.grabber_team = 3;
    h.grabber_teammate = false;
    std::snprintf(h.grabber, sizeof(h.grabber), "s1mple");
    check(world_hostage_grabber_text(h) == L"by s1mple", "enemy carrier text");
    const Rgba enemy_c = world_hostage_grabber_color(cfg, h);
    check(enemy_c.r == cfg.enemy_color.r && enemy_c.g == cfg.enemy_color.g &&
              enemy_c.b == cfg.enemy_color.b,
          "enemy carrier uses the enemy color");
    h.grabber_team = 2;
    h.grabber_teammate = true;
    const Rgba team_c = world_hostage_grabber_color(cfg, h);
    check(team_c.r == cfg.team_color.r && team_c.g == cfg.team_color.g &&
              team_c.b == cfg.team_color.b,
          "teammate carrier uses the team color");
    h.grabber_team = 0;
    h.grabber_teammate = false;
    const Rgba muted = blend_color(cfg.text_color, Rgba{148, 158, 174, 255}, 0.55f);
    const Rgba unknown_c = world_hostage_grabber_color(cfg, h);
    check(unknown_c.r == muted.r && unknown_c.g == muted.g && unknown_c.b == muted.b,
          "unknown carrier team is muted gray");
    h.hostage_state = 1;
    check(world_hostage_grabber_text(h) == L"by s1mple", "grabbed hostage shows the carrier");
    h.hostage_state = 0;
    check(world_hostage_grabber_text(h).empty(), "idle hostage hides the carrier");
    h.hostage_state = 3;
    check(world_hostage_grabber_text(h).empty(), "rescued hostage hides the carrier");
    h.hostage_state = 4;
    check(world_hostage_grabber_text(h).empty(), "dead hostage hides the carrier");
    h.hostage_state = 2;
    h.hostage_rescued = true;
    check(world_hostage_grabber_text(h).empty(), "rescued flag hides the carrier");
    h.hostage_rescued = false;
    h.grabber[0] = '\0';
    check(world_hostage_grabber_text(h).empty(), "empty carrier name shows no text");
}

// 1.46.0: repo agent observe/decide/act/learn/run_cycle/status.
__declspec(noinline) void test_agent_round() {
    using namespace wraith;
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path tmp = fs::temp_directory_path() / "cs2-wraith-selftest" / "agent";
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    auto read_file = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    };
    auto write_file = [](const fs::path& p, const std::string& text) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        out << text;
    };

    const fs::path repo = find_repo_root(fs::current_path());
    check(is_repo_root(repo), "agent finds the repo root");
    check(find_repo_root(repo / "src") == repo, "agent walks up to the repo root");
    check(!is_repo_root(tmp), "temp dir is not a repo root");

    // ---- OBSERVE on the real repo ----
    const std::string fixed_now = "2026-12-29T20:00:00Z";
    const AgentObservation real = observe(repo, fixed_now);
    check(real.version == kWraithVersion, "agent observes the repo version");
    check(real.version_cmake == kWraithVersion && real.version_header == kWraithVersion &&
              real.version_changelog == kWraithVersion,
          "agent parses every version source");
    check(real.tests.total > 2000 && real.tests.failed == 0, "agent reads the saved selftest result");
    check(real.checks.size() == 28, "agent runs twenty-eight repo checks");
    {
        int new_checks = 0;
        for (const AgentCheck& c : real.checks) {
            if (c.name == "research_docs" || c.name == "changelog_order" ||
                c.name == "readme_agent_flags" || c.name == "readme_agent_example" ||
                c.name == "memory_health") {
                ++new_checks;
            }
        }
        check(new_checks == 5, "agent runs the five new 1.47.0 checks");
        int latest_checks = 0;
        for (const AgentCheck& c : real.checks) {
            if (c.name == "readme_agent_kinds" || c.name == "readme_agent_checks") ++latest_checks;
        }
        check(latest_checks == 2, "agent runs the two new 1.48.0 checks");
        int newest_checks = 0;
        for (const AgentCheck& c : real.checks) {
            if (c.name == "layout_files" || c.name == "memory_history_match" ||
                c.name == "readme_agent_check_names") {
                ++newest_checks;
            }
        }
        check(newest_checks == 3, "agent runs the three new 1.49.0 checks");
        int newest_150_checks = 0;
        for (const AgentCheck& c : real.checks) {
            if (c.name == "offsets_fresh" || c.name == "workflow_pins" ||
                c.name == "readme_links" || c.name == "readme_agent_learning") {
                ++newest_150_checks;
            }
        }
        check(newest_150_checks == 4, "agent runs the four new 1.50.0 checks");
        int newest_151_checks = 0;
        for (const AgentCheck& c : real.checks) {
            if (c.name == "license_match" || c.name == "security_doc" ||
                c.name == "gitignore_rules") {
                ++newest_151_checks;
            }
        }
        check(newest_151_checks == 3, "agent runs the three new 1.51.0 checks");
        int newest_152_checks = 0;
        for (const AgentCheck& c : real.checks) {
            if (c.name == "gitattributes_rules" || c.name == "research_coverage") {
                ++newest_152_checks;
            }
        }
        check(newest_152_checks == 2, "agent runs the two new 1.52.0 checks");
        const std::vector<std::string> names = agent_check_names();
        bool names_match = names.size() == real.checks.size();
        for (std::size_t i = 0; names_match && i < names.size(); ++i) {
            if (names[i] != real.checks[i].name) names_match = false;
        }
        check(names_match && names.size() == 28, "agent_check_names matches observe order");
    }
    check(real.observe_ms >= 0.0 && real.observe_ms < 5000.0, "observe reports its duration");
    bool all_ok = true;
    for (const AgentCheck& c : real.checks) {
        if (!c.ok) {
            all_ok = false;
            std::printf("  agent check failed: %s: %s\n", c.name.c_str(), c.detail.c_str());
        }
    }
    check(all_ok, "all repo checks pass on the real repo");
    check(real.errors.empty(), "no repo errors on the real repo");
    check(!real.ci.workflows.empty() && real.ci.state == "unknown", "agent sees workflow files");
    check(real.deps.pinned >= 1 && real.deps.outdated == 0 && real.deps.missing == 0,
          "agent sees pinned deps and fresh offsets");
    check(real.timestamp == fixed_now, "agent keeps the given timestamp");

    // ---- temp copy of the repo for action and cycle tests ----
    const fs::path trepo = tmp / "repo";
    fs::create_directories(trepo, ec);
    const char* kCopy[] = {"CMakeLists.txt", "README.md", "CHANGELOG.md", "SECURITY.md", "LICENSE",
                           ".gitignore", ".gitattributes", "offsets.json", "agent-memory.json",
                           ".github/workflows/build.yml", ".github/workflows/windows-release.yml",
                           "docs/preview.png"};
    for (const char* rel : kCopy) {
        const fs::path dst = trepo / rel;
        fs::create_directories(dst.parent_path(), ec);
        fs::copy_file(repo / rel, dst, fs::copy_options::overwrite_existing, ec);
    }
    for (const char* dir : {"src", "tests", "tools", "docs/research"}) {
        fs::copy(repo / dir, trepo / dir,
                 fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    }
    const std::string pristine_readme = read_file(trepo / "README.md");
    const std::string pristine_header = read_file(trepo / "src" / "update.hpp");
    const std::string pristine_offsets = read_file(trepo / "offsets.json");
    const std::string pristine_security = read_file(trepo / "SECURITY.md");
    const std::string pristine_license = read_file(trepo / "LICENSE");
    const std::string pristine_gitignore = read_file(trepo / ".gitignore");
    const std::string pristine_gitattributes = read_file(trepo / ".gitattributes");
    const std::string pristine_research =
        read_file(trepo / "docs" / "research" / (real.version + ".md"));
    auto restore_repo = [&]() {
        write_file(trepo / "README.md", pristine_readme);
        write_file(trepo / "src" / "update.hpp", pristine_header);
        write_file(trepo / "offsets.json", pristine_offsets);
        write_file(trepo / "SECURITY.md", pristine_security);
        write_file(trepo / "LICENSE", pristine_license);
        write_file(trepo / ".gitignore", pristine_gitignore);
        write_file(trepo / ".gitattributes", pristine_gitattributes);
        write_file(trepo / "docs" / "research" / (real.version + ".md"), pristine_research);
    };

    const AgentObservation copy_obs = observe(trepo, fixed_now);
    bool copy_ok = true;
    for (const AgentCheck& c : copy_obs.checks) {
        if (!c.ok) {
            copy_ok = false;
            std::printf("  agent copy check failed: %s: %s\n", c.name.c_str(), c.detail.c_str());
        }
    }
    check(copy_ok, "all repo checks pass on a temp copy");
    check(copy_obs.version == real.version && copy_obs.readme_selftest == real.readme_selftest,
          "temp copy observes the same facts");

    // ---- rate, score and ranking ----
    AgentMemory empty_mem;
    check(std::fabs(agent_rate(empty_mem, "sync_readme_config") - 0.5) < 1e-9,
          "agent rate starts at 0.5");
    check(agent_hit_rate(empty_mem) == 0.0 && agent_total_tries(empty_mem) == 0,
          "empty memory has zero hit rate");
    AgentObservation o;
    o.version = "1.46.0";
    o.version_cmake = "1.46.0";
    o.version_header = "1.45.0";
    o.version_readme = "1.45.0";
    o.changelog_selftest = 100;
    o.readme_selftest = 90;
    AgentCheck vc;
    vc.name = "version_consistency";
    vc.ok = false;
    vc.detail = "header and README are old";
    o.checks.push_back(vc);
    AgentCheck rs;
    rs.name = "readme_selftest";
    rs.ok = false;
    rs.detail = "README 90 checks != CHANGELOG 100";
    o.checks.push_back(rs);
    const auto cands = decide(o, empty_mem);
    check(cands.size() == 3, "decide emits one candidate per failing rule");
    check(cands[0].kind == "sync_version_header" && cands[0].base == 0.95 &&
              std::fabs(cands[0].score - 0.95 * 0.625) < 1e-9,
          "header fix ranks first with the 0.5 prior");
    check(cands[1].kind == "sync_readme_version" && cands[1].base == 0.85 &&
              std::fabs(cands[1].score - 0.85 * 0.625) < 1e-9,
          "README version fix uses the 0.5 prior");
    check(cands[2].kind == "sync_readme_selftest" && cands[2].base == 0.80 &&
              std::fabs(cands[2].score - 0.80 * 0.625) < 1e-9,
          "README selftest fix uses the 0.5 prior");
    check(cands[0].id == "sync_version_header:src/update.hpp" &&
              cands[0].expected == "src/update.hpp matches CMakeLists.txt",
          "candidate id and expected are filled");
    check(cands[0].reason.find("src/update.hpp says 1.45.0") != std::string::npos,
          "candidate reason names the stale file");

    const AgentCandidate header_cand = cands[0];
    const AgentCandidate readme_cand = cands[1];
    const AgentCandidate selftest_cand = cands[2];

    AgentMemory learned_mem;
    apply_learning(learned_mem, readme_cand, {true, true, "updated"}, fixed_now);
    check(learned_mem.stats["sync_readme_version"].wins == 1 &&
              learned_mem.stats["sync_readme_version"].losses == 0 &&
              learned_mem.stats["sync_readme_version"].tries == 1 &&
              learned_mem.stats["sync_readme_version"].last == fixed_now,
          "one win updates the kind stats");
    check(std::fabs(agent_rate(learned_mem, "sync_readme_version") - 2.0 / 3.0) < 1e-9,
          "one win raises the rate");
    check(std::fabs(agent_hit_rate(learned_mem) - 1.0) < 1e-9 &&
              agent_total_wins(learned_mem) == 1 && agent_total_tries(learned_mem) == 1,
          "hit rate after one win");
    const auto cands2 = decide(o, learned_mem);
    check(cands2[0].kind == "sync_readme_version",
          "a learned success changes the chosen action");
    check(std::fabs(cands2[0].score - 0.85 * (0.25 + 0.75 * 2.0 / 3.0)) < 1e-9,
          "score grows with the learned rate");
    check(std::fabs(cands2[1].score - 0.95 * 0.625) < 1e-9,
          "untried kinds keep the 0.5 prior");

    // ---- 1.47.0: context-aware and recency-weighted rates ----
    {
        AgentMemory cm;
        AgentCandidate ac;
        ac.id = "sync_readme_version:README.md";
        ac.kind = "sync_readme_version";
        ac.context = "README.md";
        AgentCandidate bc = ac;
        bc.id = "sync_readme_version:docs/README.md";
        bc.context = "docs/README.md";
        for (int i = 0; i < 3; ++i) {
            apply_learning(cm, ac, {true, true, "ok"}, "2026-12-29T20:0" + std::to_string(i) + ":00Z");
        }
        for (int i = 0; i < 2; ++i) {
            apply_learning(cm, bc, {false, false, "no"}, "2026-12-29T20:1" + std::to_string(i) + ":00Z");
        }
        const double kind_rate = agent_rate(cm, "sync_readme_version");
        check(std::fabs(kind_rate - 4.0 / 7.0) < 1e-9, "context test: kind rate uses all tries");
        check(std::fabs(agent_context_rate(cm, ac.kind, ac.context) - 4.0 / 5.0) < 1e-9 &&
                  std::fabs(agent_context_rate(cm, bc.kind, bc.context) - 1.0 / 4.0) < 1e-9,
              "context rate is tracked per target");
        check(agent_effective_rate(cm, ac.kind, ac.context) > kind_rate &&
                  agent_effective_rate(cm, bc.kind, bc.context) < kind_rate,
              "a good target scores above the kind and a bad target below it");
        check(std::fabs(agent_effective_rate(cm, ac.kind, "new-file") -
                        (0.6 * kind_rate + 0.4 * agent_recent_rate(cm, ac.kind, "new-file") -
                         2.0 * kAgentKindFailureStreakPenalty + kAgentExploreBonus)) < 1e-9,
              "an untried target blends the kind rate, recent history and explore bonus");
        AgentObservation o2;
        o2.version = "1.46.0";
        o2.version_cmake = "1.46.0";
        o2.version_readme = "1.45.0";
        AgentCheck vc2;
        vc2.name = "version_consistency";
        vc2.ok = false;
        o2.checks.push_back(vc2);
        const auto dc2 = decide(o2, cm);
        check(!dc2.empty() && dc2[0].kind == "sync_readme_version" &&
                  std::fabs(dc2[0].score -
                            0.85 * (0.25 + 0.75 * agent_effective_rate(
                                                    cm, "sync_readme_version", "README.md"))) < 1e-9,
              "decide scores with the context-aware effective rate");

        AgentMemory rmem;
        apply_learning(rmem, ac, {true, true, "win 1"}, "2026-12-29T21:00:00Z");
        apply_learning(rmem, ac, {true, true, "win 2"}, "2026-12-29T21:01:00Z");
        apply_learning(rmem, ac, {false, false, "loss 3"}, "2026-12-29T21:02:00Z");
        const double plain = agent_rate(rmem, ac.kind);
        check(std::fabs(plain - 0.6) < 1e-9, "plain Laplace rate ignores order");
        check(agent_recent_rate(rmem, ac.kind, ac.context) < plain &&
                  agent_effective_rate(rmem, ac.kind, ac.context) < plain,
              "a recent loss pulls the recent and effective rates down");
        AgentMemory rmem2;
        apply_learning(rmem2, ac, {false, false, "loss 1"}, "2026-12-29T21:00:00Z");
        apply_learning(rmem2, ac, {false, false, "loss 2"}, "2026-12-29T21:01:00Z");
        apply_learning(rmem2, ac, {true, true, "win 3"}, "2026-12-29T21:02:00Z");
        const double plain2 = agent_rate(rmem2, ac.kind);
        check(agent_recent_rate(rmem2, ac.kind, ac.context) > plain2 &&
                  agent_effective_rate(rmem2, ac.kind, ac.context) > plain2,
              "a recent win pulls the recent and effective rates up");
        check(std::fabs(agent_recent_rate(AgentMemory{}, ac.kind, ac.context) - 0.5) < 1e-9,
              "recent rate starts at the 0.5 prior");
    }

    AgentMemory loss_mem;
    apply_learning(loss_mem, readme_cand, {false, false, "nope"}, fixed_now);
    check(std::fabs(agent_rate(loss_mem, "sync_readme_version") - 1.0 / 3.0) < 1e-9,
          "one loss lowers the rate");
    check(agent_hit_rate(loss_mem) == 0.0, "hit rate after one loss");

    AgentMemory cap_mem;
    for (int i = 0; i < 205; ++i) {
        apply_learning(cap_mem, readme_cand, {true, true, "ok " + std::to_string(i)}, fixed_now);
    }
    check(cap_mem.history.size() == 200, "history is capped at 200 entries");
    check(cap_mem.history.back().detail == "ok 204" && cap_mem.history.front().detail == "ok 5",
          "history keeps the newest entries");
    check(cap_mem.stats["sync_readme_version"].wins == 205 &&
              cap_mem.stats["sync_readme_version"].tries == 205,
          "stats count every action beyond the history cap");

    // ---- blocked after two failures, cleared by a success ----
    AgentMemory blocked_mem;
    AgentCandidate off_cand;
    off_cand.id = "refresh_offsets:offsets.json";
    off_cand.kind = "refresh_offsets";
    off_cand.context = "offsets.json";
    off_cand.title = "Regenerate offsets.json from the dumper";
    off_cand.base = 0.90;
    off_cand.score = 0.90 * 0.625;
    apply_learning(blocked_mem, off_cand, {false, false, "failed one"}, "2026-12-29T20:00:00Z");
    check(blocked_mem.blocked.empty() && !agent_is_blocked(blocked_mem, off_cand.kind, off_cand.context),
          "one failure is not blocked");
    apply_learning(blocked_mem, off_cand, {false, false, "failed two"}, "2026-12-29T20:01:00Z");
    check(blocked_mem.blocked.size() == 1 && blocked_mem.blocked[0].failures == 2 &&
              blocked_mem.blocked[0].since == "2026-12-29T20:00:00Z" &&
              agent_is_blocked(blocked_mem, off_cand.kind, off_cand.context),
          "two failures block the action");
    check(!agent_is_blocked(blocked_mem, off_cand.kind, "other-context") &&
              !agent_is_blocked(blocked_mem, "other_kind", off_cand.context),
          "block is per kind and context");
    apply_learning(blocked_mem, off_cand, {true, true, "fixed"}, "2026-12-29T20:02:00Z");
    check(blocked_mem.blocked.empty() && !agent_is_blocked(blocked_mem, off_cand.kind, off_cand.context),
          "a success clears the block");

    // ---- 1.47.0: failure streak resets on success, cooldown before a retry ----
    {
        AgentMemory sm;
        AgentCandidate k1;
        k1.id = "refresh_offsets:offsets.json";
        k1.kind = "refresh_offsets";
        k1.context = "offsets.json";
        AgentCandidate k2;
        k2.id = "sync_readme_version:README.md";
        k2.kind = "sync_readme_version";
        k2.context = "README.md";
        apply_learning(sm, k1, {false, false, "fail 1"}, "2026-12-29T22:00:00Z");
        check(sm.stats["refresh_offsets"].streak == 1 &&
                  sm.contexts["refresh_offsets|offsets.json"].streak == 1,
              "a failure raises the kind and target streak");
        apply_learning(sm, k1, {false, false, "fail 2"}, "2026-12-29T22:01:00Z");
        check(sm.stats["refresh_offsets"].streak == 2 &&
                  agent_is_blocked(sm, k1.kind, k1.context) && sm.blocked.size() == 1 &&
                  sm.blocked[0].failures == 2 && sm.blocked[0].since == "2026-12-29T22:00:00Z",
              "two failures in a row block the target");
        check(sm.blocked[0].cooldown_min == kAgentSlowCooldownMinutes &&
                  sm.blocked[0].cooldown_until == "2026-12-29T23:01:00Z",
              "a block on a weak target starts a 60 minute cooldown");
        check(agent_is_blocked(sm, k1.kind, k1.context, "2026-12-29T22:10:00Z") &&
                  !agent_is_blocked(sm, k1.kind, k1.context, "2026-12-29T23:01:00Z"),
              "the block holds during the cooldown and opens after it");
        apply_learning(sm, k1, {false, false, "probe failed"}, "2026-12-29T23:01:00Z");
        check(sm.blocked[0].failures == 3 && sm.blocked[0].cooldown_min == 120 &&
                  sm.blocked[0].cooldown_until == "2026-12-30T01:01:00Z" &&
                  agent_is_blocked(sm, k1.kind, k1.context, "2026-12-29T23:40:00Z"),
              "a failed probe doubles the cooldown");
        apply_learning(sm, k1, {true, true, "fixed"}, "2026-12-30T01:01:00Z");
        check(sm.blocked.empty() && sm.stats["refresh_offsets"].streak == 0 &&
                  sm.contexts["refresh_offsets|offsets.json"].streak == 0,
              "a success resets the streak and clears the block and cooldown");
        AgentMemory sm2;
        apply_learning(sm2, k1, {false, false, "fail 1"}, "2026-12-29T22:00:00Z");
        apply_learning(sm2, k2, {true, true, "other ok"}, "2026-12-29T22:00:30Z");
        apply_learning(sm2, k1, {false, false, "fail 2"}, "2026-12-29T22:01:00Z");
        check(agent_is_blocked(sm2, k1.kind, k1.context) &&
                  sm2.blocked[0].since == "2026-12-29T22:00:00Z",
              "another action's success does not reset the failure streak");
        check(sm2.stats["sync_readme_version"].streak == 0 &&
                  sm2.stats["refresh_offsets"].streak == 2,
              "streaks are tracked per kind");
        check(agent_confidence(AgentStats{4, 2, 6, fixed_now}) == 0.75 &&
                  agent_confidence(AgentStats{}) == 0.0,
              "confidence grows with tries");
    }

    // ---- memory persistence, malformed file, learn(), reset ----
    const fs::path memfile = tmp / "persist" / "agent-memory.json";
    fs::create_directories(memfile.parent_path(), ec);
    std::string serr;
    check(save_agent_memory(memfile, blocked_mem, serr), "save_agent_memory writes the file");
    check(!fs::exists(fs::path(memfile.string() + ".tmp")), "save leaves no temp file");
    AgentMemory reloaded;
    std::string lerr;
    check(load_agent_memory(memfile, reloaded, lerr), "load_agent_memory reads the file");
    check(reloaded.version == 1 && reloaded.stats.size() == blocked_mem.stats.size() &&
              reloaded.history.size() == blocked_mem.history.size() &&
              reloaded.blocked.size() == blocked_mem.blocked.size(),
          "memory round-trips");
    check(reloaded.stats["refresh_offsets"].wins == 1 &&
              reloaded.stats["refresh_offsets"].losses == 2 &&
              reloaded.stats["refresh_offsets"].tries == 3 &&
              reloaded.stats["refresh_offsets"].last == "2026-12-29T20:02:00Z",
          "stats round-trip");
    check(reloaded.history.back().ok && reloaded.history.back().detail == "fixed" &&
              reloaded.history.front().detail == "failed one",
          "history round-trips in order");
    check(std::fabs(agent_hit_rate(reloaded) - agent_hit_rate(blocked_mem)) < 1e-9,
          "hit rate round-trips");
    {
        AgentMemory nm;
        apply_learning(nm, off_cand, {false, false, "one"}, "2026-12-29T20:00:00Z");
        apply_learning(nm, off_cand, {false, false, "two"}, "2026-12-29T20:01:00Z");
        nm.last_observe = AgentLastObserve{"2026-12-29T20:02:00Z", 12, 14, 12.5};
        nm.cycles = 3;
        nm.idle_cycles = 1;
        const fs::path nmfile = tmp / "new-fields.json";
        std::string nserr;
        check(save_agent_memory(nmfile, nm, nserr), "save writes the new memory fields");
        AgentMemory nr;
        std::string nlerr;
        check(load_agent_memory(nmfile, nr, nlerr) && nr.contexts.size() == 1 &&
                  nr.contexts["refresh_offsets|offsets.json"].losses == 2 &&
                  nr.contexts["refresh_offsets|offsets.json"].streak == 2 &&
                  nr.stats["refresh_offsets"].streak == 2 && nr.blocked.size() == 1 &&
                  nr.blocked[0].cooldown_min == kAgentSlowCooldownMinutes &&
                  nr.blocked[0].cooldown_until == "2026-12-29T21:01:00Z" &&
                  nr.last_observe.ts == "2026-12-29T20:02:00Z" &&
                  nr.last_observe.checks_ok == 12 && nr.last_observe.checks_total == 14 &&
                  nr.last_observe.observe_ms == 12.5 && nr.cycles == 3 && nr.idle_cycles == 1,
              "contexts, streaks, cooldown, last observe and cycles round-trip");
    }
    AgentMemory missing_mem;
    check(load_agent_memory(tmp / "nope.json", missing_mem, lerr) && missing_mem.stats.empty(),
          "missing memory loads empty");
    write_file(tmp / "bad-memory.json", "{bad");
    AgentMemory bad_mem;
    check(!load_agent_memory(tmp / "bad-memory.json", bad_mem, lerr) && !lerr.empty(),
          "malformed memory is refused");
    const AgentMemory learned_file = learn(readme_cand, {true, true, "ok"}, tmp / "learn.json", fixed_now);
    check(fs::exists(tmp / "learn.json") &&
              learned_file.stats.at("sync_readme_version").wins == 1,
          "learn saves the memory file");
    const fs::path reset_mem = tmp / "reset" / "agent-memory.json";
    fs::create_directories(reset_mem.parent_path(), ec);
    save_agent_memory(reset_mem, blocked_mem, serr);
    fs::path archived;
    std::string rerr;
    check(reset_agent_memory(reset_mem, archived, rerr) && fs::exists(archived) &&
              archived.filename().string().rfind("agent-memory.archive-", 0) == 0,
          "reset archives the old memory");
    AgentMemory after_reset;
    check(load_agent_memory(reset_mem, after_reset, lerr) && after_reset.stats.empty() &&
              after_reset.history.empty() && after_reset.blocked.empty(),
          "reset starts with fresh memory");

    // ---- actions on the temp repo ----
    const std::string ver = real.version;
    // sync_version_header
    restore_repo();
    {
        std::string hdr = read_file(trepo / "src" / "update.hpp");
        const std::string good = "#define CS2_WRAITH_VERSION \"" + ver + "\"";
        const std::string old = "#define CS2_WRAITH_VERSION \"1.45.0\"";
        if (hdr.find(good) != std::string::npos) hdr.replace(hdr.find(good), good.size(), old);
        write_file(trepo / "src" / "update.hpp", hdr);
        const AgentObservation ob = observe(trepo, fixed_now);
        check(ob.version_header == "1.45.0", "observe reads the stale header version");
        bool vc_ok = false;
        for (const AgentCheck& c : ob.checks) {
            if (c.name == "version_consistency") vc_ok = !c.ok;
        }
        check(vc_ok, "version_consistency fails on a stale header");
        const auto dc = decide(ob, AgentMemory{});
        check(!dc.empty() && dc[0].kind == "sync_version_header", "decide picks the header fix first");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = act(dc[0], aopt);
        check(dry.ok && dry.changed && read_file(trepo / "src" / "update.hpp") == hdr,
              "dry-run header fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = act(dc[0], aopt);
        check(fixed.ok && fixed.changed &&
                  read_file(trepo / "src" / "update.hpp").find(good) != std::string::npos,
              "sync_version_header updates src/update.hpp");
        const AgentActionResult again = act(dc[0], aopt);
        check(again.ok && !again.changed, "sync_version_header is idempotent");
        check(observe(trepo, fixed_now).version_header == ver, "header check passes after the fix");
    }

    // sync_readme_version
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string up = "update " + ver + " ready";
        const std::string at = "at " + ver + ".";
        check(rd.find(up) != std::string::npos && rd.find(at) != std::string::npos,
              "README has the version mentions to test");
        if (rd.find(up) != std::string::npos) rd.replace(rd.find(up), up.size(), "update 0.0.1 ready");
        if (rd.find(at) != std::string::npos) rd.replace(rd.find(at), at.size(), "at 0.0.1.");
        write_file(trepo / "README.md", rd);
        const AgentObservation ob = observe(trepo, fixed_now);
        check(ob.version_readme == "0.0.1", "observe reads the stale README version");
        const auto dc = decide(ob, AgentMemory{});
        const AgentCandidate* rc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_readme_version") rc = &c;
        }
        check(rc != nullptr, "decide emits sync_readme_version");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = rc ? act(*rc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / "README.md") == rd,
              "dry-run README version fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = rc ? act(*rc, aopt) : AgentActionResult{};
        const std::string after = read_file(trepo / "README.md");
        check(fixed.ok && fixed.changed && after.find("update " + ver + " ready") != std::string::npos &&
                  after.find("at " + ver + ".") != std::string::npos,
              "sync_readme_version updates both README mentions");
        const AgentActionResult again = rc ? act(*rc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_readme_version is idempotent");
        check(observe(trepo, fixed_now).version_readme == ver,
              "README version check passes after the fix");
    }

    // sync_readme_selftest
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string good = "**" + std::to_string(real.readme_selftest) + " checks";
        check(rd.find(good) != std::string::npos, "README has the selftest count to test");
        if (rd.find(good) != std::string::npos) rd.replace(rd.find(good), good.size(), "**1234 checks");
        write_file(trepo / "README.md", rd);
        const AgentObservation ob = observe(trepo, fixed_now);
        check(ob.readme_selftest == 1234, "observe reads the README selftest count");
        const auto dc = decide(ob, AgentMemory{});
        const AgentCandidate* sc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_readme_selftest") sc = &c;
        }
        check(sc != nullptr, "decide emits sync_readme_selftest");
        AgentOptions aopt;
        aopt.root = trepo;
        const AgentActionResult fixed = sc ? act(*sc, aopt) : AgentActionResult{};
        const std::string after = read_file(trepo / "README.md");
        check(fixed.ok && fixed.changed && after.find(good) != std::string::npos,
              "sync_readme_selftest restores the CHANGELOG count");
        const AgentActionResult again = sc ? act(*sc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_readme_selftest is idempotent");
    }

    // sync_readme_config
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string good = "\"rescue_zones\": true";
        check(rd.find(good) != std::string::npos, "README has the config key to test");
        if (rd.find(good) != std::string::npos) rd.replace(rd.find(good), good.size(), "\"rescue_zones\": false");
        write_file(trepo / "README.md", rd);
        const AgentObservation ob = observe(trepo, fixed_now);
        bool cfg_failed = false;
        for (const AgentCheck& c : ob.checks) {
            if (c.name == "config_defaults" && !c.ok) cfg_failed = true;
        }
        check(cfg_failed, "config_defaults fails on a stale README config value");
        const auto dc = decide(ob, AgentMemory{});
        const AgentCandidate* cc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_readme_config") cc = &c;
        }
        check(cc != nullptr, "decide emits sync_readme_config");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = cc ? act(*cc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / "README.md") == rd,
              "dry-run README config fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = cc ? act(*cc, aopt) : AgentActionResult{};
        const std::string after = read_file(trepo / "README.md");
        check(fixed.ok && fixed.changed && after.find(good) != std::string::npos,
              "sync_readme_config rewrites the default config block");
        const AgentActionResult again = cc ? act(*cc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_readme_config is idempotent");
        bool cfg_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "config_defaults") cfg_ok = c.ok;
        }
        check(cfg_ok, "config_defaults passes after the fix");
    }

    // refresh_offsets failure is honest and blocks after two tries
    restore_repo();
    {
        write_file(trepo / "offsets.json", "{\"client\":{}}");
        const AgentObservation ob = observe(trepo, fixed_now);
        bool off_failed = false;
        for (const AgentCheck& c : ob.checks) {
            if (c.name == "offsets_valid" && !c.ok) off_failed = true;
        }
        check(off_failed, "offsets_valid fails on a bad offsets.json");
        const auto dc = decide(ob, AgentMemory{});
        check(!dc.empty() && dc[0].kind == "refresh_offsets", "decide picks refresh_offsets");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.allow_commands = false;
        const AgentActionResult res = act(dc[0], aopt);
        check(!res.ok && res.detail.find("commands are disabled") != std::string::npos,
              "refresh_offsets reports disabled commands honestly");
        aopt.allow_commands = true;
        fs::remove(trepo / "tools" / "update_offsets.py", ec);
        const AgentActionResult missing = act(dc[0], aopt);
        check(!missing.ok && missing.detail.find("tools/update_offsets.py not found") != std::string::npos,
              "refresh_offsets reports a missing tool honestly");
        AgentMemory bmem;
        apply_learning(bmem, dc[0], res, fixed_now);
        apply_learning(bmem, dc[0], res, fixed_now);
        check(agent_is_blocked(bmem, "refresh_offsets", "offsets.json"),
              "two refresh_offsets failures block it");
    }
    fs::copy_file(repo / "tools" / "update_offsets.py", trepo / "tools" / "update_offsets.py",
                  fs::copy_options::overwrite_existing, ec);

    // english check catches Spanish
    restore_repo();
    {
        write_file(trepo / "SECURITY.md", pristine_security + "\nesto es una prueba\n");
        bool eng_failed = false;
        std::string detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "english_docs") {
                eng_failed = !c.ok;
                detail = c.detail;
            }
        }
        check(eng_failed && detail.find("Spanish hits") != std::string::npos,
              "english_docs catches Spanish text");
    }

    // preview flag truth check
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::size_t pos = rd.find("## Build");
        if (pos != std::string::npos) rd.insert(pos + 8, "\n`--ghost-flag` preview flag\n");
        write_file(trepo / "README.md", rd);
        bool flags_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_preview_flags" && !c.ok) flags_failed = true;
        }
        check(flags_failed, "readme_preview_flags catches an undocumented flag");
    }

    // ---- 1.47.0: research_docs and changelog_order checks ----
    restore_repo();
    {
        const fs::path rdoc = trepo / "docs" / "research" / (real.version + ".md");
        const std::string good_doc = read_file(rdoc);
        write_file(rdoc, "# Wrong heading\n\n" + good_doc);
        bool bad_heading = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "research_docs" && !c.ok) bad_heading = true;
        }
        check(bad_heading, "research_docs catches a bad heading");
        write_file(rdoc, good_doc);

        std::string cl = read_file(trepo / "CHANGELOG.md");
        const std::string good_cl = cl;
        const std::size_t h1 = cl.find("## ");
        const std::size_t h2 = cl.find("\n## ", h1);
        if (h1 != std::string::npos && h2 != std::string::npos) {
            const std::size_t v1 = h1 + 3;
            const std::size_t v2 = h2 + 4;
            const std::string s1 = cl.substr(v1, cl.find('\n', v1) - v1);
            const std::string s2 = cl.substr(v2, cl.find('\n', v2) - v2);
            cl.replace(v2, s2.size(), s1);
            cl.replace(v1, s1.size(), s2);
        }
        write_file(trepo / "CHANGELOG.md", cl);
        bool bad_order = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "changelog_order" && !c.ok) bad_order = true;
        }
        check(bad_order, "changelog_order catches swapped versions");
        std::string cl2 = good_cl;
        const std::size_t sl = cl2.find("Selftest:");
        if (sl != std::string::npos) cl2.replace(sl, 8, "Notes:");
        write_file(trepo / "CHANGELOG.md", cl2);
        bool no_selftest = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "changelog_order" && !c.ok) no_selftest = true;
        }
        check(no_selftest, "changelog_order catches a missing selftest line");
        write_file(trepo / "CHANGELOG.md", good_cl);
    }

    // ---- 1.47.0: README agent flags and example checks + actions ----
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string good_rd = rd;
        const std::string flag = "--agent-memory";
        const std::size_t fp = rd.find(flag);
        check(fp != std::string::npos, "README lists the --agent-memory flag");
        if (fp != std::string::npos) rd.replace(fp, flag.size(), "--agent-mem");
        write_file(trepo / "README.md", rd);
        bool flags_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_flags" && !c.ok) flags_failed = true;
        }
        check(flags_failed, "readme_agent_flags catches an undocumented flag");
        const auto dc = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* fc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_readme_agent_flags") fc = &c;
        }
        check(fc != nullptr, "decide emits sync_readme_agent_flags");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = fc ? act(*fc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / "README.md") == rd,
              "dry-run agent flags fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = fc ? act(*fc, aopt) : AgentActionResult{};
        const std::string after = read_file(trepo / "README.md");
        bool flags_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_flags") flags_ok = c.ok;
        }
        check(fixed.ok && fixed.changed && flags_ok &&
                  after.find("`--agent-memory <file>`") != std::string::npos,
              "sync_readme_agent_flags adds the missing flag line");
        const AgentActionResult again = fc ? act(*fc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_readme_agent_flags is idempotent");
        write_file(trepo / "README.md", good_rd);

        rd = good_rd;
        const std::string good_num = "selftest count to " + std::to_string(real.readme_selftest);
        const std::size_t ep = rd.find(good_num);
        check(ep != std::string::npos, "README example has the selftest count");
        if (ep != std::string::npos) rd.replace(ep, good_num.size(), "selftest count to 7");
        write_file(trepo / "README.md", rd);
        bool ex_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_example" && !c.ok) ex_failed = true;
        }
        check(ex_failed, "readme_agent_example catches a stale example count");
        const auto dc2 = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* ex_cand = nullptr;
        for (const AgentCandidate& c : dc2) {
            if (c.kind == "sync_readme_agent_example") ex_cand = &c;
        }
        check(ex_cand != nullptr, "decide emits sync_readme_agent_example");
        AgentOptions aopt2;
        aopt2.root = trepo;
        aopt2.dry_run = true;
        const AgentActionResult dry2 = ex_cand ? act(*ex_cand, aopt2) : AgentActionResult{};
        check(dry2.ok && dry2.changed && read_file(trepo / "README.md") == rd,
              "dry-run agent example fix does not write");
        aopt2.dry_run = false;
        const AgentActionResult fixed2 = ex_cand ? act(*ex_cand, aopt2) : AgentActionResult{};
        bool ex_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_example") ex_ok = c.ok;
        }
        check(fixed2.ok && fixed2.changed && ex_ok &&
                  read_file(trepo / "README.md").find(good_num) != std::string::npos,
              "sync_readme_agent_example restores the selftest count");
        const AgentActionResult again2 = ex_cand ? act(*ex_cand, aopt2) : AgentActionResult{};
        check(again2.ok && !again2.changed, "sync_readme_agent_example is idempotent");
        write_file(trepo / "README.md", good_rd);
    }

    // ---- 1.47.0: memory_health check and repair_memory action ----
    restore_repo();
    {
        const fs::path sick_mem = tmp / "bad-health-memory.json";
        nlohmann::json bj;
        bj["version"] = 1;
        bj["stats"] = {
            {"sync_readme_config",
             {{"wins", 1}, {"losses", 0}, {"tries", 5}, {"last", fixed_now}}},
            {"ghost_kind", {{"wins", 2}, {"losses", 0}, {"tries", 2}, {"last", fixed_now}}}};
        bj["contexts"] = {
            {"ghost_kind|README.md",
             {{"wins", 1}, {"losses", 0}, {"tries", 1}, {"last", fixed_now}}}};
        bj["blocked"] = nlohmann::json::array(
            {{{"kind", "refresh_offsets"}, {"context", "offsets.json"}, {"failures", 2}, {"since", fixed_now}},
             {{"kind", "refresh_offsets"}, {"context", "offsets.json"}, {"failures", 2}, {"since", fixed_now}},
             {{"kind", "ghost_kind"}, {"context", "x"}, {"failures", 2}, {"since", fixed_now}},
             {{"kind", "sync_readme_config"}, {"context", "README.md"}, {"failures", 1}, {"since", fixed_now}}});
        bj["history"] = nlohmann::json::array();
        for (int i = 0; i < 205; ++i) {
            bj["history"].push_back({{"ts", fixed_now},
                                     {"kind", "sync_readme_config"},
                                     {"context", "README.md"},
                                     {"score", 0.5},
                                     {"ok", true},
                                     {"detail", "row " + std::to_string(i)}});
        }
        write_file(sick_mem, bj.dump(2));
        const AgentObservation ob = observe(trepo, fixed_now, sick_mem);
        bool health_failed = false;
        for (const AgentCheck& c : ob.checks) {
            if (c.name == "memory_health" && !c.ok) health_failed = true;
        }
        check(health_failed, "memory_health catches an inconsistent memory file");
        const auto dc = decide(ob, AgentMemory{});
        const AgentCandidate* rc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "repair_memory") rc = &c;
        }
        check(rc != nullptr, "decide emits repair_memory");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.memory_path = sick_mem;
        aopt.dry_run = true;
        const AgentActionResult dry = rc ? act(*rc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed, "dry-run repair_memory reports the repair");
        AgentMemory still_bad;
        std::string lerr2;
        check(load_agent_memory(sick_mem, still_bad, lerr2) &&
                  still_bad.stats["sync_readme_config"].tries == 5 &&
                  still_bad.blocked.size() == 4,
              "dry-run repair_memory does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = rc ? act(*rc, aopt) : AgentActionResult{};
        check(fixed.ok && fixed.changed && fixed.detail.find("repaired agent-memory.json") == 0,
              "repair_memory fixes the memory file");
        bool health_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now, sick_mem).checks) {
            if (c.name == "memory_health") health_ok = c.ok;
        }
        AgentMemory repaired;
        check(load_agent_memory(sick_mem, repaired, lerr2) && health_ok &&
                  repaired.stats.size() == 1 && repaired.stats["sync_readme_config"].tries == 1 &&
                  repaired.contexts.empty() && repaired.blocked.size() == 1 &&
                  repaired.blocked[0].kind == "refresh_offsets" &&
                  repaired.blocked[0].cooldown_min == 30 &&
                  repaired.blocked[0].cooldown_until == "2026-12-29T20:30:00Z" &&
                  repaired.history.size() == 200,
              "repair_memory cleans stats, contexts, blocked and history");
        const AgentActionResult again = rc ? act(*rc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "repair_memory is idempotent");
        write_file(sick_mem, "{not json");
        bool malformed_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now, sick_mem).checks) {
            if (c.name == "memory_health" && !c.ok) malformed_failed = true;
        }
        const AgentActionResult bad = rc ? act(*rc, aopt) : AgentActionResult{};
        check(malformed_failed && !bad.ok &&
                  bad.detail.find("not valid JSON") != std::string::npos,
              "repair_memory refuses malformed JSON honestly");
        fs::remove(sick_mem, ec);
    }

    // ---- 1.48.0: known kinds, confidence-weighted context rate, adaptive cooldown ----
    {
        const std::vector<std::string> kinds = agent_known_kinds();
        check(kinds.size() == 14 && agent_is_known_kind("sync_readme_agent_checks") &&
                  agent_is_known_kind("sync_readme_agent_kinds") &&
                  agent_is_known_kind("sync_readme_agent_check_names") &&
                  agent_is_known_kind("sync_readme_agent_learning") &&
                  agent_is_known_kind("sync_gitignore") &&
                  agent_is_known_kind("sync_gitattributes") &&
                  !agent_is_known_kind("ghost_kind"),
              "agent lists fourteen known action kinds including the new ones");

        AgentMemory cm;
        AgentCandidate ac;
        ac.id = "sync_readme_version:README.md";
        ac.kind = "sync_readme_version";
        ac.context = "README.md";
        for (int i = 0; i < 4; ++i) {
            apply_learning(cm, ac, {true, true, "ok"},
                           "2026-12-29T20:0" + std::to_string(i) + ":00Z");
        }
        const AgentStats ctx_stats = cm.contexts["sync_readme_version|README.md"];
        const double conf = agent_confidence(ctx_stats);
        const double kind_rate = agent_rate(cm, ac.kind);
        const double ctx_rate = agent_context_rate(cm, ac.kind, ac.context);
        const double recent = agent_recent_rate(cm, ac.kind, ac.context);
        const double expected = (0.5 * conf) * ctx_rate +
                                (1.0 - 0.5 * conf - 0.2) * kind_rate + 0.2 * recent;
        check(std::fabs(agent_effective_rate(cm, ac.kind, ac.context) - expected) < 1e-9 &&
                  std::fabs(conf - 4.0 / 6.0) < 1e-9,
              "effective rate weights the context by its confidence");

        AgentMemory sm;
        AgentCandidate win = ac;
        AgentCandidate lose = ac;
        lose.id = "sync_readme_version:docs/README.md";
        lose.context = "docs/README.md";
        for (int i = 0; i < 6; ++i) {
            apply_learning(sm, lose, {false, false, "no"},
                           "2026-12-29T21:0" + std::to_string(i) + ":00Z");
        }
        apply_learning(sm, win, {true, true, "ok"}, "2026-12-29T21:10:00Z");
        const double eff = agent_effective_rate(sm, win.kind, win.context);
        check(eff < agent_context_rate(sm, win.kind, win.context) &&
                  eff > agent_rate(sm, win.kind),
              "a single context win is shrunk toward the kind rate");

        AgentMemory m;
        AgentCandidate off;
        off.id = "refresh_offsets:offsets.json";
        off.kind = "refresh_offsets";
        off.context = "offsets.json";
        check(agent_initial_cooldown(m, off.kind) == kAgentBlockCooldownMinutes,
              "an untried kind starts with the 30 minute cooldown");
        for (int i = 0; i < 4; ++i) {
            apply_learning(m, off, {true, true, "ok"},
                           "2026-12-29T20:0" + std::to_string(i) + ":00Z");
        }
        check(agent_initial_cooldown(m, off.kind) == kAgentFastCooldownMinutes,
              "a reliable kind gets the faster 15 minute cooldown");
        apply_learning(m, off, {false, false, "fail 1"}, "2026-12-29T20:10:00Z");
        apply_learning(m, off, {false, false, "fail 2"}, "2026-12-29T20:11:00Z");
        check(m.blocked.size() == 1 && m.blocked[0].cooldown_min == kAgentFastCooldownMinutes &&
                  m.blocked[0].cooldown_until == "2026-12-29T20:26:00Z",
              "a reliable kind blocks with a 15 minute cooldown");
        check(agent_is_blocked(m, off.kind, off.context, "2026-12-29T20:20:00Z") &&
                  !agent_is_blocked(m, off.kind, off.context, "2026-12-29T20:26:00Z"),
              "the fast cooldown opens after 15 minutes");
        apply_learning(m, off, {false, false, "probe failed"}, "2026-12-29T20:26:00Z");
        check(m.blocked[0].cooldown_min == 30 &&
                  m.blocked[0].cooldown_until == "2026-12-29T20:56:00Z",
              "a failed probe doubles the fast cooldown to 30 minutes");

        AgentMemory weak;
        for (int i = 0; i < 2; ++i) {
            apply_learning(weak, off, {true, true, "ok"},
                           "2026-12-29T20:0" + std::to_string(i) + ":00Z");
        }
        for (int i = 0; i < 2; ++i) {
            apply_learning(weak, off, {false, false, "fail"},
                           "2026-12-29T20:1" + std::to_string(i) + ":00Z");
        }
        check(weak.blocked.size() == 1 &&
                  weak.blocked[0].cooldown_min == kAgentBlockCooldownMinutes &&
                  weak.blocked[0].cooldown_until == "2026-12-29T20:41:00Z",
              "a weak kind blocks with the 30 minute cooldown");
    }

    // ---- 1.48.0: README agent check count and action kinds checks + actions ----
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string good_rd = rd;
        const std::string good_count = "runs 28 cheap repo checks";
        const std::size_t sec_pos = rd.find("## Repo agent");
        const std::size_t count_pos =
            sec_pos == std::string::npos ? std::string::npos : rd.find(good_count, sec_pos);
        check(count_pos != std::string::npos, "README states the 26 check count");
        if (count_pos != std::string::npos) {
            rd.replace(count_pos, good_count.size(), "runs 5 cheap repo checks");
        }
        write_file(trepo / "README.md", rd);
        bool checks_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_checks" && !c.ok) checks_failed = true;
        }
        check(checks_failed, "readme_agent_checks catches a stale check count");
        const auto dc = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* cc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_readme_agent_checks") cc = &c;
        }
        check(cc != nullptr, "decide emits sync_readme_agent_checks");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = cc ? act(*cc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / "README.md") == rd,
              "dry-run agent check count fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = cc ? act(*cc, aopt) : AgentActionResult{};
        bool checks_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_checks" && c.ok) checks_ok = true;
        }
        check(fixed.ok && fixed.changed && checks_ok &&
                  read_file(trepo / "README.md").find(good_count) != std::string::npos,
              "sync_readme_agent_checks sets the real check count");
        const AgentActionResult again = cc ? act(*cc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_readme_agent_checks is idempotent");
        write_file(trepo / "README.md", good_rd);
    }
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string good_rd = rd;
        const std::string kind = "`sync_readme_agent_kinds`";
        check(rd.find(kind) != std::string::npos, "README lists the new action kind");
        if (rd.find(kind) != std::string::npos) {
            rd.replace(rd.find(kind), kind.size(), "`sync_readme_agent_kind`");
        }
        write_file(trepo / "README.md", rd);
        bool kinds_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_kinds" && !c.ok) kinds_failed = true;
        }
        check(kinds_failed, "readme_agent_kinds catches a missing action kind");
        const auto dc = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* kc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_readme_agent_kinds") kc = &c;
        }
        check(kc != nullptr, "decide emits sync_readme_agent_kinds");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = kc ? act(*kc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / "README.md") == rd,
              "dry-run agent kinds fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = kc ? act(*kc, aopt) : AgentActionResult{};
        bool kinds_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_kinds" && c.ok) kinds_ok = true;
        }
        const std::string after = read_file(trepo / "README.md");
        check(fixed.ok && fixed.changed && kinds_ok && after.find(kind) != std::string::npos &&
                  after.find("Action kinds:") != std::string::npos,
              "sync_readme_agent_kinds adds the missing kind to the Action kinds line");
        const AgentActionResult again = kc ? act(*kc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_readme_agent_kinds is idempotent");

        std::string no_line = good_rd;
        const std::size_t ap = no_line.find("Action kinds:");
        if (ap != std::string::npos) {
            const std::size_t ls = no_line.rfind('\n', ap);
            const std::size_t from = ls == std::string::npos ? ap : ls + 1;
            const std::size_t le = no_line.find('\n', ap);
            no_line.erase(from, (le == std::string::npos ? no_line.size() : le + 1) - from);
        }
        write_file(trepo / "README.md", no_line);
        bool no_line_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_kinds" && !c.ok) no_line_failed = true;
        }
        const AgentActionResult added = kc ? act(*kc, aopt) : AgentActionResult{};
        bool added_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_kinds" && c.ok) added_ok = true;
        }
        check(no_line_failed && added.ok && added.changed && added_ok &&
                  read_file(trepo / "README.md").find("Action kinds:") != std::string::npos,
              "sync_readme_agent_kinds adds a new Action kinds line when missing");
        write_file(trepo / "README.md", good_rd);
    }

    // ---- 1.48.0: memory health checks history, last observe and cycles ----
    {
        const fs::path bad_extra_mem = tmp / "bad-extra-memory.json";
        nlohmann::json bj;
        bj["version"] = 1;
        bj["stats"] = nlohmann::json::object();
        bj["contexts"] = nlohmann::json::object();
        bj["blocked"] = nlohmann::json::array();
        bj["history"] = nlohmann::json::array(
            {{{"ts", fixed_now},
              {"kind", "sync_readme_config"},
              {"context", "README.md"},
              {"score", 0.5},
              {"ok", true},
              {"detail", "good row"}},
             {{"ts", "not-a-time"},
              {"kind", "sync_readme_config"},
              {"context", "README.md"},
              {"score", 0.5},
              {"ok", true},
              {"detail", "bad time"}},
             {{"ts", fixed_now},
              {"kind", "ghost_kind"},
              {"context", "README.md"},
              {"score", 0.5},
              {"ok", true},
              {"detail", "unknown kind"}}});
        bj["last_observe"] = {{"ts", fixed_now},
                              {"checks_ok", 20},
                              {"checks_total", 16},
                              {"observe_ms", -1.0}};
        bj["cycles"] = 1;
        bj["idle_cycles"] = 3;
        write_file(bad_extra_mem, bj.dump(2));
        const AgentObservation ob = observe(trepo, fixed_now, bad_extra_mem);
        bool health_failed = false;
        std::string detail;
        for (const AgentCheck& c : ob.checks) {
            if (c.name == "memory_health" && !c.ok) {
                health_failed = true;
                detail = c.detail;
            }
        }
        check(health_failed &&
                  detail.find("unknown history kind ghost_kind") != std::string::npos &&
                  detail.find("bad time") != std::string::npos &&
                  detail.find("ok count exceeds total") != std::string::npos &&
                  detail.find("idle cycles exceed total cycles") != std::string::npos,
              "memory_health catches bad history, last observe and cycles");
        const auto dc = decide(ob, AgentMemory{});
        const AgentCandidate* rc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "repair_memory") rc = &c;
        }
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.memory_path = bad_extra_mem;
        const AgentActionResult fixed = rc ? act(*rc, aopt) : AgentActionResult{};
        AgentMemory repaired;
        std::string lerr3;
        bool health_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now, bad_extra_mem).checks) {
            if (c.name == "memory_health" && c.ok) health_ok = true;
        }
        check(fixed.ok && fixed.changed && health_ok &&
                  load_agent_memory(bad_extra_mem, repaired, lerr3) && repaired.history.size() == 1 &&
                  repaired.history[0].detail == "good row" &&
                  repaired.last_observe.checks_ok == 16 &&
                  repaired.last_observe.checks_total == 16 &&
                  repaired.last_observe.observe_ms == 0.0 &&
                  repaired.cycles == 1 && repaired.idle_cycles == 1,
              "repair_memory drops bad history, clamps last observe and idle cycles");
        const AgentActionResult again = rc ? act(*rc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "repair_memory stays idempotent on the new fields");
        fs::remove(bad_extra_mem, ec);
    }

    // ---- 1.49.0: time-decayed recency and context-aware cooldown ----
    {
        AgentMemory tm;
        AgentCandidate ac;
        ac.id = "sync_readme_version:README.md";
        ac.kind = "sync_readme_version";
        ac.context = "README.md";
        apply_learning(tm, ac, {true, true, "ok"}, "2026-12-29T20:00:00Z");
        const std::string later = "2026-12-31T20:00:00Z";
        const double recent_now =
            agent_recent_rate(tm, ac.kind, ac.context, "2026-12-29T20:00:00Z");
        const double recent_later = agent_recent_rate(tm, ac.kind, ac.context, later);
        check(std::fabs(recent_now - agent_recent_rate(tm, ac.kind, ac.context)) < 1e-9 &&
                  std::fabs(recent_now - 2.0 / 3.0) < 1e-9,
              "time decay keeps the plain recent rate when the row is fresh");
        check(recent_later < recent_now && recent_later > 0.5,
              "time decay fades an old win toward the 0.5 prior");
        AgentMemory tm2;
        apply_learning(tm2, ac, {true, true, "old win"}, "2026-12-27T20:00:00Z");
        apply_learning(tm2, ac, {false, false, "fresh loss"}, "2026-12-29T20:00:00Z");
        const double fresh_loss =
            agent_recent_rate(tm2, ac.kind, ac.context, "2026-12-29T20:00:00Z");
        const double fresh_plain = agent_recent_rate(tm2, ac.kind, ac.context);
        check(fresh_loss < fresh_plain, "time decay lets a fresh loss outweigh an old win");
        AgentObservation od;
        od.timestamp = "2026-12-29T20:00:00Z";
        od.version = "1.49.0";
        od.version_cmake = "1.49.0";
        od.version_readme = "1.48.0";
        AgentCheck vc_time;
        vc_time.name = "version_consistency";
        vc_time.ok = false;
        od.checks.push_back(vc_time);
        const auto d_now = decide(od, tm);
        od.timestamp = later;
        const auto d_later = decide(od, tm);
        check(!d_now.empty() && !d_later.empty() &&
                  std::fabs(d_now[0].score -
                            0.85 * (0.25 + 0.75 * agent_effective_rate(
                                                    tm, ac.kind, ac.context,
                                                    "2026-12-29T20:00:00Z"))) < 1e-9 &&
                  d_later[0].score < d_now[0].score,
              "decide uses the observation time to fade old results");

        AgentMemory m;
        AgentCandidate off;
        off.id = "refresh_offsets:offsets.json";
        off.kind = "refresh_offsets";
        off.context = "offsets.json";
        AgentCandidate weak = off;
        weak.id = "refresh_offsets:weak.json";
        weak.context = "weak.json";
        for (int i = 0; i < 4; ++i) {
            apply_learning(m, off, {true, true, "ok"},
                           "2026-12-29T20:0" + std::to_string(i) + ":00Z");
        }
        check(agent_initial_cooldown(m, off.kind, off.context) == kAgentFastCooldownMinutes,
              "a strong target keeps the fast 15 minute cooldown");
        check(agent_initial_cooldown(m, off.kind, "new.json") == kAgentFastCooldownMinutes,
              "an untried target of a reliable kind gets the fast cooldown");
        apply_learning(m, weak, {false, false, "bad 1"}, "2026-12-29T20:10:00Z");
        apply_learning(m, weak, {false, false, "bad 2"}, "2026-12-29T20:11:00Z");
        check(m.blocked.size() == 1 && m.blocked[0].context == "weak.json" &&
                  m.blocked[0].cooldown_min == kAgentSlowCooldownMinutes &&
                  m.blocked[0].cooldown_until == "2026-12-29T21:11:00Z",
              "a weak target blocks with the slow 60 minute cooldown");
        AgentMemory weak_kind;
        AgentCandidate neutral = off;
        neutral.context = "neutral.json";
        apply_learning(weak_kind, neutral, {true, true, "win 1"}, "2026-12-29T20:00:00Z");
        apply_learning(weak_kind, neutral, {true, true, "win 2"}, "2026-12-29T20:01:00Z");
        apply_learning(weak_kind, neutral, {false, false, "bad 1"}, "2026-12-29T20:02:00Z");
        apply_learning(weak_kind, neutral, {false, false, "bad 2"}, "2026-12-29T20:03:00Z");
        check(weak_kind.blocked.size() == 1 &&
                  weak_kind.blocked[0].cooldown_min == kAgentBlockCooldownMinutes &&
                  weak_kind.blocked[0].cooldown_until == "2026-12-29T20:33:00Z",
              "a neutral target of a weak kind keeps the 30 minute cooldown");
    }

    // ---- 1.49.0: layout_files check and README check names check + action ----
    restore_repo();
    {
        const fs::path extra = trepo / "src" / "extra_agent_test.hpp";
        write_file(extra, "// extra\n");
        bool layout_failed = false;
        std::string detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "layout_files" && !c.ok) {
                layout_failed = true;
                detail = c.detail;
            }
        }
        check(layout_failed && detail.find("unlisted src/extra_agent_test.hpp") != std::string::npos,
              "layout_files catches a source file missing from the README Layout block");
        fs::remove(extra, ec);
        bool layout_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "layout_files" && c.ok) layout_ok = true;
        }
        check(layout_ok, "layout_files passes after removing the extra file");
        std::string rd = read_file(trepo / "README.md");
        const std::string good_rd = rd;
        const std::string entry = "src/math.hpp";
        const std::size_t mpos = rd.find(entry);
        if (mpos != std::string::npos) rd.replace(mpos, entry.size(), "src/missing_math.hpp");
        write_file(trepo / "README.md", rd);
        bool missing_failed = false;
        std::string mdetail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "layout_files" && !c.ok) {
                missing_failed = true;
                mdetail = c.detail;
            }
        }
        check(missing_failed && mdetail.find("missing src/missing_math.hpp") != std::string::npos,
              "layout_files catches a Layout path that does not exist");
        write_file(trepo / "README.md", good_rd);
    }
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string good_rd = rd;
        const std::string token = "`layout_files`";
        check(rd.find(token) != std::string::npos, "README lists the layout_files check");
        if (rd.find(token) != std::string::npos) {
            rd.replace(rd.find(token), token.size(), "`layout_file`");
        }
        write_file(trepo / "README.md", rd);
        bool names_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_check_names" && !c.ok) names_failed = true;
        }
        check(names_failed, "readme_agent_check_names catches a missing check name");
        const auto dc = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* nc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_readme_agent_check_names") nc = &c;
        }
        check(nc != nullptr, "decide emits sync_readme_agent_check_names");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = nc ? act(*nc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / "README.md") == rd,
              "dry-run check names fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = nc ? act(*nc, aopt) : AgentActionResult{};
        bool names_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_check_names" && c.ok) names_ok = true;
        }
        check(fixed.ok && fixed.changed && names_ok &&
                  read_file(trepo / "README.md").find(token) != std::string::npos,
              "sync_readme_agent_check_names restores the missing check name");
        const AgentActionResult again = nc ? act(*nc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_readme_agent_check_names is idempotent");

        std::string no_line = good_rd;
        const std::size_t cp = no_line.find("Checks:");
        if (cp != std::string::npos) {
            const std::size_t ls = no_line.rfind('\n', cp);
            const std::size_t from = ls == std::string::npos ? cp : ls + 1;
            const std::size_t le = no_line.find('\n', cp);
            no_line.erase(from, (le == std::string::npos ? no_line.size() : le + 1) - from);
        }
        write_file(trepo / "README.md", no_line);
        bool no_line_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_check_names" && !c.ok) no_line_failed = true;
        }
        const auto dc2 = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* nc2 = nullptr;
        for (const AgentCandidate& c : dc2) {
            if (c.kind == "sync_readme_agent_check_names") nc2 = &c;
        }
        const AgentActionResult added = nc2 ? act(*nc2, aopt) : AgentActionResult{};
        bool added_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_check_names" && c.ok) added_ok = true;
        }
        check(no_line_failed && added.ok && added.changed && added_ok &&
                  read_file(trepo / "README.md").find("Checks:") != std::string::npos,
              "sync_readme_agent_check_names adds a new Checks line when missing");
        write_file(trepo / "README.md", good_rd);
    }

    // ---- 1.49.0: memory_history_match check and history repair ----
    restore_repo();
    {
        const fs::path hist_mem = tmp / "history-memory.json";
        AgentMemory hm;
        AgentCandidate hv;
        hv.id = "sync_readme_version:README.md";
        hv.kind = "sync_readme_version";
        hv.context = "README.md";
        AgentCandidate ho = hv;
        ho.id = "refresh_offsets:offsets.json";
        ho.kind = "refresh_offsets";
        ho.context = "offsets.json";
        apply_learning(hm, hv, {true, true, "win 1"}, "2026-12-29T20:00:00Z");
        apply_learning(hm, hv, {true, true, "win 2"}, "2026-12-29T20:01:00Z");
        apply_learning(hm, ho, {false, false, "fail 1"}, "2026-12-29T20:02:00Z");
        apply_learning(hm, ho, {false, false, "fail 2"}, "2026-12-29T20:03:00Z");
        std::string herr;
        save_agent_memory(hist_mem, hm, herr);
        bool hist_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now, hist_mem).checks) {
            if (c.name == "memory_history_match") hist_ok = c.ok;
        }
        check(hist_ok, "memory_history_match passes on a clean memory");
        nlohmann::json hj = nlohmann::json::parse(read_file(hist_mem));
        hj["stats"]["sync_readme_version"]["wins"] = 1;
        hj["contexts"]["sync_readme_version|README.md"]["tries"] = 1;
        hj["contexts"]["sync_readme_version|README.md"]["wins"] = 1;
        hj["blocked"] = nlohmann::json::array();
        hj["blocked"].push_back({{"kind", "sync_readme_config"},
                                 {"context", "README.md"},
                                 {"failures", 2},
                                 {"since", fixed_now},
                                 {"cooldown_min", 30},
                                 {"cooldown_until", "2026-12-29T20:33:00Z"}});
        write_file(hist_mem, hj.dump(2));
        bool hist_failed = false;
        std::string hdetail;
        for (const AgentCheck& c : observe(trepo, fixed_now, hist_mem).checks) {
            if (c.name == "memory_history_match" && !c.ok) {
                hist_failed = true;
                hdetail = c.detail;
            }
        }
        check(hist_failed &&
                  hdetail.find("stats sync_readme_version does not match history") !=
                      std::string::npos &&
                  hdetail.find("context sync_readme_version|README.md does not match history") !=
                      std::string::npos &&
                  hdetail.find("has no failure streak in history") != std::string::npos &&
                  hdetail.find("not blocked") != std::string::npos,
              "memory_history_match catches stats, contexts and block drift");
        const auto hdc = decide(observe(trepo, fixed_now, hist_mem), AgentMemory{});
        const AgentCandidate* hrep = nullptr;
        for (const AgentCandidate& c : hdc) {
            if (c.kind == "repair_memory") hrep = &c;
        }
        check(hrep != nullptr, "decide emits repair_memory on history drift");
        AgentOptions haopt;
        haopt.root = trepo;
        haopt.memory_path = hist_mem;
        haopt.dry_run = true;
        const AgentActionResult hdry = hrep ? act(*hrep, haopt) : AgentActionResult{};
        AgentMemory still;
        std::string lerr4;
        check(hdry.ok && hdry.changed && load_agent_memory(hist_mem, still, lerr4) &&
                  still.stats["sync_readme_version"].wins == 1 && still.blocked.size() == 1 &&
                  still.blocked[0].kind == "sync_readme_config",
              "dry-run history repair does not write");
        haopt.dry_run = false;
        const AgentActionResult hfix = hrep ? act(*hrep, haopt) : AgentActionResult{};
        AgentMemory repaired;
        bool hist_ok2 = false;
        for (const AgentCheck& c : observe(trepo, fixed_now, hist_mem).checks) {
            if (c.name == "memory_history_match" && c.ok) hist_ok2 = true;
        }
        check(hfix.ok && hfix.changed && hist_ok2 &&
                  load_agent_memory(hist_mem, repaired, lerr4) &&
                  repaired.stats["sync_readme_version"].wins == 2 &&
                  repaired.stats["refresh_offsets"].losses == 2 &&
                  repaired.stats["refresh_offsets"].streak == 2 &&
                  repaired.contexts["sync_readme_version|README.md"].wins == 2 &&
                  repaired.blocked.size() == 1 &&
                  repaired.blocked[0].kind == "refresh_offsets" &&
                  repaired.blocked[0].failures == 2 &&
                  repaired.blocked[0].since == "2026-12-29T20:02:00Z" &&
                  repaired.blocked[0].cooldown_min == kAgentSlowCooldownMinutes &&
                  repaired.blocked[0].cooldown_until == "2026-12-29T21:03:00Z",
              "repair_memory rebuilds stats, contexts and blocks from history");
        const AgentActionResult hagain = hrep ? act(*hrep, haopt) : AgentActionResult{};
        check(hagain.ok && !hagain.changed, "history repair is idempotent");
        AgentMemory full;
        for (int i = 0; i < 200; ++i) {
            apply_learning(full, hv, {true, true, "ok"}, fixed_now);
        }
        full.stats["sync_readme_version"].wins = 1;
        const fs::path full_mem = tmp / "full-history-memory.json";
        save_agent_memory(full_mem, full, herr);
        bool full_ok = false;
        std::string full_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now, full_mem).checks) {
            if (c.name == "memory_history_match") {
                full_ok = c.ok;
                full_detail = c.detail;
            }
        }
        check(full_ok && full_detail.find("row cap") != std::string::npos,
              "memory_history_match skips counts when history is at the cap");
        // A real cycle with repair_memory keeps the repair after learn saves.
        const fs::path cycle_repair_mem = tmp / "cycle-repair-memory.json";
        nlohmann::json cj = nlohmann::json::parse(read_file(hist_mem));
        cj["contexts"]["sync_readme_version|README.md"]["tries"] = 1;
        cj["contexts"]["sync_readme_version|README.md"]["wins"] = 1;
        cj["blocked"] = nlohmann::json::array();
        write_file(cycle_repair_mem, cj.dump(2));
        AgentOptions cropt;
        cropt.root = trepo;
        cropt.memory_path = cycle_repair_mem;
        cropt.now = fixed_now;
        const AgentCycleReport crep = run_cycle(cropt);
        bool cycle_hist_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now, cycle_repair_mem).checks) {
            if (c.name == "memory_history_match" && c.ok) cycle_hist_ok = true;
        }
        AgentMemory cmem;
        std::string cmerr;
        check(crep.has_chosen && crep.chosen.kind == "repair_memory" && crep.result.ok &&
                  cycle_hist_ok && load_agent_memory(cycle_repair_mem, cmem, cmerr) &&
                  cmem.contexts["sync_readme_version|README.md"].wins == 2 &&
                  cmem.stats["repair_memory"].wins == 1 && cmem.history.size() == 5,
              "a real cycle keeps repair_memory changes after learn saves");
        fs::remove(hist_mem, ec);
        fs::remove(full_mem, ec);
        fs::remove(cycle_repair_mem, ec);
    }

    // ---- 1.50.0: offsets_fresh check and stale offsets decision ----
    restore_repo();
    {
        std::string off_text = read_file(trepo / "offsets.json");
        const std::string good_off = off_text;
        const std::string gen = "2026-12-29T17:53:46Z";
        check(off_text.find(gen) != std::string::npos, "offsets.json has the known generated time");
        if (off_text.find(gen) != std::string::npos) {
            off_text.replace(off_text.find(gen), gen.size(), "2026-01-01T00:00:00Z");
        }
        write_file(trepo / "offsets.json", off_text);
        bool fresh_failed = false, valid_ok = false;
        std::string fresh_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "offsets_valid") valid_ok = c.ok;
            if (c.name == "offsets_fresh" && !c.ok) {
                fresh_failed = true;
                fresh_detail = c.detail;
            }
        }
        check(valid_ok && fresh_failed &&
                  fresh_detail.find("days old (max 7)") != std::string::npos,
              "offsets_fresh catches an offsets file older than 7 days");
        const auto dc = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* rc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "refresh_offsets") rc = &c;
        }
        check(rc != nullptr && std::fabs(rc->base - 0.60) < 1e-9 &&
                  rc->reason.find("days old") != std::string::npos,
              "decide emits refresh_offsets from the offsets_fresh check");
        write_file(trepo / "offsets.json", good_off);
        bool fresh_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "offsets_fresh" && c.ok) fresh_ok = true;
        }
        check(fresh_ok, "offsets_fresh passes on the current offsets.json");
        write_file(trepo / "offsets.json", "{\"client\":{}}");
        bool invalid_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "offsets_fresh" && !c.ok &&
                c.detail.find("not valid") != std::string::npos) {
                invalid_failed = true;
            }
        }
        check(invalid_failed, "offsets_fresh fails when offsets.json does not load");
        write_file(trepo / "offsets.json", good_off);
    }
    restore_repo();

    // ---- 1.50.0: workflow_pins check ----
    {
        const fs::path bfile = trepo / ".github" / "workflows" / "build.yml";
        const std::string good_build = read_file(bfile);
        bool pins_ok = false;
        std::string pins_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "workflow_pins") {
                pins_ok = c.ok;
                pins_detail = c.detail;
            }
        }
        check(pins_ok &&
                  pins_detail.find("2 workflows pinned to commit SHAs") != std::string::npos,
              "workflow_pins passes on pinned read-only workflows");
        std::string unpinned = good_build;
        const std::string sha = "actions/checkout@3d3c42e5aac5ba805825da76410c181273ba90b1";
        check(unpinned.find(sha) != std::string::npos, "build workflow pins checkout to a SHA");
        if (unpinned.find(sha) != std::string::npos) {
            unpinned.replace(unpinned.find(sha), sha.size(), "actions/checkout@v7");
        }
        write_file(bfile, unpinned);
        bool unpinned_failed = false;
        std::string unpinned_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "workflow_pins" && !c.ok) {
                unpinned_failed = true;
                unpinned_detail = c.detail;
            }
        }
        check(unpinned_failed &&
                  unpinned_detail.find("unpinned actions/checkout@v7") != std::string::npos,
              "workflow_pins catches an action tag that is not a commit SHA");
        write_file(bfile, good_build);
        std::string no_perms = good_build;
        const std::string perms = "permissions:\n  contents: read\n";
        if (no_perms.find(perms) != std::string::npos) {
            no_perms.replace(no_perms.find(perms), perms.size(), "");
        }
        write_file(bfile, no_perms);
        bool perms_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "workflow_pins" && !c.ok &&
                c.detail.find("no read-only permissions") != std::string::npos) {
                perms_failed = true;
            }
        }
        check(perms_failed, "workflow_pins catches missing read-only permissions");
        write_file(bfile, good_build + "\non: pull_request_target\n");
        bool target_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "workflow_pins" && !c.ok &&
                c.detail.find("pull_request_target") != std::string::npos) {
                target_failed = true;
            }
        }
        check(target_failed, "workflow_pins catches pull_request_target");
        write_file(bfile, good_build);
    }

    // ---- 1.50.0: readme_links check ----
    {
        bool links_ok = false;
        std::string links_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_links") {
                links_ok = c.ok;
                links_detail = c.detail;
            }
        }
        check(links_ok && links_detail.find("2 relative links resolve") != std::string::npos,
              "readme_links passes on the README links");
        std::string rd = read_file(trepo / "README.md");
        const std::string good_rd = rd;
        const std::string target = "docs/preview.png";
        check(rd.find(target) != std::string::npos, "README links the preview image");
        if (rd.find(target) != std::string::npos) {
            rd.replace(rd.find(target), target.size(), "docs/missing_preview.png");
        }
        write_file(trepo / "README.md", rd);
        bool missing_failed = false;
        std::string missing_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_links" && !c.ok) {
                missing_failed = true;
                missing_detail = c.detail;
            }
        }
        check(missing_failed &&
                  missing_detail.find("docs/missing_preview.png") != std::string::npos,
              "readme_links catches a broken relative link");
        write_file(trepo / "README.md", good_rd);
    }
    restore_repo();

    // ---- 1.50.0: readme_agent_learning check and action ----
    {
        const std::string want = agent_learning_line();
        check(want ==
                  "Learning: Laplace rate, 0.8 decay over 20 rows, 24 h half-life, 0.04 target "
                  "/ 0.02 kind failure streak penalty, 0.05 new-target explore bonus, "
                  "15/30/60 min cooldown up to 1440 min, 2 failures block.",
              "agent learning line matches the constants");
        std::string rd = read_file(trepo / "README.md");
        const std::string good_rd = rd;
        check(rd.find(want) != std::string::npos, "README states the learning line");
        std::string bad = rd;
        const std::size_t lp = bad.find(want);
        if (lp != std::string::npos) {
            bad.replace(lp, want.size(), "Learning: old constants.");
        }
        write_file(trepo / "README.md", bad);
        bool learning_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_learning" && !c.ok) learning_failed = true;
        }
        check(learning_failed, "readme_agent_learning catches a stale learning line");
        const auto dc = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* lc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_readme_agent_learning") lc = &c;
        }
        check(lc != nullptr && std::fabs(lc->base - 0.63) < 1e-9,
              "decide emits sync_readme_agent_learning");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = lc ? act(*lc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / "README.md") == bad,
              "dry-run learning line fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = lc ? act(*lc, aopt) : AgentActionResult{};
        bool learning_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_learning" && c.ok) learning_ok = true;
        }
        check(fixed.ok && fixed.changed && learning_ok &&
                  read_file(trepo / "README.md").find(want) != std::string::npos,
              "sync_readme_agent_learning replaces a stale learning line");
        const AgentActionResult again = lc ? act(*lc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_readme_agent_learning is idempotent");

        std::string no_line = good_rd;
        const std::size_t wl = no_line.find(want);
        if (wl != std::string::npos) {
            const std::size_t ls = no_line.rfind('\n', wl);
            const std::size_t from = ls == std::string::npos ? wl : ls + 1;
            const std::size_t le = no_line.find('\n', wl);
            no_line.erase(from, (le == std::string::npos ? no_line.size() : le + 1) - from);
        }
        write_file(trepo / "README.md", no_line);
        bool no_line_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_learning" && !c.ok) no_line_failed = true;
        }
        const auto dc2 = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* lc2 = nullptr;
        for (const AgentCandidate& c : dc2) {
            if (c.kind == "sync_readme_agent_learning") lc2 = &c;
        }
        const AgentActionResult added = lc2 ? act(*lc2, aopt) : AgentActionResult{};
        bool added_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "readme_agent_learning" && c.ok) added_ok = true;
        }
        check(no_line_failed && added.ok && added.changed && added_ok &&
                  read_file(trepo / "README.md").find(want) != std::string::npos,
              "sync_readme_agent_learning adds the learning line when missing");
        write_file(trepo / "README.md", good_rd);
    }
    restore_repo();

    // ---- 1.50.0: failure-streak penalty, win streaks and hot cooldowns ----
    {
        AgentMemory pm;
        AgentCandidate pc;
        pc.id = "sync_readme_config:README.md";
        pc.kind = "sync_readme_config";
        pc.context = "README.md";
        apply_learning(pm, pc, {true, true, "win 1"}, "2026-12-29T20:00:00Z");
        apply_learning(pm, pc, {true, true, "win 2"}, "2026-12-29T20:01:00Z");
        check(pm.stats["sync_readme_config"].win_streak == 2 &&
                  pm.contexts["sync_readme_config|README.md"].win_streak == 2,
              "wins grow the kind and target win streaks");
        apply_learning(pm, pc, {false, false, "loss 1"}, "2026-12-29T20:02:00Z");
        const AgentStats ps1 = pm.contexts["sync_readme_config|README.md"];
        const double krate = agent_rate(pm, pc.kind);
        const double crate = agent_context_rate(pm, pc.kind, pc.context);
        const double recent = agent_recent_rate(pm, pc.kind, pc.context);
        const double cw = 0.5 * agent_confidence(ps1);
        const double blend1 = cw * crate + (1.0 - cw - 0.2) * krate + 0.2 * recent;
        check(ps1.streak == 1 && ps1.win_streak == 0 &&
                  std::fabs(agent_effective_rate(pm, pc.kind, pc.context) -
                            (blend1 - kAgentFailureStreakPenalty -
                             kAgentKindFailureStreakPenalty)) < 1e-9,
              "one recent failure lowers the effective rate by the penalty");
        apply_learning(pm, pc, {false, false, "loss 2"}, "2026-12-29T20:03:00Z");
        const AgentStats ps2 = pm.contexts["sync_readme_config|README.md"];
        const double krate2 = agent_rate(pm, pc.kind);
        const double crate2 = agent_context_rate(pm, pc.kind, pc.context);
        const double recent2 = agent_recent_rate(pm, pc.kind, pc.context);
        const double cw2 = 0.5 * agent_confidence(ps2);
        const double blend2 = cw2 * crate2 + (1.0 - cw2 - 0.2) * krate2 + 0.2 * recent2;
        check(ps2.streak == 2 &&
                  std::fabs(agent_effective_rate(pm, pc.kind, pc.context) -
                            (blend2 - 2.0 * kAgentFailureStreakPenalty -
                             2.0 * kAgentKindFailureStreakPenalty)) < 1e-9,
              "two failures in a row double the penalty");
        apply_learning(pm, pc, {false, false, "loss 3"}, "2026-12-29T20:04:00Z");
        const AgentStats ps3 = pm.contexts["sync_readme_config|README.md"];
        const double krate3 = agent_rate(pm, pc.kind);
        const double crate3 = agent_context_rate(pm, pc.kind, pc.context);
        const double recent3 = agent_recent_rate(pm, pc.kind, pc.context);
        const double cw3 = 0.5 * agent_confidence(ps3);
        const double blend3 = cw3 * crate3 + (1.0 - cw3 - 0.2) * krate3 + 0.2 * recent3;
        check(ps3.streak == 3 &&
                  std::fabs(agent_effective_rate(pm, pc.kind, pc.context) -
                            std::max(0.0, blend3 - 2.0 * kAgentFailureStreakPenalty -
                                              2.0 * kAgentKindFailureStreakPenalty)) < 1e-9,
              "the failure penalty caps at two failures");

        const fs::path wmem = tmp / "win-streak-memory.json";
        std::string werr;
        AgentMemory wm2;
        apply_learning(wm2, pc, {true, true, "win 1"}, "2026-12-29T20:00:00Z");
        apply_learning(wm2, pc, {true, true, "win 2"}, "2026-12-29T20:01:00Z");
        apply_learning(wm2, pc, {true, true, "win 3"}, "2026-12-29T20:02:00Z");
        check(save_agent_memory(wmem, wm2, werr), "memory with win streaks saves");
        AgentMemory wm3;
        check(load_agent_memory(wmem, wm3, werr) &&
                  wm3.stats["sync_readme_config"].win_streak == 3 &&
                  wm3.contexts["sync_readme_config|README.md"].win_streak == 3,
              "win streaks round trip through the memory file");
        nlohmann::json wj = nlohmann::json::parse(read_file(wmem));
        wj["stats"]["sync_readme_config"]["win_streak"] = -2;
        wj["contexts"]["sync_readme_config|README.md"]["win_streak"] = -1;
        write_file(wmem, wj.dump(2));
        bool neg_failed = false;
        std::string neg_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now, wmem).checks) {
            if (c.name == "memory_health" && !c.ok) {
                neg_failed = true;
                neg_detail = c.detail;
            }
        }
        check(neg_failed && neg_detail.find("negative streak") != std::string::npos,
              "memory_health catches a negative win streak");
        const auto wdc = decide(observe(trepo, fixed_now, wmem), AgentMemory{});
        const AgentCandidate* wrc = nullptr;
        for (const AgentCandidate& c : wdc) {
            if (c.kind == "repair_memory") wrc = &c;
        }
        AgentOptions wopt;
        wopt.root = trepo;
        wopt.memory_path = wmem;
        const AgentActionResult wfix = wrc ? act(*wrc, wopt) : AgentActionResult{};
        AgentMemory wrepaired;
        bool w_hist_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now, wmem).checks) {
            if (c.name == "memory_history_match" && c.ok) w_hist_ok = true;
        }
        check(wfix.ok && wfix.changed && w_hist_ok &&
                  load_agent_memory(wmem, wrepaired, werr) &&
                  wrepaired.stats["sync_readme_config"].win_streak == 3 &&
                  wrepaired.contexts["sync_readme_config|README.md"].win_streak == 3,
              "repair_memory rebuilds win streaks from the history");

        AgentMemory hot;
        AgentCandidate hc;
        hc.id = "refresh_offsets:offsets.json";
        hc.kind = "refresh_offsets";
        hc.context = "offsets.json";
        for (int i = 0; i < 4; ++i) {
            apply_learning(hot, hc, {false, false, "loss"},
                           "2026-12-29T20:0" + std::to_string(i) + ":00Z");
        }
        for (int i = 0; i < 2; ++i) {
            apply_learning(hot, hc, {true, true, "win"},
                           "2026-12-29T20:1" + std::to_string(i) + ":00Z");
        }
        check(hot.contexts["refresh_offsets|offsets.json"].win_streak == 2 &&
                  agent_initial_cooldown(hot, hc.kind, hc.context) == kAgentFastCooldownMinutes,
              "a hot target streak overrides the weak target cooldown");
        AgentMemory hot_kind;
        AgentCandidate hk = hc;
        hk.id = "sync_readme_selftest:README.md";
        hk.kind = "sync_readme_selftest";
        hk.context = "README.md";
        for (int i = 0; i < 5; ++i) {
            apply_learning(hot_kind, hk, {false, false, "loss"},
                           "2026-12-29T20:0" + std::to_string(i) + ":00Z");
        }
        for (int i = 0; i < 3; ++i) {
            apply_learning(hot_kind, hk, {true, true, "win"},
                           "2026-12-29T20:1" + std::to_string(i) + ":00Z");
        }
        check(hot_kind.stats["sync_readme_selftest"].win_streak == 3 &&
                  agent_initial_cooldown(hot_kind, hk.kind, "other.md") ==
                      kAgentFastCooldownMinutes,
              "a hot kind streak gives the fast cooldown to untried targets");

        AgentMemory longm;
        for (int i = 0; i < 25; ++i) {
            AgentHistoryEntry e;
            e.ts = "2026-12-29T20:00:00Z";
            e.kind = "sync_readme_config";
            e.context = "README.md";
            e.ok = i >= 5;
            longm.history.push_back(e);
        }
        longm.stats["sync_readme_config"] = AgentStats{20, 5, 25, "2026-12-29T20:00:00Z", 0, 20};
        longm.contexts["sync_readme_config|README.md"] =
            AgentStats{20, 5, 25, "2026-12-29T20:00:00Z", 0, 20};
        const fs::path lmem = tmp / "recent-status-memory.json";
        std::string lmem_err;
        save_agent_memory(lmem, longm, lmem_err);
        const AgentStatus lst = wraith::status(lmem);
        check(lst.recent_rows == 20 && std::fabs(lst.recent_hit_rate - 1.0) < 1e-9 &&
                  lst.win_streak == 20,
              "status recent hit rate covers the last 20 rows and the win streak");
        fs::remove(wmem, ec);
        fs::remove(lmem, ec);
    }

    // ---- 1.51.0: license, security doc and gitignore checks + sync_gitignore ----
    restore_repo();
    {
        bool license_ok = false, security_ok = false, ignore_ok = false;
        std::string ignore_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "license_match") license_ok = c.ok;
            if (c.name == "security_doc") security_ok = c.ok;
            if (c.name == "gitignore_rules") {
                ignore_ok = c.ok;
                ignore_detail = c.detail;
            }
        }
        check(license_ok && security_ok && ignore_ok &&
                  ignore_detail.find("8 ignore rules present") != std::string::npos,
              "license, security doc and gitignore checks pass on the temp copy");
        write_file(trepo / "LICENSE", "Apache License\n");
        bool license_failed = false;
        std::string license_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "license_match" && !c.ok) {
                license_failed = true;
                license_detail = c.detail;
            }
        }
        check(license_failed && license_detail.find("LICENSE is not MIT") != std::string::npos,
              "license_match catches a non-MIT license file");
        write_file(trepo / "LICENSE", pristine_license);
        std::string sec_bad = pristine_security;
        const std::string threat = "## Threat model";
        const std::size_t tp = sec_bad.find(threat);
        if (tp != std::string::npos) sec_bad.replace(tp, threat.size(), "## Notes");
        write_file(trepo / "SECURITY.md", sec_bad);
        bool sec_failed = false;
        std::string sec_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "security_doc" && !c.ok) {
                sec_failed = true;
                sec_detail = c.detail;
            }
        }
        check(sec_failed && sec_detail.find("Threat model") != std::string::npos,
              "security_doc catches a missing threat model section");
        write_file(trepo / "SECURITY.md", pristine_security);

        std::string gi = pristine_gitignore;
        const std::string rule = "*.exe\n";
        const std::size_t rp = gi.find(rule);
        if (rp != std::string::npos) gi.replace(rp, rule.size(), "");
        write_file(trepo / ".gitignore", gi);
        bool ignore_failed = false;
        std::string ignore_missing;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitignore_rules" && !c.ok) {
                ignore_failed = true;
                ignore_missing = c.detail;
            }
        }
        check(ignore_failed && ignore_missing.find("*.exe") != std::string::npos,
              "gitignore_rules catches a missing build rule");
        const auto dc = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* gc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_gitignore") gc = &c;
        }
        check(gc != nullptr && std::fabs(gc->base - 0.72) < 1e-9,
              "decide emits sync_gitignore");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = gc ? act(*gc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / ".gitignore") == gi,
              "dry-run gitignore fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = gc ? act(*gc, aopt) : AgentActionResult{};
        bool ignore_fixed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitignore_rules" && c.ok) ignore_fixed = true;
        }
        check(fixed.ok && fixed.changed && ignore_fixed &&
                  read_file(trepo / ".gitignore").find("*.exe\n") != std::string::npos,
              "sync_gitignore adds the missing rule");
        const AgentActionResult again = gc ? act(*gc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_gitignore is idempotent");

        fs::remove(trepo / ".gitignore", ec);
        bool missing_file_failed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitignore_rules" && !c.ok &&
                c.detail.find(".gitignore missing") != std::string::npos) {
                missing_file_failed = true;
            }
        }
        const auto dc2 = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* gc2 = nullptr;
        for (const AgentCandidate& c : dc2) {
            if (c.kind == "sync_gitignore") gc2 = &c;
        }
        const AgentActionResult created = gc2 ? act(*gc2, aopt) : AgentActionResult{};
        bool created_ok = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitignore_rules" && c.ok) created_ok = true;
        }
        check(missing_file_failed && created.ok && created.changed && created_ok &&
                  read_file(trepo / ".gitignore").find("build/\n") != std::string::npos,
              "sync_gitignore creates a missing .gitignore with every rule");
        write_file(trepo / ".gitignore", pristine_gitignore);
    }
    restore_repo();

    // ---- 1.51.0: kind failure-streak penalty and recent rates in status ----
    {
        AgentMemory km;
        AgentCandidate kc;
        kc.id = "refresh_offsets:offsets.json";
        kc.kind = "refresh_offsets";
        kc.context = "offsets.json";
        apply_learning(km, kc, {true, true, "win 1"}, "2026-12-29T20:00:00Z");
        apply_learning(km, kc, {true, true, "win 2"}, "2026-12-29T20:01:00Z");
        apply_learning(km, kc, {false, false, "loss 1"}, "2026-12-29T20:02:00Z");
        apply_learning(km, kc, {false, false, "loss 2"}, "2026-12-29T20:03:00Z");
        const double kind_rate = agent_rate(km, kc.kind);
        const double untried_recent = agent_recent_rate(km, kc.kind, "new-target");
        const double expected = 0.6 * kind_rate + 0.4 * untried_recent -
                                2.0 * kAgentKindFailureStreakPenalty + kAgentExploreBonus;
        check(km.stats[kc.kind].streak == 2 &&
                  std::fabs(agent_effective_rate(km, kc.kind, "new-target") - expected) < 1e-9,
              "a failing kind lowers the rate of an untried target");
        apply_learning(km, kc, {false, false, "loss 3"}, "2026-12-29T20:04:00Z");
        const double kind_rate3 = agent_rate(km, kc.kind);
        const double untried_recent3 = agent_recent_rate(km, kc.kind, "new-target");
        const double expected3 = 0.6 * kind_rate3 + 0.4 * untried_recent3 -
                                 2.0 * kAgentKindFailureStreakPenalty + kAgentExploreBonus;
        check(km.stats[kc.kind].streak == 3 &&
                  std::fabs(agent_effective_rate(km, kc.kind, "new-target") - expected3) < 1e-9,
              "the kind failure penalty caps at two failures");
        apply_learning(km, kc, {true, true, "win 3"}, "2026-12-29T20:05:00Z");
        const double kind_rate4 = agent_rate(km, kc.kind);
        const double untried_recent4 = agent_recent_rate(km, kc.kind, "new-target");
        check(km.stats[kc.kind].streak == 0 &&
                  std::fabs(agent_effective_rate(km, kc.kind, "new-target") -
                            (0.6 * kind_rate4 + 0.4 * untried_recent4 + kAgentExploreBonus)) <
                      1e-9,
              "a success resets the kind failure penalty");

        AgentMemory sm;
        sm.stats["sync_readme_config"] = AgentStats{4, 2, 6, fixed_now, 0, 0};
        sm.contexts["sync_readme_config|README.md"] = AgentStats{4, 2, 6, fixed_now, 0, 0};
        AgentHistoryEntry he;
        he.ts = fixed_now;
        he.kind = "sync_readme_config";
        he.context = "README.md";
        he.ok = true;
        he.detail = "recent win";
        sm.history.push_back(he);
        const fs::path smem2 = tmp / "status-recent-memory.json";
        std::string serr3;
        save_agent_memory(smem2, sm, serr3);
        const AgentStatus sst = wraith::status(smem2);
        const std::string st_text2 = agent_status_text(sst);
        check(st_text2.find("recent 67%") != std::string::npos &&
                  st_text2.find("confidence 75%") != std::string::npos,
              "status text shows the recent rate per kind and target");
        const auto sj2 = nlohmann::json::parse(agent_status_json(sst), nullptr, false);
        check(!sj2.is_discarded() &&
                  std::fabs(sj2["per_kind"]["sync_readme_config"]["recent_rate"].get<double>() -
                            2.0 / 3.0) < 1e-9 &&
                  std::fabs(
                      sj2["contexts"]["sync_readme_config|README.md"]["recent_rate"].get<double>() -
                      2.0 / 3.0) < 1e-9,
              "status JSON shows the recent rate per kind and target");
        fs::remove(smem2, ec);
    }

    // ---- 1.52.0: gitattributes rules, research coverage and explore bonus ----
    restore_repo();
    {
        bool attr_ok = false, cov_ok = false;
        std::string attr_detail, cov_detail;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitattributes_rules") {
                attr_ok = c.ok;
                attr_detail = c.detail;
            }
            if (c.name == "research_coverage") {
                cov_ok = c.ok;
                cov_detail = c.detail;
            }
        }
        check(attr_ok && attr_detail.find("4 line-ending rules present") != std::string::npos &&
                  cov_ok &&
                  cov_detail.find("changelog versions have research docs") != std::string::npos,
              "gitattributes and research coverage checks pass on the temp copy");
        std::string ga = pristine_gitattributes;
        const std::string rule = "*.vcxproj text eol=crlf\n";
        const std::size_t rp = ga.find(rule);
        if (rp != std::string::npos) ga.replace(rp, rule.size(), "");
        write_file(trepo / ".gitattributes", ga);
        bool attr_failed = false;
        std::string attr_missing;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitattributes_rules" && !c.ok) {
                attr_failed = true;
                attr_missing = c.detail;
            }
        }
        check(attr_failed && attr_missing.find("*.vcxproj text eol=crlf") != std::string::npos,
              "gitattributes_rules catches a missing line-ending rule");
        const auto dc = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* gc = nullptr;
        for (const AgentCandidate& c : dc) {
            if (c.kind == "sync_gitattributes") gc = &c;
        }
        check(gc != nullptr && std::fabs(gc->base - 0.71) < 1e-9 &&
                  gc->context == ".gitattributes",
              "decide emits sync_gitattributes");
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.dry_run = true;
        const AgentActionResult dry = gc ? act(*gc, aopt) : AgentActionResult{};
        check(dry.ok && dry.changed && read_file(trepo / ".gitattributes") == ga,
              "dry-run gitattributes fix does not write");
        aopt.dry_run = false;
        const AgentActionResult fixed = gc ? act(*gc, aopt) : AgentActionResult{};
        bool attr_fixed = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitattributes_rules" && c.ok) attr_fixed = true;
        }
        check(fixed.ok && fixed.changed && attr_fixed &&
                  read_file(trepo / ".gitattributes").find(rule) != std::string::npos,
              "sync_gitattributes adds the missing line-ending rule");
        const AgentActionResult again = gc ? act(*gc, aopt) : AgentActionResult{};
        check(again.ok && !again.changed, "sync_gitattributes is idempotent");

        fs::remove(trepo / ".gitattributes", ec);
        bool attr_missing_file = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitattributes_rules" && !c.ok &&
                c.detail.find(".gitattributes missing") != std::string::npos) {
                attr_missing_file = true;
            }
        }
        const auto dc2 = decide(observe(trepo, fixed_now), AgentMemory{});
        const AgentCandidate* gc2 = nullptr;
        for (const AgentCandidate& c : dc2) {
            if (c.kind == "sync_gitattributes") gc2 = &c;
        }
        const AgentActionResult created = gc2 ? act(*gc2, aopt) : AgentActionResult{};
        bool attr_created = false;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "gitattributes_rules" && c.ok) attr_created = true;
        }
        check(attr_missing_file && created.ok && created.changed && attr_created &&
                  read_file(trepo / ".gitattributes").find("* text=auto eol=lf\n") !=
                      std::string::npos,
              "sync_gitattributes creates a missing .gitattributes with every rule");
        write_file(trepo / ".gitattributes", pristine_gitattributes);

        fs::remove(trepo / "docs" / "research" / (real.version + ".md"), ec);
        bool cov_failed = false;
        std::string cov_missing;
        for (const AgentCheck& c : observe(trepo, fixed_now).checks) {
            if (c.name == "research_coverage" && !c.ok) {
                cov_failed = true;
                cov_missing = c.detail;
            }
        }
        check(cov_failed &&
                  cov_missing.find("docs/research/" + real.version + ".md") != std::string::npos,
              "research_coverage catches a missing research doc");
        write_file(trepo / "docs" / "research" / (real.version + ".md"), pristine_research);

        AgentMemory xm;
        AgentCandidate xc;
        xc.id = "refresh_offsets:offsets.json";
        xc.kind = "refresh_offsets";
        xc.context = "offsets.json";
        apply_learning(xm, xc, {true, true, "win 1"}, "2026-12-29T20:00:00Z");
        apply_learning(xm, xc, {false, false, "loss 1"}, "2026-12-29T20:01:00Z");
        const double x_kind = agent_rate(xm, xc.kind);
        const double x_recent = agent_recent_rate(xm, xc.kind, "new.json");
        const double x_base =
            0.6 * x_kind + 0.4 * x_recent - kAgentKindFailureStreakPenalty;
        const double x_expected = x_base + kAgentExploreBonus;
        check(std::fabs(agent_effective_rate(xm, xc.kind, "new.json") - x_expected) < 1e-9 &&
                  std::fabs(agent_effective_rate(xm, xc.kind, "new.json") - x_base -
                            kAgentExploreBonus) < 1e-9 &&
                  std::fabs(kAgentExploreBonus - 0.05) < 1e-9,
              "an untried target gets the 0.05 exploration bonus");
        check(std::fabs(agent_effective_rate(AgentMemory{}, xc.kind, "new.json") - 0.5) < 1e-9,
              "an untried kind keeps the 0.5 prior without the exploration bonus");
        const AgentStats xctx = xm.contexts["refresh_offsets|offsets.json"];
        const double x_cw = 0.5 * agent_confidence(xctx);
        const double tried_expected =
            x_cw * agent_context_rate(xm, xc.kind, xc.context) +
            (1.0 - x_cw - 0.2) * x_kind + 0.2 * agent_recent_rate(xm, xc.kind, xc.context) -
            kAgentFailureStreakPenalty - kAgentKindFailureStreakPenalty;
        check(std::fabs(agent_effective_rate(xm, xc.kind, xc.context) - tried_expected) < 1e-9,
              "a tried target does not get the exploration bonus");
        AgentObservation xo;
        xo.timestamp = "2026-12-29T20:02:00Z";
        xo.version_cmake = "1.52.0";
        xo.version_header = "1.52.0";
        AgentCheck xoff;
        xoff.name = "offsets_valid";
        xoff.ok = false;
        xo.checks.push_back(xoff);
        const auto xd = decide(xo, xm);
        const AgentCandidate* xoff_cand = nullptr;
        for (const AgentCandidate& c : xd) {
            if (c.kind == "refresh_offsets") xoff_cand = &c;
        }
        check(xoff_cand != nullptr &&
                  std::fabs(xoff_cand->score -
                            0.90 * (0.25 + 0.75 * agent_effective_rate(
                                                     xm, xc.kind, xc.context, xo.timestamp))) < 1e-9,
              "decide scores tried targets with the effective rate");
    }
    restore_repo();

    // ---- dry-run cycle ----
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string up = "update " + ver + " ready";
        if (rd.find(up) != std::string::npos) rd.replace(rd.find(up), up.size(), "update 0.0.1 ready");
        write_file(trepo / "README.md", rd);
        const fs::path dry_mem = tmp / "dry-memory.json";
        fs::remove(dry_mem, ec);
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.memory_path = dry_mem;
        aopt.dry_run = true;
        aopt.now = fixed_now;
        const AgentCycleReport rep = run_cycle(aopt);
        check(rep.has_chosen && rep.chosen.kind == "sync_readme_version",
              "dry-run cycle picks the README version fix");
        check(rep.result.ok && !rep.result.changed &&
                  rep.result.detail.find("dry run: would") == 0,
              "dry-run cycle reports what it would do");
        check(!fs::exists(dry_mem), "dry-run cycle does not write memory");
        check(read_file(trepo / "README.md") == rd, "dry-run cycle does not change README");
        check(rep.memory.history.empty() && rep.memory.stats.empty() &&
                  rep.memory.cycles == 0 && rep.memory.idle_cycles == 0,
              "dry-run cycle does not learn or count cycles");
        check(rep.report_line == "agent: Update README version mentions to " + ver +
                                     " \u00B7 hit rate 0% (0/0) \u00B7 0 blocked",
              "dry-run cycle report line");
    }

    // ---- real cycle, memory persists across runs ----
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string up = "update " + ver + " ready";
        if (rd.find(up) != std::string::npos) rd.replace(rd.find(up), up.size(), "update 0.0.1 ready");
        write_file(trepo / "README.md", rd);
        const fs::path cycle_mem = tmp / "cycle-memory.json";
        fs::remove(cycle_mem, ec);
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.memory_path = cycle_mem;
        aopt.now = fixed_now;
        const AgentCycleReport rep = run_cycle(aopt);
        check(rep.has_chosen && rep.chosen.kind == "sync_readme_version",
              "real cycle picks the README version fix");
        check(rep.result.ok && rep.result.changed, "real cycle applies the fix");
        check(fs::exists(cycle_mem), "real cycle writes the memory file");
        check(rep.report_line == "agent: Update README version mentions to " + ver +
                                     " \u00B7 hit rate 100% (1/1) \u00B7 0 blocked",
              "real cycle report line after a win");
        AgentMemory cm;
        std::string cerr;
        check(load_agent_memory(cycle_mem, cm, cerr) &&
                  cm.stats["sync_readme_version"].wins == 1 &&
                  cm.stats["sync_readme_version"].tries == 1 && cm.history.size() == 1 &&
                  cm.history.back().ok && cm.history.back().kind == "sync_readme_version",
              "real cycle saves the decision and outcome");
        check(cm.cycles == 1 && cm.idle_cycles == 0 &&
                  cm.last_observe.checks_total == 28 &&
                  cm.last_observe.checks_ok == 27 && cm.last_observe.observe_ms >= 0.0,
              "real cycle counts cycles and saves the observe time");
        check(agent_panel_line(cm) ==
                  "agent: sync_readme_version \u00B7 hit rate 100% (1/1) \u00B7 0 blocked",
              "panel line after the real cycle");
        check(read_file(trepo / "README.md").find("update " + ver + " ready") != std::string::npos,
              "real cycle fixed README on disk");

        const AgentCycleReport rep2 = run_cycle(aopt);
        check(!rep2.has_chosen && rep2.result.detail == "nothing to do",
              "second cycle has nothing to do");
        check(rep2.report_line == "agent: nothing to do \u00B7 hit rate 100% (1/1) \u00B7 0 blocked",
              "second cycle report line");
        AgentMemory cm2;
        check(load_agent_memory(cycle_mem, cm2, cerr) && cm2.history.size() == 1 &&
                  cm2.stats["sync_readme_version"].wins == 1 && cm2.cycles == 2 &&
                  cm2.idle_cycles == 1,
              "memory persists across runs and counts idle cycles");

        std::string rd2 = read_file(trepo / "README.md");
        const std::string good = "**" + std::to_string(real.readme_selftest) + " checks";
        if (rd2.find(good) != std::string::npos) rd2.replace(rd2.find(good), good.size(), "**1234 checks");
        write_file(trepo / "README.md", rd2);
        const AgentCycleReport rep3 = run_cycle(aopt);
        check(rep3.has_chosen && rep3.chosen.kind == "sync_readme_selftest" && rep3.result.ok,
              "third cycle picks the selftest fix");
        AgentMemory cm3;
        check(load_agent_memory(cycle_mem, cm3, cerr) &&
                  cm3.stats.size() == 2 && cm3.stats["sync_readme_selftest"].wins == 1 &&
                  agent_total_wins(cm3) == 2 && agent_total_tries(cm3) == 2 &&
                  std::fabs(agent_hit_rate(cm3) - 1.0) < 1e-9 && cm3.history.size() == 2 &&
                  cm3.cycles == 3 && cm3.idle_cycles == 1,
              "memory accumulates both kinds across runs");
    }

    // ---- 1.47.0: blocked top action -> lower-ranked explored; cooldown probe ----
    restore_repo();
    {
        std::string rd = read_file(trepo / "README.md");
        const std::string up = "update " + ver + " ready";
        if (rd.find(up) != std::string::npos) rd.replace(rd.find(up), up.size(), "update 0.0.1 ready");
        write_file(trepo / "README.md", rd);
        write_file(trepo / "offsets.json", "{\"client\":{}}");
        const fs::path ex_mem = tmp / "explore-memory.json";
        AgentMemory em;
        AgentCandidate off;
        off.id = "refresh_offsets:offsets.json";
        off.kind = "refresh_offsets";
        off.context = "offsets.json";
        off.title = "Regenerate offsets.json from the dumper";
        off.base = 0.90;
        off.score = 0.90 * 0.625;
        for (int i = 0; i < 8; ++i) {
            apply_learning(em, off, {true, true, "ok"}, "2026-12-29T19:0" + std::to_string(i) + ":00Z");
        }
        apply_learning(em, off, {false, false, "one"}, "2026-12-29T20:00:00Z");
        apply_learning(em, off, {false, false, "two"}, "2026-12-29T20:01:00Z");
        std::string eerr;
        save_agent_memory(ex_mem, em, eerr);
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.memory_path = ex_mem;
        aopt.now = "2026-12-29T20:10:00Z";
        aopt.allow_commands = false;
        const AgentCycleReport rep = run_cycle(aopt);
        check(rep.has_chosen && rep.chosen.kind == "sync_readme_version" && rep.explored &&
                  rep.skipped_blocked == 1 && !rep.retried_after_cooldown,
              "blocked top action makes the cycle explore the next ranked action");
        check(rep.result.ok && rep.result.changed, "the explored action fixes the README version");
        check(rep.report_line.find("1 blocked") != std::string::npos,
              "explored cycle line keeps the blocked count");
        AgentMemory em2;
        check(load_agent_memory(ex_mem, em2, eerr) && !em2.history.empty() &&
                  em2.history.back().explored && !em2.history.back().probe &&
                  em2.history.back().kind == "sync_readme_version" && em2.blocked.size() == 1 &&
                  em2.stats["sync_readme_version"].wins == 1 &&
                  em2.last_observe.ts == "2026-12-29T20:10:00Z" &&
                  em2.last_observe.checks_total == 28 && em2.last_observe.checks_ok == 25 &&
                  em2.cycles == 1 && em2.idle_cycles == 0,
              "the cycle records exploration and the observation in memory");
        write_file(trepo / "offsets.json", "{\"client\":{}}");
        AgentOptions aopt2;
        aopt2.root = trepo;
        aopt2.memory_path = ex_mem;
        aopt2.now = "2026-12-29T20:35:00Z";
        aopt2.allow_commands = false;
        const AgentCycleReport rep2 = run_cycle(aopt2);
        check(rep2.has_chosen && rep2.chosen.kind == "refresh_offsets" &&
                  rep2.retried_after_cooldown && !rep2.explored && !rep2.result.ok,
              "after the cooldown the blocked action is probed once");
        AgentMemory em3;
        check(load_agent_memory(ex_mem, em3, eerr) && em3.blocked.size() == 1 &&
                  em3.blocked[0].failures == 3 && em3.blocked[0].cooldown_min == 30 &&
                  em3.blocked[0].cooldown_until == "2026-12-29T21:05:00Z" &&
                  em3.history.back().probe && !em3.history.back().ok,
              "a failed probe doubles the reliable kind cooldown from 15 to 30 minutes");
        check(agent_is_blocked(em3, "refresh_offsets", "offsets.json", "2026-12-29T20:40:00Z"),
              "the doubled cooldown holds");
    }
    restore_repo();

    // ---- blocked candidate is skipped by run_cycle ----
    restore_repo();
    {
        write_file(trepo / "offsets.json", "{\"client\":{}}");
        const fs::path blocked_file = tmp / "blocked-memory.json";
        AgentMemory bmem;
        AgentCandidate bc;
        bc.id = "refresh_offsets:offsets.json";
        bc.kind = "refresh_offsets";
        bc.context = "offsets.json";
        bc.title = "Regenerate offsets.json from the dumper";
        bc.base = 0.90;
        bc.score = 0.90 * 0.625;
        apply_learning(bmem, bc, {false, false, "one"}, fixed_now);
        apply_learning(bmem, bc, {false, false, "two"}, fixed_now);
        std::string berr;
        save_agent_memory(blocked_file, bmem, berr);
        AgentOptions aopt;
        aopt.root = trepo;
        aopt.memory_path = blocked_file;
        aopt.now = fixed_now;
        aopt.allow_commands = false;
        const AgentCycleReport rep = run_cycle(aopt);
        check(!rep.has_chosen && rep.skipped_blocked == 1,
              "run_cycle skips an action blocked after two failures");
        check(rep.result.detail == "nothing to do", "blocked-only cycle does nothing");
        check(rep.report_line == "agent: nothing to do \u00B7 hit rate 0% (0/2) \u00B7 1 blocked",
              "blocked-only cycle report line");
        AgentMemory after;
        std::string aerr;
        check(load_agent_memory(blocked_file, after, aerr) && after.blocked.size() == 1 &&
                  after.history.size() == 2,
              "blocked cycle leaves the memory untouched");
    }
    restore_repo();

    // ---- real repo run cycle (memory in temp dir) ----
    {
        const fs::path repo_mem = tmp / "real-repo-memory.json";
        fs::remove(repo_mem, ec);
        AgentOptions aopt;
        aopt.root = repo;
        aopt.memory_path = repo_mem;
        aopt.now = fixed_now;
        aopt.dry_run = !all_ok;  // never edit the real repo if a check fails
        const AgentCycleReport rep = run_cycle(aopt);
        check(!rep.has_chosen && rep.result.detail == "nothing to do",
              "real repo cycle has nothing to do");
        check(fs::exists(repo_mem), "real repo cycle writes the memory file");
        AgentMemory rm;
        std::string rmerr;
        check(load_agent_memory(repo_mem, rm, rmerr) && rm.stats.empty() && rm.history.empty(),
              "real repo memory starts clean");
        check(rm.last_observe.ts == fixed_now &&
                  rm.last_observe.checks_total == static_cast<int>(rep.observation.checks.size()) &&
                  rm.last_observe.checks_ok == rm.last_observe.checks_total,
              "idle cycle keeps the observation in memory");
        check(rep.report_line == "agent: nothing to do \u00B7 hit rate 0% (0/0) \u00B7 0 blocked",
              "real repo cycle report line");
    }

    // ---- panel line, report line, status and JSON shapes ----
    {
        AgentMemory lm;
        lm.stats["sync_readme_config"] = AgentStats{4, 2, 6, fixed_now};
        lm.blocked.push_back(AgentBlocked{"refresh_offsets", "offsets.json", 2, fixed_now});
        lm.contexts["sync_readme_config|README.md"] = AgentStats{4, 2, 6, fixed_now, 0};
        lm.last_observe = AgentLastObserve{fixed_now, 13, 14, 12.4};
        lm.cycles = 5;
        lm.idle_cycles = 2;
        lm.history.push_back(
            AgentHistoryEntry{fixed_now, "sync_readme_config", "README.md", 0.6, true, "rewrote"});
        check(agent_panel_line(lm) ==
                  "agent: sync_readme_config \u00B7 hit rate 67% (4/6) \u00B7 1 blocked",
              "panel line format");
        check(agent_panel_line_w(lm) ==
                  L"agent: sync_readme_config \u00B7 hit rate 67% (4/6) \u00B7 1 blocked",
              "wide panel line format");
        check(agent_report_line("Sync README selftest count to 2073", lm) ==
                  "agent: Sync README selftest count to 2073 \u00B7 hit rate 67% (4/6) \u00B7 1 blocked",
              "report line format");
        AgentMemory idle;
        check(agent_panel_line(idle) == "agent: idle \u00B7 hit rate 0% (0/0) \u00B7 0 blocked",
              "empty panel line");
        check(agent_report_line("", idle) ==
                  "agent: nothing to do \u00B7 hit rate 0% (0/0) \u00B7 0 blocked",
              "nothing-to-do line");

        const fs::path smem = tmp / "status-memory.json";
        std::string serr2;
        save_agent_memory(smem, lm, serr2);
        const AgentStatus st = wraith::status(smem);
        check(std::fabs(st.hit_rate - 4.0 / 6.0) < 1e-9 && st.wins == 4 && st.tries == 6 &&
                  st.blocked_count == 1 && st.has_last && st.last.kind == "sync_readme_config" &&
                  st.per_kind.count("sync_readme_config") == 1 && st.recent_rows == 1 &&
                  std::fabs(st.recent_hit_rate - 1.0) < 1e-9 && st.win_streak == 1,
              "status reads the memory summary");
        const std::string st_text = agent_status_text(st);
        check(st_text.find("hit rate: 67% (4/6)") != std::string::npos &&
                  st_text.find("blocked: 1") != std::string::npos &&
                  st_text.find("last: " + fixed_now) != std::string::npos,
              "status text is simple English");
        check(st_text.find("confidence 75%") != std::string::npos &&
                  st_text.find("contexts:") != std::string::npos &&
                  st_text.find("sync_readme_config|README.md") != std::string::npos &&
                  st_text.find("last observe: " + fixed_now + " 13/14 checks ok (12 ms)") !=
                      std::string::npos &&
                  st_text.find("cycles: 5 (2 idle)") != std::string::npos &&
                  st_text.find("recent hit rate: 100% over last 1 actions, win streak 1") !=
                      std::string::npos &&
                  st_text.find("recent 67%") != std::string::npos &&
                  st_text.find("win streak 0") != std::string::npos,
              "status text shows confidence, contexts, cycles and the last observation");
        const std::string st_json = agent_status_json(st);
        const auto sj = nlohmann::json::parse(st_json, nullptr, false);
        check(!sj.is_discarded() && sj.contains("hit_rate") && sj.contains("per_kind") &&
                  sj.contains("blocked") && sj.contains("last_history"),
              "status JSON has the contract fields");
        check(!sj.is_discarded() && sj.contains("contexts") &&
                  sj["per_kind"]["sync_readme_config"]["confidence"] == 0.75 &&
                  sj["per_kind"]["sync_readme_config"].contains("streak") &&
                  sj["per_kind"]["sync_readme_config"].contains("win_streak") &&
                  sj["per_kind"]["sync_readme_config"].contains("recent_rate") &&
                  sj["contexts"].contains("sync_readme_config|README.md") &&
                  sj["contexts"]["sync_readme_config|README.md"].contains("win_streak") &&
                  sj["contexts"]["sync_readme_config|README.md"].contains("recent_rate") &&
                  sj["recent_hit_rate"] == 1.0 && sj["recent_rows"] == 1 &&
                  sj["win_streak"] == 1 &&
                  sj["last_observe"]["checks_ok"] == 13 &&
                  sj["last_observe"]["observe_ms"] == 12.4 &&
                  sj["cycles"] == 5 && sj["idle_cycles"] == 2,
              "status JSON shows confidence, contexts, cycles and last observe");

        const std::string oj = agent_observation_json(real);
        const auto oj_parsed = nlohmann::json::parse(oj, nullptr, false);
        check(!oj_parsed.is_discarded() && oj_parsed.contains("version") &&
                  oj_parsed.contains("tests") && oj_parsed.contains("checks") &&
                  oj_parsed.contains("ci") && oj_parsed.contains("errors") &&
                  oj_parsed.contains("deps") && oj_parsed.contains("timestamp") &&
                  oj_parsed["checks"].size() == real.checks.size(),
              "observation JSON has the contract fields");
        check(!oj_parsed.is_discarded() && oj_parsed.contains("observe_ms") &&
                  oj_parsed["observe_ms"].get<double>() >= 0.0,
              "observation JSON reports observe_ms");
        AgentCycleReport fake_rep;
        fake_rep.observation = real;
        fake_rep.has_chosen = true;
        fake_rep.chosen = readme_cand;
        fake_rep.result = {true, true, "updated"};
        fake_rep.memory = lm;
        fake_rep.report_line = "agent: test";
        const auto rj = nlohmann::json::parse(agent_report_json(fake_rep), nullptr, false);
        check(!rj.is_discarded() && rj.contains("observation") && rj.contains("candidates") &&
                  rj.contains("chosen") && rj.contains("result") && rj.contains("memory") &&
                  rj.contains("report_line") && rj["chosen"]["kind"] == "sync_readme_version",
              "report JSON has the contract fields");
    }

    // ---- default config JSON ----
    {
        const auto cj = nlohmann::json::parse(config_defaults_json(), nullptr, false);
        check(!cj.is_discarded() && cj.size() == 105 && cj["rescue_zones"] == true &&
                  cj["ui_mode"] == "simple" && cj["max_distance"] == 3000.0,
              "Config::to_json gives the default config");
    }

    fs::remove_all(tmp, ec);
}

}  // namespace

int main(int argc, char** argv) {
    using namespace wraith;

    if (argc > 1 && std::string_view(argv[1]) == "--version") {
        std::printf("cs2-wraith %s\n", kWraithVersion);
        std::fflush(stdout);
        return 0;
    }
    const std::filesystem::path arg = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::current_path();
    std::error_code ec;
    const auto offsets_path = std::filesystem::is_directory(arg, ec) ? arg / "offsets.json" : arg;
    const auto tmp_dir = std::filesystem::temp_directory_path() / "cs2-wraith-selftest";
    std::filesystem::create_directories(tmp_dir, ec);

    // ---- offsets.json ----
    Offsets off;
    std::string err;
    const bool offsets_loaded = off.load(offsets_path, err);
    check(offsets_loaded, ("offsets.json loads: " + err).c_str());
    check(off.dwEntityList > 0x1000000u && off.dwEntityList < 0x8000000u, "dwEntityList in sane range");
    check(off.dwLocalPlayerPawn > 0x1000000u && off.dwLocalPlayerPawn < 0x8000000u, "dwLocalPlayerPawn sane");
    check(off.dwViewMatrix > 0x1000000u && off.dwViewMatrix < 0x8000000u, "dwViewMatrix sane");
    check(off.pawnSceneNode == 0x330u, "C_CSPlayerPawn.m_pGameSceneNode is 0x330");
    check(off.sceneOrigin == 0xC8u, "CGameSceneNode.m_vecAbsOrigin is 0xC8");
    check(off.skeletonModelState > 0 && off.modelBonesRel == 0x80u, "bone array relative offset is 0x80");
    check(off.entityChunkShift == 9u && off.entityStride == 0x70u, "entity list stride/shift");
    check(off.controllerPawn > 0 && off.pawnHealth > 0 && off.weaponClip > 0, "core fields present");
    // 1.1.0: the optional fields must load from the current dump (they ride
    // the real offsets.json), or the generator dropped them.
    check(off.havePawnFlash && off.pawnFlashDuration > 0, "flash duration offset present");
    check(off.havePawnScoped && off.pawnScoped > 0, "scoped offset present");
    check(off.havePawnShots && off.pawnShotsFired > 0, "shots fired offset present");
    // 1.4.0: reload chip and bomb card fields ride the real offsets.json too.
    check(off.haveWeaponReload && off.weaponInReload > 0, "weapon reload offset present");
    check(off.haveC4DefuseLength && off.c4DefuseLength > 0, "C4 defuse length offset present");
    check(off.haveC4TimerLength && off.c4TimerLength > 0, "C4 timer length offset present");
    check(off.haveC4Defused && off.c4Defused > 0, "C4 defused offset present");
    // 1.6.0: kit chip, C4 planting chip and no-defuse tag fields ride offsets.json too.
    check(off.haveControllerDefuser && off.controllerDefuser > 0, "controller defuser offset present");
    check(off.haveC4Arming && off.c4StartedArming > 0, "C4 arming offset present");
    check(off.haveC4CannotBeDefused && off.c4CannotBeDefused > 0,
          "C4 cannot-be-defused offset present");
    // 1.8.0: world entities (grenades, fire, dropped C4) and the entity name.
    check(off.haveEntityIdentity && off.entityIdentity > 0, "entity identity offset present");
    check(off.haveEntityDesignerName && off.entityDesignerName > 0, "entity designer name offset present");
    check(off.haveGrenadeDetonateTime && off.grenadeDetonateTime > 0, "grenade detonate time offset present");
    check(off.haveSmokeEffectTick && off.smokeEffectTickBegin > 0, "smoke effect tick offset present");
    check(off.haveSmokeDidEffect && off.smokeDidEffect > 0, "smoke did-effect offset present");
    check(off.haveSmokeDetonationPos && off.smokeDetonationPos > 0, "smoke detonation pos offset present");
    check(off.haveInfernoFirePositions && off.infernoFirePositions > 0, "inferno fire positions offset present");
    check(off.haveInfernoFireCount && off.infernoFireCount > 0, "inferno fire count offset present");
    check(off.haveInfernoFireLifetime && off.infernoFireLifetime > 0, "inferno fire lifetime offset present");
    check(off.haveInfernoFireTick && off.infernoFireTickBegin > 0, "inferno fire tick offset present");
    check(off.haveInfernoFireBurning && off.infernoFireIsBurning > 0, "inferno fire burning offset present");
    check(off.world_scan_ready(), "world scan is ready with the full dump");
    // 1.9.0: radar yaw and helmet icon fields ride offsets.json too.
    check(off.havePawnEyeAngles && off.pawnEyeAngles > 0, "pawn eye angles offset present");
    check(off.haveControllerHelmet && off.controllerHelmet > 0, "controller helmet offset present");
    // 1.10.0: spectator list fields ride offsets.json too.
    check(off.haveObserverTarget && off.pawnObserverServices > 0 && off.observerTarget > 0,
          "observer services and target offsets present");
    // 1.13.0: silent reload and grenade pin fields ride offsets.json too.
    check(off.haveWeaponStealthReload && off.weaponStealthReload > 0,
          "weapon stealth reload offset present");
    check(off.haveWeaponPinPulled && off.weaponPinPulled > 0, "grenade pin pulled offset present");
    // 1.14.0: flash end time, footstep sound time and walk flag ride offsets.json too.
    check(off.havePawnFlashEnd && off.pawnFlashEnd > 0, "flash end time offset present");
    check(off.havePawnEmitSound && off.pawnEmitSound > 0, "footstep sound time offset present");
    check(off.havePawnWalking && off.pawnWalking > 0, "walk flag offset present");
    // 1.15.0: death marker fields ride offsets.json too.
    check(off.haveRagdollOrigin && off.ragdollOrigin > 0, "ragdoll origin offset present");
    check(off.haveDeathTime && off.deathTime > 0, "death time offset present");
    check(off.haveKilledByHeadshot && off.killedByHeadshot > 0, "headshot flag offset present");
    // 1.16.0: inferno type field rides offsets.json too.
    check(off.haveInfernoType && off.infernoType > 0, "inferno type offset present");
    // 1.18.0: spectator camera mode field rides offsets.json too.
    check(off.haveObserverMode && off.observerMode > 0, "observer mode offset present");
    // 1.28.0: round HUD, radar sites, callout, air chip and plant timer fields.
    check(off.haveGameRules && off.dwGameRules > 0, "game rules pointer present");
    check(off.haveGameRulesProxy && off.gameRulesProxy > 0, "game rules proxy offset present");
    check(off.haveMatchRules && off.matchFreezePeriod > 0 && off.matchWarmupPeriod > 0 &&
              off.matchFreezeTime > 0 && off.matchRoundTime > 0 && off.matchRoundStart > 0 &&
              off.matchTotalRounds > 0,
          "match rules offsets present");
    check(off.havePawnPlace && off.pawnPlace > 0, "callout place offset present");
    check(off.havePawnOnGround && off.pawnOnGround > 0, "on-ground offset present");
    check(off.haveC4ArmedTime && off.c4ArmedTime > 0, "C4 armed time offset present");
    check(off.haveBombsiteA && off.bombsiteA > 0 && off.haveBombsiteB && off.bombsiteB > 0,
          "bombsite center offsets present");
    check(off.haveTeamScore && off.teamScore > 0, "team score offset present");
    check(off.haveEntityTeam && off.entityTeam > 0, "entity team offset present");
    // 1.29.0: reserve ammo field for the info pill.
    check(off.haveWeaponReserve && off.weaponReserve > 0, "weapon reserve ammo offset present");
    // 1.30.0: weapon inventory and death weapon name fields.
    check(off.haveWeaponList && off.weaponList > 0, "weapon list offset present");
    check(off.haveRagdollWeapon && off.ragdollWeapon > 0, "ragdoll weapon name offset present");
    // 1.31.0: match K/D/A fields.
    check(off.haveActionTracking && off.actionTracking > 0, "action tracking offset present");
    check(off.haveMatchStats && off.matchStats > 0, "match stats offset present");
    check(off.haveMatchKills && off.matchKills > 0 && off.haveMatchDeaths && off.matchDeaths > 0 &&
              off.haveMatchAssists && off.matchAssists > 0,
          "match K/D/A offsets present");
    // 1.33.0: grenade velocity field for landing prediction.
    check(off.haveEntityVelocity && off.entityVelocity > 0, "entity velocity offset present");
    // 1.34.0: round end, round history and table stats fields.
    check(off.haveRoundWinStatus && off.roundWinStatus > 0 && off.haveRoundWinReason &&
              off.roundWinReason > 0 && off.haveRoundEndWinner && off.roundEndWinner > 0 &&
              off.haveRoundEndReason && off.roundEndReason > 0 && off.haveRoundResults &&
              off.roundResults > 0,
          "round end and history offsets present");
    check(off.haveMatchDamage && off.matchDamage > 0 && off.haveMatchHeadshots &&
              off.matchHeadshots > 0,
          "match damage and headshot offsets present");
    // 1.35.0: round damage, round kills and loss bonus fields.
    check(off.haveRoundDamage && off.roundDamageDealt > 0 && off.haveRoundKills &&
              off.roundKills > 0 && off.haveRoundKillsHeadshots && off.roundKillsHeadshots > 0,
          "round damage and kill offsets present");
    check(off.haveLossBonus && off.lossBonusCT > 0 && off.lossBonusT > 0,
          "loss bonus offsets present");
    // 1.36.0: killer index, equipment value and MVP fields.
    check(off.haveKillerIndex && off.killerIndex > 0, "killer index offset present");
    check(off.haveEquipmentValue && off.equipmentValue > 0, "equipment value offset present");
    check(off.haveMvps && off.mvps > 0, "MVP offset present");
    // 1.37.0: overtime, MVP reason, cash spent and bomb dropped fields.
    check(off.haveOvertime && off.overtimePlaying > 0, "overtime offset present");
    check(off.haveMvpReason && off.mvpReason > 0, "MVP reason offset present");
    check(off.haveMoneySpent && off.moneySpent > 0, "cash spent offset present");
    check(off.haveBombDropped && off.bombDropped > 0, "bomb dropped offset present");
    // 1.38.0: game phase, pause, timeouts, hurt and tagged fields.
    check(off.haveGamePhase && off.gamePhase > 0, "game phase offset present");
    check(off.haveMatchPause && off.matchPause > 0, "match pause offset present");
    check(off.haveTechPause && off.techPause > 0, "technical pause offset present");
    check(off.haveTimeoutT && off.timeoutT > 0 && off.haveTimeoutCT && off.timeoutCT > 0,
          "timeout active offsets present");
    check(off.haveTimeoutTRemaining && off.timeoutTRemaining > 0 &&
              off.haveTimeoutCTRemaining && off.timeoutCTRemaining > 0,
          "timeout remaining offsets present");
    check(off.haveLastInjury && off.lastInjury > 0, "last injury offset present");
    check(off.haveVelocityModifier && off.velocityModifier > 0,
          "velocity modifier offset present");
    // 1.39.0: rank and match utility fields.
    check(off.haveRanking && off.ranking > 0, "rank rating offset present");
    check(off.haveRankType && off.rankType > 0, "rank type offset present");
    check(off.haveMatchUtility && off.matchUtility > 0, "match utility damage offset present");
    check(off.haveMatchFlashes && off.matchFlashes > 0, "match enemies flashed offset present");
    // 1.40.0: clan tag, timeouts left and half score fields.
    check(off.haveClanTag && off.clanTag > 0, "clan tag offset present");
    check(off.haveTimeoutsT && off.timeoutsT > 0, "T timeouts left offset present");
    check(off.haveTimeoutsCT && off.timeoutsCT > 0, "CT timeouts left offset present");
    check(off.haveScoreFirstHalf && off.scoreFirstHalf > 0, "first half score offset present");
    check(off.haveScoreSecondHalf && off.scoreSecondHalf > 0, "second half score offset present");
    check(off.haveScoreOvertime && off.scoreOvertime > 0, "overtime score offset present");
    // 1.41.0: rescope, boost, hostage, minimap bounds and predicted rating fields.
    check(off.haveResumeZoom && off.resumeZoom > 0, "resume zoom offset present");
    check(off.haveHealthShotBoost && off.healthShotBoost > 0, "health shot boost offset present");
    check(off.haveGrabbingHostage && off.grabbingHostage > 0, "grabbing hostage offset present");
    check(off.haveMinimapMins && off.minimapMins > 0, "minimap mins offset present");
    check(off.haveMinimapMaxs && off.minimapMaxs > 0, "minimap maxs offset present");
    check(off.havePredWin && off.predWin > 0, "predicted win rating offset present");
    check(off.havePredLoss && off.predLoss > 0, "predicted loss rating offset present");
    check(off.havePredTie && off.predTie > 0, "predicted tie rating offset present");
    // 1.42.0: burning, immunity, bot tag, domination, match time and wins fields.
    check(off.haveMolotovDamage && off.molotovDamage > 0, "molotov damage time offset present");
    check(off.haveGunGameImmunity && off.gunGameImmunity > 0, "gun game immunity offset present");
    check(off.haveSteamId && off.steamId > 0, "steam id offset present");
    check(off.haveDominated && off.dominated > 0, "dominated mask offset present");
    check(off.haveDominatingMe && off.dominatingMe > 0, "dominating me mask offset present");
    check(off.haveGameStartTime && off.gameStartTime > 0, "game start time offset present");
    check(off.haveCompetitiveWins && off.competitiveWins > 0, "competitive wins offset present");
    check(off.havePawnFlags && off.pawnFlags > 0, "pawn flags offset present");
    check(off.haveBuyMenuOpen && off.buyMenuOpen > 0, "buy menu offset present");
    check(off.haveWhichBombZone && off.whichBombZone > 0, "bomb zone offset present");
    check(off.haveHostagesRemaining && off.hostagesRemaining > 0, "hostages remaining offset present");
    check(off.haveMapHasRescueZone && off.mapHasRescueZone > 0, "rescue zone offset present");
    check(off.haveWarmupEnd && off.warmupEnd > 0, "warmup end offset present");
    check(off.haveHostageState && off.hostageState > 0, "hostage state offset present");
    check(off.haveOwnerEntity && off.ownerEntity > 0, "owner entity offset present");
    check(off.haveRescueZones && off.hostageRescueX > 0 && off.hostageRescueY > 0 &&
              off.hostageRescueZ > 0,
          "hostage rescue zone offsets present");
    check(off.haveHostageRescued && off.hostageRescued > 0, "hostage rescued offset present");
    check(off.haveHostageGrabber && off.hostageGrabber > 0, "hostage grabber offset present");
    // An offsets file without the optional fields still loads, features off.
    {
        std::ifstream src(offsets_path);
        std::stringstream body;
        body << src.rdbuf();
        const std::string original = body.str();
        auto strip_field = [](const std::string& text, const char* key) {
            nlohmann::json doc = nlohmann::json::parse(text);
            doc["fields"].erase(key);
            return doc.dump(2) + "\n";
        };
        const char* flash_key = "C_CSPlayerPawn.m_flFlashDuration";
        check(original.find(flash_key) != std::string::npos,
              "optional flash key present in offsets.json");
        const std::string stripped_text = strip_field(original, flash_key);
        check(stripped_text != original, "optional flash field stripped for fail-soft test");
        const auto stripped = tmp_dir / "no-flash-offsets.json";
        std::ofstream(stripped) << stripped_text;
        Offsets softer;
        std::string soft_err;
        check(softer.load(stripped, soft_err) && !softer.havePawnFlash,
              "missing optional field loads with feature off");
        check(softer.havePawnScoped && softer.havePawnShots,
              "other optional fields still load after stripping flash");

        {
            nlohmann::json doc = nlohmann::json::parse(original);
            doc["client"].erase("dwGameRules");
            const auto no_rules_path = tmp_dir / "no-game-rules-offsets.json";
            std::ofstream(no_rules_path) << doc.dump(2) + "\n";
            Offsets no_rules;
            check(no_rules.load(no_rules_path, soft_err) && !no_rules.haveGameRules &&
                      !no_rules.haveMatchRules,
                  "missing game rules pointer turns the round HUD off");
            check(no_rules.havePawnPlace && no_rules.haveC4ArmedTime,
                  "other 1.28.0 fields still load without game rules");
        }
        {
            const std::string no_round_time_text = strip_field(original, "C_CSGameRules.m_iRoundTime");
            const auto no_round_time_path = tmp_dir / "no-round-time-offsets.json";
            std::ofstream(no_round_time_path) << no_round_time_text;
            Offsets no_round_time;
            check(no_round_time.load(no_round_time_path, soft_err) && no_round_time.haveGameRules &&
                      !no_round_time.haveMatchRules,
                  "missing match field turns the round HUD off");
        }
        {
            const std::string no_reserve_text =
                strip_field(original, "C_BasePlayerWeapon.m_pReserveAmmo");
            const auto no_reserve_path = tmp_dir / "no-reserve-ammo-offsets.json";
            std::ofstream(no_reserve_path) << no_reserve_text;
            Offsets no_reserve;
            check(no_reserve.load(no_reserve_path, soft_err) && !no_reserve.haveWeaponReserve &&
                      no_reserve.haveWeaponReload,
                  "missing reserve ammo field loads with feature off");
        }
        {
            const std::string no_list_text =
                strip_field(original, "CPlayer_WeaponServices.m_hMyWeapons");
            const auto no_list_path = tmp_dir / "no-weapon-list-offsets.json";
            std::ofstream(no_list_path) << no_list_text;
            Offsets no_list;
            check(no_list.load(no_list_path, soft_err) && !no_list.haveWeaponList &&
                      no_list.haveWeaponReserve,
                  "missing weapon list field loads with equipment off");
        }
        {
            const std::string no_ragdoll_weapon_text =
                strip_field(original, "C_CSPlayerPawn.m_szRagdollDamageWeaponName");
            const auto no_ragdoll_weapon_path = tmp_dir / "no-ragdoll-weapon-offsets.json";
            std::ofstream(no_ragdoll_weapon_path) << no_ragdoll_weapon_text;
            Offsets no_ragdoll_weapon;
            check(no_ragdoll_weapon.load(no_ragdoll_weapon_path, soft_err) &&
                      !no_ragdoll_weapon.haveRagdollWeapon && no_ragdoll_weapon.haveRagdollOrigin,
                  "missing ragdoll weapon field loads with death weapon off");
        }
        {
            const std::string no_tracking_text =
                strip_field(original, "CCSPlayerController.m_pActionTrackingServices");
            const auto no_tracking_path = tmp_dir / "no-action-tracking-offsets.json";
            std::ofstream(no_tracking_path) << no_tracking_text;
            Offsets no_tracking;
            check(no_tracking.load(no_tracking_path, soft_err) &&
                      !no_tracking.haveActionTracking && no_tracking.haveMatchStats,
                  "missing action tracking loads with player stats off");
        }
        {
            const std::string no_kills_text = strip_field(original, "CSPerRoundStats_t.m_iKills");
            const auto no_kills_path = tmp_dir / "no-match-kills-offsets.json";
            std::ofstream(no_kills_path) << no_kills_text;
            Offsets no_kills;
            check(no_kills.load(no_kills_path, soft_err) && !no_kills.haveMatchKills &&
                      no_kills.haveMatchDeaths && no_kills.haveMatchAssists,
                  "missing match kills loads with player stats off");
        }
        {
            const std::string no_velocity_text =
                strip_field(original, "C_BaseEntity.m_vecAbsVelocity");
            const auto no_velocity_path = tmp_dir / "no-entity-velocity-offsets.json";
            std::ofstream(no_velocity_path) << no_velocity_text;
            Offsets no_velocity;
            check(no_velocity.load(no_velocity_path, soft_err) && !no_velocity.haveEntityVelocity &&
                      no_velocity.haveEntityTeam,
                  "missing entity velocity loads with prediction off");
        }
        {
            const std::string no_round_end_text =
                strip_field(original, "C_CSGameRules.m_iRoundWinStatus");
            const auto no_round_end_path = tmp_dir / "no-round-end-offsets.json";
            std::ofstream(no_round_end_path) << no_round_end_text;
            Offsets no_round_end;
            check(no_round_end.load(no_round_end_path, soft_err) &&
                      !no_round_end.haveRoundWinStatus && no_round_end.haveRoundWinReason &&
                      no_round_end.haveMatchRules,
                  "missing round win status loads with round end off");
        }
        {
            const std::string no_results_text =
                strip_field(original, "C_CSGameRules.m_iMatchStats_RoundResults");
            const auto no_results_path = tmp_dir / "no-round-results-offsets.json";
            std::ofstream(no_results_path) << no_results_text;
            Offsets no_results;
            check(no_results.load(no_results_path, soft_err) && !no_results.haveRoundResults &&
                      no_results.haveRoundWinStatus,
                  "missing round results loads with history off");
        }
        {
            const std::string no_damage_text = strip_field(original, "CSPerRoundStats_t.m_iDamage");
            const auto no_damage_path = tmp_dir / "no-match-damage-offsets.json";
            std::ofstream(no_damage_path) << no_damage_text;
            Offsets no_damage;
            check(no_damage.load(no_damage_path, soft_err) && !no_damage.haveMatchDamage &&
                      no_damage.haveMatchHeadshots && no_damage.haveMatchKills,
                  "missing match damage loads with ADR off");
        }
        {
            const std::string no_round_damage_text = strip_field(
                original, "CCSPlayerController_ActionTrackingServices.m_flTotalRoundDamageDealt");
            const auto no_round_damage_path = tmp_dir / "no-round-damage-offsets.json";
            std::ofstream(no_round_damage_path) << no_round_damage_text;
            Offsets no_round_damage;
            check(no_round_damage.load(no_round_damage_path, soft_err) &&
                      !no_round_damage.haveRoundDamage && no_round_damage.haveRoundKills &&
                      no_round_damage.haveActionTracking,
                  "missing round damage loads with the pill off");
        }
        {
            const std::string no_loss_text =
                strip_field(original, "C_CSGameRules.m_iNumConsecutiveCTLoses");
            const auto no_loss_path = tmp_dir / "no-loss-bonus-offsets.json";
            std::ofstream(no_loss_path) << no_loss_text;
            Offsets no_loss;
            check(no_loss.load(no_loss_path, soft_err) && !no_loss.haveLossBonus &&
                      no_loss.haveMatchRules,
                  "missing loss counter loads with the loss bonus off");
        }
        {
            const std::string no_killer_text =
                strip_field(original, "C_CSPlayerPawn.m_nLastKillerIndex");
            const auto no_killer_path = tmp_dir / "no-killer-index-offsets.json";
            std::ofstream(no_killer_path) << no_killer_text;
            Offsets no_killer;
            check(no_killer.load(no_killer_path, soft_err) && !no_killer.haveKillerIndex &&
                      no_killer.haveEquipmentValue && no_killer.haveMvps,
                  "missing killer index loads with the kill feed off");
        }
        {
            const std::string no_gear_text =
                strip_field(original, "C_CSPlayerPawn.m_unCurrentEquipmentValue");
            const auto no_gear_path = tmp_dir / "no-equipment-value-offsets.json";
            std::ofstream(no_gear_path) << no_gear_text;
            Offsets no_gear;
            check(no_gear.load(no_gear_path, soft_err) && !no_gear.haveEquipmentValue &&
                      no_gear.haveKillerIndex,
                  "missing equipment value loads with the gear pill off");
        }
        {
            const std::string no_mvp_text = strip_field(original, "CCSPlayerController.m_iMVPs");
            const auto no_mvp_path = tmp_dir / "no-mvp-offsets.json";
            std::ofstream(no_mvp_path) << no_mvp_text;
            Offsets no_mvp;
            check(no_mvp.load(no_mvp_path, soft_err) && !no_mvp.haveMvps &&
                      no_mvp.haveKillerIndex,
                  "missing MVP field loads with the MVP column off");
        }
        {
            const std::string no_ot_text = strip_field(original, "C_CSGameRules.m_nOvertimePlaying");
            const auto no_ot_path = tmp_dir / "no-overtime-offsets.json";
            std::ofstream(no_ot_path) << no_ot_text;
            Offsets no_ot;
            check(no_ot.load(no_ot_path, soft_err) && !no_ot.haveOvertime && no_ot.haveMvpReason,
                  "missing overtime loads with the match point pill off");
        }
        {
            const std::string no_reason_text = strip_field(original, "CCSPlayerController.m_eMvpReason");
            const auto no_reason_path = tmp_dir / "no-mvp-reason-offsets.json";
            std::ofstream(no_reason_path) << no_reason_text;
            Offsets no_reason;
            check(no_reason.load(no_reason_path, soft_err) && !no_reason.haveMvpReason &&
                      no_reason.haveOvertime,
                  "missing MVP reason loads with the MVP line off");
        }
        {
            const std::string no_spent_text =
                strip_field(original, "CCSPlayerController_InGameMoneyServices.m_iCashSpentThisRound");
            const auto no_spent_path = tmp_dir / "no-money-spent-offsets.json";
            std::ofstream(no_spent_path) << no_spent_text;
            Offsets no_spent;
            check(no_spent.load(no_spent_path, soft_err) && !no_spent.haveMoneySpent &&
                      no_spent.haveOvertime,
                  "missing cash spent loads with the spent segment off");
        }
        {
            const std::string no_dropped_text = strip_field(original, "C_CSGameRules.m_bBombDropped");
            const auto no_dropped_path = tmp_dir / "no-bomb-dropped-offsets.json";
            std::ofstream(no_dropped_path) << no_dropped_text;
            Offsets no_dropped;
            check(no_dropped.load(no_dropped_path, soft_err) && !no_dropped.haveBombDropped &&
                      no_dropped.haveOvertime,
                  "missing bomb dropped loads with the bomb events off");
        }
        {
            const std::string no_phase_text = strip_field(original, "C_CSGameRules.m_gamePhase");
            const auto no_phase_path = tmp_dir / "no-game-phase-offsets.json";
            std::ofstream(no_phase_path) << no_phase_text;
            Offsets no_phase;
            check(no_phase.load(no_phase_path, soft_err) && !no_phase.haveGamePhase &&
                      no_phase.haveMatchPause,
                  "missing game phase loads with the match over off");
        }
        {
            const std::string no_pause_text =
                strip_field(original, "C_CSGameRules.m_bMatchWaitingForResume");
            const auto no_pause_path = tmp_dir / "no-match-pause-offsets.json";
            std::ofstream(no_pause_path) << no_pause_text;
            Offsets no_pause;
            check(no_pause.load(no_pause_path, soft_err) && !no_pause.haveMatchPause &&
                      no_pause.haveGamePhase,
                  "missing match pause loads with the pause off");
        }
        {
            const std::string no_timeout_text =
                strip_field(original, "C_CSGameRules.m_bTerroristTimeOutActive");
            const auto no_timeout_path = tmp_dir / "no-timeout-offsets.json";
            std::ofstream(no_timeout_path) << no_timeout_text;
            Offsets no_timeout;
            check(no_timeout.load(no_timeout_path, soft_err) && !no_timeout.haveTimeoutT &&
                      no_timeout.haveTimeoutCT,
                  "missing T timeout loads with the timeout off");
        }
        {
            const std::string no_injury_text =
                strip_field(original, "C_CSPlayerPawn.m_flTimeOfLastInjury");
            const auto no_injury_path = tmp_dir / "no-last-injury-offsets.json";
            std::ofstream(no_injury_path) << no_injury_text;
            Offsets no_injury;
            check(no_injury.load(no_injury_path, soft_err) && !no_injury.haveLastInjury &&
                      no_injury.haveVelocityModifier,
                  "missing last injury loads with the hurt chip off");
        }
        {
            const std::string no_velocity_text =
                strip_field(original, "C_CSPlayerPawn.m_flVelocityModifier");
            const auto no_velocity_path = tmp_dir / "no-velocity-modifier-offsets.json";
            std::ofstream(no_velocity_path) << no_velocity_text;
            Offsets no_velocity;
            check(no_velocity.load(no_velocity_path, soft_err) &&
                      !no_velocity.haveVelocityModifier && no_velocity.haveLastInjury,
                  "missing velocity modifier loads with the tagged chip off");
        }
        {
            const std::string no_rank_text =
                strip_field(original, "CCSPlayerController.m_iCompetitiveRanking");
            const auto no_rank_path = tmp_dir / "no-ranking-offsets.json";
            std::ofstream(no_rank_path) << no_rank_text;
            Offsets no_rank;
            check(no_rank.load(no_rank_path, soft_err) && !no_rank.haveRanking &&
                      no_rank.haveRankType,
                  "missing ranking loads with the rank column off");
        }
        {
            const std::string no_rank_type_text =
                strip_field(original, "CCSPlayerController.m_iCompetitiveRankType");
            const auto no_rank_type_path = tmp_dir / "no-rank-type-offsets.json";
            std::ofstream(no_rank_type_path) << no_rank_type_text;
            Offsets no_rank_type;
            check(no_rank_type.load(no_rank_type_path, soft_err) && !no_rank_type.haveRankType &&
                      no_rank_type.haveRanking,
                  "missing rank type loads with the rank column off");
        }
        {
            const std::string no_util_text =
                strip_field(original, "CSPerRoundStats_t.m_iUtilityDamage");
            const auto no_util_path = tmp_dir / "no-match-utility-offsets.json";
            std::ofstream(no_util_path) << no_util_text;
            Offsets no_util;
            check(no_util.load(no_util_path, soft_err) && !no_util.haveMatchUtility &&
                      no_util.haveMatchFlashes,
                  "missing utility damage loads with the UTIL column off");
        }
        {
            const std::string no_flash_text =
                strip_field(original, "CSPerRoundStats_t.m_iEnemiesFlashed");
            const auto no_flash_path = tmp_dir / "no-match-flashes-offsets.json";
            std::ofstream(no_flash_path) << no_flash_text;
            Offsets no_flash;
            check(no_flash.load(no_flash_path, soft_err) && !no_flash.haveMatchFlashes &&
                      no_flash.haveMatchUtility,
                  "missing enemies flashed loads with the FLASH column off");
        }
        {
            const std::string no_clan_text =
                strip_field(original, "CCSPlayerController.m_sSanitizedClanTag");
            const auto no_clan_path = tmp_dir / "no-clan-tag-offsets.json";
            std::ofstream(no_clan_path) << no_clan_text;
            Offsets no_clan;
            check(no_clan.load(no_clan_path, soft_err) && !no_clan.haveClanTag &&
                      no_clan.haveMatchFlashes,
                  "missing clan tag loads with the clan tag off");
        }
        {
            const std::string no_timeouts_t_text =
                strip_field(original, "C_CSGameRules.m_nTerroristTimeOuts");
            const auto no_timeouts_t_path = tmp_dir / "no-timeouts-t-offsets.json";
            std::ofstream(no_timeouts_t_path) << no_timeouts_t_text;
            Offsets no_timeouts_t;
            check(no_timeouts_t.load(no_timeouts_t_path, soft_err) &&
                      !no_timeouts_t.haveTimeoutsT && no_timeouts_t.haveTimeoutsCT,
                  "missing T timeouts loads with the T count off");
        }
        {
            const std::string no_timeouts_ct_text =
                strip_field(original, "C_CSGameRules.m_nCTTimeOuts");
            const auto no_timeouts_ct_path = tmp_dir / "no-timeouts-ct-offsets.json";
            std::ofstream(no_timeouts_ct_path) << no_timeouts_ct_text;
            Offsets no_timeouts_ct;
            check(no_timeouts_ct.load(no_timeouts_ct_path, soft_err) &&
                      !no_timeouts_ct.haveTimeoutsCT && no_timeouts_ct.haveTimeoutsT,
                  "missing CT timeouts loads with the CT count off");
        }
        {
            const std::string no_first_half_text =
                strip_field(original, "C_CSTeam.m_scoreFirstHalf");
            const auto no_first_half_path = tmp_dir / "no-first-half-offsets.json";
            std::ofstream(no_first_half_path) << no_first_half_text;
            Offsets no_first_half;
            check(no_first_half.load(no_first_half_path, soft_err) &&
                      !no_first_half.haveScoreFirstHalf && no_first_half.haveScoreSecondHalf,
                  "missing first half score loads with the half scores off");
        }
        {
            const std::string no_second_half_text =
                strip_field(original, "C_CSTeam.m_scoreSecondHalf");
            const auto no_second_half_path = tmp_dir / "no-second-half-offsets.json";
            std::ofstream(no_second_half_path) << no_second_half_text;
            Offsets no_second_half;
            check(no_second_half.load(no_second_half_path, soft_err) &&
                      !no_second_half.haveScoreSecondHalf &&
                      no_second_half.haveScoreFirstHalf,
                  "missing second half score loads with the half scores off");
        }
        {
            const std::string no_overtime_score_text =
                strip_field(original, "C_CSTeam.m_scoreOvertime");
            const auto no_overtime_score_path = tmp_dir / "no-overtime-score-offsets.json";
            std::ofstream(no_overtime_score_path) << no_overtime_score_text;
            Offsets no_overtime_score;
            check(no_overtime_score.load(no_overtime_score_path, soft_err) &&
                      !no_overtime_score.haveScoreOvertime &&
                      no_overtime_score.haveScoreFirstHalf,
                  "missing overtime score loads with the overtime score off");
        }
        {
            const std::string no_resume_text =
                strip_field(original, "C_CSPlayerPawn.m_bResumeZoom");
            const auto no_resume_path = tmp_dir / "no-resume-zoom-offsets.json";
            std::ofstream(no_resume_path) << no_resume_text;
            Offsets no_resume;
            check(no_resume.load(no_resume_path, soft_err) && !no_resume.haveResumeZoom &&
                      no_resume.haveHealthShotBoost,
                  "missing resume zoom loads with the rescope chip off");
        }
        {
            const std::string no_boost_text =
                strip_field(original, "C_CSPlayerPawn.m_flHealthShotBoostExpirationTime");
            const auto no_boost_path = tmp_dir / "no-health-shot-boost-offsets.json";
            std::ofstream(no_boost_path) << no_boost_text;
            Offsets no_boost;
            check(no_boost.load(no_boost_path, soft_err) && !no_boost.haveHealthShotBoost &&
                      no_boost.haveResumeZoom,
                  "missing health shot boost loads with the boost chip off");
        }
        {
            const std::string no_hostage_text =
                strip_field(original, "C_CSPlayerPawn.m_bIsGrabbingHostage");
            const auto no_hostage_path = tmp_dir / "no-grabbing-hostage-offsets.json";
            std::ofstream(no_hostage_path) << no_hostage_text;
            Offsets no_hostage;
            check(no_hostage.load(no_hostage_path, soft_err) &&
                      !no_hostage.haveGrabbingHostage && no_hostage.haveResumeZoom,
                  "missing grabbing hostage loads with the hostage chip off");
        }
        {
            const std::string no_minimap_mins_text =
                strip_field(original, "C_CSGameRules.m_vMinimapMins");
            const auto no_minimap_mins_path = tmp_dir / "no-minimap-mins-offsets.json";
            std::ofstream(no_minimap_mins_path) << no_minimap_mins_text;
            Offsets no_minimap_mins;
            check(no_minimap_mins.load(no_minimap_mins_path, soft_err) &&
                      !no_minimap_mins.haveMinimapMins && no_minimap_mins.haveMinimapMaxs,
                  "missing minimap mins loads with the full-map radar off");
        }
        {
            const std::string no_minimap_maxs_text =
                strip_field(original, "C_CSGameRules.m_vMinimapMaxs");
            const auto no_minimap_maxs_path = tmp_dir / "no-minimap-maxs-offsets.json";
            std::ofstream(no_minimap_maxs_path) << no_minimap_maxs_text;
            Offsets no_minimap_maxs;
            check(no_minimap_maxs.load(no_minimap_maxs_path, soft_err) &&
                      !no_minimap_maxs.haveMinimapMaxs && no_minimap_maxs.haveMinimapMins,
                  "missing minimap maxs loads with the full-map radar off");
        }
        {
            const std::string no_pred_win_text =
                strip_field(original, "CCSPlayerController.m_iCompetitiveRankingPredicted_Win");
            const auto no_pred_win_path = tmp_dir / "no-pred-win-offsets.json";
            std::ofstream(no_pred_win_path) << no_pred_win_text;
            Offsets no_pred_win;
            check(no_pred_win.load(no_pred_win_path, soft_err) && !no_pred_win.havePredWin &&
                      no_pred_win.havePredLoss,
                  "missing predicted win loads with the rating line off");
        }
        {
            const std::string no_pred_loss_text =
                strip_field(original, "CCSPlayerController.m_iCompetitiveRankingPredicted_Loss");
            const auto no_pred_loss_path = tmp_dir / "no-pred-loss-offsets.json";
            std::ofstream(no_pred_loss_path) << no_pred_loss_text;
            Offsets no_pred_loss;
            check(no_pred_loss.load(no_pred_loss_path, soft_err) && !no_pred_loss.havePredLoss &&
                      no_pred_loss.havePredWin,
                  "missing predicted loss loads with the rating line off");
        }
        {
            const std::string no_pred_tie_text =
                strip_field(original, "CCSPlayerController.m_iCompetitiveRankingPredicted_Tie");
            const auto no_pred_tie_path = tmp_dir / "no-pred-tie-offsets.json";
            std::ofstream(no_pred_tie_path) << no_pred_tie_text;
            Offsets no_pred_tie;
            check(no_pred_tie.load(no_pred_tie_path, soft_err) && !no_pred_tie.havePredTie &&
                      no_pred_tie.havePredWin,
                  "missing predicted tie loads with the rating line off");
        }
        {
            const std::string no_molotov_text =
                strip_field(original, "C_CSPlayerPawn.m_fMolotovDamageTime");
            const auto no_molotov_path = tmp_dir / "no-molotov-offsets.json";
            std::ofstream(no_molotov_path) << no_molotov_text;
            Offsets no_molotov;
            check(no_molotov.load(no_molotov_path, soft_err) && !no_molotov.haveMolotovDamage &&
                      no_molotov.haveGunGameImmunity,
                  "missing molotov damage time loads with the burning chip off");
        }
        {
            const std::string no_steam_text =
                strip_field(original, "CBasePlayerController.m_steamID");
            const auto no_steam_path = tmp_dir / "no-steam-offsets.json";
            std::ofstream(no_steam_path) << no_steam_text;
            Offsets no_steam;
            check(no_steam.load(no_steam_path, soft_err) && !no_steam.haveSteamId &&
                      no_steam.haveDominated,
                  "missing steam id loads with the bot tag off");
        }
        {
            const std::string no_dom_text =
                strip_field(original, "CCSPlayerController.m_nPlayerDominated");
            const auto no_dom_path = tmp_dir / "no-dom-offsets.json";
            std::ofstream(no_dom_path) << no_dom_text;
            Offsets no_dom;
            check(no_dom.load(no_dom_path, soft_err) && !no_dom.haveDominated &&
                      no_dom.haveDominatingMe,
                  "missing dominated mask loads with the domination chips off");
        }
        {
            const std::string no_start_text =
                strip_field(original, "C_CSGameRules.m_flGameStartTime");
            const auto no_start_path = tmp_dir / "no-start-offsets.json";
            std::ofstream(no_start_path) << no_start_text;
            Offsets no_start;
            check(no_start.load(no_start_path, soft_err) && !no_start.haveGameStartTime &&
                      no_start.haveCompetitiveWins,
                  "missing game start time loads with the match time off");
        }
        {
            const std::string no_owner_text =
                strip_field(original, "C_BaseEntity.m_hOwnerEntity");
            const auto no_owner_path = tmp_dir / "no-owner-entity-offsets.json";
            std::ofstream(no_owner_path) << no_owner_text;
            Offsets no_owner;
            check(no_owner.load(no_owner_path, soft_err) && !no_owner.haveOwnerEntity &&
                      no_owner.haveGrenadeDetonateTime,
                  "missing owner entity loads with the thrower name off");
        }
        {
            const std::string no_rescue_text =
                strip_field(original, "C_CSPlayerResource.m_hostageRescueX");
            const auto no_rescue_path = tmp_dir / "no-rescue-zone-offsets.json";
            std::ofstream(no_rescue_path) << no_rescue_text;
            Offsets no_rescue;
            check(no_rescue.load(no_rescue_path, soft_err) && !no_rescue.haveRescueZones &&
                      no_rescue.haveHostageRescued,
                  "missing rescue zone field loads with the rescue zones off");
        }
        {
            const std::string no_rescued_text = strip_field(original, "C_Hostage.m_isRescued");
            const auto no_rescued_path = tmp_dir / "no-hostage-rescued-offsets.json";
            std::ofstream(no_rescued_path) << no_rescued_text;
            Offsets no_rescued;
            check(no_rescued.load(no_rescued_path, soft_err) && !no_rescued.haveHostageRescued &&
                      no_rescued.haveHostageGrabber,
                  "missing hostage rescued flag loads with the rescued override off");
        }
        {
            const std::string no_grabber_text =
                strip_field(original, "C_Hostage.m_hHostageGrabber");
            const auto no_grabber_path = tmp_dir / "no-hostage-grabber-offsets.json";
            std::ofstream(no_grabber_path) << no_grabber_text;
            Offsets no_grabber;
            check(no_grabber.load(no_grabber_path, soft_err) && !no_grabber.haveHostageGrabber &&
                      no_grabber.haveHostageRescued,
                  "missing hostage grabber loads with the carrier name off");
        }

        std::string none_text = original;
        for (const char* key : {"C_CSPlayerPawn.m_flFlashDuration", "C_CSPlayerPawn.m_bIsScoped",
                                "C_CSPlayerPawn.m_iShotsFired", "C_CSWeaponBase.m_bInReload",
                                "C_PlantedC4.m_flDefuseLength", "C_PlantedC4.m_flTimerLength",
                                "C_PlantedC4.m_bBombDefused", "C_PlantedC4.m_bCannotBeDefused",
                                "CCSPlayerController.m_bPawnHasDefuser", "C_C4.m_bStartedArming",
                                "C_CSPlayerPawn.m_angEyeAngles", "CCSPlayerController.m_bPawnHasHelmet",
                                "C_BasePlayerPawn.m_pObserverServices",
                                "CPlayer_ObserverServices.m_hObserverTarget",
                                "C_CSWeaponBase.m_bIsInStealthReload", "C_BaseCSGrenade.m_bPinPulled",
                                "C_CSPlayerPawn.m_flFlashBangTime", "C_CSPlayerPawn.m_flEmitSoundTime",
                                "C_CSPlayerPawn.m_bIsWalking", "C_CSPlayerPawn.m_vRagdollServerOrigin",
                                "C_BasePlayerPawn.m_flDeathTime",
                                "C_CSPlayerPawn.m_bKilledByHeadshot",
                                "C_Inferno.m_nInfernoType",
                                "CPlayer_ObserverServices.m_iObserverMode",
                                "C_CSGameRulesProxy.m_pGameRules",
                                "C_CSGameRules.m_bFreezePeriod",
                                "C_CSGameRules.m_bWarmupPeriod",
                                "C_CSGameRules.m_iFreezeTime",
                                "C_CSGameRules.m_iRoundTime",
                                "C_CSGameRules.m_fRoundStartTime",
                                "C_CSGameRules.m_totalRoundsPlayed",
                                "C_CSPlayerPawn.m_szLastPlaceName",
                                "C_CSPlayerPawn.m_bOnGroundLastTick",
                                "C_C4.m_fArmedTime",
                                "C_CSPlayerResource.m_bombsiteCenterA",
                                "C_CSPlayerResource.m_bombsiteCenterB",
                                "C_Team.m_iScore",
                                "C_BaseEntity.m_iTeamNum",
                                "C_BaseEntity.m_vecAbsVelocity",
                                "C_BasePlayerWeapon.m_pReserveAmmo",
                                "CPlayer_WeaponServices.m_hMyWeapons",
                                "C_CSPlayerPawn.m_szRagdollDamageWeaponName",
                                "CCSPlayerController.m_pActionTrackingServices",
                                "CCSPlayerController_ActionTrackingServices.m_matchStats",
                                "CSPerRoundStats_t.m_iKills",
                                "CSPerRoundStats_t.m_iDeaths",
                                "CSPerRoundStats_t.m_iAssists",
                                "C_CSGameRules.m_iRoundWinStatus",
                                "C_CSGameRules.m_eRoundWinReason",
                                "C_CSGameRules.m_iRoundEndWinnerTeam",
                                "C_CSGameRules.m_eRoundEndReason",
                                "C_CSGameRules.m_iMatchStats_RoundResults",
                                "CSPerRoundStats_t.m_iDamage",
                                "CSPerRoundStats_t.m_iHeadShotKills",
                                "CCSPlayerController_ActionTrackingServices.m_flTotalRoundDamageDealt",
                                "CCSPlayerController_ActionTrackingServices.m_iNumRoundKills",
                                "CCSPlayerController_ActionTrackingServices.m_iNumRoundKillsHeadshots",
                                "C_CSGameRules.m_iNumConsecutiveCTLoses",
                                "C_CSGameRules.m_iNumConsecutiveTerroristLoses",
                                "C_CSPlayerPawn.m_nLastKillerIndex",
                                "C_CSPlayerPawn.m_unCurrentEquipmentValue",
                                "CCSPlayerController.m_iMVPs",
                                "C_CSGameRules.m_nOvertimePlaying",
                                "CCSPlayerController.m_eMvpReason",
                                "CCSPlayerController_InGameMoneyServices.m_iCashSpentThisRound",
                                "C_CSGameRules.m_bBombDropped",
                                "C_CSGameRules.m_gamePhase",
                                "C_CSGameRules.m_bMatchWaitingForResume",
                                "C_CSGameRules.m_bTechnicalTimeOut",
                                "C_CSGameRules.m_bTerroristTimeOutActive",
                                "C_CSGameRules.m_bCTTimeOutActive",
                                "C_CSGameRules.m_flTerroristTimeOutRemaining",
                                "C_CSGameRules.m_flCTTimeOutRemaining",
                                "C_CSPlayerPawn.m_flTimeOfLastInjury",
                                "C_CSPlayerPawn.m_flVelocityModifier",
                                "CCSPlayerController.m_iCompetitiveRanking",
                                "CCSPlayerController.m_iCompetitiveRankType",
                                "CSPerRoundStats_t.m_iUtilityDamage",
                                "CSPerRoundStats_t.m_iEnemiesFlashed",
                                "CCSPlayerController.m_sSanitizedClanTag",
                                "C_CSGameRules.m_nTerroristTimeOuts",
                                "C_CSGameRules.m_nCTTimeOuts",
                                "C_CSTeam.m_scoreFirstHalf",
                                "C_CSTeam.m_scoreSecondHalf",
                                "C_CSTeam.m_scoreOvertime",
                                "C_CSPlayerPawn.m_bResumeZoom",
                                "C_CSPlayerPawn.m_flHealthShotBoostExpirationTime",
                                "C_CSPlayerPawn.m_bIsGrabbingHostage",
                                "C_CSGameRules.m_vMinimapMins",
                                "C_CSGameRules.m_vMinimapMaxs",
                                "CCSPlayerController.m_iCompetitiveRankingPredicted_Win",
                                "CCSPlayerController.m_iCompetitiveRankingPredicted_Loss",
                                "CCSPlayerController.m_iCompetitiveRankingPredicted_Tie",
                                "C_CSPlayerPawn.m_fMolotovDamageTime",
                                "C_CSPlayerPawn.m_bGunGameImmunity",
                                "CBasePlayerController.m_steamID",
                                "CCSPlayerController.m_nPlayerDominated",
                                "CCSPlayerController.m_nPlayerDominatingMe",
                                "C_CSGameRules.m_flGameStartTime",
                                "CCSPlayerController.m_iCompetitiveWins",
                                "C_BaseEntity.m_fFlags",
                                "C_CSPlayerPawn.m_bIsBuyMenuOpen",
                                "C_CSPlayerPawn.m_nWhichBombZone",
                                "C_CSGameRules.m_iHostagesRemaining",
                                "C_CSGameRules.m_bMapHasRescueZone",
                                "C_CSGameRules.m_fWarmupPeriodEnd",
                                "C_Hostage.m_nHostageState",
                                "C_BaseEntity.m_hOwnerEntity",
                                "C_CSPlayerResource.m_hostageRescueX",
                                "C_CSPlayerResource.m_hostageRescueY",
                                "C_CSPlayerResource.m_hostageRescueZ",
                                "C_Hostage.m_isRescued",
                                "C_Hostage.m_hHostageGrabber"}) {
            none_text = strip_field(none_text, key);
        }
        {
            nlohmann::json doc = nlohmann::json::parse(none_text);
            doc["client"].erase("dwGameRules");
            none_text = doc.dump(2) + "\n";
        }
        const auto none_path = tmp_dir / "no-optional-offsets.json";
        std::ofstream(none_path) << none_text;
        Offsets none;
        check(none.load(none_path, soft_err) && !none.havePawnFlash && !none.havePawnScoped &&
                  !none.havePawnShots && !none.haveWeaponReload && !none.haveC4DefuseLength &&
                  !none.haveC4TimerLength && !none.haveC4Defused && !none.haveControllerDefuser &&
                  !none.haveC4Arming && !none.haveC4CannotBeDefused && !none.havePawnEyeAngles &&
                  !none.haveControllerHelmet && !none.haveObserverTarget &&
                  !none.haveWeaponStealthReload && !none.haveWeaponPinPulled &&
                  !none.havePawnFlashEnd && !none.havePawnEmitSound && !none.havePawnWalking &&
                  !none.haveRagdollOrigin && !none.haveDeathTime && !none.haveKilledByHeadshot &&
                  !none.haveInfernoType && !none.haveObserverMode && !none.haveGameRules &&
                  !none.haveGameRulesProxy && !none.haveMatchRules && !none.havePawnPlace &&
                  !none.havePawnOnGround && !none.haveC4ArmedTime && !none.haveBombsiteA &&
                  !none.haveBombsiteB && !none.haveTeamScore && !none.haveEntityTeam &&
                  !none.haveWeaponReserve && !none.haveWeaponList && !none.haveRagdollWeapon &&
                  !none.haveActionTracking && !none.haveMatchStats && !none.haveMatchKills &&
                  !none.haveMatchDeaths && !none.haveMatchAssists && !none.haveEntityVelocity &&
                  !none.haveRoundWinStatus && !none.haveRoundWinReason &&
                  !none.haveRoundEndWinner && !none.haveRoundEndReason &&
                  !none.haveRoundResults && !none.haveMatchDamage && !none.haveMatchHeadshots &&
                  !none.haveRoundDamage && !none.haveRoundKills &&
                  !none.haveRoundKillsHeadshots && !none.haveLossBonus &&
                  !none.haveKillerIndex && !none.haveEquipmentValue && !none.haveMvps &&
                  !none.haveOvertime && !none.haveMvpReason && !none.haveMoneySpent &&
                  !none.haveBombDropped && !none.haveGamePhase && !none.haveMatchPause &&
                  !none.haveTechPause && !none.haveTimeoutT && !none.haveTimeoutCT &&
                  !none.haveTimeoutTRemaining && !none.haveTimeoutCTRemaining &&
                  !none.haveLastInjury && !none.haveVelocityModifier &&
                  !none.haveRanking && !none.haveRankType && !none.haveMatchUtility &&
                  !none.haveMatchFlashes && !none.haveClanTag && !none.haveTimeoutsT &&
                  !none.haveTimeoutsCT && !none.haveScoreFirstHalf &&
                  !none.haveScoreSecondHalf && !none.haveScoreOvertime &&
                  !none.haveResumeZoom && !none.haveHealthShotBoost &&
                  !none.haveGrabbingHostage && !none.haveMinimapMins &&
                  !none.haveMinimapMaxs && !none.havePredWin && !none.havePredLoss &&
                  !none.havePredTie && !none.haveMolotovDamage && !none.haveGunGameImmunity &&
                  !none.haveSteamId && !none.haveDominated && !none.haveDominatingMe &&
                  !none.haveGameStartTime && !none.haveCompetitiveWins &&
                  !none.havePawnFlags && !none.haveBuyMenuOpen && !none.haveWhichBombZone &&
                  !none.haveHostagesRemaining && !none.haveMapHasRescueZone &&
                  !none.haveWarmupEnd && !none.haveHostageState && !none.haveOwnerEntity &&
                  !none.haveRescueZones && !none.haveHostageRescued && !none.haveHostageGrabber,
              "all optional fields absent loads with features off");
        check(none.pawnHealth == off.pawnHealth && none.entityStride == off.entityStride,
              "core fields still load without optional fields");
    }

    // Missing/malformed offsets must fail closed.
    {
        Offsets bad;
        check(!bad.load(tmp_dir / "does-not-exist.json", err), "missing offsets fails");
        const auto bad_json = tmp_dir / "bad-offsets.json";
        std::ofstream(bad_json) << "{ not json";
        check(!bad.load(bad_json, err), "malformed offsets fails");
        check(bad.load(bad_json, err) == false && err.find("parse error") != std::string::npos,
              "malformed offsets reports parse error");
        std::ofstream(tmp_dir / "partial-offsets.json") << "{\"client\":{},\"fields\":{},\"relative\":{}}";
        check(!bad.load(tmp_dir / "partial-offsets.json", err), "empty offsets fails");
        std::ofstream(tmp_dir / "array-offsets.json") << "[]";
        check(!bad.load(tmp_dir / "array-offsets.json", err), "non-object offsets root fails");

        // Structural mutations of a real dump, each refused with a diagnostic.
        std::ifstream base_in(offsets_path, std::ios::binary);
        nlohmann::json base;
        base_in >> base;
        auto write_variant = [&](const char* name, const nlohmann::json& doc) {
            const auto p = tmp_dir / name;
            std::ofstream(p) << doc.dump();
            return p;
        };
        {
            nlohmann::json doc = base;
            doc["client"]["dwEntityList"] = -1;
            check(!bad.load(write_variant("neg-offsets.json", doc), err), "negative offset rejected");
        }
        {
            nlohmann::json doc = base;
            doc["client"]["dwEntityList"] = 12.5;
            check(!bad.load(write_variant("float-offsets.json", doc), err), "fractional offset rejected");
        }
        {
            nlohmann::json doc = base;
            doc["client"] = nlohmann::json::array();
            check(!bad.load(write_variant("array-client.json", doc), err), "non-object client section rejected");
        }
        {
            nlohmann::json doc = base;
            doc["relative"]["entity_chunk_shift"] = 32;
            check(!bad.load(write_variant("shift-offsets.json", doc), err), "oversized chunk shift rejected");
        }
        {
            nlohmann::json doc = base;
            doc["relative"]["controller_stride"] = 4;
            check(!bad.load(write_variant("stride-offsets.json", doc), err), "tiny controller stride rejected");
        }
        {
            // Non-string metadata used to throw out of load(); it must stay diagnostic-only.
            nlohmann::json doc = base;
            doc["generated_utc"] = 12345;
            doc["source"] = nlohmann::json::object();
            Offsets meta;
            const bool ok = meta.load(write_variant("meta-offsets.json", doc), err);
            check(ok, ("non-string metadata still loads: " + err).c_str());
            check(ok && meta.generatedUtc == "unknown" && meta.source == "unknown",
                  "non-string metadata replaced with unknown");
        }
        {
            nlohmann::json doc = base;
            doc["fields"]["C_CSPlayerPawn.m_iHealth"] = 0;
            check(!bad.load(write_variant("zero-field.json", doc), err), "zero field rejected");
        }
        {
            const auto huge = tmp_dir / "huge-offsets.json";
            std::ofstream(huge) << std::string((1u << 20) + 16, ' ');
            check(!bad.load(huge, err) && err.find("too large") != std::string::npos,
                  "oversized offsets rejected before parse");
        }
    }

    // ---- weapon names (1.6.0: C4) ----
    check(std::string(weapon_name(49)) == "C4", "item 49 is C4");
    check(std::string(weapon_name(7)) == "AK-47", "item 7 is AK-47");

    // ---- entity list addressing (1.8.0: chunk pointer is read first) ----
    {
        Offsets eo;
        eo.entityListStart = 0x10;
        eo.entityStride = 0x70;
        eo.entityChunkShift = 9;
        eo.entityChunkStride = 0x8;
        const uintptr_t base = 0x100000;
        const uintptr_t chunk = 0x200000;
        check(entity_chunk_slot(base, eo, 0) == base + 0x10, "chunk slot for entity 0");
        check(entity_chunk_slot(base, eo, 1) == base + 0x10, "entity 1 is in chunk 0");
        check(entity_chunk_slot(base, eo, 512) == base + 0x10 + 0x8, "entity 512 starts chunk 1");
        check(entity_chunk_slot(base, eo, 513) == base + 0x10 + 0x8, "entity 513 is in chunk 1");
        check(entity_in_chunk(chunk, eo, 0) == chunk, "entity 0 is the first slot");
        check(entity_in_chunk(chunk, eo, 1) == chunk + 0x70, "entity 1 is the second slot");
        check(entity_in_chunk(chunk, eo, 512) == chunk, "entity 512 is the first slot of its chunk");
        check(entity_in_chunk(chunk, eo, 513) == chunk + 0x70,
              "entity 513 is the second slot of its chunk");
        eo.entityChunkShift = 4;  // 16 slots per chunk
        check(entity_chunk_slot(base, eo, 20) == base + 0x10 + 0x8,
              "chunk slot follows entityChunkShift");
        check(entity_in_chunk(chunk, eo, 20) == chunk + 0x70 * 4,
              "slot inside the chunk follows entityChunkShift");
    }

    // ---- window tracking (1.4.0) ----
    {
        std::vector<WindowCandidate> wins;
        check(!pick_game_window(wins).valid, "no windows gives no game window");
        WindowCandidate hidden{};
        hidden.visible = false;
        hidden.rect = WindowRect{true, 0, 0, 1920, 1080};
        wins.push_back(hidden);
        check(!pick_game_window(wins).valid, "hidden window is ignored");
        WindowCandidate minimized{};
        minimized.visible = true;
        minimized.minimized = true;
        minimized.rect = WindowRect{true, 0, 0, 1920, 1080};
        wins.push_back(minimized);
        check(!pick_game_window(wins).valid, "minimized window is ignored");
        WindowCandidate tiny{};
        tiny.visible = true;
        tiny.rect = WindowRect{true, 10, 10, 32, 32};
        wins.push_back(tiny);
        check(!pick_game_window(wins).valid, "tiny window is ignored");
        WindowCandidate helper{};
        helper.visible = true;
        helper.rect = WindowRect{true, 100, 100, 400, 300};
        wins.push_back(helper);
        WindowCandidate game{};
        game.visible = true;
        game.rect = WindowRect{true, 1920, 0, 1280, 720};
        wins.push_back(game);
        const WindowRect picked = pick_game_window(wins);
        check(picked.valid && picked.x == 1920 && picked.y == 0 && picked.w == 1280 && picked.h == 720,
              "largest visible window wins");
        const Viewport vp = choose_viewport(picked, 1920, 1080);
        check(vp.x == 1920 && vp.y == 0 && vp.w == 1280 && vp.h == 720,
              "viewport follows the game window");
        const Viewport fallback = choose_viewport(WindowRect{}, 2560, 1440);
        check(fallback.x == 0 && fallback.y == 0 && fallback.w == 2560 && fallback.h == 1440,
              "viewport falls back to the primary monitor");
        const Viewport zero = choose_viewport(WindowRect{}, 0, 0);
        check(zero.w == 1920 && zero.h == 1080, "viewport fallback keeps a sane size");
        check(!find_game_window(0).valid, "pid 0 has no game window");
        check(!find_game_window(GetCurrentProcessId()).valid,
              "console process has no visible game window");
    }

    // ---- firing state (1.1.0) ----
    {
        auto make_snap = [](std::initializer_list<PlayerEsp> players) {
            Snapshot s;
            for (const auto& p : players) s.players[s.player_count++] = p;
            return s;
        };
        auto player = [](int index, int shots) {
            PlayerEsp p;
            p.index = index;
            p.shots_fired = shots;
            return p;
        };

        FiringTracker tracker;
        auto step = [&](std::initializer_list<PlayerEsp> players, bool rendered) {
            Snapshot s = make_snap(players);
            tracker.update(s);
            if (rendered) tracker.consume();
            return s;
        };

        // First sight with a non-zero counter must not light the dot.
        Snapshot s = step({player(5, 3)}, true);
        check(!s.players[0].firing, "first sight with shots > 0 does not fire");

        // Rising count lights the dot; equal count clears it.
        s = step({player(5, 4)}, true);
        check(s.players[0].firing, "rising shots_fired lights firing dot");
        s = step({player(5, 4)}, true);
        check(!s.players[0].firing, "steady shots_fired clears firing dot");

        // A falling count (new round / respawn) clears it and re-baselines.
        s = step({player(5, 6)}, true);
        check(s.players[0].firing, "second rise fires again");
        s = step({player(5, 0)}, true);
        check(!s.players[0].firing, "falling shots_fired clears firing dot");
        s = step({player(5, 1)}, true);
        check(s.players[0].firing, "rise after reset fires");

        // Keyed by PlayerEsp::index, not array position: a different player
        // at slot 0 must not inherit index 5's counter.
        s = step({player(3, 0), player(5, 1)}, true);
        check(!s.players[0].firing && !s.players[1].firing,
              "array reorder does not inherit another player's counter");
        s = step({player(3, 1), player(5, 2)}, true);
        check(s.players[0].firing && s.players[1].firing,
              "both players fire when their own counters rise");

        // Disappearing resets the baseline: reappearing mid-round with a
        // higher counter must not light a stale dot.
        s = step({player(3, 1)}, true);
        s = step({player(3, 1), player(5, 9)}, true);
        check(!s.players[1].firing, "reappearing player does not inherit stale counter");

        // Unknown shots_fired (-1) never fires and resets the baseline.
        s = step({player(3, -1)}, true);
        check(!s.players[0].firing, "unknown shots_fired never fires");
        s = step({player(3, 5)}, true);
        check(!s.players[0].firing, "counter after unknown is a fresh baseline");

        // Out-of-range index is ignored safely.
        s = step({player(999, 5)}, true);
        check(!s.players[0].firing, "out-of-range player index does not fire");

        // Coalescing: a rising sample that is throttled (not rendered) must
        // stay latched until the next rendered frame consumes it.
        FiringTracker coalesced;
        auto cstep = [&](std::initializer_list<PlayerEsp> players, bool rendered) {
            Snapshot cs = make_snap(players);
            coalesced.update(cs);
            if (rendered) coalesced.consume();
            return cs;
        };
        cstep({player(7, 2)}, true);                 // rendered baseline
        Snapshot c = cstep({player(7, 3)}, false);   // throttled rise
        check(c.players[0].firing, "throttled rising sample sets firing");
        c = cstep({player(7, 3)}, true);             // steady sample rendered
        check(c.players[0].firing, "coalesced firing survives until rendered frame");
        c = cstep({player(7, 3)}, true);             // next steady frame after render
        check(!c.players[0].firing, "firing clears after rendered frame consumes it");

        // A falling count or disappearance before render clears the latch.
        cstep({player(7, 4)}, false);                // throttled rise
        c = cstep({player(7, 0)}, true);             // reset before render
        check(!c.players[0].firing, "falling count before render clears latched firing");
        cstep({player(7, 1)}, false);                // throttled rise
        c = cstep({player(8, 0)}, true);             // player 7 disappeared before render
        check(!c.players[0].firing, "disappearance before render clears latched firing");
        c = cstep({player(7, 1)}, true);             // reappears steady
        check(!c.players[0].firing, "reappearing after disappearance does not fire");

        // Posting does not consume: submits between PostMessage and the
        // render() snapshot copy must keep the latched transition alive.
        cstep({player(7, 2)}, true);                 // rendered baseline
        c = cstep({player(7, 3)}, false);            // rise, posted, not rendered yet
        check(c.players[0].firing, "rise before render sets firing");
        c = cstep({player(7, 3)}, false);            // another submit before render
        check(c.players[0].firing, "latch survives submits between post and render");
        c = cstep({player(7, 3)}, true);             // render copies and consumes
        check(c.players[0].firing, "rendered frame still shows latched firing");
        c = cstep({player(7, 3)}, true);             // next frame after render
        check(!c.players[0].firing, "firing clears after render consumes the latch");
    }

    // ---- frame pacer (1.5.0) ----
    {
        auto count_posts = [](int reader_hz, int fps, int frames) {
            FramePacer pacer;
            int posts = 0;
            const int64_t step = 1000000 / reader_hz;
            for (int i = 0; i < frames; ++i) {
                if (pacer.due(static_cast<int64_t>(i) * step, fps)) ++posts;
            }
            return posts;
        };
        // A 120 Hz reader with render_fps 90 posts about 90 frames a second,
        // not 60 (every other frame).
        const int p90 = count_posts(120, 90, 120);
        check(p90 >= 89 && p90 <= 91, "120 Hz reader with 90 fps posts about 90 frames");
        const int p60 = count_posts(120, 60, 120);
        check(p60 >= 59 && p60 <= 61, "120 Hz reader with 60 fps posts about 60 frames");
        const int p30 = count_posts(120, 30, 120);
        check(p30 >= 29 && p30 <= 31, "120 Hz reader with 30 fps posts about 30 frames");
        check(count_posts(30, 90, 30) == 30, "30 Hz reader posts every frame at 90 fps");
        check(count_posts(240, 144, 240) >= 143 && count_posts(240, 144, 240) <= 145,
              "240 Hz reader with 144 fps posts about 144 frames");

        // A long stall posts once and resyncs, no burst.
        FramePacer stall;
        check(stall.due(0, 90), "first frame posts");
        check(!stall.due(1000, 90), "frame before the interval waits");
        check(stall.due(1000000, 90), "frame after a long stall posts");
        check(!stall.due(1001000, 90), "no burst after a long stall");
        check(stall.due(1011111, 90), "pacing resumes after the stall");

        // fps is clamped to a sane range.
        FramePacer low;
        check(low.due(0, 0), "zero fps still posts the first frame");
        check(!low.due(500000, 0), "zero fps clamps to 1 fps");
        check(low.due(1000000, 0), "1 fps posts after one second");
    }

    // ---- header toast (1.6.0) ----
    {
        Toast toast;
        check(!toast.active(0), "empty toast is not active");
        toast.show(L"offsets reloaded", Rgba{120, 235, 160, 235}, 1000, 2500);
        check(toast.active(1000) && toast.active(3499), "toast is active during its window");
        check(!toast.active(3500), "toast expires at the deadline");
        toast.show(L"config reloaded", Rgba{1, 2, 3, 255}, 5000, 1500);
        check(toast.active(5000) && toast.text == L"config reloaded" && toast.color.r == 1,
              "new toast replaces the old one");
        toast.clear();
        check(!toast.active(5000), "cleared toast is not active");
        toast.show(L"zero", Rgba{255, 255, 255, 255}, 100, 0);
        check(!toast.active(100), "zero duration toast is not active");
    }

    // ---- ESP style, layout and animation (1.2.0) ----
    {
        // Box geometry from projected feet/eye.
        const BoxGeometry b = compute_box(Vec2{500.0f, 400.0f}, Vec2{500.0f, 100.0f}, 1920.0f, 1080.0f);
        check(b.visible, "box visible for a normal player");
        check(std::fabs(b.top - 70.0f) < 0.01f, "box top lifts 10% above the eye");
        check(std::fabs(b.height - 330.0f) < 0.01f, "box height spans lifted top to feet");
        check(std::fabs(b.width - 330.0f * 0.42f) < 0.01f, "box width is 42% of height");
        check(std::fabs(b.left - (500.0f - b.width * 0.5f)) < 0.01f, "box centered on the player");
        check(!compute_box(Vec2{500.0f, 100.0f}, Vec2{500.0f, 100.0f}, 1920.0f, 1080.0f).visible,
              "degenerate eye-to-feet rejected");
        check(!compute_box(Vec2{500.0f, 100.0f}, Vec2{500.0f, 300.0f}, 1920.0f, 1080.0f).visible,
              "inverted eye-to-feet rejected");
        check(!compute_box(Vec2{500.0f, 4000.0f}, Vec2{500.0f, 100.0f}, 1920.0f, 1080.0f).visible,
              "oversized box rejected");
        const BoxGeometry culled = compute_box(Vec2{-500.0f, 400.0f}, Vec2{-500.0f, 100.0f}, 1920.0f, 1080.0f);
        check(!culled.visible, "off-screen box culled");
        const BoxGeometry tiny = compute_box(Vec2{500.0f, 400.0f}, Vec2{500.0f, 390.0f}, 1920.0f, 1080.0f);
        check(tiny.visible && tiny.width >= 8.0f, "tiny box keeps minimum width");

        // Health color thresholds.
        check(health_color(100).g == 224 && health_color(61).g == 224, "health > 60 is green");
        check(health_color(60).r == 255 && health_color(60).g == 205, "health 60 is amber");
        check(health_color(31).g == 205, "health 31 is amber");
        check(health_color(30).r == 255 && health_color(30).g == 74, "health 30 is red");
        check(health_color(0).g == 74, "health 0 is red");

        // Color blending.
        const Rgba a{0, 0, 0, 255};
        const Rgba bcol{200, 100, 50, 255};
        const Rgba mid = blend_color(a, bcol, 0.5f);
        check(mid.r == 100 && mid.g == 50 && mid.b == 25, "blend midpoint");
        check(blend_color(a, bcol, 0.0f).r == 0 && blend_color(a, bcol, 1.0f).r == 200, "blend endpoints");
        check(blend_color(a, bcol, 2.0f).r == 200, "blend clamps t");
        check(with_alpha(Rgba{10, 20, 30, 200}, 0.5f).a == 100, "with_alpha scales alpha");

        // Bar fill grows from the bottom.
        const EspRect track{10.0f, 20.0f, 4.0f, 100.0f};
        const EspRect half = bar_fill_rect(track, 0.5f);
        check(std::fabs(half.y - 70.0f) < 0.01f && std::fabs(half.h - 50.0f) < 0.01f, "bar half fill");
        check(bar_fill_rect(track, 0.0f).h == 0.0f, "bar empty fill");
        check(std::fabs(bar_fill_rect(track, 1.5f).h - 100.0f) < 0.01f, "bar fill clamps to full");

        // Exponential approach.
        check(exp_approach(0.0f, 1.0f, 0.0f, 0.1f) == 0.0f, "approach with dt 0 holds");
        check(std::fabs(exp_approach(0.0f, 1.0f, 10.0f, 0.1f) - 1.0f) < 0.001f, "approach converges");
        const float step = exp_approach(0.0f, 1.0f, 0.016f, 0.1f);
        check(step > 0.0f && step < 1.0f, "approach moves partway");
        check(exp_approach(0.5f, 0.0f, 0.016f, 0.1f) < 0.5f, "approach decays toward zero");

        // Info segments follow config flags.
        PlayerEsp p{};
        std::snprintf(p.weapon, sizeof(p.weapon), "AK-47");
        p.clip = 30;
        Config icfg;
        auto segs = info_segments(p, icfg, 24.4f);
        check(segs.size() == 3, "info has weapon, clip and distance");
        check(segs[0].text == L"AK-47" && segs[0].role == InfoRole::Primary, "weapon segment");
        check(segs[1].text == L"30" && segs[1].role == InfoRole::Accent, "clip segment");
        check(segs[2].text == L"24m" && segs[2].role == InfoRole::Muted, "distance segment");
        icfg.money = true;
        icfg.ping = true;
        p.money = 4200;
        p.ping = 18;
        segs = info_segments(p, icfg, 10.0f);
        check(segs.size() == 5 && segs[3].text == L"$4200" && segs[4].text == L"18ms",
              "money and ping segments");
        icfg.weapon = false;
        icfg.distance = false;
        icfg.money = false;
        icfg.ping = false;
        check(info_segments(p, icfg, 10.0f).empty(), "all info flags off yields no segments");
        p.clip = -1;
        icfg.weapon = true;
        segs = info_segments(p, icfg, 10.0f);
        check(segs.size() == 1 && segs[0].text == L"AK-47", "unknown clip omits the clip segment");

        // Chips.
        ChipDef chips[32];
        check(player_chips(p, true, chips) == 0, "clean player has no chips");
        p.flashed = true;
        p.scoped = true;
        p.defusing = true;
        check(player_chips(p, true, chips) == 3, "three chips when three flags on");
        check(std::wstring(chips[0].label) == L"FLASH" && std::wstring(chips[1].label) == L"SCOPED" &&
                  std::wstring(chips[2].label) == L"DEFUSING",
              "chip order is FLASH, SCOPED, DEFUSING");
        check(chips[0].slot == 0 && chips[1].slot == 1 && chips[2].slot == 2,
              "chips carry their animation slot");
        p.reloading = true;
        check(player_chips(p, true, chips) == 4 && std::wstring(chips[3].label) == L"RELOAD" &&
                  chips[3].slot == 3,
              "reload chip is last with slot 3");
        p.flashed = false;
        p.defusing = false;
        check(player_chips(p, true, chips) == 2 && chips[0].slot == 1 && chips[1].slot == 3,
              "scoped and reload chips keep their animation slots");
        p.scoped = false;
        check(player_chips(p, true, chips) == 1 && chips[0].slot == 3,
              "reload-only chip keeps its animation slot");
        p.reloading = false;
        check(player_chips(p, false, chips) == 0, "status_flags off hides chips");

        // 1.6.0: C4 carrier, planting and defuse kit chips.
        p.has_c4 = true;
        check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"C4" &&
                  chips[0].slot == 4,
              "C4 carrier chip uses slot 4");
        p.planting = true;
        check(player_chips(p, true, chips) == 1 && std::wstring(chips[0].label) == L"PLANTING" &&
                  chips[0].slot == 4,
              "PLANTING chip replaces C4 in slot 4");
        p.has_kit = true;
        check(player_chips(p, true, chips) == 2 && std::wstring(chips[1].label) == L"KIT" &&
                  chips[1].slot == 5,
              "KIT chip uses slot 5");
        p.planting = false;
        check(player_chips(p, true, chips) == 2 && std::wstring(chips[0].label) == L"C4",
              "C4 chip returns when planting stops");
        p.has_c4 = false;
        p.has_kit = false;
        check(player_chips(p, true, chips) == 0, "clean player again has no chips");

        // Bomb formatting.
        BombEsp bomb{};
        bomb.valid = true;
        bomb.ticking = true;
        bomb.site = 0;
        bomb.blow_time = 112.4f;
        check(bomb_title(bomb) == L"C4 \u00B7 SITE A", "bomb site A title");
        bomb.site = 1;
        check(bomb_title(bomb) == L"C4 \u00B7 SITE B", "bomb site B title");
        check(bomb_time_text(bomb, 100.0f) == L"12.4s", "bomb countdown text");
        check(std::fabs(bomb_progress(bomb, 100.0f) - 12.4f / 40.0f) < 0.001f, "bomb progress fraction");
        check(!bomb_urgent(bomb, 100.0f), "bomb not urgent above 5s");
        check(bomb_urgent(bomb, 108.0f), "bomb urgent at 4.4s");
        bomb.being_defused = true;
        bomb.defuse_countdown = 104.2f;
        check(bomb_defuse_outcome(bomb) == DefuseOutcome::InTime, "defuse in time outcome");
        check(bomb_title(bomb) == L"DEFUSE OK", "defusing in time title");
        check(bomb_time_text(bomb, 100.0f) == L"4.2s", "defuse countdown text");
        check(std::fabs(bomb_progress(bomb, 100.0f) - 0.42f) < 0.001f, "defuse progress fraction");
        check(bomb_urgent(bomb, 100.0f), "defusing is always urgent");

        // 1.6.0: a defuse that ends after the bomb blows shows TOO LATE and
        // the bomb fuse instead of the defuse countdown.
        bomb.defuse_countdown = 115.0f;
        check(bomb_defuse_outcome(bomb) == DefuseOutcome::TooLate, "defuse too late outcome");
        check(bomb_title(bomb) == L"TOO LATE", "too late title");
        check(bomb_time_text(bomb, 100.0f) == L"12.4s", "too late shows the bomb time");
        check(std::fabs(bomb_progress(bomb, 100.0f) - 12.4f / 40.0f) < 0.001f,
              "too late shows the bomb progress");
        bomb.defuse_countdown = 0.0f;
        check(bomb_defuse_outcome(bomb) == DefuseOutcome::Unknown && bomb_title(bomb) == L"DEFUSING",
              "missing defuse time falls back to DEFUSING");
        bomb.defuse_countdown = 104.2f;

        // 1.6.0: bomb card tags (KIT, NO KIT, NO DEFUSE).
        BombEsp tagged{};
        tagged.valid = true;
        tagged.ticking = true;
        tagged.blow_time = 112.4f;
        check(!bomb_tag(tagged).show, "ticking bomb has no tag");
        tagged.being_defused = true;
        tagged.defuse_countdown = 104.2f;
        tagged.defuse_length = 5.0f;
        const BombTag kit_tag = bomb_tag(tagged);
        check(kit_tag.show && kit_tag.text == L"KIT" && kit_tag.color.b == 255,
              "defusing with kit shows KIT tag");
        tagged.defuse_length = 10.0f;
        const BombTag nokit_tag = bomb_tag(tagged);
        check(nokit_tag.show && nokit_tag.text == L"NO KIT", "defusing without kit shows NO KIT tag");
        tagged.cannot_be_defused = true;
        const BombTag nodef_tag = bomb_tag(tagged);
        check(nodef_tag.show && nodef_tag.text == L"NO DEFUSE", "cannot-be-defused bomb shows NO DEFUSE tag");
        tagged.cannot_be_defused = false;
        tagged.defused = true;
        tagged.being_defused = false;
        check(!bomb_tag(tagged).show, "defused bomb has no tag");

        // 1.4.0: real fuse and defuse lengths, kit tag and defused state.
        BombEsp fast = bomb;
        fast.being_defused = false;
        fast.defused = false;
        fast.timer_length = 20.0f;
        fast.blow_time = 110.0f;
        check(std::fabs(bomb_progress(fast, 100.0f) - 0.5f) < 0.001f, "bomb progress uses timer_length");
        fast.timer_length = 0.0f;
        check(std::fabs(bomb_progress(fast, 100.0f) - 10.0f / 40.0f) < 0.001f,
              "bad timer_length falls back to 40s");
        BombEsp kit = bomb;
        kit.defuse_length = 5.0f;
        kit.defuse_countdown = 102.5f;
        check(bomb_has_kit(kit), "5s defuse is a kit");
        check(std::fabs(bomb_progress(kit, 100.0f) - 0.5f) < 0.001f, "kit defuse progress uses 5s");
        kit.defuse_length = 10.0f;
        check(!bomb_has_kit(kit), "10s defuse is no kit");
        check(std::fabs(bomb_progress(kit, 100.0f) - 0.25f) < 0.001f, "no-kit defuse progress uses 10s");
        kit.defuse_length = 0.0f;
        check(!bomb_has_kit(kit) && std::fabs(bomb_progress(kit, 100.0f) - 0.25f) < 0.001f,
              "bad defuse_length falls back to 10s");
        BombEsp done = bomb;
        done.defused = true;
        done.being_defused = false;
        check(bomb_title(done) == L"DEFUSED", "defused title");
        check(bomb_time_text(done, 100.0f) == L"0.0s", "defused time text");
        check(!bomb_urgent(done, 100.0f), "defused card is not urgent");
        check(bomb_progress(done, 100.0f) == 1.0f, "defused bar is full");

        // Animator: fade in, smoothing, firing glow, fade out, animations off.
        auto make_snap = [](std::initializer_list<PlayerEsp> players) {
            Snapshot s;
            s.in_game = true;
            s.view.m[0] = s.view.m[5] = s.view.m[10] = s.view.m[15] = 1.0f;
            for (const auto& pl : players) s.players[s.player_count++] = pl;
            return s;
        };
        auto mk = [](int index, int health, bool firing) {
            PlayerEsp pl{};
            pl.index = index;
            pl.health = health;
            pl.armor = 50;
            pl.origin = Vec3{0.0f, -0.5f, 0.0f};
            pl.head = Vec3{0.0f, 0.2f, 0.0f};
            pl.firing = firing;
            return pl;
        };
        Config acfg;
        EspAnimator anim;
        Snapshot s1 = make_snap({mk(4, 80, false)});
        anim.update(s1, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].active && anim.players[4].alpha > 0.0f && anim.players[4].alpha < 1.0f,
              "player fades in from zero");
        check(std::fabs(anim.players[4].health_frac - 0.8f) < 0.001f, "first sight snaps health bar");
        for (int i = 0; i < 60; ++i) anim.update(s1, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].alpha > 0.99f, "player reaches full alpha");

        Snapshot s2 = make_snap({mk(4, 40, true)});
        anim.update(s2, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].health_frac > 0.4f && anim.players[4].health_frac < 0.8f,
              "health bar smooths toward the new value");
        check(anim.players[4].health_trail > anim.players[4].health_frac,
              "damage trail lags behind the health fill");
        check(anim.players[4].fire_glow == 1.0f, "firing frame lights the glow");
        Snapshot s3 = make_snap({mk(4, 40, false)});
        anim.update(s3, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].fire_glow > 0.5f && anim.players[4].fire_glow < 1.0f,
              "firing glow decays after the shot frame");
        for (int i = 0; i < 30; ++i) anim.update(s3, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].fire_glow < 0.1f, "firing glow fades out");
        check(std::fabs(anim.players[4].health_frac - 0.4f) < 0.01f, "health bar settles");
        check(anim.players[4].health_trail > anim.players[4].health_frac &&
                  anim.players[4].health_trail < 0.8f,
              "damage trail decays toward the new health");
        for (int i = 0; i < 120; ++i) anim.update(s3, acfg, 1920.0f, 1080.0f, 0.016f);
        check(std::fabs(anim.players[4].health_trail - 0.4f) < 0.02f, "damage trail catches up");
        Snapshot heal = make_snap({mk(4, 90, false)});
        anim.update(heal, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].health_trail >= anim.players[4].health_frac,
              "healing snaps the damage trail");

        // Spotted tint blend.
        PlayerEsp sp = mk(4, 40, false);
        sp.spotted = true;
        Snapshot s4 = make_snap({sp});
        anim.update(s4, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].spotted_mix > 0.0f && anim.players[4].spotted_mix < 1.0f,
              "spotted tint blends in");
        for (int i = 0; i < 60; ++i) anim.update(s4, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].spotted_mix > 0.99f, "spotted tint reaches full");

        // Chips fade in.
        PlayerEsp cp = mk(4, 40, false);
        cp.flashed = true;
        Snapshot s5 = make_snap({cp});
        anim.update(s5, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].chip_alpha[0] > 0.0f && anim.players[4].chip_alpha[0] < 1.0f,
              "chip fades in");
        check(anim.players[4].chip_alpha[1] == 0.0f, "inactive chip stays hidden");
        PlayerEsp rp = mk(4, 40, false);
        rp.reloading = true;
        Snapshot s5b = make_snap({rp});
        anim.update(s5b, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].chip_alpha[3] > 0.0f && anim.players[4].chip_alpha[3] < 1.0f,
              "reload chip fades in");
        PlayerEsp c4p = mk(4, 40, false);
        c4p.has_c4 = true;
        c4p.planting = true;
        c4p.has_kit = true;
        Snapshot s5c = make_snap({c4p});
        anim.update(s5c, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].chip_alpha[4] > 0.0f && anim.players[4].chip_alpha[4] < 1.0f &&
                  anim.players[4].chip_alpha[5] > 0.0f && anim.players[4].chip_alpha[5] < 1.0f,
              "C4/PLANTING and KIT chips fade in");

        // Disappearance fades out then deactivates.
        Snapshot empty = make_snap({});
        anim.update(empty, acfg, 1920.0f, 1080.0f, 0.016f);
        check(anim.players[4].active && anim.players[4].alpha < 1.0f, "missing player fades out");
        for (int i = 0; i < 60; ++i) anim.update(empty, acfg, 1920.0f, 1080.0f, 0.016f);
        check(!anim.players[4].active, "faded player deactivates");

        // Animations off snaps everything.
        Config no_anim;
        no_anim.animations = false;
        EspAnimator snap_anim;
        PlayerEsp fp = mk(9, 55, true);
        fp.flashed = true;
        Snapshot s6 = make_snap({fp});
        snap_anim.update(s6, no_anim, 1920.0f, 1080.0f, 0.016f);
        check(snap_anim.players[9].alpha == 1.0f && snap_anim.players[9].fire_glow == 1.0f &&
                  snap_anim.players[9].chip_alpha[0] == 1.0f &&
                  std::fabs(snap_anim.players[9].health_frac - 0.55f) < 0.001f,
              "animations off snaps to targets");
        snap_anim.update(empty, no_anim, 1920.0f, 1080.0f, 0.016f);
        check(!snap_anim.players[9].active, "animations off drops missing players immediately");

        // Bomb card fades in and out.
        Snapshot sb = make_snap({});
        sb.bomb.valid = true;
        sb.bomb.ticking = true;
        sb.bomb.blow_time = 110.0f;
        sb.curtime = 100.0f;
        EspAnimator banim;
        banim.update(sb, acfg, 1920.0f, 1080.0f, 0.016f);
        check(banim.bomb_alpha > 0.0f && banim.bomb_alpha < 1.0f, "bomb card fades in");
        for (int i = 0; i < 60; ++i) banim.update(sb, acfg, 1920.0f, 1080.0f, 0.016f);
        check(banim.bomb_alpha > 0.99f && banim.last_bomb.valid, "bomb card settles visible");
        banim.update(empty, acfg, 1920.0f, 1080.0f, 0.016f);
        check(banim.bomb_alpha < 1.0f, "bomb card fades out");

        // 1.4.0: defused card shows for a short hold, then fades out.
        Snapshot sd = make_snap({});
        sd.bomb.valid = true;
        sd.bomb.defused = true;
        sd.bomb.ticking = false;
        sd.curtime = 100.0f;
        EspAnimator danim;
        for (int i = 0; i < 10; ++i) danim.update(sd, acfg, 1920.0f, 1080.0f, 0.05f);
        check(danim.bomb_alpha > 0.9f && danim.last_bomb.defused, "defused card shows");
        for (int i = 0; i < 60; ++i) danim.update(sd, acfg, 1920.0f, 1080.0f, 0.05f);
        check(danim.bomb_alpha < 0.05f, "defused card fades out after the hold");
        Snapshot sb2 = make_snap({});
        sb2.bomb.valid = true;
        sb2.bomb.ticking = true;
        sb2.bomb.blow_time = 110.0f;
        sb2.curtime = 100.0f;
        for (int i = 0; i < 10; ++i) danim.update(sb2, acfg, 1920.0f, 1080.0f, 0.05f);
        check(danim.bomb_alpha > 0.9f && !danim.last_bomb.defused, "new ticking bomb shows again");
    }

    test_bomb_extras();
    test_ui_round();
    test_world_round();
    test_radar_round();
    test_aware_round();
    test_icons_round();
    test_ammo_round();
    test_alert_round();
    test_death_round();
    test_area_round();
    test_trail_round();
    test_last_seen_round();
    test_focus_round();
    test_smoke_round();
    test_fade_round();
    test_feedback_round();
    test_economy_round();
    test_trace_round();
    test_motion_round();
    test_awareness_round();
    test_hearing_round();
    test_round_hud_round();
    test_radar_fov_round();
    test_event_log_round();
    test_reserve_ammo_round();
    test_equipment_round();
    test_dropped_ammo_round();
    test_death_weapon_round();
    test_radar_enemy_fov_round();
    test_jump_stats_round();
    test_clutch_round();
    test_player_stats_round();
    test_player_table_round();
    test_nade_predict_round();
    test_last_seen_screen_round();
    test_round_end_round();
    test_table_stats_round();
    test_team_utility_round();
    test_round_damage_round();
    test_loss_bonus_round();
    test_kill_feed_round();
    test_enemy_gear_round();
    test_round_end_score_round();
    test_table_mvp_round();
    test_match_point_round();
    test_round_mvp_round();
    test_enemy_spent_round();
    test_radar_aim_ring();
    test_bomb_events_round();
    test_match_over_round();
    test_match_pause_round();
    test_hurt_tagged_round();
    test_death_info_round();
    test_fps_round();
    test_round_number_fix();
    test_table_rank_round();
    test_table_utility_round();
    test_half_score_round();
    test_round_result_fix();
    test_name_read_round();
    test_clan_tag_round();
    test_match_summary_round();
    test_timeout_left_round();
    test_half_score_game_round();
    test_minimap_round();
    test_state_chips_round();
    test_pred_rating_round();
    test_burning_immune_chips_round();
    test_bot_domination_round();
    test_match_summary_extra_round();
    test_duck_buy_zone_chips_round();
    test_simple_mode_round();
    test_hostage_warmup_round();
    test_nade_thrower_round();
    test_rescue_zones_round();
    test_agent_round();

    // ---- world to screen ----
    {
        ViewMatrix identity{};
        identity.m[0] = identity.m[5] = identity.m[10] = identity.m[15] = 1.0f;
        Vec2 out{};
        check(identity.world_to_screen(Vec3{0, 0, 0}, 1920, 1080, out) && out.x == 960.0f && out.y == 540.0f,
              "origin projects to screen center");
        // +Y in clip space is up, so a point at y=+1 draws above center.
        check(identity.world_to_screen(Vec3{0, 1, 0}, 1920, 1080, out) && out.y == 0.0f,
              "positive clip Y maps upward on screen");
        ViewMatrix depth{};
        depth.m[0] = depth.m[5] = 1.0f;
        depth.m[14] = 1.0f;  // w = z
        check(!depth.world_to_screen(Vec3{0, 0, -5}, 1920, 1080, out), "negative w rejected");
        check(depth.world_to_screen(Vec3{0, 0, 5}, 1920, 1080, out), "positive w accepted");
        ViewMatrix zero{};
        check(!zero.world_to_screen(Vec3{0, 0, 0}, 1920, 1080, out), "zero matrix fails closed");
    }

    // ---- color parsing ----
    {
        Rgba c;
        check(parse_color("#FF8040", c) && c.r == 255 && c.g == 128 && c.b == 64 && c.a == 255, "hex rgb");
        check(parse_color("#11223344", c) && c.a == 0x44, "hex rgba");
        check(!parse_color("FF8040", c), "missing # rejected");
        check(!parse_color("#FFF", c), "short hex rejected");
        check(!parse_color("#GG8040", c), "non-hex rejected");
    }

    // ---- key names ----
    check(vk_from_name("F8") == 0x77, "F8 maps to VK_F8");
    check(vk_from_name("insert") == 0x2D, "case-insensitive INSERT");
    check(vk_from_name("END") == 0x23, "END key");
    check(vk_from_name("NOPE") == 0, "unknown key is 0");

    // ---- config round trip ----
    {
        Config cfg;
        cfg.enabled = false;
        cfg.box = true;
        cfg.corner_box = false;
        cfg.max_distance = 1500.0f;
        cfg.reader_hz = 240;
        cfg.render_fps = 144;
        cfg.status_flags = false;
        cfg.firing_dot = false;
        cfg.animations = false;
        cfg.auto_update = false;
        cfg.bomb_marker = false;
        cfg.grenades = false;
        cfg.offscreen_arrows = false;
        cfg.radar = false;
        cfg.kits = false;
        cfg.look_lines = false;
        cfg.aim_warning = false;
        cfg.spectators = false;
        cfg.radar_rotate = false;
        cfg.radar_range = 2400.0f;
        cfg.weapons = false;
        cfg.radar_size = 220.0f;
        cfg.weapon_icons = false;
        cfg.radar_names = true;
        cfg.radar_look = false;
        cfg.ammo_bar = true;
        cfg.sound_esp = false;
        cfg.death_markers = false;
        cfg.spotted_only = true;
        cfg.area_effects = false;
        cfg.radar_health = true;
        cfg.trails = true;
        cfg.nade_warning = false;
        cfg.radar_timers = false;
        cfg.radar_last_seen = false;
        cfg.spectator_mode = false;
        cfg.radar_square = true;
        cfg.focus_target = true;
        cfg.distance_fade = true;
        cfg.crosshair_fade = true;
        cfg.far_dot = true;
        cfg.damage_numbers = true;
        cfg.projectile_trails = true;
        cfg.enemy_economy = true;
        cfg.bullet_tracers = true;
        cfg.movement_hud = true;
        cfg.player_speed = true;
        cfg.radar_height = true;
        cfg.hitmarker = true;
        cfg.head_dot = true;
        cfg.velocity_vectors = true;
        cfg.sound_arrows = true;
        cfg.legit_mode = true;
        cfg.heard_list = true;
        cfg.arrow_info = true;
        cfg.round_hud = true;
        cfg.radar_sites = false;
        cfg.callout = true;
        cfg.radar_fov = true;
        cfg.event_log = true;
        cfg.reserve_ammo = true;
        cfg.equipment = true;
        cfg.dropped_ammo = true;
        cfg.radar_enemy_fov = true;
        cfg.clutch_esp = true;
        cfg.player_stats = true;
        cfg.player_table = true;
        cfg.nade_predict = true;
        cfg.last_seen = true;
        cfg.round_end = true;
        cfg.round_history = true;
        cfg.table_stats = true;
        cfg.team_utility = true;
        cfg.round_damage = true;
        cfg.kill_feed = true;
        cfg.show_fps = true;
        cfg.table_rank = true;
        cfg.match_summary = true;
        cfg.radar_map = true;
        cfg.hostages = false;
        cfg.nade_thrower = false;
        cfg.rescue_zones = false;
        cfg.advanced_ui = true;
        cfg.mode_key = "F6";
        cfg.toggle_key = "F7";
        cfg.update_key = "F11";
        cfg.enemy_color = Rgba{1, 2, 3, 200};
        const auto cfg_path = tmp_dir / "config.json";
        std::string cerr;
        const bool saved = cfg.save(cfg_path, cerr);
        check(saved, ("config saves: " + cerr).c_str());

        Config loaded;
        loaded.enemy_color = Rgba{9, 9, 9, 255};
        loaded.max_distance = 42.0f;
        const bool config_loaded = loaded.load(cfg_path, cerr);
        check(config_loaded, ("config loads: " + cerr).c_str());
        check(!loaded.enabled && loaded.box && !loaded.corner_box, "bool fields round-trip");
        check(loaded.max_distance == 1500.0f, "max_distance round-trips");
        check(loaded.reader_hz == 240 && loaded.render_fps == 144,
              "reader_hz and render_fps round-trip");
        check(!loaded.status_flags && !loaded.firing_dot, "1.1.0 flags round-trip");
        check(!loaded.animations, "animations flag round-trips");
        check(!loaded.auto_update, "auto_update flag round-trips");
        check(!loaded.bomb_marker && !loaded.grenades && !loaded.offscreen_arrows,
              "1.8.0 flags round-trip");
        check(!loaded.radar && !loaded.kits, "1.9.0 flags round-trip");
        check(!loaded.look_lines && !loaded.aim_warning && !loaded.spectators && !loaded.radar_rotate,
              "1.10.0 flags round-trip");
        check(loaded.radar_range == 2400.0f, "radar_range round-trips");
        check(!loaded.weapons && loaded.radar_size == 220.0f, "1.11.0 flags round-trip");
        check(!loaded.weapon_icons && loaded.radar_names && !loaded.radar_look,
              "1.12.0 flags round-trip");
        check(loaded.ammo_bar, "1.13.0 flags round-trip");
        check(!loaded.sound_esp, "1.14.0 flags round-trip");
        check(!loaded.death_markers && loaded.spotted_only, "1.15.0 flags round-trip");
        check(!loaded.area_effects && loaded.radar_health, "1.16.0 flags round-trip");
        check(loaded.trails && !loaded.nade_warning && !loaded.radar_timers,
              "1.17.0 flags round-trip");
        check(!loaded.radar_last_seen && !loaded.spectator_mode, "1.18.0 flags round-trip");
        check(loaded.radar_square && loaded.focus_target, "1.19.0 flags round-trip");
        check(loaded.distance_fade, "1.20.0 flags round-trip");
        check(loaded.crosshair_fade && loaded.far_dot, "1.21.0 flags round-trip");
        check(loaded.damage_numbers && loaded.projectile_trails, "1.22.0 flags round-trip");
        check(loaded.enemy_economy, "1.23.0 flags round-trip");
        check(loaded.bullet_tracers, "1.24.0 flags round-trip");
        check(loaded.movement_hud && loaded.player_speed && loaded.radar_height && loaded.hitmarker,
              "1.25.0 flags round-trip");
        check(loaded.head_dot && loaded.velocity_vectors && loaded.sound_arrows,
              "1.26.0 flags round-trip");
        check(loaded.legit_mode && loaded.heard_list && loaded.arrow_info,
              "1.27.0 flags round-trip");
        check(loaded.round_hud && !loaded.radar_sites && loaded.callout,
              "1.28.0 flags round-trip");
        check(loaded.radar_fov && loaded.event_log && loaded.reserve_ammo,
              "1.29.0 flags round-trip");
        check(loaded.equipment && loaded.dropped_ammo && loaded.radar_enemy_fov,
              "1.30.0 flags round-trip");
        check(loaded.clutch_esp && loaded.player_stats, "1.31.0 flags round-trip");
        check(loaded.player_table, "1.32.0 flags round-trip");
        check(loaded.nade_predict && loaded.last_seen, "1.33.0 flags round-trip");
        check(loaded.round_end && loaded.round_history && loaded.table_stats,
              "1.34.0 flags round-trip");
        check(loaded.team_utility && loaded.round_damage, "1.35.0 flags round-trip");
        check(loaded.kill_feed, "1.36.0 flags round-trip");
        check(loaded.show_fps, "1.38.0 flags round-trip");
        check(loaded.table_rank, "1.39.0 flags round-trip");
        check(loaded.match_summary, "1.40.0 flags round-trip");
        check(loaded.radar_map, "1.41.0 flags round-trip");
        check(!loaded.hostages && !loaded.nade_thrower, "1.43.0 and 1.44.0 flags round-trip");
        check(!loaded.rescue_zones, "1.45.0 rescue_zones flag round-trips");
        Config defaults2;
        check(defaults2.bomb_marker && defaults2.grenades && defaults2.offscreen_arrows,
              "1.8.0 flags default on");
        check(defaults2.radar && defaults2.kits, "1.9.0 flags default on");
        check(defaults2.look_lines && defaults2.aim_warning && defaults2.spectators &&
                  defaults2.radar_rotate && defaults2.radar_range == 1800.0f,
              "1.10.0 flags default on");
        check(defaults2.weapons && defaults2.radar_size == 184.0f, "1.11.0 flags default on");
        check(defaults2.weapon_icons && !defaults2.radar_names && defaults2.radar_look,
              "1.12.0 flags default on");
        check(!defaults2.ammo_bar, "1.13.0 flags default off");
        check(defaults2.sound_esp, "1.14.0 flags default on");
        check(defaults2.death_markers && !defaults2.spotted_only, "1.15.0 flags default on");
        check(defaults2.area_effects && !defaults2.radar_health, "1.16.0 flags default on");
        check(!defaults2.trails && defaults2.nade_warning && defaults2.radar_timers,
              "1.17.0 flags default on");
        check(defaults2.radar_last_seen && defaults2.spectator_mode, "1.18.0 flags default on");
        check(!defaults2.radar_square && !defaults2.focus_target, "1.19.0 flags default off");
        check(!defaults2.distance_fade, "1.20.0 flags default off");
        check(!defaults2.crosshair_fade && !defaults2.far_dot, "1.21.0 flags default off");
        check(!defaults2.damage_numbers && !defaults2.projectile_trails, "1.22.0 flags default off");
        check(!defaults2.enemy_economy, "1.23.0 flags default off");
        check(!defaults2.bullet_tracers, "1.24.0 flags default off");
        check(!defaults2.movement_hud && !defaults2.player_speed && !defaults2.radar_height &&
                  !defaults2.hitmarker,
              "1.25.0 flags default off");
        check(!defaults2.head_dot && !defaults2.velocity_vectors && !defaults2.sound_arrows,
              "1.26.0 flags default off");
        check(!defaults2.legit_mode && !defaults2.heard_list && !defaults2.arrow_info,
              "1.27.0 flags default off");
        check(!defaults2.round_hud && defaults2.radar_sites && !defaults2.callout,
              "1.28.0 flags default");
        check(!defaults2.radar_fov && !defaults2.event_log && !defaults2.reserve_ammo,
              "1.29.0 flags default off");
        check(!defaults2.equipment && !defaults2.dropped_ammo && !defaults2.radar_enemy_fov,
              "1.30.0 flags default off");
        check(!defaults2.clutch_esp && !defaults2.player_stats, "1.31.0 flags default off");
        check(!defaults2.player_table, "1.32.0 flags default off");
        check(!defaults2.nade_predict && !defaults2.last_seen, "1.33.0 flags default off");
        check(!defaults2.round_end && !defaults2.round_history && !defaults2.table_stats,
              "1.34.0 flags default off");
        check(!defaults2.team_utility && !defaults2.round_damage, "1.35.0 flags default off");
        check(!defaults2.kill_feed, "1.36.0 flags default off");
        check(!defaults2.table_rank, "1.39.0 flags default off");
        check(!defaults2.match_summary, "1.40.0 flags default off");
        check(!defaults2.radar_map, "1.41.0 flags default off");
        check(defaults2.hostages && defaults2.nade_thrower, "1.43.0 and 1.44.0 flags default on");
        check(defaults2.rescue_zones, "1.45.0 rescue_zones flag defaults on");
        check(loaded.advanced_ui && loaded.mode_key == "F6", "1.8.0 mode round-trips");
        check(!defaults2.advanced_ui && defaults2.mode_key == "F7", "simple mode and F7 by default");
        check(loaded.toggle_key == "F7" && loaded.update_key == "F11", "key round-trips");
        Config defaults;
        check(defaults.auto_update && defaults.update_key == "F10", "auto_update defaults on with F10");
        check(loaded.enemy_color.r == 1 && loaded.enemy_color.g == 2 && loaded.enemy_color.b == 3 &&
                  loaded.enemy_color.a == 200,
              "color round-trips with alpha");

        // Malformed value rejects the whole file.
        const auto bad_cfg = tmp_dir / "bad-config.json";
        std::ofstream(bad_cfg) << "{\"max_distance\": 5}";
        Config refused;
        check(!refused.load(bad_cfg, cerr), "out-of-range max_distance rejected");
        std::ofstream(tmp_dir / "bad-config2.json") << "{\"toggle_key\": \"NOTAKEY\"}";
        check(!refused.load(tmp_dir / "bad-config2.json", cerr), "unknown key rejected");
        std::ofstream(tmp_dir / "bad-config3.json") << "{\"enemy_color\": \"red\"}";
        check(!refused.load(tmp_dir / "bad-config3.json", cerr), "bad color rejected");
        std::ofstream(tmp_dir / "bad-config4.json") << "{\"reader_hz\": \"fast\"}";
        check(!refused.load(tmp_dir / "bad-config4.json", cerr), "non-int hz rejected");
        std::ofstream(tmp_dir / "bad-radar-range.json") << "{\"radar_range\": 100}";
        check(!refused.load(tmp_dir / "bad-radar-range.json", cerr), "out-of-range radar_range rejected");
        std::ofstream(tmp_dir / "bad-radar-range2.json") << "{\"radar_range\": \"far\"}";
        check(!refused.load(tmp_dir / "bad-radar-range2.json", cerr), "non-number radar_range rejected");
        std::ofstream(tmp_dir / "bad-radar-size.json") << "{\"radar_size\": 100}";
        check(!refused.load(tmp_dir / "bad-radar-size.json", cerr), "out-of-range radar_size rejected");
        std::ofstream(tmp_dir / "bad-radar-size2.json") << "{\"radar_size\": \"big\"}";
        check(!refused.load(tmp_dir / "bad-radar-size2.json", cerr), "non-number radar_size rejected");
        std::ofstream(tmp_dir / "bad-radar-names.json") << "{\"radar_names\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-radar-names.json", cerr), "non-bool radar_names rejected");
        std::ofstream(tmp_dir / "bad-weapon-icons.json") << "{\"weapon_icons\": 1}";
        check(!refused.load(tmp_dir / "bad-weapon-icons.json", cerr), "non-bool weapon_icons rejected");
        std::ofstream(tmp_dir / "bad-ammo-bar.json") << "{\"ammo_bar\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-ammo-bar.json", cerr), "non-bool ammo_bar rejected");
        std::ofstream(tmp_dir / "bad-sound-esp.json") << "{\"sound_esp\": 1}";
        check(!refused.load(tmp_dir / "bad-sound-esp.json", cerr), "non-bool sound_esp rejected");
        std::ofstream(tmp_dir / "bad-head-dot.json") << "{\"head_dot\": 1}";
        check(!refused.load(tmp_dir / "bad-head-dot.json", cerr), "non-bool head_dot rejected");
        std::ofstream(tmp_dir / "bad-heard-list.json") << "{\"heard_list\": 1}";
        check(!refused.load(tmp_dir / "bad-heard-list.json", cerr), "non-bool heard_list rejected");
        std::ofstream(tmp_dir / "bad-round-hud.json") << "{\"round_hud\": 1}";
        check(!refused.load(tmp_dir / "bad-round-hud.json", cerr), "non-bool round_hud rejected");
        std::ofstream(tmp_dir / "bad-radar-sites.json") << "{\"radar_sites\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-radar-sites.json", cerr), "non-bool radar_sites rejected");
        std::ofstream(tmp_dir / "bad-callout.json") << "{\"callout\": 1}";
        check(!refused.load(tmp_dir / "bad-callout.json", cerr), "non-bool callout rejected");
        std::ofstream(tmp_dir / "bad-radar-fov.json") << "{\"radar_fov\": 1}";
        check(!refused.load(tmp_dir / "bad-radar-fov.json", cerr), "non-bool radar_fov rejected");
        std::ofstream(tmp_dir / "bad-event-log.json") << "{\"event_log\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-event-log.json", cerr), "non-bool event_log rejected");
        std::ofstream(tmp_dir / "bad-kill-feed.json") << "{\"kill_feed\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-kill-feed.json", cerr), "non-bool kill_feed rejected");
        std::ofstream(tmp_dir / "bad-reserve-ammo.json") << "{\"reserve_ammo\": 1}";
        check(!refused.load(tmp_dir / "bad-reserve-ammo.json", cerr),
              "non-bool reserve_ammo rejected");
        std::ofstream(tmp_dir / "bad-equipment.json") << "{\"equipment\": 1}";
        check(!refused.load(tmp_dir / "bad-equipment.json", cerr), "non-bool equipment rejected");
        std::ofstream(tmp_dir / "bad-dropped-ammo.json") << "{\"dropped_ammo\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-dropped-ammo.json", cerr),
              "non-bool dropped_ammo rejected");
        std::ofstream(tmp_dir / "bad-radar-enemy-fov.json") << "{\"radar_enemy_fov\": 1}";
        check(!refused.load(tmp_dir / "bad-radar-enemy-fov.json", cerr),
              "non-bool radar_enemy_fov rejected");
        std::ofstream(tmp_dir / "bad-clutch-esp.json") << "{\"clutch_esp\": 1}";
        check(!refused.load(tmp_dir / "bad-clutch-esp.json", cerr), "non-bool clutch_esp rejected");
        std::ofstream(tmp_dir / "bad-player-stats.json") << "{\"player_stats\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-player-stats.json", cerr), "non-bool player_stats rejected");
        std::ofstream(tmp_dir / "bad-player-table.json") << "{\"player_table\": 1}";
        check(!refused.load(tmp_dir / "bad-player-table.json", cerr), "non-bool player_table rejected");
        std::ofstream(tmp_dir / "bad-nade-predict.json") << "{\"nade_predict\": 1}";
        check(!refused.load(tmp_dir / "bad-nade-predict.json", cerr), "non-bool nade_predict rejected");
        std::ofstream(tmp_dir / "bad-last-seen.json") << "{\"last_seen\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-last-seen.json", cerr), "non-bool last_seen rejected");
        std::ofstream(tmp_dir / "bad-round-end.json") << "{\"round_end\": 1}";
        check(!refused.load(tmp_dir / "bad-round-end.json", cerr), "non-bool round_end rejected");
        std::ofstream(tmp_dir / "bad-round-history.json") << "{\"round_history\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-round-history.json", cerr),
              "non-bool round_history rejected");
        std::ofstream(tmp_dir / "bad-table-stats.json") << "{\"table_stats\": 1}";
        check(!refused.load(tmp_dir / "bad-table-stats.json", cerr), "non-bool table_stats rejected");
        std::ofstream(tmp_dir / "bad-team-utility.json") << "{\"team_utility\": 1}";
        check(!refused.load(tmp_dir / "bad-team-utility.json", cerr), "non-bool team_utility rejected");
        std::ofstream(tmp_dir / "bad-round-damage.json") << "{\"round_damage\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-round-damage.json", cerr), "non-bool round_damage rejected");
        std::ofstream(tmp_dir / "bad-death-markers.json") << "{\"death_markers\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-death-markers.json", cerr), "non-bool death_markers rejected");
        std::ofstream(tmp_dir / "bad-spotted-only.json") << "{\"spotted_only\": 1}";
        check(!refused.load(tmp_dir / "bad-spotted-only.json", cerr), "non-bool spotted_only rejected");
        std::ofstream(tmp_dir / "bad-area-effects.json") << "{\"area_effects\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-area-effects.json", cerr), "non-bool area_effects rejected");
        std::ofstream(tmp_dir / "bad-radar-health.json") << "{\"radar_health\": 1}";
        check(!refused.load(tmp_dir / "bad-radar-health.json", cerr), "non-bool radar_health rejected");
        std::ofstream(tmp_dir / "bad-trails.json") << "{\"trails\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-trails.json", cerr), "non-bool trails rejected");
        std::ofstream(tmp_dir / "bad-nade-warning.json") << "{\"nade_warning\": 1}";
        check(!refused.load(tmp_dir / "bad-nade-warning.json", cerr), "non-bool nade_warning rejected");
        std::ofstream(tmp_dir / "bad-radar-timers.json") << "{\"radar_timers\": \"no\"}";
        check(!refused.load(tmp_dir / "bad-radar-timers.json", cerr), "non-bool radar_timers rejected");
        std::ofstream(tmp_dir / "bad-radar-last-seen.json") << "{\"radar_last_seen\": 1}";
        check(!refused.load(tmp_dir / "bad-radar-last-seen.json", cerr),
              "non-bool radar_last_seen rejected");
        std::ofstream(tmp_dir / "bad-spectator-mode.json") << "{\"spectator_mode\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-spectator-mode.json", cerr),
              "non-bool spectator_mode rejected");
        std::ofstream(tmp_dir / "bad-radar-square.json") << "{\"radar_square\": 1}";
        check(!refused.load(tmp_dir / "bad-radar-square.json", cerr),
              "non-bool radar_square rejected");
        std::ofstream(tmp_dir / "bad-focus-target.json") << "{\"focus_target\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-focus-target.json", cerr),
              "non-bool focus_target rejected");
        std::ofstream(tmp_dir / "bad-distance-fade.json") << "{\"distance_fade\": 1}";
        check(!refused.load(tmp_dir / "bad-distance-fade.json", cerr),
              "non-bool distance_fade rejected");
        std::ofstream(tmp_dir / "bad-crosshair-fade.json") << "{\"crosshair_fade\": 1}";
        check(!refused.load(tmp_dir / "bad-crosshair-fade.json", cerr),
              "non-bool crosshair_fade rejected");
        std::ofstream(tmp_dir / "bad-far-dot.json") << "{\"far_dot\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-far-dot.json", cerr), "non-bool far_dot rejected");
        std::ofstream(tmp_dir / "bad-damage-numbers.json") << "{\"damage_numbers\": 1}";
        check(!refused.load(tmp_dir / "bad-damage-numbers.json", cerr),
              "non-bool damage_numbers rejected");
        std::ofstream(tmp_dir / "bad-projectile-trails.json") << "{\"projectile_trails\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-projectile-trails.json", cerr),
              "non-bool projectile_trails rejected");
        std::ofstream(tmp_dir / "bad-enemy-economy.json") << "{\"enemy_economy\": 1}";
        check(!refused.load(tmp_dir / "bad-enemy-economy.json", cerr),
              "non-bool enemy_economy rejected");
        std::ofstream(tmp_dir / "bad-bullet-tracers.json") << "{\"bullet_tracers\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-bullet-tracers.json", cerr),
              "non-bool bullet_tracers rejected");
        std::ofstream(tmp_dir / "bad-nade-thrower.json") << "{\"nade_thrower\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-nade-thrower.json", cerr),
              "non-bool nade_thrower rejected");
        std::ofstream(tmp_dir / "bad-rescue-zones.json") << "{\"rescue_zones\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-rescue-zones.json", cerr),
              "non-bool rescue_zones rejected");
        std::ofstream(tmp_dir / "bad-config5.json") << "[1, 2, 3]";
        check(!refused.load(tmp_dir / "bad-config5.json", cerr), "non-object config root rejected");
        std::ofstream(tmp_dir / "bad-config6.json") << "{\"render_fps\": 29}";
        check(!refused.load(tmp_dir / "bad-config6.json", cerr), "render_fps below 30 rejected");
        std::ofstream(tmp_dir / "bad-config6b.json") << "{\"reader_hz\": 29}";
        check(!refused.load(tmp_dir / "bad-config6b.json", cerr), "reader_hz below 30 rejected");
        std::ofstream(tmp_dir / "bad-config6c.json") << "{\"render_fps\": 361}";
        check(!refused.load(tmp_dir / "bad-config6c.json", cerr), "render_fps above 360 rejected");
        std::ofstream(tmp_dir / "bad-config7.json") << "{\"enabled\": 1}";
        check(!refused.load(tmp_dir / "bad-config7.json", cerr), "integer for bool rejected");
        std::ofstream(tmp_dir / "bad-config7b.json") << "{\"animations\": \"yes\"}";
        check(!refused.load(tmp_dir / "bad-config7b.json", cerr), "non-bool animations rejected");
        std::ofstream(tmp_dir / "bad-config7c.json") << "{\"auto_update\": 1}";
        check(!refused.load(tmp_dir / "bad-config7c.json", cerr), "non-bool auto_update rejected");
        std::ofstream(tmp_dir / "bad-config7d.json") << "{\"update_key\": \"NOPE\"}";
        check(!refused.load(tmp_dir / "bad-config7d.json", cerr), "unknown update_key rejected");
        std::ofstream(tmp_dir / "bad-config-mode.json") << "{\"ui_mode\": \"fancy\"}";
        check(!refused.load(tmp_dir / "bad-config-mode.json", cerr), "unknown ui_mode rejected");
        std::ofstream(tmp_dir / "bad-config8.json") << "{\"max_distance\": 10001}";
        check(!refused.load(tmp_dir / "bad-config8.json", cerr), "max_distance above 10000 rejected");
        {
            const auto huge_cfg = tmp_dir / "huge-config.json";
            std::ofstream(huge_cfg) << std::string((1u << 20) + 16, ' ');
            check(!refused.load(huge_cfg, cerr) && cerr.find("too large") != std::string::npos,
                  "oversized config rejected before parse");
        }

        const auto missing_cfg = tmp_dir / "created-config.json";
        std::filesystem::remove(missing_cfg, ec);
        Config fresh;
        check(fresh.load_or_create(missing_cfg, cerr) && std::filesystem::exists(missing_cfg),
              "missing config gets created with defaults");

        const auto nested_cfg = tmp_dir / "nested" / "dir" / "config.json";
        std::filesystem::remove_all(tmp_dir / "nested", ec);
        std::string nerr;
        check(fresh.save(nested_cfg, nerr) && std::filesystem::exists(nested_cfg),
              ("save creates missing parent directories: " + nerr).c_str());
    }

    // ---- live config reload (1.4.0) ----
    {
        const auto watch_path = tmp_dir / "watch-config.json";
        std::filesystem::remove(watch_path, ec);
        std::ofstream(watch_path) << "{\"enabled\": true}";
        const FileStamp s1 = file_stamp(watch_path);
        check(s1.exists && s1.size > 0, "file stamp reads an existing file");
        check(!file_stamp(tmp_dir / "no-such-config.json").exists, "missing file stamp is empty");

        ConfigWatcher watcher;
        check(!watcher.poll(s1, 0), "first poll only records the starting file");
        check(!watcher.poll(s1, 250), "unchanged file does not reload");
        std::ofstream(watch_path) << "{\"enabled\": false, \"box\": true}";
        const FileStamp s2 = file_stamp(watch_path);
        check(s2 != s1, "file stamp changes after a write");
        check(!watcher.poll(s2, 500), "first look at a new stamp waits");
        check(!watcher.poll(s2, 550), "reload waits for the settle time");
        check(watcher.poll(s2, 700), "stable new stamp asks for a reload");
        check(!watcher.poll(s2, 950), "same stamp does not reload twice");
        std::ofstream(watch_path) << "{\"enabled\": false, \"box\": true, \"name\": false}";
        const FileStamp s3 = file_stamp(watch_path);
        check(!watcher.poll(s3, 1000), "next change waits again");
        check(watcher.poll(s3, 1200), "next stable change reloads");

        // A half-written file that changes again restarts the wait.
        std::ofstream(watch_path)
            << "{\"enabled\": false, \"box\": true, \"name\": false, \"ping\": true}";
        const FileStamp s4 = file_stamp(watch_path);
        check(!watcher.poll(s4, 1300), "first look at half-written file waits");
        std::ofstream(watch_path)
            << "{\"enabled\": false, \"box\": true, \"name\": false, \"ping\": true, \"money\": true}";
        const FileStamp s5 = file_stamp(watch_path);
        check(!watcher.poll(s5, 1400), "changed again restarts the wait");
        check(watcher.poll(s5, 1600), "settled file reloads");

        // Reload keeps the F8 toggle when the file's enabled value did not change.
        Config runtime;
        runtime.enabled = false;  // toggled off with F8
        Config fresh_cfg;
        fresh_cfg.enabled = true;
        fresh_cfg.box = true;
        Config merged = merge_reloaded_config(runtime, true, fresh_cfg);
        check(!merged.enabled && merged.box, "reload keeps the runtime toggle");
        fresh_cfg.enabled = false;
        merged = merge_reloaded_config(runtime, true, fresh_cfg);
        check(!merged.enabled, "file enabled change applies");
        runtime.enabled = true;
        fresh_cfg.enabled = false;
        merged = merge_reloaded_config(runtime, false, fresh_cfg);
        check(merged.enabled, "runtime toggle stays on when the file did not change enabled");

        // Reload starts from defaults, so a key removed from the file resets.
        const auto partial_cfg = tmp_dir / "partial-config.json";
        std::ofstream(partial_cfg) << "{\"enabled\": false}";
        Config reloaded;
        std::string rerr;
        check(reloaded.load(partial_cfg, rerr), "partial config loads");
        check(!reloaded.enabled && !reloaded.box && reloaded.max_distance == 3000.0f,
              "reload starts from defaults for missing keys");
    }

    // ---- auto-update (1.3.0) ----
    {
        Semver sv;
        check(parse_semver("1.4.0", sv) && sv.major == 1 && sv.minor == 4 && sv.patch == 0, "semver plain");
        check(parse_semver("v1.2.9", sv) && sv.major == 1 && sv.minor == 2 && sv.patch == 9, "semver with v");
        check(!parse_semver("1.2", sv), "semver short rejected");
        check(!parse_semver("1.2.3-beta", sv), "semver prerelease rejected");
        check(!parse_semver("v01.2.3", sv), "semver leading zero rejected");
        check(!parse_semver("", sv), "semver empty rejected");
        check(compare_semver(Semver{1, 3, 0}, Semver{1, 2, 9}) > 0, "semver 1.3.0 > 1.2.9");
        check(compare_semver(Semver{1, 2, 0}, Semver{1, 2, 0}) == 0, "semver equal");
        check(compare_semver(Semver{1, 2, 0}, Semver{2, 0, 0}) < 0, "semver 1.2.0 < 2.0.0");

        check(sha256_bytes_hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
              "sha256 vector abc");
        check(sha256_bytes_hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
              "sha256 vector empty");
        std::string hex;
        check(parse_sha256("sha256:BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD", hex) &&
                  hex == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
              "sha256 digest parsed and lowercased");
        check(!parse_sha256("md5:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", hex),
              "non-sha256 digest rejected");
        check(!parse_sha256("sha256:1234", hex), "short digest rejected");

        const std::string sums_text =
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  cs2-wraith.exe\r\n"
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855 *offsets.json\n";
        check(find_sums_hash(sums_text, "cs2-wraith.exe", hex) &&
                  hex == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
              "sums finds exe");
        check(find_sums_hash(sums_text, "offsets.json", hex) &&
                  hex == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
              "sums finds offsets with star");
        check(!find_sums_hash(sums_text, "other.exe", hex), "sums missing name fails");
        check(!find_sums_hash("nothex  cs2-wraith.exe\n", "cs2-wraith.exe", hex), "sums bad hash fails");

        check(url_allowed("https://api.github.com/repos/ezurinho/cs2-wraith/releases/latest"), "api url allowed");
        check(url_allowed("https://github.com/ezurinho/cs2-wraith/releases/download/v1.3.0/cs2-wraith.exe"),
              "release url allowed");
        check(url_allowed("https://objects.githubusercontent.com/github-production-release-asset-2e65be/1/2"),
              "objects url allowed");
        check(url_allowed("https://release-assets.githubusercontent.com/x"), "release-assets url allowed");
        check(!url_allowed("http://api.github.com/repos/ezurinho/cs2-wraith/releases/latest"), "plain http refused");
        check(!url_allowed("https://evil.example/repos/ezurinho/cs2-wraith/releases/latest"), "other host refused");
        check(!url_allowed("https://api.github.com/repos/other/cs2-wraith/releases/latest"), "other repo refused");
        check(!url_allowed("https://github.com/ezurinho/other/releases/download/v1/x.exe"), "other github repo refused");
        check(!url_allowed("https://api.github.com@evil.example/x"), "userinfo host refused");
        check(!url_allowed("https://api.github.com.evil.example/x"), "lookalike host refused");
        check(!url_allowed("http://127.0.0.1:8080/x"), "local http refused by default");
        check(url_allowed("http://127.0.0.1:8080/x", true), "local http allowed for tests");
        check(!url_allowed("http://127.0.0.1.evil.example:8080/x", true), "local lookalike refused");
        check(!url_allowed("http://127.0.0.1:0/x", true), "local port 0 refused");

        auto asset_json = [](const std::string& name, const std::string& url, uint64_t size, const std::string& digest) {
            nlohmann::json a = {{"name", name}, {"browser_download_url", url}, {"size", size}};
            if (!digest.empty()) a["digest"] = digest;
            return a;
        };
        const std::string good_hex = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        const std::string good_digest = "sha256:" + good_hex;
        nlohmann::json rel = {
            {"tag_name", "v1.42.0"},
            {"draft", false},
            {"prerelease", false},
            {"body", "notes"},
            {"assets", nlohmann::json::array({
                asset_json("cs2-wraith.exe", "https://github.com/ezurinho/cs2-wraith/releases/download/v1.3.0/cs2-wraith.exe", 123, good_digest),
                asset_json("SHA256SUMS.txt", "https://github.com/ezurinho/cs2-wraith/releases/download/v1.3.0/SHA256SUMS.txt", 90, ""),
            })},
        };
        ReleaseInfo info;
        std::string uerr;
        check(parse_release_json(rel.dump(), info, uerr), ("release json parses: " + uerr).c_str());
        check(info.version == "1.42.0" && info.tag == "v1.42.0", "release version from tag");
        check(info.find_asset("cs2-wraith.exe") && info.find_asset("cs2-wraith.exe")->sha256 == good_hex,
              "release asset digest parsed");
        check(info.find_asset("SHA256SUMS.txt") && info.find_asset("SHA256SUMS.txt")->sha256.empty(),
              "asset without digest has empty hash");
        {
            nlohmann::json bad = rel;
            bad["draft"] = true;
            check(!parse_release_json(bad.dump(), info, uerr), "draft release rejected");
            bad = rel;
            bad["prerelease"] = true;
            check(!parse_release_json(bad.dump(), info, uerr), "prerelease rejected");
            bad = rel;
            bad["tag_name"] = "nightly";
            check(!parse_release_json(bad.dump(), info, uerr), "bad tag rejected");
            bad = rel;
            bad["assets"].push_back(asset_json("cs2-wraith.exe", "https://github.com/ezurinho/cs2-wraith/releases/download/v1.3.0/x.exe", 1, ""));
            check(!parse_release_json(bad.dump(), info, uerr), "duplicate asset rejected");
            bad = rel;
            bad["assets"][0]["digest"] = "md5:abc";
            check(!parse_release_json(bad.dump(), info, uerr), "bad digest format rejected");
            check(!parse_release_json("{not json", info, uerr), "bad release json rejected");
        }

        wchar_t self_path_w[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self_path_w, MAX_PATH);
        const std::filesystem::path self_path(self_path_w);
        std::string self_bytes;
        {
            std::ifstream in(self_path, std::ios::binary);
            self_bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        const std::string self_hash = sha256_bytes_hex(self_bytes.data(), self_bytes.size());
        check(self_hash.size() == 64, "test exe hash computed");
        check(verify_exe_version(self_path, kWraithVersion), "verify_exe_version accepts the real version");
        check(!verify_exe_version(self_path, "9.9.9"), "verify_exe_version rejects another version");

        MockServer server;
        check(server.start(), "mock server starts");
        const std::string base = server.base();
        const std::string offsets_body = "{\"test\":true}\n";
        const std::string offsets_hash = sha256_bytes_hex(offsets_body.data(), offsets_body.size());
        const std::string sums_body = self_hash + "  cs2-wraith.exe\n" + offsets_hash + "  offsets.json\n";
        const std::string sums_hash = sha256_bytes_hex(sums_body.data(), sums_body.size());
        const std::string rel_tag = std::string("v") + kWraithVersion;
        const std::string rel_ver = kWraithVersion;

        auto build_release = [&](const std::string& tag, const std::string& exe_hash, uint64_t exe_size,
                                 const std::string& sums_text, const std::string& offsets_hash_in,
                                 bool include_sums, bool include_offsets, bool include_digest) {
            nlohmann::json assets = nlohmann::json::array();
            nlohmann::json exe = {{"name", "cs2-wraith.exe"},
                                  {"browser_download_url", base + "/dl/cs2-wraith.exe"},
                                  {"size", exe_size}};
            if (include_digest) exe["digest"] = "sha256:" + exe_hash;
            assets.push_back(exe);
            if (include_sums) {
                assets.push_back({{"name", "SHA256SUMS.txt"},
                                  {"browser_download_url", base + "/dl/SHA256SUMS.txt"},
                                  {"size", sums_text.size()},
                                  {"digest", "sha256:" + sha256_bytes_hex(sums_text.data(), sums_text.size())}});
            }
            if (include_offsets) {
                assets.push_back({{"name", "offsets.json"},
                                  {"browser_download_url", base + "/dl/offsets.json"},
                                  {"size", offsets_body.size()},
                                  {"digest", "sha256:" + offsets_hash_in}});
            }
            nlohmann::json j = {{"tag_name", tag},
                                {"draft", false},
                                {"prerelease", false},
                                {"body", "test release"},
                                {"assets", assets}};
            return j.dump();
        };

        server.route("/dl/cs2-wraith.exe", MockServer::Reply{200, self_bytes, ""});
        server.route("/dl/SHA256SUMS.txt", MockServer::Reply{200, sums_body, ""});
        server.route("/dl/offsets.json", MockServer::Reply{200, offsets_body, ""});
        server.route("/releases/latest",
                     MockServer::Reply{200, build_release(rel_tag, self_hash, self_bytes.size(), sums_body, offsets_hash, true, true, true), ""});
        server.route("/releases/redirect", MockServer::Reply{302, "", base + "/releases/latest"});
        server.route("/releases/evil-redirect", MockServer::Reply{302, "", "http://evil.example/release.json"});

        {
            std::string herr;
            const HttpResult r = http_get(base + "/releases/latest", kMaxReleaseJsonBytes, true, herr);
            check(r.status == 200 && r.body.find(rel_tag) != std::string::npos, "http_get reads the mock release");
            const HttpResult rr = http_get(base + "/releases/redirect", kMaxReleaseJsonBytes, true, herr);
            check(rr.status == 200 && rr.body.find(rel_tag) != std::string::npos, "http_get follows a local redirect");
            const HttpResult evil = http_get(base + "/releases/evil-redirect", kMaxReleaseJsonBytes, true, herr);
            check(evil.status == 0 && herr.find("not allowed") != std::string::npos, "redirect to a bad host refused");
            const HttpResult missing = http_get(base + "/nope", kMaxReleaseJsonBytes, true, herr);
            check(missing.status == 404, "http_get reports 404");
            const HttpResult tiny = http_get(base + "/releases/latest", 16, true, herr);
            check(tiny.status == 0 && herr.find("too large") != std::string::npos, "oversized response refused");
            const HttpResult no_local = http_get(base + "/releases/latest", kMaxReleaseJsonBytes, false, herr);
            check(no_local.status == 0 && herr.find("not allowed") != std::string::npos,
                  "local http refused without the test flag");
            const auto dl_path = tmp_dir / "dl-test.bin";
            check(http_download(base + "/dl/offsets.json", dl_path, kMaxOffsetsBytes, true, herr),
                  "http_download writes the file");
            std::string dl_body;
            {
                std::ifstream in(dl_path, std::ios::binary);
                dl_body.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            check(dl_body == offsets_body, "http_download body matches");
            check(!http_download(base + "/dl/offsets.json", dl_path, 4, true, herr), "http_download refuses too large");
            check(!std::filesystem::exists(dl_path), "failed download leaves no file");
        }

        const auto stage_dir = tmp_dir / "update-stage";
        std::filesystem::remove_all(stage_dir, ec);
        std::filesystem::create_directories(stage_dir, ec);
        {
            UpdateOptions uopt;
            uopt.exe_dir = stage_dir;
            uopt.current_version = "1.4.0";
            uopt.release_url = base + "/releases/latest";
            uopt.allow_local_http = true;
            const UpdateResult res = check_and_stage(uopt);
            check(res.state == UpdateResult::State::Staged && res.version == rel_ver,
                  ("check_and_stage stages the mock release: " + res.message).c_str());
            check(staged_update_ready(stage_dir), "staged_update_ready sees pending.json");
            check(staged_update_version(stage_dir) == rel_ver, "staged_update_version reads the mock version");
            PendingUpdate pend;
            std::string perr;
            check(read_pending(stage_dir / "update", pend, perr) && pend.version == rel_ver &&
                      pend.exe_sha256 == self_hash && pend.exe_size == self_bytes.size() && pend.has_offsets &&
                      pend.offsets_sha256 == offsets_hash && pend.offsets_size == offsets_body.size(),
                  "pending.json round-trips");
            std::string staged_hash;
            std::string herr;
            check(sha256_file_hex(stage_dir / "update" / "cs2-wraith.exe.staged", staged_hash, herr) &&
                      staged_hash == self_hash,
                  "staged exe matches the release hash");
            check(!std::filesystem::exists(stage_dir / "update" / "cs2-wraith.exe.download"),
                  "download temp file is gone");
        }

        {
            const auto apply_dir = tmp_dir / "update-apply";
            std::filesystem::remove_all(apply_dir, ec);
            std::filesystem::create_directories(apply_dir / "update", ec);
            std::filesystem::copy_file(stage_dir / "update" / "cs2-wraith.exe.staged",
                                       apply_dir / "update" / "cs2-wraith.exe.staged",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            std::filesystem::copy_file(stage_dir / "update" / "offsets.json.staged",
                                       apply_dir / "update" / "offsets.json.staged",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            std::filesystem::copy_file(stage_dir / "update" / "pending.json", apply_dir / "update" / "pending.json",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            const std::string old_exe = "old exe bytes";
            const std::string old_offsets = "old offsets";
            std::ofstream(apply_dir / "cs2-wraith.exe", std::ios::binary) << old_exe;
            std::ofstream(apply_dir / "offsets.json", std::ios::binary) << old_offsets;

            ApplyOptions aopt;
            aopt.exe_dir = apply_dir;
            aopt.current_version = "1.4.0";
            aopt.restart = true;
            bool launched = false;
            aopt.launch_exe = [&](const std::filesystem::path& exe) { launched = exe.filename() == "cs2-wraith.exe"; };
            const int rc = run_apply_update(aopt);
            check(rc == 0, "run_apply_update succeeds");
            check(launched, "run_apply_update asks to restart the app");
            std::string new_hash;
            std::string herr;
            check(sha256_file_hex(apply_dir / "cs2-wraith.exe", new_hash, herr) && new_hash == self_hash,
                  "new exe installed");
            std::string new_offsets;
            {
                std::ifstream in(apply_dir / "offsets.json", std::ios::binary);
                new_offsets.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            check(new_offsets == offsets_body, "new offsets installed");
            std::string backup_exe;
            {
                std::ifstream in(apply_dir / "update" / "backup" / "cs2-wraith.exe", std::ios::binary);
                backup_exe.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            check(backup_exe == old_exe, "old exe kept in backup");
            std::string backup_offsets;
            {
                std::ifstream in(apply_dir / "update" / "backup" / "offsets.json", std::ios::binary);
                backup_offsets.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            check(backup_offsets == old_offsets, "old offsets kept in backup");
            check(!staged_update_ready(apply_dir), "pending.json removed after apply");
            check(!std::filesystem::exists(apply_dir / "update" / "cs2-wraith.exe.staged"),
                  "staged exe removed after apply");
        }
        {
            const auto rb_dir = tmp_dir / "update-rollback";
            std::filesystem::remove_all(rb_dir, ec);
            std::filesystem::create_directories(rb_dir / "update", ec);
            std::filesystem::copy_file(stage_dir / "update" / "cs2-wraith.exe.staged",
                                       rb_dir / "update" / "cs2-wraith.exe.staged",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            std::filesystem::copy_file(stage_dir / "update" / "offsets.json.staged",
                                       rb_dir / "update" / "offsets.json.staged",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            std::filesystem::copy_file(stage_dir / "update" / "pending.json", rb_dir / "update" / "pending.json",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            const std::string old_exe = "old exe bytes";
            const std::string old_offsets = "old offsets";
            std::ofstream(rb_dir / "cs2-wraith.exe", std::ios::binary) << old_exe;
            std::ofstream(rb_dir / "offsets.json", std::ios::binary) << old_offsets;
            ApplyOptions aopt;
            aopt.exe_dir = rb_dir;
            aopt.current_version = "1.4.0";
            int calls = 0;
            aopt.verify_exe = [&](const std::filesystem::path&, const std::string&) {
                ++calls;
                return calls == 1;
            };
            const int rc = run_apply_update(aopt);
            check(rc == 1, "run_apply_update fails when the new exe check fails");
            std::string now_exe;
            {
                std::ifstream in(rb_dir / "cs2-wraith.exe", std::ios::binary);
                now_exe.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            check(now_exe == old_exe, "rollback restores the old exe");
            std::string now_offsets;
            {
                std::ifstream in(rb_dir / "offsets.json", std::ios::binary);
                now_offsets.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            check(now_offsets == old_offsets, "rollback keeps the old offsets");
            check(!staged_update_ready(rb_dir), "failed apply clears pending.json");
        }
        {
            const auto bad_dir = tmp_dir / "update-tampered";
            std::filesystem::remove_all(bad_dir, ec);
            std::filesystem::create_directories(bad_dir / "update", ec);
            std::filesystem::copy_file(stage_dir / "update" / "cs2-wraith.exe.staged",
                                       bad_dir / "update" / "cs2-wraith.exe.staged",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            std::filesystem::copy_file(stage_dir / "update" / "pending.json", bad_dir / "update" / "pending.json",
                                       std::filesystem::copy_options::overwrite_existing, ec);
            {
                std::ofstream out(bad_dir / "update" / "cs2-wraith.exe.staged", std::ios::binary | std::ios::app);
                out << "x";
            }
            std::ofstream(bad_dir / "cs2-wraith.exe", std::ios::binary) << "old exe bytes";
            ApplyOptions aopt;
            aopt.exe_dir = bad_dir;
            aopt.current_version = "1.4.0";
            aopt.verify_exe = [](const std::filesystem::path&, const std::string&) { return true; };
            const int rc = run_apply_update(aopt);
            check(rc == 1, "tampered staged exe is refused");
            std::string now_exe;
            {
                std::ifstream in(bad_dir / "cs2-wraith.exe", std::ios::binary);
                now_exe.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            }
            check(now_exe == "old exe bytes", "tampered update leaves the old exe");
            check(!staged_update_ready(bad_dir), "tampered update clears pending.json");
        }

        auto fail_case = [&](const std::string& name, const std::string& release_path) {
            UpdateOptions uopt;
            uopt.exe_dir = tmp_dir / ("update-" + name);
            std::filesystem::remove_all(uopt.exe_dir, ec);
            std::filesystem::create_directories(uopt.exe_dir, ec);
            uopt.current_version = "1.4.0";
            uopt.release_url = base + release_path;
            uopt.allow_local_http = true;
            const UpdateResult res = check_and_stage(uopt);
            check(res.state == UpdateResult::State::Failed, ("check_and_stage fails: " + name).c_str());
            check(!staged_update_ready(uopt.exe_dir), ("failed check stages nothing: " + name).c_str());
            check(!std::filesystem::exists(uopt.exe_dir / "update" / "cs2-wraith.exe.staged"),
                  ("failed check leaves no staged exe: " + name).c_str());
            return res;
        };
        {
            UpdateOptions uopt;
            uopt.exe_dir = tmp_dir / "update-uptodate";
            std::filesystem::remove_all(uopt.exe_dir, ec);
            std::filesystem::create_directories(uopt.exe_dir, ec);
            uopt.current_version = kWraithVersion;
            uopt.release_url = base + "/releases/latest";
            uopt.allow_local_http = true;
            const UpdateResult res = check_and_stage(uopt);
            check(res.state == UpdateResult::State::UpToDate, "same version is up to date");
            check(!staged_update_ready(uopt.exe_dir), "up to date stages nothing");
        }
        {
            UpdateOptions uopt;
            uopt.exe_dir = tmp_dir / "update-newer";
            std::filesystem::remove_all(uopt.exe_dir, ec);
            std::filesystem::create_directories(uopt.exe_dir, ec);
            uopt.current_version = "9.9.9";
            uopt.release_url = base + "/releases/latest";
            uopt.allow_local_http = true;
            const UpdateResult res = check_and_stage(uopt);
            check(res.state == UpdateResult::State::UpToDate, "older release is refused (no rollback)");
        }
        {
            UpdateOptions uopt;
            uopt.exe_dir = tmp_dir / "update-badurl";
            uopt.current_version = "1.4.0";
            uopt.release_url = "http://evil.example/releases/latest";
            const UpdateResult res = check_and_stage(uopt);
            check(res.state == UpdateResult::State::Failed && res.message.find("not allowed") != std::string::npos,
                  "release url outside allowlist fails");
        }
        {
            server.route("/releases/bad-digest",
                         MockServer::Reply{200, build_release(rel_tag, std::string(64, 'a'), self_bytes.size(), sums_body, offsets_hash, true, true, true), ""});
            fail_case("bad-digest", "/releases/bad-digest");
        }
        {
            const std::string wrong_sums = std::string(64, 'b') + "  cs2-wraith.exe\n";
            server.route("/dl/SHA256SUMS-bad.txt", MockServer::Reply{200, wrong_sums, ""});
            nlohmann::json j = nlohmann::json::parse(build_release(rel_tag, self_hash, self_bytes.size(), sums_body, offsets_hash, true, true, true));
            j["assets"][1]["browser_download_url"] = base + "/dl/SHA256SUMS-bad.txt";
            j["assets"][1]["size"] = wrong_sums.size();
            j["assets"][1]["digest"] = "sha256:" + sha256_bytes_hex(wrong_sums.data(), wrong_sums.size());
            server.route("/releases/bad-sums", MockServer::Reply{200, j.dump(), ""});
            fail_case("bad-sums", "/releases/bad-sums");
        }
        {
            server.route("/releases/no-digest",
                         MockServer::Reply{200, build_release(rel_tag, self_hash, self_bytes.size(), sums_body, offsets_hash, true, true, false), ""});
            fail_case("no-digest", "/releases/no-digest");
        }
        {
            server.route("/releases/no-sums",
                         MockServer::Reply{200, build_release(rel_tag, self_hash, self_bytes.size(), sums_body, offsets_hash, false, true, true), ""});
            fail_case("no-sums", "/releases/no-sums");
        }
        {
            // 1.5.0: the checksum file itself must carry a GitHub digest.
            nlohmann::json j = nlohmann::json::parse(build_release(rel_tag, self_hash, self_bytes.size(), sums_body, offsets_hash, true, true, true));
            j["assets"][1].erase("digest");
            server.route("/releases/no-sums-digest", MockServer::Reply{200, j.dump(), ""});
            fail_case("no-sums-digest", "/releases/no-sums-digest");
        }
        {
            server.route("/releases/wrong-version",
                         MockServer::Reply{200, build_release("v9.9.9", self_hash, self_bytes.size(), sums_body, offsets_hash, true, true, true), ""});
            fail_case("wrong-version", "/releases/wrong-version");
        }
        {
            server.route("/releases/bad-offsets",
                         MockServer::Reply{200, build_release(rel_tag, self_hash, self_bytes.size(), sums_body, std::string(64, 'c'), true, true, true), ""});
            fail_case("bad-offsets", "/releases/bad-offsets");
        }
        {
            nlohmann::json j = nlohmann::json::parse(build_release(rel_tag, self_hash, self_bytes.size(), sums_body, offsets_hash, true, true, true));
            j["assets"][1]["digest"] = "sha256:" + std::string(64, 'd');
            server.route("/releases/bad-sums-digest", MockServer::Reply{200, j.dump(), ""});
            fail_case("bad-sums-digest", "/releases/bad-sums-digest");
        }
        {
            nlohmann::json j = nlohmann::json::parse(build_release(rel_tag, self_hash, self_bytes.size(), sums_body, offsets_hash, true, true, true));
            j["assets"][0]["browser_download_url"] = "http://evil.example/cs2-wraith.exe";
            server.route("/releases/bad-asset-url", MockServer::Reply{200, j.dump(), ""});
            fail_case("bad-asset-url", "/releases/bad-asset-url");
        }
        {
            std::string serr;
            check(!spawn_apply_helper(tmp_dir / "update-empty", serr), "spawn_apply_helper refuses without a staged update");
        }
        server.stop();
    }

    std::filesystem::remove_all(tmp_dir, ec);
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
