#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <string>
#include <thread>

#include "agent.hpp"
#include "config.hpp"
#include "entities.hpp"
#include "game_window.hpp"
#include "offsets.hpp"
#include "overlay.hpp"
#include "process.hpp"
#include "update.hpp"
#include "window_track.hpp"

namespace {

using namespace wraith;

struct Options {
    std::filesystem::path offsets;
    std::filesystem::path config;
    bool show_version = false;
    bool apply_update = false;
    std::filesystem::path apply_dir;
    unsigned long wait_pid = 0;
    bool restart = false;
    // 1.46.0: repo agent CLI.
    bool agent_run = false;
    bool agent_status = false;
    bool agent_json = false;
    bool agent_dry_run = false;
    bool agent_reset = false;
    std::filesystem::path agent_root;
    std::filesystem::path agent_memory;
};

std::filesystem::path exe_dir() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n == MAX_PATH) return std::filesystem::current_path();
    return std::filesystem::path(buf).parent_path();
}

Options parse_args(int argc, wchar_t** argv) {
    Options opt;
    opt.offsets = exe_dir() / "offsets.json";
    opt.config = exe_dir() / "config.json";
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--offsets" && i + 1 < argc) {
            opt.offsets = argv[++i];
        } else if (a == L"--config" && i + 1 < argc) {
            opt.config = argv[++i];
        } else if (a == L"--version") {
            opt.show_version = true;
        } else if (a == L"--apply-update") {
            opt.apply_update = true;
        } else if (a == L"--exe-dir" && i + 1 < argc) {
            opt.apply_dir = argv[++i];
        } else if (a == L"--wait-pid" && i + 1 < argc) {
            opt.wait_pid = static_cast<unsigned long>(wcstoul(argv[++i], nullptr, 10));
        } else if (a == L"--restart") {
            opt.restart = true;
        } else if (a == L"--agent-run") {
            opt.agent_run = true;
        } else if (a == L"--agent-status") {
            opt.agent_status = true;
        } else if (a == L"--agent-json") {
            opt.agent_json = true;
        } else if (a == L"--agent-dry-run") {
            opt.agent_dry_run = true;
        } else if (a == L"--agent-reset") {
            opt.agent_reset = true;
        } else if (a == L"--agent-root" && i + 1 < argc) {
            opt.agent_root = argv[++i];
        } else if (a == L"--agent-memory" && i + 1 < argc) {
            opt.agent_memory = argv[++i];
        }
    }
    return opt;
}

