#pragma once

#include <windows.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include "config.hpp"
#include "entities.hpp"
#include "esp_render.hpp"
#include "esp_style.hpp"
#include "firing.hpp"
#include "frame_pace.hpp"
#include "toast.hpp"

namespace wraith {

// Layered, click-through overlay covering the virtual screen. GDI+ draws
// into a 32-bit premultiplied DIB and UpdateLayeredWindow presents it.
class Overlay {
public:
    Overlay() = default;
    ~Overlay();
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    bool create(HINSTANCE instance, const Config& cfg, std::string& err);
    void destroy();

    // Thread-safe: called by the reader thread for each captured frame.
    void submit(const Snapshot& frame);
    void set_status(const std::wstring& text, Rgba color);
    // 1.3.0: auto-update note for the header; ready adds the update hotkey.
    void set_update_note(const std::wstring& text, bool ready);
    bool update_ready() const { return update_ready_.load(); }
    // 1.4.0: live config reload error shown in the header; empty clears it.
    void set_config_note(const std::wstring& text);
    // 1.6.0: short header message, for example "offsets reloaded".
    void set_toast(const std::wstring& text, Rgba color, int duration_ms = 2500);
    // 1.46.0: repo agent one-line status under the header (Advanced mode).
    void set_agent_line(const std::wstring& text);

    // For the UI thread: processes pending messages; false means WM_QUIT.
    bool pump();
    void request_quit();
    void toggle_enabled();
    // 1.8.0: flip Simple / Advanced and return the new advanced state.
    bool toggle_mode();
    Config config() const;
    void set_config(const Config& cfg);
    bool enabled() const;

    HWND hwnd() const { return hwnd_; }

private:
    bool ensure_surface(int width, int height);
    void release_surface();
    void render();
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    HWND hwnd_ = nullptr;
    HDC mem_dc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ old_bmp_ = nullptr;
    void* dib_bits_ = nullptr;
    int surface_w_ = 0;
    int surface_h_ = 0;
    bool gdiplus_ready_ = false;
    ULONG_PTR token_ = 0;

    mutable std::mutex mu_;
    Snapshot frame_{};
    // 1.1.0: shots_fired delta + latched firing transitions (consumed on render).
    FiringTracker firing_;
    // 1.5.0: render_fps pacing with a deadline, so frames between posts coalesce.
    FramePacer pacer_;
    // UI thread visual state: fades, bar smoothing, firing glow, bomb card.
    EspAnimator anim_;
    // 1.5.0: GDI+ fonts built once in create() and reused on every frame.
    std::unique_ptr<RenderFonts> fonts_;
    std::chrono::steady_clock::time_point last_render_{};
    float fps_ = 0.0f;  // 1.38.0: smoothed overlay FPS for the header
    std::wstring status_;
    Rgba status_color_{255, 255, 255, 200};
    std::wstring update_note_;
    std::wstring config_note_;
    std::wstring agent_line_;
    Toast toast_;
    std::atomic<bool> update_ready_{false};
    Config cfg_{};
};

}  // namespace wraith
