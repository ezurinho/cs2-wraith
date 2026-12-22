#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>

#include "config.hpp"
#include "entities.hpp"
#include "esp_style.hpp"
#include "firing.hpp"
#include "math.hpp"
#include "offsets.hpp"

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

}  // namespace

int main(int argc, char** argv) {
    using namespace wraith;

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
    // An offsets file without the optional fields still loads, features off.
    {
        std::ifstream src(offsets_path);
        std::stringstream body;
        body << src.rdbuf();
        const std::string original = body.str();
        auto strip_field = [](std::string text, const char* key) {
            const std::size_t at = text.find(key);
            if (at == std::string::npos) return text;
            const std::size_t line_end = text.find('\n', at);
            const std::size_t prev_nl = text.rfind('\n', at);
            const std::size_t line_start = prev_nl == std::string::npos ? 0 : prev_nl;
            if (line_end == std::string::npos) {
                text.erase(line_start);
            } else {
                text.erase(line_start, line_end - line_start);
            }
            return text;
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

        std::string none_text = original;
        for (const char* key : {"C_CSPlayerPawn.m_flFlashDuration", "C_CSPlayerPawn.m_bIsScoped",
                                "C_CSPlayerPawn.m_iShotsFired"}) {
            none_text = strip_field(none_text, key);
        }
        const auto none_path = tmp_dir / "no-optional-offsets.json";
        std::ofstream(none_path) << none_text;
        Offsets none;
        check(none.load(none_path, soft_err) && !none.havePawnFlash && !none.havePawnScoped &&
                  !none.havePawnShots,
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

    // ---- entity list addressing ----
    {
        Offsets eo;
        eo.entityListStart = 0x10;
        eo.entityStride = 0x70;
        eo.entityChunkShift = 9;
        eo.entityChunkStride = 0x8;
        const uintptr_t base = 0x100000;
        check(entity_entry(base, eo, 0) == base + 0x10, "entity slot 0");
        check(entity_entry(base, eo, 1) == base + 0x10 + 0x70, "entity slot 1");
        check(entity_entry(base, eo, 512) == base + 0x10 + 0x8, "entity slot 512 starts chunk 1");
        check(entity_entry(base, eo, 513) == base + 0x10 + 0x8 + 0x70, "entity slot 513 in chunk 1");
        eo.entityChunkShift = 4;  // 16 slots per chunk
        check(entity_entry(base, eo, 20) == base + 0x10 + 0x8 + 0x70 * 4,
              "entity slot addressing follows entityChunkShift");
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
        ChipDef chips[3];
        check(player_chips(p, true, chips) == 0, "clean player has no chips");
        p.flashed = true;
        p.scoped = true;
        p.defusing = true;
        check(player_chips(p, true, chips) == 3, "three chips when all flags on");
        check(std::wstring(chips[0].label) == L"FLASH" && std::wstring(chips[1].label) == L"SCOPED" &&
                  std::wstring(chips[2].label) == L"DEFUSING",
              "chip order is FLASH, SCOPED, DEFUSING");
        check(chips[0].slot == 0 && chips[1].slot == 1 && chips[2].slot == 2,
              "chips carry their animation slot");
        p.flashed = false;
        p.defusing = false;
        check(player_chips(p, true, chips) == 1 && chips[0].slot == 1,
              "scoped-only chip keeps its animation slot");
        check(player_chips(p, false, chips) == 0, "status_flags off hides chips");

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
        check(bomb_title(bomb) == L"DEFUSING", "defusing title");
        check(bomb_time_text(bomb, 100.0f) == L"4.2s", "defuse countdown text");
        check(std::fabs(bomb_progress(bomb, 100.0f) - 0.42f) < 0.001f, "defuse progress fraction");
        check(bomb_urgent(bomb, 100.0f), "defusing is always urgent");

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
    }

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
        cfg.toggle_key = "F7";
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
        check(loaded.toggle_key == "F7", "key round-trips");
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

    std::filesystem::remove_all(tmp_dir, ec);
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