void show_error(const std::wstring& title, const std::wstring& text) {
    MessageBoxW(nullptr, text.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
}

struct Shared {
    std::atomic<bool> running{true};
    std::atomic<bool> reload{false};
    std::atomic<int> reader_hz{120};
};

// Per-monitor v2: window and screen metrics come back in real pixels, so the
// overlay lines up on scaled displays (125%, 150%). Must run before any
// window or metric call.
void enable_dpi_awareness() {
    using SetDpiContextFn = BOOL(WINAPI*)(HANDLE);
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    const auto set_ctx =
        user32 ? reinterpret_cast<SetDpiContextFn>(
                     reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")))
               : nullptr;
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 is (HANDLE)-4.
    if (set_ctx && set_ctx(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) return;
    SetProcessDPIAware();
}

void reader_thread(Shared* shared, Overlay* overlay, std::filesystem::path offsets_path) {
    Offsets off;
    std::string err;
    if (!off.load(offsets_path, err)) {
        overlay->set_status(L"offsets error: " + std::wstring(err.begin(), err.end()),
                            Rgba{255, 80, 80, 230});
        return;
    }

    int hz = std::clamp(shared->reader_hz.load(), 30, 1000);
    auto period = std::chrono::microseconds(1000000 / hz);
    auto next_tick = std::chrono::steady_clock::now();

    Process proc;
    WorldCache world_cache;
    bool process_ok = false;
    bool client_ok = false;
    uintptr_t client = 0;
    WindowRect game_window{};
    auto next_window_check = std::chrono::steady_clock::now();

    while (shared->running.load()) {
        const int want_hz = std::clamp(shared->reader_hz.load(), 30, 1000);
        if (want_hz != hz) {
            hz = want_hz;
            period = std::chrono::microseconds(1000000 / hz);
        }

        if (shared->reload.exchange(false)) {
            std::string rel_err;
            Offsets fresh;
            if (fresh.load(offsets_path, rel_err)) {
                off = fresh;
                overlay->set_toast(L"offsets reloaded", Rgba{120, 235, 160, 235});
            } else {
                overlay->set_toast(L"offsets reload failed: " +
                                       std::wstring(rel_err.begin(), rel_err.end()),
                                   Rgba{255, 107, 94, 235}, 4000);
            }
            proc.close();
            world_cache = WorldCache{};
            process_ok = false;
            client_ok = false;
        }

        if (!process_ok) {
            std::string open_err;
            if (!proc.open(L"cs2.exe", open_err)) {
                overlay->set_status(L"waiting for cs2.exe", Rgba{255, 205, 74, 220});
                overlay->submit(Snapshot{});
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            process_ok = true;
            client_ok = false;
            game_window = WindowRect{};
            next_window_check = std::chrono::steady_clock::now();
        }

        if (!proc.alive()) {
            proc.close();
            process_ok = false;
            game_window = WindowRect{};
            overlay->submit(Snapshot{});
            continue;
        }

        if (!client_ok) {
            client = proc.module_base(L"client.dll");
            if (client == 0) {
                overlay->set_status(L"waiting for client.dll", Rgba{255, 205, 74, 220});
                overlay->submit(Snapshot{});
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }
            client_ok = true;
        }

        // The game window can move or resize; refresh it a few times a second.
        const auto now = std::chrono::steady_clock::now();
        if (now >= next_window_check) {
            game_window = find_game_window(proc.pid());
            next_window_check = now + std::chrono::milliseconds(250);
        }

        Snapshot snap;
        if (read_frame(proc, client, off, snap, &world_cache)) {
            overlay->set_status(L"", Rgba{120, 235, 160, 225});
        } else {
            Snapshot empty;
            snap = empty;
            overlay->set_status(L"not in match", Rgba{255, 205, 74, 220});
        }
        snap.window = game_window;
        overlay->submit(snap);
        // Deadline-based cadence: read+submit time counts toward the period,
        // and a slow iteration resyncs instead of bursting to catch up.
        next_tick += period;
        const auto after = std::chrono::steady_clock::now();
        if (next_tick > after) {
            std::this_thread::sleep_for(next_tick - after);
        } else {
            next_tick = after;
        }
    }
    proc.close();
}

// 1.3.0: check GitHub in the background, stage a verified update and show a
// note in the header. Nothing blocks the overlay and nothing pops up.
// 1.46.0: the same thread runs the repo agent on startup and every 6 hours
// when the exe sits in a repo checkout, and keeps the header pill in sync.
void update_thread(Shared* shared, Overlay* overlay, std::filesystem::path dir) {
    auto wait_ms = [&](long long total_ms) {
        for (long long waited = 0; waited < total_ms && shared->running.load(); waited += 250) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    };
    const std::filesystem::path agent_root = find_repo_root(dir);
    const bool repo_here = is_repo_root(agent_root);
    const std::filesystem::path agent_mem = agent_root / "agent-memory.json";
    wait_ms(5000);
    auto next_agent = std::chrono::steady_clock::now();
    auto next_update = next_agent;
    while (shared->running.load()) {
        const auto now = std::chrono::steady_clock::now();
        if (repo_here && now >= next_agent) {
            AgentOptions aopt;
            aopt.root = agent_root;
            aopt.memory_path = agent_mem;
            const AgentCycleReport rep = run_cycle(aopt);
            overlay->set_agent_line(agent_panel_line_w(rep.memory));
            next_agent = now + std::chrono::hours(6);
        }
        if (overlay->config().auto_update && now >= next_update) {
            UpdateOptions uopt;
            uopt.exe_dir = dir;
            const UpdateResult res = check_and_stage(uopt);
            if (res.state == UpdateResult::State::Staged) {
                append_update_log(dir, "staged " + res.version);
                const std::wstring ver(res.version.begin(), res.version.end());
                overlay->set_update_note(L"update " + ver + L" ready", true);
                return;
            }
            if (res.state == UpdateResult::State::Failed) {
                append_update_log(dir, "check failed: " + res.message);
            }
            next_update = now + std::chrono::hours(6);
        }
        wait_ms(15000);
    }
}

void print_text(const std::string& text) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    enable_dpi_awareness();
    const Options opt = parse_args(__argc, __wargv);

    if (opt.show_version) {
        std::printf("cs2-wraith %s\n", kWraithVersion);
        std::fflush(stdout);
        return 0;
    }
    if (opt.apply_update) {
        ApplyOptions apply;
        apply.exe_dir = opt.apply_dir.empty() ? exe_dir() : opt.apply_dir;
        apply.wait_pid = opt.wait_pid;
        apply.restart = opt.restart;
        return run_apply_update(apply);
    }

    const std::filesystem::path dir = exe_dir();
    // 1.46.0: repo agent CLI. Headless, no overlay window, no update helper.
    if (opt.agent_run || opt.agent_status || opt.agent_reset) {
        const std::filesystem::path root =
            opt.agent_root.empty() ? find_repo_root(dir) : opt.agent_root;
        const std::filesystem::path memory =
            opt.agent_memory.empty() ? root / "agent-memory.json" : opt.agent_memory;
        if (opt.agent_reset) {
            std::filesystem::path archived;
            std::string rerr;
            if (!reset_agent_memory(memory, archived, rerr)) {
                print_text("agent reset failed: " + rerr + "\n");
                return 1;
            }
            if (archived.empty()) {
                print_text("agent memory reset (no old memory to archive)\n");
            } else {
                print_text("agent memory archived to " + archived.string() + "\n");
            }
            if (!opt.agent_status && !opt.agent_run) return 0;
        }
        if (opt.agent_status) {
            const AgentStatus st = wraith::status(memory);
            print_text(opt.agent_json ? agent_status_json(st) + "\n" : agent_status_text(st));
            return 0;
        }
        AgentOptions aopt;
        aopt.root = root;
        aopt.memory_path = memory;
        aopt.dry_run = opt.agent_dry_run;
        const AgentCycleReport rep = run_cycle(aopt);
        print_text(opt.agent_json ? agent_report_json(rep) + "\n" : rep.report_line + "\n");
        return 0;
    }
    // A staged update installs itself before anything else starts.
    if (staged_update_ready(dir)) {
        std::string uerr;
        if (spawn_apply_helper(dir, uerr)) return 0;
        append_update_log(dir, "helper start failed: " + uerr);
    }

    Config cfg;
    std::string err;
    if (!cfg.load_or_create(opt.config, err)) {
        show_error(L"cs2-wraith", L"config error: " + std::wstring(err.begin(), err.end()));
        return 1;
    }

    Offsets check_off;
    if (!check_off.load(opt.offsets, err)) {
        show_error(L"cs2-wraith", L"offsets error: " + std::wstring(err.begin(), err.end()) +
                                      L"\nRun: python tools/update_offsets.py");
        return 1;
    }

    Overlay overlay;
    if (!overlay.create(instance, cfg, err)) {
        show_error(L"cs2-wraith", L"overlay error: " + std::wstring(err.begin(), err.end()));
        return 1;
    }
    {
        // 1.46.0: show the last saved repo agent line right away.
        AgentMemory mem;
        std::string merr;
        const std::filesystem::path agent_mem = find_repo_root(dir) / "agent-memory.json";
        if (load_agent_memory(agent_mem, mem, merr) && !mem.history.empty()) {
            overlay.set_agent_line(agent_panel_line_w(mem));
        }
    }

    Shared shared;
    shared.reader_hz.store(cfg.reader_hz);
    timeBeginPeriod(1);
    std::thread reader(&reader_thread, &shared, &overlay, opt.offsets);
    std::thread updater(&update_thread, &shared, &overlay, dir);

    uint32_t toggle_vk = vk_from_name(cfg.toggle_key);
    uint32_t reload_vk = vk_from_name(cfg.reload_key);
    uint32_t exit_vk = vk_from_name(cfg.exit_key);
    uint32_t update_vk = vk_from_name(cfg.update_key);
    uint32_t mode_vk = vk_from_name(cfg.mode_key);

    // 1.4.0: live config reload. Poll config.json a few times a second; a
    // changed file waits until it stops changing, then loads. A bad file keeps
    // the old config and shows the error in the header until it is fixed.
    ConfigWatcher watcher;
    bool file_enabled = cfg.enabled;
    const auto watch_start = std::chrono::steady_clock::now();
    watcher.poll(file_stamp(opt.config), 0);
    auto next_watch = watch_start + std::chrono::milliseconds(250);

    bool prev_toggle = false;
    bool prev_reload = false;
    bool prev_exit = false;
    bool prev_update = false;
    bool prev_mode = false;

    while (overlay.pump()) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= next_watch) {
            next_watch = now + std::chrono::milliseconds(250);
            const FileStamp stamp = file_stamp(opt.config);
            const int64_t ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(now - watch_start).count();
            if (watcher.poll(stamp, ms)) {
                Config fresh;
                std::string rerr;
                if (fresh.load(opt.config, rerr)) {
                    const Config merged = merge_reloaded_config(overlay.config(), file_enabled, fresh);
                    file_enabled = fresh.enabled;
                    overlay.set_config(merged);
                    overlay.set_config_note(L"");
                    overlay.set_toast(L"config reloaded", Rgba{120, 235, 160, 235}, 1500);
                    shared.reader_hz.store(merged.reader_hz);
                    toggle_vk = vk_from_name(merged.toggle_key);
                    reload_vk = vk_from_name(merged.reload_key);
                    exit_vk = vk_from_name(merged.exit_key);
                    update_vk = vk_from_name(merged.update_key);
                    mode_vk = vk_from_name(merged.mode_key);
                } else {
                    overlay.set_config_note(L"config error: " +
                                            std::wstring(rerr.begin(), rerr.end()));
                }
            }
        }

        const bool t_down = toggle_vk && (GetAsyncKeyState(static_cast<int>(toggle_vk)) & 0x8000) != 0;
        const bool r_down = reload_vk && (GetAsyncKeyState(static_cast<int>(reload_vk)) & 0x8000) != 0;
        const bool e_down = exit_vk && (GetAsyncKeyState(static_cast<int>(exit_vk)) & 0x8000) != 0;
        const bool u_down = update_vk && (GetAsyncKeyState(static_cast<int>(update_vk)) & 0x8000) != 0;
        const bool m_down = mode_vk && (GetAsyncKeyState(static_cast<int>(mode_vk)) & 0x8000) != 0;

        if (t_down && !prev_toggle) {
            overlay.toggle_enabled();
        }
        if (m_down && !prev_mode) {
            // 1.8.0: Simple / Advanced switch, saved to config.json.
            const bool advanced = overlay.toggle_mode();
            Config saved = overlay.config();
            std::string serr;
            if (saved.save(opt.config, serr)) {
                // Our own write is not an external edit: absorb the new stamp.
                watcher.seen = file_stamp(opt.config);
                watcher.has_pending = false;
                overlay.set_toast(advanced ? L"mode: advanced" : L"mode: simple",
                                  advanced ? Rgba{186, 170, 255, 235} : Rgba{111, 211, 255, 235}, 1500);
            } else {
                overlay.set_toast(L"config save failed", Rgba{255, 107, 94, 235}, 3000);
            }
        }
        if (r_down && !prev_reload) {
            shared.reload.store(true);
        }
        if (e_down && !prev_exit) {
            overlay.request_quit();
        }
        if (u_down && !prev_update && overlay.update_ready()) {
            std::string uerr;
            if (spawn_apply_helper(dir, uerr)) {
                overlay.request_quit();
            } else {
                append_update_log(dir, "helper start failed: " + uerr);
            }
        }
        prev_toggle = t_down;
        prev_reload = r_down;
        prev_exit = e_down;
        prev_update = u_down;
        prev_mode = m_down;

        Sleep(10);
    }

    shared.running.store(false);
    updater.join();
    reader.join();
    timeEndPeriod(1);
    overlay.destroy();
    return 0;
}
