#include "esp_render.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace wraith {
namespace {

using namespace Gdiplus;

constexpr int kBoneLinks[][2] = {
    {1, 3},   {3, 4},   {4, 23},  {23, 6}, {6, 7},
    {6, 9},   {9, 10},  {10, 11},
    {6, 13},  {13, 14}, {14, 15},
    {1, 17},  {17, 18}, {18, 19},
    {1, 20},  {20, 21}, {21, 22},
};

constexpr int kJoints[] = {1, 6, 9, 10, 11, 13, 14, 15, 17, 18, 19, 20, 21, 22};

constexpr BYTE kGlassA = 178;
constexpr BYTE kGlassR = 9;
constexpr BYTE kGlassG = 11;
constexpr BYTE kGlassB = 16;

BYTE alpha_byte(float a) {
    return static_cast<BYTE>(std::lround(clamp01(a) * 255.0f));
}

Color rgba(const Rgba& c, float alpha = 1.0f) {
    const float a = clamp01((static_cast<float>(c.a) / 255.0f) * clamp01(alpha));
    return Color(alpha_byte(a), c.r, c.g, c.b);
}

Color glass(float alpha, float base = static_cast<float>(kGlassA)) {
    return Color(alpha_byte((base / 255.0f) * alpha), kGlassR, kGlassG, kGlassB);
}

Rgba muted_text(const Config& cfg) {
    return blend_color(cfg.text_color, Rgba{148, 158, 174, 255}, 0.55f);
}

void build_round_rect(GraphicsPath& p, const EspRect& r, float radius) {
    const float rad = std::clamp(radius, 0.0f, std::min(r.w, r.h) * 0.5f);
    if (rad <= 0.5f) {
        p.AddRectangle(RectF(r.x, r.y, r.w, r.h));
        return;
    }
    const float d = rad * 2.0f;
    p.AddArc(r.x, r.y, d, d, 180.0f, 90.0f);
    p.AddArc(r.x + r.w - d, r.y, d, d, 270.0f, 90.0f);
    p.AddArc(r.x + r.w - d, r.y + r.h - d, d, d, 0.0f, 90.0f);
    p.AddArc(r.x, r.y + r.h - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

void fill_round(Graphics& g, const Brush& brush, const EspRect& r, float radius) {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    GraphicsPath p;
    build_round_rect(p, r, radius);
    g.FillPath(&brush, &p);
}

void stroke_round(Graphics& g, const Pen& pen, const EspRect& r, float radius) {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    GraphicsPath p;
    build_round_rect(p, r, radius);
    g.DrawPath(&pen, &p);
}

SizeF measure_text(Graphics& g, std::wstring_view text, const Font& font) {
    if (text.empty()) return SizeF(0.0f, 0.0f);
    RectF bounds;
    g.MeasureString(text.data(), static_cast<INT>(text.size()), &font, PointF(0.0f, 0.0f),
                    StringFormat::GenericTypographic(), &bounds);
    return SizeF(bounds.Width, bounds.Height);
}

std::wstring fit_text(Graphics& g, const std::wstring& text, const Font& font, float max_w) {
    if (max_w <= 0.0f) return L"";
    if (measure_text(g, text, font).Width <= max_w) return text;
    const std::wstring ellipsis = L"\u2026";
    std::wstring out = text;
    while (!out.empty()) {
        out.pop_back();
        const std::wstring candidate = out + ellipsis;
        if (measure_text(g, candidate, font).Width <= max_w) return candidate;
    }
    return ellipsis;
}

void draw_text(Graphics& g, std::wstring_view text, const Font& font, const Color& color,
               const EspRect& rect, StringAlignment align, StringAlignment line_align,
               bool shadow = true, bool trim = false) {
    if (text.empty() || color.GetA() == 0) return;
    std::wstring owned;
    std::wstring_view shown = text;
    if (trim) {
        owned = fit_text(g, std::wstring(text), font, rect.w);
        shown = owned;
        if (shown.empty()) return;
    }
    const SizeF sz = measure_text(g, shown, font);
    float tx = rect.x;
    if (align == StringAlignmentCenter) tx = rect.x + (rect.w - sz.Width) * 0.5f;
    else if (align == StringAlignmentFar) tx = rect.x + rect.w - sz.Width;
    float ty = rect.y;
    if (line_align == StringAlignmentCenter) ty = rect.y + (rect.h - sz.Height) * 0.5f;
    else if (line_align == StringAlignmentFar) ty = rect.y + rect.h - sz.Height;
    const StringFormat* fmt = StringFormat::GenericTypographic();
    if (shadow) {
        SolidBrush sh(Color(static_cast<BYTE>(color.GetA() * 0.8f), 0, 0, 0));
        g.DrawString(shown.data(), static_cast<INT>(shown.size()), &font, PointF(tx + 1.0f, ty + 1.0f), fmt,
                     &sh);
    }
    SolidBrush br(color);
    g.DrawString(shown.data(), static_cast<INT>(shown.size()), &font, PointF(tx, ty), fmt, &br);
}

void draw_pill(Graphics& g, const EspRect& r, float radius, float alpha, const Rgba& accent,
               float accent_mix) {
    SolidBrush fill(glass(alpha));
    fill_round(g, fill, r, radius);
    const Rgba border = blend_color(Rgba{255, 255, 255, 255}, accent, accent_mix);
    Pen pen(Color(alpha_byte((46.0f / 255.0f) * alpha), border.r, border.g, border.b), 1.0f);
    stroke_round(g, pen, EspRect{r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f}, radius);
}

void draw_bar(Graphics& g, const EspRect& track, float frac, float trail, const Rgba& color,
              float alpha) {
    if (track.w <= 0.0f || track.h <= 0.0f) return;
    const float radius = track.w * 0.5f;
    SolidBrush bg(Color(alpha_byte((178.0f / 255.0f) * alpha), 6, 8, 12));
    fill_round(g, bg, track, radius);
    Pen border(Color(alpha_byte((72.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{track.x + 0.5f, track.y + 0.5f, track.w - 1.0f, track.h - 1.0f}, radius);

    const EspRect inner{track.x + 1.0f, track.y + 1.0f, track.w - 2.0f, track.h - 2.0f};
    frac = clamp01(frac);
    trail = clamp01(trail);
    if (trail > frac + 0.005f) {
        EspRect tfill = bar_fill_rect(inner, trail);
        if (tfill.h >= 2.0f) {
            SolidBrush tb(Color(alpha_byte((150.0f / 255.0f) * alpha), 255, 244, 236));
            fill_round(g, tb, tfill, std::min(radius, tfill.w * 0.5f));
        }
    }
    if (frac <= 0.005f) return;
    EspRect fill = bar_fill_rect(inner, frac);
    if (fill.h < 2.0f) {
        fill.y = track.y + track.h - 3.0f;
        fill.h = 2.0f;
    }
    const Rgba top_c = lighten(color, 0.22f);
    const Rgba bot_c = darken(color, 0.10f);
    LinearGradientBrush grad(PointF(fill.x, fill.y), PointF(fill.x, fill.y + fill.h),
                             rgba(top_c, alpha), rgba(bot_c, alpha));
    fill_round(g, grad, fill, std::min(radius, fill.w * 0.5f));
    SolidBrush cap(Color(alpha_byte((170.0f / 255.0f) * alpha), 255, 255, 255));
    g.FillRectangle(&cap, fill.x + 1.0f, fill.y, std::max(0.0f, fill.w - 2.0f), 1.0f);
}

void draw_corners(Graphics& g, const Pen& pen, float left, float top, float width, float height) {
    const float arm = std::clamp(std::min(width, height) * 0.24f, 6.0f, 20.0f);
    g.DrawLine(&pen, left, top, left + arm, top);
    g.DrawLine(&pen, left, top, left, top + arm);
    g.DrawLine(&pen, left + width - arm, top, left + width, top);
    g.DrawLine(&pen, left + width, top, left + width, top + arm);
    g.DrawLine(&pen, left, top + height, left + arm, top + height);
    g.DrawLine(&pen, left, top + height - arm, left, top + height);
    g.DrawLine(&pen, left + width - arm, top + height, left + width, top + height);
    g.DrawLine(&pen, left + width, top + height - arm, left + width, top + height);
}

void draw_player_visual(Graphics& g, const Snapshot& snap, const Config& cfg, const PlayerAnim& a,
                        const RenderFonts& fonts, float W, float H, float time, bool animate) {
    const float alpha = a.alpha;
    if (alpha <= 0.01f) return;

    const PlayerEsp& p = a.player;
    const BoxGeometry& b = a.box;
    const float left = b.left;
    const float top = b.top;
    const float width = b.width;
    const float height = b.height;
    const float cx = left + width * 0.5f;

    const Rgba base = p.teammate ? cfg.team_color : cfg.enemy_color;
    const Rgba accent = blend_color(base, cfg.visible_color, a.spotted_mix);
    const Rgba text = cfg.text_color;
    const Rgba muted = muted_text(cfg);
    const float dist = distance_3d(p.origin, snap.local_origin);

    if (cfg.snapline) {
        const float dx = b.feet_x - W * 0.5f;
        const float dy = b.feet_y - H;
        if (dx * dx + dy * dy > 4.0f) {
            LinearGradientBrush grad(PointF(W * 0.5f, H), PointF(b.feet_x, b.feet_y),
                                     Color(0, accent.r, accent.g, accent.b),
                                     rgba(accent, alpha * 0.55f));
            Pen line(&grad, 1.3f);
            g.DrawLine(&line, W * 0.5f, H, b.feet_x, b.feet_y);
        }
    }

    if (height > 2.0f) {
        LinearGradientBrush fill(PointF(left, top), PointF(left, top + height),
                                 Color(0, accent.r, accent.g, accent.b),
                                 Color(alpha_byte((24.0f / 255.0f) * alpha), accent.r, accent.g, accent.b));
        g.FillRectangle(&fill, left, top, width, height);
    }

    if (cfg.skeleton && p.has_bones) {
        Vec2 pts[kBoneCount]{};
        bool ok[kBoneCount]{};
        for (int i = 0; i < kBoneCount; ++i) {
            ok[i] = snap.view.world_to_screen(p.bones[i], W, H, pts[i]);
        }
        // 1.5.0: one path per pass instead of 17 DrawLine calls. GDI+ pays a
        // fixed cost per call, so batching cuts skeleton time by about 3x.
        GraphicsPath key_path;
        GraphicsPath bone_path;
        for (const auto& link : kBoneLinks) {
            if (ok[link[0]] && ok[link[1]]) {
                key_path.StartFigure();
                key_path.AddLine(pts[link[0]].x, pts[link[0]].y, pts[link[1]].x, pts[link[1]].y);
                bone_path.StartFigure();
                bone_path.AddLine(pts[link[0]].x, pts[link[0]].y, pts[link[1]].x, pts[link[1]].y);
            }
        }
        Pen key(Color(alpha_byte((112.0f / 255.0f) * alpha), 0, 0, 0), 3.6f);
        key.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawPath(&key, &key_path);
        Pen bone(rgba(accent, alpha * 0.88f), 1.7f);
        bone.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawPath(&bone, &bone_path);
        GraphicsPath jkey_path;
        GraphicsPath jfill_path;
        for (const int j : kJoints) {
            if (!ok[j]) continue;
            jkey_path.AddEllipse(pts[j].x - 2.6f, pts[j].y - 2.6f, 5.2f, 5.2f);
            jfill_path.AddEllipse(pts[j].x - 1.6f, pts[j].y - 1.6f, 3.2f, 3.2f);
        }
        SolidBrush jkey(Color(alpha_byte((150.0f / 255.0f) * alpha), 0, 0, 0));
        SolidBrush jfill(rgba(lighten(accent, 0.18f), alpha));
        g.FillPath(&jkey, &jkey_path);
        g.FillPath(&jfill, &jfill_path);
        if (ok[7] && ok[6]) {
            const float dx = pts[7].x - pts[6].x;
            const float dy = pts[7].y - pts[6].y;
            const float r = std::clamp(std::sqrt(dx * dx + dy * dy) * 0.72f, 3.5f, 18.0f);
            Pen hk(Color(alpha_byte((120.0f / 255.0f) * alpha), 0, 0, 0), 3.6f);
            Pen hp(rgba(accent, alpha * 0.95f), 1.7f);
            g.DrawEllipse(&hk, pts[7].x - r, pts[7].y - r, r * 2.0f, r * 2.0f);
            g.DrawEllipse(&hp, pts[7].x - r, pts[7].y - r, r * 2.0f, r * 2.0f);
        }
    }

    const Color accent_c = rgba(accent, alpha);
    if (cfg.corner_box) {
        Pen key(Color(alpha_byte((118.0f / 255.0f) * alpha), 0, 0, 0), 4.2f);
        key.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        Pen pen(accent_c, 2.0f);
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        draw_corners(g, key, left, top, width, height);
        draw_corners(g, pen, left, top, width, height);
    } else if (cfg.box) {
        Pen key(Color(alpha_byte((118.0f / 255.0f) * alpha), 0, 0, 0), 4.2f);
        Pen pen(accent_c, 2.0f);
        stroke_round(g, key, EspRect{left, top, width, height}, 3.0f);
        stroke_round(g, pen, EspRect{left, top, width, height}, 3.0f);
    }

    if (cfg.health_bar) {
        const EspRect track{left - 8.0f, top, 4.0f, height};
        draw_bar(g, track, a.health_frac, a.health_trail, health_color(p.health), alpha);
        if (height >= 46.0f) {
            const std::wstring hp = std::to_wstring(p.health);
            draw_text(g, hp, fonts.mono, rgba(health_color(p.health), alpha),
                      EspRect{track.x - 4.0f - 36.0f, top - 1.0f, 36.0f, 14.0f},
                      StringAlignmentFar, StringAlignmentNear);
        }
    }

    if (cfg.armor_bar) {
        const EspRect track{left + width + 4.0f, top, 4.0f, height};
        draw_bar(g, track, a.armor_frac, a.armor_frac, Rgba{169, 199, 232, 255}, alpha);
    }

    if (cfg.name && p.name[0] != '\0') {
        const std::wstring wname = widen_ascii(p.name);
        const SizeF ts = measure_text(g, wname, fonts.name);
        const float pill_w = std::min(ts.Width + 14.0f, 240.0f);
        const EspRect pill{cx - pill_w * 0.5f, top - 6.0f - 18.0f, pill_w, 18.0f};
        draw_pill(g, pill, 5.0f, alpha, accent, 0.35f);
        draw_text(g, wname, fonts.name, rgba(text, alpha),
                  EspRect{pill.x + 7.0f, pill.y, pill.w - 14.0f, pill.h},
                  StringAlignmentCenter, StringAlignmentCenter, true, true);
    }

    float info_bottom = top + height;
    const std::vector<InfoSegment> segs = info_segments(p, cfg, dist);
    if (!segs.empty()) {
        const float pad_x = 8.0f;
        const float sep = 12.0f;
        const float info_h = 18.0f;
        std::vector<SizeF> sizes;
        sizes.reserve(segs.size());
        float content_w = 0.0f;
        for (const auto& s : segs) {
            const SizeF sz = measure_text(g, s.text, fonts.small_font);
            sizes.push_back(sz);
            content_w += sz.Width;
        }
        content_w += sep * static_cast<float>(segs.size() - 1);
        const float pill_w = content_w + pad_x * 2.0f;
        const EspRect pill{cx - pill_w * 0.5f, top + height + 6.0f, pill_w, info_h};
        draw_pill(g, pill, 5.0f, alpha, accent, 0.30f);
        float x = pill.x + pad_x;
        for (std::size_t i = 0; i < segs.size(); ++i) {
            if (i > 0) {
                SolidBrush div(Color(alpha_byte((64.0f / 255.0f) * alpha), 255, 255, 255));
                g.FillRectangle(&div, x + sep * 0.5f - 0.5f, pill.y + 5.0f, 1.0f, pill.h - 10.0f);
                x += sep;
            }
            Rgba c = text;
            if (segs[i].role == InfoRole::Accent) c = lighten(accent, 0.18f);
            else if (segs[i].role == InfoRole::Muted) c = muted;
            draw_text(g, segs[i].text, fonts.small_font, rgba(c, alpha),
                      EspRect{x, pill.y, sizes[i].Width + 2.0f, pill.h},
                      StringAlignmentNear, StringAlignmentCenter);
            x += sizes[i].Width;
        }
        info_bottom = pill.y + pill.h;
    }

    if (cfg.status_flags) {
        ChipDef chips[6];
        const int n = player_chips(p, true, chips);
        struct ChipLayout {
            const ChipDef* def;
            float w;
            float alpha;
            float slide;
        };
        std::vector<ChipLayout> vis;
        const float chip_h = 16.0f;
        const float chip_pad = 6.0f;
        const float dot_r = 2.2f;
        const float dot_gap = 4.0f;
        const float chip_gap = 4.0f;
        for (int i = 0; i < n; ++i) {
            const int slot = chips[i].slot;
            const float ca = a.chip_alpha[slot];
            if (ca <= 0.01f) continue;
            const SizeF ts = measure_text(g, chips[i].label, fonts.chip);
            const float w = chip_pad * 2.0f + dot_r * 2.0f + dot_gap + ts.Width;
            vis.push_back(ChipLayout{&chips[i], w, ca, a.chip_slide[slot]});
        }
        if (!vis.empty()) {
            float total = 0.0f;
            for (const auto& c : vis) total += c.w;
            total += chip_gap * static_cast<float>(vis.size() - 1);
            float x = cx - total * 0.5f;
            const float base_y = info_bottom + 4.0f;
            for (const auto& c : vis) {
                const float slide = (1.0f - c.slide) * 4.0f;
                const EspRect pill{x, base_y + slide, c.w, chip_h};
                const Rgba cc = c.def->color;
                const float ca = c.alpha * alpha;
                SolidBrush fill(Color(alpha_byte((200.0f / 255.0f) * ca), 10, 12, 17));
                fill_round(g, fill, pill, chip_h * 0.5f);
                Pen pen(rgba(cc, ca * 0.85f), 1.0f);
                stroke_round(g, pen, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f},
                             chip_h * 0.5f);
                SolidBrush dot(rgba(cc, ca));
                g.FillEllipse(&dot, pill.x + chip_pad, pill.y + (chip_h - dot_r * 2.0f) * 0.5f,
                              dot_r * 2.0f, dot_r * 2.0f);
                draw_text(g, c.def->label, fonts.chip, rgba(cc, ca),
                          EspRect{pill.x + chip_pad + dot_r * 2.0f + dot_gap, pill.y, c.w, chip_h},
                          StringAlignmentNear, StringAlignmentCenter);
                x += c.w + chip_gap;
            }
        }
    }

    if (cfg.firing_dot && a.fire_glow > 0.02f) {
        const float glow = clamp01(a.fire_glow);
        float s = 0.85f + 0.25f * glow;
        if (animate) s *= 1.0f + 0.06f * std::sin(time * 22.0f);
        const float fx = left + width + 7.0f;
        const float fy = top - 7.0f;
        const Rgba hot{255, 122, 60, 255};
        const Rgba core{255, 214, 170, 255};
        SolidBrush g1(Color(alpha_byte((46.0f / 255.0f) * glow * alpha), hot.r, hot.g, hot.b));
        g.FillEllipse(&g1, fx - 9.0f * s, fy - 9.0f * s, 18.0f * s, 18.0f * s);
        SolidBrush g2(Color(alpha_byte((110.0f / 255.0f) * glow * alpha), hot.r, hot.g, hot.b));
        g.FillEllipse(&g2, fx - 5.5f * s, fy - 5.5f * s, 11.0f * s, 11.0f * s);
        SolidBrush g3(rgba(hot, glow * alpha));
        g.FillEllipse(&g3, fx - 3.0f * s, fy - 3.0f * s, 6.0f * s, 6.0f * s);
        SolidBrush g4(rgba(core, glow * alpha));
        g.FillEllipse(&g4, fx - 1.4f * s, fy - 1.4f * s, 2.8f * s, 2.8f * s);
    }
}

void draw_bomb_card(Graphics& g, const BombEsp& bomb, float curtime, float alpha, float time,
                    bool animate, const RenderFonts& fonts, float W, const char* defuser_name) {
    if (alpha <= 0.01f) return;
    const bool defused = bomb.defused;
    const bool defusing = bomb.being_defused && !defused;
    const bool too_late = defusing && bomb_defuse_outcome(bomb) == DefuseOutcome::TooLate;
    const Rgba accent = defused ? Rgba{86, 224, 122, 255}
                                : (defusing && !too_late ? Rgba{111, 211, 255, 255}
                                                         : Rgba{255, 90, 90, 255});
    const float card_w = 240.0f;
    const float card_h = 62.0f;
    const float x = W * 0.5f - card_w * 0.5f;
    const float y = 54.0f;
    const bool urgent = bomb_urgent(bomb, curtime);
    const float pulse = (urgent && animate) ? 0.5f + 0.5f * std::sin(time * 9.0f) : 0.0f;

    if (urgent) {
        SolidBrush glow(Color(alpha_byte(((30.0f + 30.0f * pulse) / 255.0f) * alpha), accent.r, accent.g, accent.b));
        fill_round(g, glow, EspRect{x - 3.0f, y - 3.0f, card_w + 6.0f, card_h + 6.0f}, 12.0f);
    }
    SolidBrush fill(glass(alpha, 198.0f));
    fill_round(g, fill, EspRect{x, y, card_w, card_h}, 9.0f);
    Pen border(rgba(accent, alpha * (0.55f + 0.45f * pulse)), 1.4f);
    stroke_round(g, border, EspRect{x + 0.7f, y + 0.7f, card_w - 1.4f, card_h - 1.4f}, 9.0f);

    const std::wstring title = bomb_title(bomb);
    draw_text(g, title, fonts.bomb_label, rgba(accent, alpha),
              EspRect{x + 14.0f, y + 8.0f, 150.0f, 20.0f}, StringAlignmentNear, StringAlignmentCenter);
    const BombTag tag = bomb_tag(bomb);
    if (tag.show) {
        const SizeF title_sz = measure_text(g, title, fonts.bomb_label);
        const SizeF tag_sz = measure_text(g, tag.text, fonts.chip);
        const float tag_w = tag_sz.Width + 10.0f;
        const float tag_h = 14.0f;
        const float tag_x = x + 14.0f + title_sz.Width + 6.0f;
        const float tag_y = y + 11.0f;
        SolidBrush tfill(Color(alpha_byte((190.0f / 255.0f) * alpha), 10, 12, 17));
        fill_round(g, tfill, EspRect{tag_x, tag_y, tag_w, tag_h}, tag_h * 0.5f);
        Pen tpen(rgba(tag.color, alpha * 0.85f), 1.0f);
        stroke_round(g, tpen, EspRect{tag_x + 0.5f, tag_y + 0.5f, tag_w - 1.0f, tag_h - 1.0f},
                     tag_h * 0.5f);
        draw_text(g, tag.text, fonts.chip, rgba(tag.color, alpha), EspRect{tag_x, tag_y, tag_w, tag_h},
                  StringAlignmentCenter, StringAlignmentCenter);
    }
    const std::wstring t = bomb_time_text(bomb, curtime);
    draw_text(g, t, fonts.bomb_time, rgba(Rgba{245, 247, 250, 255}, alpha),
              EspRect{x + card_w - 104.0f, y + 5.0f, 90.0f, 26.0f}, StringAlignmentFar,
              StringAlignmentCenter);

    if (defusing && defuser_name && defuser_name[0] != '\0') {
        const std::wstring who = L"by " + widen_ascii(defuser_name);
        draw_text(g, who, fonts.small_font, rgba(Rgba{170, 180, 196, 255}, alpha * 0.95f),
                  EspRect{x + 14.0f, y + 27.0f, card_w - 84.0f, 14.0f}, StringAlignmentNear,
                  StringAlignmentCenter, true, true);
    }

    const EspRect track{x + 14.0f, y + card_h - 16.0f, card_w - 28.0f, 4.0f};
    SolidBrush tbg(Color(alpha_byte((46.0f / 255.0f) * alpha), 255, 255, 255));
    fill_round(g, tbg, track, 2.0f);
    const float frac = bomb_progress(bomb, curtime);
    if (frac > 0.005f) {
        const EspRect fillr{track.x, track.y, track.w * frac, track.h};
        LinearGradientBrush grad(PointF(fillr.x, fillr.y), PointF(fillr.x + fillr.w, fillr.y),
                                 rgba(lighten(accent, 0.25f), alpha), rgba(accent, alpha));
        fill_round(g, grad, fillr, 2.0f);
    }
}

void draw_header(Graphics& g, const Snapshot& snap, const Config& cfg, const RenderOptions& opt,
                 const RenderFonts& fonts, float time, int target_count) {
    if (!opt.draw_header) return;
    const float W = opt.width > 0.0f ? opt.width : 1920.0f;
    const float pad_x = 10.0f;
    const float h = 28.0f;
    const float y = 12.0f;
    const float x = 14.0f;
    const float dot_r = 3.5f;
    const float gap = 8.0f;
    const float sep = 10.0f;
    const float key_pad = 5.0f;
    const float key_h = 17.0f;
    const float key_label_gap = 4.0f;
    const float key_group_gap = 9.0f;

    const std::wstring brand = L"cs2-wraith";
    const SizeF brand_sz = measure_text(g, brand, fonts.header);
    const std::wstring state = cfg.enabled ? L"ON" : L"OFF";
    const SizeF state_sz = measure_text(g, state, fonts.header);

    struct KeyHint {
        std::wstring key;
        std::wstring label;
        SizeF key_sz;
        SizeF label_sz;
    };
    std::vector<KeyHint> keys;
    auto add_key = [&](const std::string& k, const wchar_t* label) {
        KeyHint kh;
        kh.key = widen_ascii(k);
        kh.label = label;
        kh.key_sz = measure_text(g, kh.key, fonts.key);
        kh.label_sz = measure_text(g, kh.label, fonts.small_font);
        keys.push_back(std::move(kh));
    };
    add_key(cfg.toggle_key, L"toggle");
    add_key(cfg.reload_key, L"reload");
    add_key(cfg.exit_key, L"exit");
    if (opt.update_ready) add_key(cfg.update_key, L"install");

    std::wstring status(opt.status);
    Rgba status_c = opt.status_color;
    if (status.empty() && snap.in_game) {
        if (cfg.enabled && target_count > 0) {
            status = L"in match \u00B7 " + std::to_wstring(target_count) +
                     (target_count == 1 ? L" target" : L" targets");
        } else if (cfg.enabled) {
            status = L"in match";
        } else {
            status = L"paused";
        }
        status_c = cfg.enabled ? Rgba{120, 235, 160, 230} : Rgba{255, 205, 74, 230};
    }
    const SizeF status_sz = measure_text(g, status, fonts.small_font);
    std::wstring note(opt.update_note);
    const SizeF note_sz = measure_text(g, note, fonts.small_font);
    float note_w = note_sz.Width;

    float w = pad_x + dot_r * 2.0f + gap + brand_sz.Width + gap + state_sz.Width;
    w += sep * 2.0f;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        w += keys[i].key_sz.Width + key_pad * 2.0f + key_label_gap + keys[i].label_sz.Width;
        if (i + 1 < keys.size()) w += key_group_gap;
    }
    float status_w = status_sz.Width;
    if (!status.empty()) w += sep + status_w;
    if (!note.empty()) w += sep + note_w;
    w += pad_x;

    const float max_w = std::max(120.0f, W - 28.0f);
    if (w > max_w && !note.empty()) {
        const float avail = max_w - (w - note_w);
        if (avail < 24.0f) {
            note.clear();
            w -= sep + note_w;
        } else {
            note_w = avail;
            w = max_w;
        }
    }
    if (w > max_w && !status.empty()) {
        const float avail = max_w - (w - status_w);
        if (avail < 24.0f) {
            status.clear();
            w -= sep + status_w;
        } else {
            status_w = avail;
            w = max_w;
        }
    }
    if (w > max_w) w = max_w;

    const EspRect pill{x, y, w, h};
    SolidBrush fill(glass(1.0f, 176.0f));
    fill_round(g, fill, pill, 8.0f);
    Pen border(Color(48, 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f}, 8.0f);

    float cx = x + pad_x;
    const bool live = snap.in_game && cfg.enabled && status.empty();
    const float pulse = live ? 1.0f : (cfg.animations ? 0.5f + 0.5f * std::sin(time * 4.0f) : 0.5f);
    const float pr = dot_r * (0.9f + 0.1f * pulse);
    if (!live) {
        SolidBrush halo(rgba(status_c, 0.10f + 0.16f * (1.0f - pulse)));
        g.FillEllipse(&halo, cx + dot_r - pr * 2.0f, y + h * 0.5f - pr * 2.0f, pr * 4.0f, pr * 4.0f);
    }
    SolidBrush dot(rgba(status_c, 0.95f));
    g.FillEllipse(&dot, cx + dot_r - pr, y + h * 0.5f - pr, pr * 2.0f, pr * 2.0f);
    cx += dot_r * 2.0f + gap;

    draw_text(g, brand, fonts.header, rgba(cfg.text_color, 1.0f),
              EspRect{cx, y, brand_sz.Width + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter);
    cx += brand_sz.Width + gap;
    const Rgba state_c = cfg.enabled ? Rgba{110, 231, 160, 255} : Rgba{255, 205, 74, 255};
    draw_text(g, state, fonts.header, rgba(state_c, 1.0f),
              EspRect{cx, y, state_sz.Width + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter);
    cx += state_sz.Width;

    auto draw_sep = [&]() {
        cx += sep * 0.5f;
        SolidBrush sb(Color(54, 255, 255, 255));
        g.FillRectangle(&sb, cx - 0.5f, y + 7.0f, 1.0f, h - 14.0f);
        cx += sep * 0.5f;
    };
    draw_sep();
    const Rgba muted = muted_text(cfg);
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const auto& k = keys[i];
        const float kw = k.key_sz.Width + key_pad * 2.0f;
        const EspRect kr{cx, y + (h - key_h) * 0.5f, kw, key_h};
        SolidBrush kfill(Color(34, 255, 255, 255));
        fill_round(g, kfill, kr, 4.0f);
        Pen kpen(Color(64, 255, 255, 255), 1.0f);
        stroke_round(g, kpen, EspRect{kr.x + 0.5f, kr.y + 0.5f, kr.w - 1.0f, kr.h - 1.0f}, 4.0f);
        draw_text(g, k.key, fonts.key, rgba(cfg.text_color, 1.0f), kr, StringAlignmentCenter,
                  StringAlignmentCenter);
        cx += kw + key_label_gap;
        draw_text(g, k.label, fonts.small_font, rgba(muted, 1.0f),
                  EspRect{cx, y, k.label_sz.Width + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter);
        cx += k.label_sz.Width;
        if (i + 1 < keys.size()) cx += key_group_gap;
    }
    if (!status.empty()) {
        draw_sep();
        draw_text(g, status, fonts.small_font, rgba(status_c, 0.95f),
                  EspRect{cx, y, status_w + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter, true,
                  status_w < status_sz.Width - 0.5f);
        cx += status_w;
    }
    if (!note.empty()) {
        draw_sep();
        draw_text(g, note, fonts.small_font, rgba(opt.note_color, 0.95f),
                  EspRect{cx, y, note_w + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter, true,
                  note_w < note_sz.Width - 0.5f);
    }
}

}  // namespace

void render_scene(Graphics& g, const Snapshot& snap, const Config& cfg, EspAnimator& anim,
                  const RenderOptions& opt, const RenderFonts& fonts) {
    const float W = opt.width > 0.0f ? opt.width : 1920.0f;
    const float H = opt.height > 0.0f ? opt.height : 1080.0f;
    anim.update(snap, cfg, W, H, opt.dt);

    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    // 1.5.0: default compositing is about 10x faster than HighQuality for
    // alpha fills in GDI+; the look is almost the same.
    g.SetCompositingQuality(CompositingQualityDefault);

    std::array<int, kMaxPlayers> order{};
    int count = 0;
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (anim.players[i].active && anim.players[i].alpha > 0.01f) order[count++] = i;
    }
    std::sort(order.begin(), order.begin() + count, [&](int a, int b) {
        return anim.players[a].box.height < anim.players[b].box.height;
    });

    int targets = 0;
    for (int k = 0; k < count; ++k) {
        const PlayerAnim& a = anim.players[order[k]];
        if (a.alpha > 0.5f) ++targets;
        draw_player_visual(g, snap, cfg, a, fonts, W, H, anim.time, cfg.animations);
    }

    if (anim.bomb_alpha > 0.01f) {
        draw_bomb_card(g, anim.last_bomb, anim.last_curtime, anim.bomb_alpha, anim.time, cfg.animations,
                       fonts, W, anim.defuser_name);
    }

    draw_header(g, snap, cfg, opt, fonts, anim.time, targets);
}

}  // namespace wraith
