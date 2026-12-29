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

BYTE alpha_byte(float a) {
    return static_cast<BYTE>(std::lround(clamp01(a) * 255.0f));
}

Color rgba(const Rgba& c, float alpha = 1.0f) {
    const float a = clamp01((static_cast<float>(c.a) / 255.0f) * clamp01(alpha));
    return Color(alpha_byte(a), c.r, c.g, c.b);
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

// 1.7.0: soft drop shadow made of a few stacked rounded rects (GDI+ has no blur).
void draw_shadow(Graphics& g, const EspRect& r, float radius, float alpha) {
    if (alpha <= 0.0f || r.w <= 0.0f || r.h <= 0.0f) return;
    for (int i = 3; i >= 1; --i) {
        const float grow = static_cast<float>(i) * 1.8f;
        SolidBrush sh(Color(alpha_byte(alpha * (0.11f / static_cast<float>(i))), 0, 0, 0));
        fill_round(g, sh, EspRect{r.x - grow, r.y - grow + 2.5f, r.w + grow * 2.0f, r.h + grow * 2.0f},
                   radius + grow);
    }
}

// 1.7.0: dark glass card: vertical gradient, soft border, top sheen.
void draw_glass(Graphics& g, const EspRect& r, float radius, float alpha, float base = 196.0f) {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    LinearGradientBrush fill(PointF(r.x, r.y), PointF(r.x, r.y + r.h),
                             Color(alpha_byte((base / 255.0f) * alpha), 16, 20, 30),
                             Color(alpha_byte(((base - 18.0f) / 255.0f) * alpha), 7, 9, 14));
    fill_round(g, fill, r, radius);
    LinearGradientBrush border_brush(PointF(r.x, r.y), PointF(r.x, r.y + r.h),
                                     Color(alpha_byte((46.0f / 255.0f) * alpha), 255, 255, 255),
                                     Color(alpha_byte((16.0f / 255.0f) * alpha), 255, 255, 255));
    Pen border(&border_brush, 1.0f);
    stroke_round(g, border, EspRect{r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f}, radius);
}

void draw_pill(Graphics& g, const EspRect& r, float radius, float alpha, const Rgba& accent,
               float accent_mix) {
    LinearGradientBrush fill(PointF(r.x, r.y), PointF(r.x, r.y + r.h),
                             Color(alpha_byte((200.0f / 255.0f) * alpha), 16, 20, 30),
                             Color(alpha_byte((176.0f / 255.0f) * alpha), 8, 10, 16));
    fill_round(g, fill, r, radius);
    const Rgba border = blend_color(Rgba{255, 255, 255, 255}, accent, accent_mix);
    Pen pen(Color(alpha_byte((56.0f / 255.0f) * alpha), border.r, border.g, border.b), 1.0f);
    stroke_round(g, pen, EspRect{r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f}, radius);
}

void draw_bar(Graphics& g, const EspRect& track, float frac, float trail, const Rgba& color,
              float alpha, float time, bool animate, bool pulse_low) {
    if (track.w <= 0.0f || track.h <= 0.0f) return;
    const float radius = track.w * 0.5f;
    float pulse = 1.0f;
    if (pulse_low && animate) pulse = 0.78f + 0.22f * (0.5f + 0.5f * std::sin(time * 6.0f));
    if (pulse_low) {
        SolidBrush glow(Color(alpha_byte((70.0f / 255.0f) * alpha * pulse), color.r, color.g, color.b));
        fill_round(g, glow, EspRect{track.x - 2.0f, track.y - 2.0f, track.w + 4.0f, track.h + 4.0f},
                   radius + 2.0f);
    }
    SolidBrush bg(Color(alpha_byte((186.0f / 255.0f) * alpha), 6, 8, 12));
    fill_round(g, bg, track, radius);
    Pen border(Color(alpha_byte((78.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{track.x + 0.5f, track.y + 0.5f, track.w - 1.0f, track.h - 1.0f}, radius);

    const EspRect inner{track.x + 1.0f, track.y + 1.0f, track.w - 2.0f, track.h - 2.0f};
    frac = clamp01(frac);
    trail = clamp01(trail);
    if (trail > frac + 0.005f) {
        EspRect tfill = bar_fill_rect(inner, trail);
        if (tfill.h >= 2.0f) {
            SolidBrush tb(Color(alpha_byte((160.0f / 255.0f) * alpha), 255, 244, 236));
            fill_round(g, tb, tfill, std::min(radius, tfill.w * 0.5f));
        }
    }
    if (frac <= 0.005f) return;
    EspRect fill = bar_fill_rect(inner, frac);
    if (fill.h < 2.0f) {
        fill.y = track.y + track.h - 3.0f;
        fill.h = 2.0f;
    }
    const Rgba top_c = lighten(color, 0.24f);
    const Rgba bot_c = darken(color, 0.10f);
    LinearGradientBrush grad(PointF(fill.x, fill.y), PointF(fill.x, fill.y + fill.h),
                             rgba(top_c, alpha * pulse), rgba(bot_c, alpha * pulse));
    fill_round(g, grad, fill, std::min(radius, fill.w * 0.5f));
    SolidBrush cap(Color(alpha_byte((180.0f / 255.0f) * alpha), 255, 255, 255));
    g.FillRectangle(&cap, fill.x + 1.0f, fill.y, std::max(0.0f, fill.w - 2.0f), 1.0f);

    // 1.7.0: soft light sweep on a healthy bar.
    if (animate && frac > 0.6f && fill.h > 12.0f) {
        const float phase = std::fmod(time * 0.5f, 1.0f);
        const float band_h = 16.0f;
        const float half = band_h * 0.5f;
        const float by = fill.y + phase * (fill.h + band_h) - band_h;
        const BYTE sweep_a = alpha_byte((58.0f / 255.0f) * alpha);
        GraphicsPath clip;
        build_round_rect(clip, fill, std::min(radius, fill.w * 0.5f));
        g.SetClip(&clip);
        LinearGradientBrush top(PointF(fill.x, by), PointF(fill.x, by + half), Color(0, 255, 255, 255),
                                Color(sweep_a, 255, 255, 255));
        g.FillRectangle(&top, fill.x, by, fill.w, half);
        LinearGradientBrush bot(PointF(fill.x, by + half), PointF(fill.x, by + band_h),
                                Color(sweep_a, 255, 255, 255), Color(0, 255, 255, 255));
        g.FillRectangle(&bot, fill.x, by + half, fill.w, half);
        g.ResetClip();
    }
}

// 1.13.0: thin ammo bar under the box. Shows clip / max clip.
void draw_ammo_bar(Graphics& g, const EspRect& track, float frac, const Rgba& color, float alpha) {
    if (track.w <= 0.0f || track.h <= 0.0f) return;
    const float radius = track.h * 0.5f;
    SolidBrush bg(Color(alpha_byte((186.0f / 255.0f) * alpha), 6, 8, 12));
    fill_round(g, bg, track, radius);
    Pen border(Color(alpha_byte((78.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{track.x + 0.5f, track.y + 0.5f, track.w - 1.0f, track.h - 1.0f}, radius);
    frac = clamp01(frac);
    if (frac <= 0.005f) return;
    const EspRect inner{track.x + 1.0f, track.y + 1.0f, track.w - 2.0f, track.h - 2.0f};
    const EspRect fill{inner.x, inner.y, std::max(2.0f, inner.w * frac), inner.h};
    const float fr = std::min(radius, fill.w * 0.5f);
    const float mid_x = fill.x + fill.w * 0.5f;
    const Rgba left_c = darken(color, 0.16f);
    const Rgba right_c = lighten(color, 0.22f);
    GraphicsPath clip;
    build_round_rect(clip, fill, fr);
    g.SetClip(&clip);
    LinearGradientBrush g1(PointF(fill.x, fill.y), PointF(mid_x, fill.y), rgba(left_c, alpha),
                           rgba(color, alpha));
    g.FillRectangle(&g1, fill.x, fill.y, fill.w * 0.5f + 0.5f, fill.h);
    LinearGradientBrush g2(PointF(mid_x, fill.y), PointF(fill.x + fill.w, fill.y), rgba(color, alpha),
                           rgba(right_c, alpha));
    g.FillRectangle(&g2, mid_x, fill.y, fill.w * 0.5f, fill.h);
    g.ResetClip();
}

// 1.7.0: small vector icons for the status chips.
void draw_chip_icon(Graphics& g, int icon, float cx, float cy, float r, const Rgba& color, float alpha) {
    const Color c = rgba(color, alpha);
    SolidBrush br(c);
    Pen pen(c, 1.4f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    switch (icon) {
        case 0: {  // flash: 4-point star
            const float k = r * 0.30f;
            PointF pts[8] = {PointF(cx, cy - r),       PointF(cx + k, cy - k),
                             PointF(cx + r, cy),       PointF(cx + k, cy + k),
                             PointF(cx, cy + r),       PointF(cx - k, cy + k),
                             PointF(cx - r, cy),       PointF(cx - k, cy - k)};
            g.FillPolygon(&br, pts, 8);
            break;
        }
        case 1: {  // scoped: crosshair
            g.DrawEllipse(&pen, cx - r * 0.70f, cy - r * 0.70f, r * 1.40f, r * 1.40f);
            g.DrawLine(&pen, cx, cy - r, cx, cy - r * 0.35f);
            g.DrawLine(&pen, cx, cy + r * 0.35f, cx, cy + r);
            g.DrawLine(&pen, cx - r, cy, cx - r * 0.35f, cy);
            g.DrawLine(&pen, cx + r * 0.35f, cy, cx + r, cy);
            g.FillEllipse(&br, cx - 1.0f, cy - 1.0f, 2.0f, 2.0f);
            break;
        }
        case 2: {  // defusing: clock
            g.DrawEllipse(&pen, cx - r * 0.82f, cy - r * 0.82f, r * 1.64f, r * 1.64f);
            g.DrawLine(&pen, cx, cy, cx, cy - r * 0.52f);
            g.DrawLine(&pen, cx, cy, cx + r * 0.42f, cy + r * 0.14f);
            break;
        }
        case 3: {  // reload: circular arrow
            g.DrawArc(&pen, cx - r * 0.78f, cy - r * 0.78f, r * 1.56f, r * 1.56f, -55.0f, 290.0f);
            const float a = -55.0f * 3.14159265f / 180.0f;
            const float ex = cx + r * 0.78f * std::cos(a);
            const float ey = cy + r * 0.78f * std::sin(a);
            PointF tri[3] = {PointF(ex + 2.0f, ey - 2.6f), PointF(ex + 2.4f, ey + 1.8f),
                             PointF(ex - 1.8f, ey + 0.6f)};
            g.FillPolygon(&br, tri, 3);
            break;
        }
        case 4: {  // C4: bomb
            g.FillEllipse(&br, cx - r * 0.72f, cy - r * 0.28f, r * 1.44f, r * 1.44f);
            g.DrawLine(&pen, cx + r * 0.34f, cy - r * 0.34f, cx + r * 0.70f, cy - r * 0.86f);
            g.FillEllipse(&br, cx + r * 0.62f, cy - r * 1.12f, 2.2f, 2.2f);
            break;
        }
        case 5: {  // planting: bomb inside a ring
            g.DrawEllipse(&pen, cx - r, cy - r, r * 2.0f, r * 2.0f);
            g.FillEllipse(&br, cx - r * 0.42f, cy - r * 0.22f, r * 0.84f, r * 0.84f);
            g.FillEllipse(&br, cx + r * 0.20f, cy - r * 0.62f, 1.8f, 1.8f);
            break;
        }
        case 6: {  // kit: plus in a square
            const float s = r * 0.82f;
            g.DrawRectangle(&pen, cx - s, cy - s, s * 2.0f, s * 2.0f);
            g.DrawLine(&pen, cx - s * 0.48f, cy, cx + s * 0.48f, cy);
            g.DrawLine(&pen, cx, cy - s * 0.48f, cx, cy + s * 0.48f);
            break;
        }
        case 7: {  // aiming: bullseye
            g.DrawEllipse(&pen, cx - r * 0.85f, cy - r * 0.85f, r * 1.7f, r * 1.7f);
            g.FillEllipse(&br, cx - r * 0.32f, cy - r * 0.32f, r * 0.64f, r * 0.64f);
            break;
        }
        case 8: {  // pin: grenade
            g.FillEllipse(&br, cx - r * 0.62f, cy - r * 0.30f, r * 1.24f, r * 1.36f);
            g.FillRectangle(&br, cx - r * 0.24f, cy - r * 0.72f, r * 0.48f, r * 0.42f);
            g.DrawLine(&pen, cx + r * 0.22f, cy - r * 0.66f, cx + r * 0.66f, cy - r * 0.24f);
            break;
        }
        case 9: {  // walk: two footprints
            g.FillEllipse(&br, cx - r * 0.72f, cy - r * 0.02f, r * 0.56f, r * 0.80f);
            g.FillEllipse(&br, cx - r * 0.66f, cy - r * 0.34f, r * 0.44f, r * 0.38f);
            g.FillEllipse(&br, cx + r * 0.16f, cy - r * 0.80f, r * 0.56f, r * 0.80f);
            g.FillEllipse(&br, cx + r * 0.22f, cy - r * 1.12f, r * 0.44f, r * 0.38f);
            break;
        }
        case 10: {  // low hp: heart
            g.FillEllipse(&br, cx - r * 0.80f, cy - r * 0.62f, r * 0.86f, r * 0.86f);
            g.FillEllipse(&br, cx - r * 0.06f, cy - r * 0.62f, r * 0.86f, r * 0.86f);
            PointF tri[3] = {PointF(cx - r * 0.80f, cy - r * 0.10f),
                             PointF(cx + r * 0.80f, cy - r * 0.10f),
                             PointF(cx, cy + r * 0.86f)};
            g.FillPolygon(&br, tri, 3);
            break;
        }
        case 11: {  // smoke: cloud
            g.FillEllipse(&br, cx - r * 0.80f, cy - r * 0.34f, r * 0.84f, r * 0.84f);
            g.FillEllipse(&br, cx - r * 0.52f, cy - r * 0.64f, r * 1.04f, r * 1.04f);
            g.FillEllipse(&br, cx - r * 0.04f, cy - r * 0.34f, r * 0.84f, r * 0.84f);
            g.FillRectangle(&br, cx - r * 0.80f, cy + r * 0.05f, r * 1.60f, r * 0.45f);
            break;
        }
        case 12: {  // refire: bullet
            g.FillRectangle(&br, cx - r * 0.26f, cy - r * 0.15f, r * 0.52f, r * 0.95f);
            PointF tip[3] = {PointF(cx - r * 0.26f, cy - r * 0.15f),
                             PointF(cx + r * 0.26f, cy - r * 0.15f),
                             PointF(cx, cy - r * 0.90f)};
            g.FillPolygon(&br, tip, 3);
            break;
        }
        case 13: {  // no armor: shield with a slash
            const float s = r * 0.82f;
            PointF shield[5] = {PointF(cx - s, cy - s * 0.78f), PointF(cx + s, cy - s * 0.78f),
                                PointF(cx + s * 0.86f, cy + s * 0.12f), PointF(cx, cy + s),
                                PointF(cx - s * 0.86f, cy + s * 0.12f)};
            pen.SetLineJoin(LineJoinRound);
            g.DrawPolygon(&pen, shield, 5);
            g.DrawLine(&pen, cx - s * 0.86f, cy - s * 0.92f, cx + s * 0.86f, cy + s * 0.92f);
            break;
        }
        case 14: {  // callout: map pin
            g.DrawEllipse(&pen, cx - r * 0.62f, cy - r * 0.92f, r * 1.24f, r * 1.24f);
            g.FillEllipse(&br, cx - r * 0.22f, cy - r * 0.52f, r * 0.44f, r * 0.44f);
            PointF tip[3] = {PointF(cx - r * 0.42f, cy - r * 0.10f),
                             PointF(cx + r * 0.42f, cy - r * 0.10f),
                             PointF(cx, cy + r * 0.95f)};
            g.FillPolygon(&br, tip, 3);
            break;
        }
        case 15: {  // air: up arrow
            g.DrawLine(&pen, cx, cy + r * 0.85f, cx, cy - r * 0.85f);
            PointF tip[3] = {PointF(cx, cy - r * 0.95f), PointF(cx - r * 0.62f, cy - r * 0.20f),
                             PointF(cx + r * 0.62f, cy - r * 0.20f)};
            g.FillPolygon(&br, tip, 3);
            break;
        }
        case 16: {  // hurt: drop
            g.FillEllipse(&br, cx - r * 0.62f, cy - r * 0.30f, r * 1.24f, r * 1.24f);
            PointF tip[3] = {PointF(cx - r * 0.52f, cy + r * 0.02f),
                             PointF(cx + r * 0.52f, cy + r * 0.02f),
                             PointF(cx, cy - r * 0.95f)};
            g.FillPolygon(&br, tip, 3);
            break;
        }
        case 17: {  // tagged: weight
            PointF body[4] = {PointF(cx - r * 0.42f, cy - r * 0.30f),
                              PointF(cx + r * 0.42f, cy - r * 0.30f),
                              PointF(cx + r * 0.72f, cy + r * 0.80f),
                              PointF(cx - r * 0.72f, cy + r * 0.80f)};
            g.FillPolygon(&br, body, 4);
            g.DrawArc(&pen, cx - r * 0.34f, cy - r * 0.92f, r * 0.68f, r * 0.68f, 180.0f, 180.0f);
            break;
        }
        case 18: {  // rescope: scope with a return arrow
            g.DrawEllipse(&pen, cx - r * 0.62f, cy - r * 0.62f, r * 1.24f, r * 1.24f);
            g.FillEllipse(&br, cx - 1.2f, cy - 1.2f, 2.4f, 2.4f);
            g.DrawArc(&pen, cx - r * 0.95f, cy - r * 0.95f, r * 1.9f, r * 1.9f, -150.0f,
                      110.0f);
            const float a = -150.0f * 3.14159265f / 180.0f;
            const float ex = cx + r * 0.95f * std::cos(a);
            const float ey = cy + r * 0.95f * std::sin(a);
            PointF tri[3] = {PointF(ex - 2.2f, ey - 1.4f), PointF(ex + 1.6f, ey - 2.4f),
                             PointF(ex + 0.2f, ey + 1.8f)};
            g.FillPolygon(&br, tri, 3);
            break;
        }
        case 19: {  // boost: lightning bolt
            PointF bolt[6] = {PointF(cx + r * 0.18f, cy - r * 0.95f),
                              PointF(cx - r * 0.55f, cy + r * 0.10f),
                              PointF(cx - r * 0.08f, cy + r * 0.10f),
                              PointF(cx - r * 0.22f, cy + r * 0.95f),
                              PointF(cx + r * 0.55f, cy - r * 0.14f),
                              PointF(cx + r * 0.08f, cy - r * 0.14f)};
            g.FillPolygon(&br, bolt, 6);
            break;
        }
        case 20: {  // hostage: person
            g.FillEllipse(&br, cx - r * 0.36f, cy - r * 0.92f, r * 0.72f, r * 0.72f);
            g.FillEllipse(&br, cx - r * 0.62f, cy - r * 0.06f, r * 1.24f, r * 1.0f);
            break;
        }
        case 21: {  // burning: flame
            g.FillEllipse(&br, cx - r * 0.66f, cy - r * 0.05f, r * 1.32f, r * 1.05f);
            PointF tip[3] = {PointF(cx - r * 0.44f, cy + r * 0.10f),
                             PointF(cx + r * 0.44f, cy + r * 0.10f),
                             PointF(cx + r * 0.28f, cy - r * 0.95f)};
            g.FillPolygon(&br, tip, 3);
            break;
        }
        case 22: {  // immune: shield with a check
            const float s = r * 0.82f;
            PointF shield[5] = {PointF(cx - s, cy - s * 0.78f), PointF(cx + s, cy - s * 0.78f),
                                PointF(cx + s * 0.86f, cy + s * 0.12f), PointF(cx, cy + s),
                                PointF(cx - s * 0.86f, cy + s * 0.12f)};
            pen.SetLineJoin(LineJoinRound);
            g.DrawPolygon(&pen, shield, 5);
            g.DrawLine(&pen, cx - s * 0.42f, cy + s * 0.02f, cx - s * 0.08f, cy + s * 0.36f);
            g.DrawLine(&pen, cx - s * 0.08f, cy + s * 0.36f, cx + s * 0.46f, cy - s * 0.30f);
            break;
        }
        case 23: {  // dom: star
            PointF star[10];
            for (int i = 0; i < 10; ++i) {
                const float a = -1.5707963f + static_cast<float>(i) * 0.6283185f;
                const float rr = (i % 2 == 0) ? r : r * 0.44f;
                star[i] = PointF(cx + rr * std::cos(a), cy + rr * std::sin(a));
            }
            g.FillPolygon(&br, star, 10);
            break;
        }
        case 24: {  // dom'd: skull
            g.DrawEllipse(&pen, cx - r * 0.70f, cy - r * 0.88f, r * 1.40f, r * 1.24f);
            g.FillEllipse(&br, cx - r * 0.44f, cy - r * 0.36f, r * 0.30f, r * 0.30f);
            g.FillEllipse(&br, cx + r * 0.14f, cy - r * 0.36f, r * 0.30f, r * 0.30f);
            g.DrawLine(&pen, cx - r * 0.30f, cy + r * 0.36f, cx - r * 0.30f, cy + r * 0.82f);
            g.DrawLine(&pen, cx + r * 0.30f, cy + r * 0.36f, cx + r * 0.30f, cy + r * 0.82f);
            g.DrawLine(&pen, cx - r * 0.30f, cy + r * 0.82f, cx + r * 0.30f, cy + r * 0.82f);
            break;
        }
        case 25: {  // duck: down chevron over a low bar
            g.DrawLine(&pen, cx - r * 0.62f, cy - r * 0.46f, cx, cy + r * 0.06f);
            g.DrawLine(&pen, cx + r * 0.62f, cy - r * 0.46f, cx, cy + r * 0.06f);
            g.DrawLine(&pen, cx - r * 0.62f, cy + r * 0.52f, cx + r * 0.62f, cy + r * 0.52f);
            break;
        }
        case 26: {  // buying: cart
            g.DrawLine(&pen, cx - r * 0.80f, cy - r * 0.64f, cx - r * 0.46f, cy - r * 0.64f);
            g.DrawLine(&pen, cx - r * 0.46f, cy - r * 0.64f, cx - r * 0.18f, cy + r * 0.28f);
            g.DrawLine(&pen, cx - r * 0.18f, cy + r * 0.28f, cx + r * 0.62f, cy + r * 0.28f);
            g.DrawLine(&pen, cx - r * 0.32f, cy - r * 0.32f, cx + r * 0.76f, cy - r * 0.32f);
            g.DrawLine(&pen, cx + r * 0.76f, cy - r * 0.32f, cx + r * 0.62f, cy + r * 0.28f);
            g.FillEllipse(&br, cx - r * 0.14f, cy + r * 0.50f, r * 0.34f, r * 0.34f);
            g.FillEllipse(&br, cx + r * 0.40f, cy + r * 0.50f, r * 0.34f, r * 0.34f);
            break;
        }
        case 27: {  // zone: map pin
            g.DrawEllipse(&pen, cx - r * 0.56f, cy - r * 0.88f, r * 1.12f, r * 1.12f);
            PointF tip[3] = {PointF(cx - r * 0.40f, cy + r * 0.08f),
                             PointF(cx + r * 0.40f, cy + r * 0.08f),
                             PointF(cx, cy + r * 0.92f)};
            g.FillPolygon(&br, tip, 3);
            g.FillEllipse(&br, cx - r * 0.20f, cy - r * 0.52f, r * 0.40f, r * 0.40f);
            break;
        }
        default: {
            g.FillEllipse(&br, cx - r * 0.5f, cy - r * 0.5f, r, r);
            break;
        }
    }
}

void draw_brand_mark(Graphics& g, float x, float y, float size, float alpha) {
    const EspRect r{x, y, size, size};
    LinearGradientBrush fill(PointF(x, y), PointF(x + size, y + size),
                             Color(alpha_byte(alpha), 111, 195, 255),
                             Color(alpha_byte(alpha), 46, 123, 214));
    fill_round(g, fill, r, size * 0.30f);
    Pen hi(Color(alpha_byte(0.38f * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, hi, EspRect{x + 0.5f, y + 0.5f, size - 1.0f, size - 1.0f}, size * 0.30f);
    const float cx = x + size * 0.5f;
    const float cy = y + size * 0.5f;
    Pen p(Color(alpha_byte(0.96f * alpha), 255, 255, 255), 1.6f);
    p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    const float a = size * 0.30f;
    const float b = size * 0.15f;
    g.DrawLine(&p, cx - a, cy - a, cx - b, cy - a);
    g.DrawLine(&p, cx - a, cy - a, cx - a, cy - b);
    g.DrawLine(&p, cx + a, cy - a, cx + b, cy - a);
    g.DrawLine(&p, cx + a, cy - a, cx + a, cy - b);
    g.DrawLine(&p, cx - a, cy + a, cx - b, cy + a);
    g.DrawLine(&p, cx - a, cy + a, cx - a, cy + b);
    g.DrawLine(&p, cx + a, cy + a, cx + b, cy + a);
    g.DrawLine(&p, cx + a, cy + a, cx + a, cy + b);
    SolidBrush dot(Color(alpha_byte(alpha), 255, 255, 255));
    g.FillEllipse(&dot, cx - 1.6f, cy - 1.6f, 3.2f, 3.2f);
}

void draw_bomb_icon(Graphics& g, float cx, float cy, float r, const Rgba& color, float alpha) {
    SolidBrush br(rgba(color, alpha));
    Pen pen(rgba(color, alpha), 1.6f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.FillEllipse(&br, cx - r * 0.78f, cy - r * 0.35f, r * 1.56f, r * 1.56f);
    g.DrawLine(&pen, cx + r * 0.34f, cy - r * 0.42f, cx + r * 0.70f, cy - r * 0.94f);
    SolidBrush spark(rgba(lighten(color, 0.5f), alpha));
    g.FillEllipse(&spark, cx + r * 0.60f, cy - r * 1.16f, r * 0.44f, r * 0.44f);
}

void draw_shield_icon(Graphics& g, float cx, float cy, float r, const Rgba& color, float alpha) {
    PointF pts[5] = {PointF(cx - r, cy - r * 0.9f), PointF(cx + r, cy - r * 0.9f),
                     PointF(cx + r, cy + r * 0.15f), PointF(cx, cy + r * 1.15f),
                     PointF(cx - r, cy + r * 0.15f)};
    SolidBrush br(rgba(color, alpha));
    g.FillPolygon(&br, pts, 5);
}

// 1.9.0: small helmet icon next to the armor bar.
void draw_helmet_icon(Graphics& g, float cx, float cy, float r, const Rgba& color, float alpha) {
    SolidBrush br(rgba(color, alpha));
    g.FillPie(&br, cx - r, cy - r, r * 2.0f, r * 2.0f, 180.0f, 180.0f);
    g.FillRectangle(&br, cx - r * 1.15f, cy, r * 2.3f, r * 0.45f);
}

// 1.12.0: small vector icons for the weapon groups. r is half the icon width.
void draw_weapon_icon(Graphics& g, WeaponClass cls, float cx, float cy, float r, const Rgba& color,
                      float alpha) {
    const Color c = rgba(color, alpha);
    SolidBrush br(c);
    Pen pen(c, 1.3f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    auto rect = [&](float x0, float y0, float x1, float y1) {
        g.FillRectangle(&br, cx + x0 * r, cy + y0 * r, (x1 - x0) * r, (y1 - y0) * r);
    };
    auto poly = [&](const float (*pts)[2], int n) {
        PointF out[8];
        for (int i = 0; i < n && i < 8; ++i) {
            out[i] = PointF(cx + pts[i][0] * r, cy + pts[i][1] * r);
        }
        g.FillPolygon(&br, out, n);
    };
    switch (cls) {
        case WeaponClass::Rifle: {
            static const float stock[4][2] = {
                {-0.70f, -0.16f}, {-1.0f, -0.16f}, {-1.0f, 0.28f}, {-0.70f, 0.14f}};
            static const float mag[4][2] = {
                {-0.08f, 0.14f}, {0.16f, 0.14f}, {0.30f, 0.62f}, {0.06f, 0.62f}};
            static const float grip[4][2] = {
                {-0.50f, 0.14f}, {-0.32f, 0.14f}, {-0.42f, 0.50f}, {-0.60f, 0.50f}};
            rect(-0.72f, -0.16f, 0.52f, 0.14f);
            rect(0.52f, -0.11f, 0.98f, 0.03f);
            rect(-0.12f, -0.30f, 0.18f, -0.16f);
            poly(stock, 4);
            poly(mag, 4);
            poly(grip, 4);
            break;
        }
        case WeaponClass::Sniper: {
            static const float stock[4][2] = {
                {-0.70f, -0.10f}, {-1.0f, -0.10f}, {-1.0f, 0.32f}, {-0.70f, 0.12f}};
            static const float grip[4][2] = {
                {-0.46f, 0.10f}, {-0.30f, 0.10f}, {-0.38f, 0.44f}, {-0.54f, 0.44f}};
            rect(-0.72f, -0.10f, 0.48f, 0.10f);
            rect(0.48f, -0.06f, 1.0f, 0.04f);
            rect(-0.30f, -0.42f, 0.42f, -0.24f);
            rect(-0.16f, -0.24f, -0.06f, -0.10f);
            rect(0.18f, -0.24f, 0.28f, -0.10f);
            poly(stock, 4);
            poly(grip, 4);
            break;
        }
        case WeaponClass::SMG: {
            static const float grip[4][2] = {
                {-0.42f, 0.14f}, {-0.24f, 0.14f}, {-0.32f, 0.48f}, {-0.50f, 0.48f}};
            rect(-0.78f, -0.10f, -0.50f, 0.04f);
            rect(-0.50f, -0.16f, 0.42f, 0.14f);
            rect(0.42f, -0.10f, 0.72f, 0.02f);
            rect(-0.06f, 0.14f, 0.14f, 0.62f);
            rect(-0.10f, -0.28f, 0.16f, -0.16f);
            poly(grip, 4);
            break;
        }
        case WeaponClass::Shotgun: {
            static const float stock[4][2] = {
                {-0.70f, -0.12f}, {-1.0f, -0.12f}, {-1.0f, 0.30f}, {-0.70f, 0.10f}};
            static const float grip[4][2] = {
                {-0.46f, 0.10f}, {-0.30f, 0.10f}, {-0.38f, 0.42f}, {-0.54f, 0.42f}};
            rect(-0.72f, -0.12f, 0.50f, 0.10f);
            rect(0.50f, -0.10f, 1.0f, 0.02f);
            rect(0.10f, 0.02f, 0.52f, 0.22f);
            poly(stock, 4);
            poly(grip, 4);
            break;
        }
        case WeaponClass::MG: {
            static const float stock[4][2] = {
                {-0.60f, -0.18f}, {-1.0f, -0.18f}, {-1.0f, 0.26f}, {-0.60f, 0.14f}};
            static const float grip[4][2] = {
                {-0.42f, 0.14f}, {-0.26f, 0.14f}, {-0.34f, 0.46f}, {-0.50f, 0.46f}};
            rect(-0.62f, -0.18f, 0.46f, 0.14f);
            rect(0.46f, -0.11f, 1.0f, 0.03f);
            rect(-0.30f, 0.14f, 0.22f, 0.56f);
            poly(stock, 4);
            poly(grip, 4);
            g.DrawLine(&pen, cx + 0.66f * r, cy + 0.02f * r, cx + 0.86f * r, cy + 0.50f * r);
            g.DrawLine(&pen, cx + 0.66f * r, cy + 0.02f * r, cx + 0.46f * r, cy + 0.50f * r);
            break;
        }
        case WeaponClass::Pistol: {
            static const float grip[4][2] = {
                {-0.50f, -0.12f}, {-0.18f, -0.12f}, {-0.30f, 0.62f}, {-0.64f, 0.62f}};
            rect(-0.55f, -0.36f, 0.70f, -0.12f);
            poly(grip, 4);
            break;
        }
        case WeaponClass::Knife: {
            static const float blade[5][2] = {
                {-0.08f, -0.30f}, {0.55f, -0.30f}, {0.98f, -0.02f}, {0.80f, 0.12f}, {-0.08f, 0.12f}};
            rect(-0.88f, -0.10f, -0.08f, 0.12f);
            rect(-0.14f, -0.26f, -0.04f, 0.28f);
            poly(blade, 5);
            break;
        }
        case WeaponClass::C4: {
            draw_bomb_icon(g, cx, cy + 1.0f, r * 0.85f, color, alpha);
            break;
        }
        case WeaponClass::Taser: {
            static const float bolt[6][2] = {
                {0.15f, -0.75f}, {-0.45f, 0.05f}, {-0.05f, 0.05f},
                {-0.20f, 0.75f}, {0.45f, -0.10f}, {0.05f, -0.10f}};
            poly(bolt, 6);
            break;
        }
        case WeaponClass::Grenade: {
            g.FillEllipse(&br, cx - 0.42f * r, cy - 0.22f * r, 0.84f * r, 0.92f * r);
            rect(-0.16f, -0.48f, 0.16f, -0.22f);
            g.DrawLine(&pen, cx + 0.14f * r, cy - 0.44f * r, cx + 0.44f * r, cy - 0.16f * r);
            break;
        }
        default: {
            rect(-0.95f, -0.22f, 0.60f, 0.22f);
            rect(0.55f, -0.12f, 1.10f, 0.12f);
            rect(-0.55f, 0.18f, -0.21f, 0.73f);
            rect(-0.95f, -0.45f, -0.57f, -0.17f);
            break;
        }
    }
}

// 1.8.0: small vector icons for world markers (grenades, fire, C4).
// 1.12.0: dropped weapons use the weapon group icon.
void draw_world_icon(Graphics& g, WorldKind kind, float cx, float cy, float r, const Rgba& color,
                     float alpha, WeaponClass cls = WeaponClass::None) {
    const Color c = rgba(color, alpha);
    SolidBrush br(c);
    Pen pen(c, 1.5f);
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    switch (kind) {
        case WorldKind::Smoke: {
            g.FillEllipse(&br, cx - r * 0.95f, cy - r * 0.15f, r * 1.1f, r * 1.1f);
            g.FillEllipse(&br, cx - r * 0.35f, cy - r * 0.75f, r * 1.25f, r * 1.25f);
            g.FillEllipse(&br, cx + r * 0.05f, cy - r * 0.10f, r * 1.0f, r * 1.0f);
            break;
        }
        case WorldKind::Flash: {
            draw_chip_icon(g, 0, cx, cy, r, color, alpha);
            break;
        }
        case WorldKind::HE: {
            g.FillEllipse(&br, cx - r * 0.42f, cy - r * 0.42f, r * 0.84f, r * 0.84f);
            for (int i = 0; i < 8; ++i) {
                const float a = static_cast<float>(i) * 3.14159265f / 4.0f;
                g.DrawLine(&pen, cx + std::cos(a) * r * 0.62f, cy + std::sin(a) * r * 0.62f,
                           cx + std::cos(a) * r, cy + std::sin(a) * r);
            }
            break;
        }
        case WorldKind::Molotov:
        case WorldKind::Fire: {
            PointF pts[5] = {PointF(cx, cy - r), PointF(cx + r * 0.62f, cy - r * 0.05f),
                             PointF(cx + r * 0.45f, cy + r * 0.72f),
                             PointF(cx - r * 0.45f, cy + r * 0.72f),
                             PointF(cx - r * 0.62f, cy - r * 0.05f)};
            g.FillPolygon(&br, pts, 5);
            SolidBrush inner(rgba(lighten(color, 0.55f), alpha));
            g.FillEllipse(&inner, cx - r * 0.24f, cy + r * 0.05f, r * 0.48f, r * 0.55f);
            break;
        }
        case WorldKind::Decoy: {
            g.FillRectangle(&br, cx - r * 0.8f, cy - r * 0.35f, r * 0.7f, r * 0.7f);
            PointF pts[3] = {PointF(cx - r * 0.15f, cy - r * 0.35f), PointF(cx + r * 0.35f, cy - r * 0.85f),
                             PointF(cx + r * 0.35f, cy + r * 0.85f)};
            g.FillPolygon(&br, pts, 3);
            g.FillRectangle(&br, cx - r * 0.15f, cy - r * 0.35f, r * 0.5f, r * 0.7f);
            g.DrawArc(&pen, cx - r * 0.1f, cy - r * 0.55f, r * 1.0f, r * 1.1f, -55.0f, 110.0f);
            g.DrawArc(&pen, cx - r * 0.1f, cy - r * 0.85f, r * 1.6f, r * 1.7f, -50.0f, 100.0f);
            break;
        }
        case WorldKind::DroppedC4: {
            draw_bomb_icon(g, cx, cy + 1.0f, r * 0.9f, color, alpha);
            break;
        }
        case WorldKind::DefuseKit: {
            draw_chip_icon(g, 6, cx, cy, r * 0.95f, color, alpha);
            break;
        }
        case WorldKind::Weapon: {
            draw_weapon_icon(g, cls, cx, cy, r, color, alpha);
            break;
        }
        case WorldKind::Hostage: {
            draw_chip_icon(g, 20, cx, cy, r, color, alpha);
            break;
        }
        case WorldKind::RescueZone: {
            // 1.45.0: small flag on a pole for a hostage rescue zone.
            g.DrawLine(&pen, cx - r * 0.45f, cy - r, cx - r * 0.45f, cy + r);
            PointF flag[3] = {PointF(cx - r * 0.45f, cy - r), PointF(cx + r * 0.85f, cy - r * 0.52f),
                              PointF(cx - r * 0.45f, cy - r * 0.05f)};
            g.FillPolygon(&br, flag, 3);
            break;
        }
    }
}

// 1.8.0: edge arrow with a small label pill.
void draw_edge_arrow(Graphics& g, const RenderFonts& fonts, const ArrowPos& ap, const Rgba& color,
                     float alpha, const std::wstring& label, float view_w, float view_h) {
    if (!ap.show || alpha <= 0.01f) return;
    const float s = 11.0f;
    const float ca = std::cos(ap.angle);
    const float sa = std::sin(ap.angle);
    PointF tri[3] = {
        PointF(ap.x + ca * s, ap.y + sa * s),
        PointF(ap.x - ca * s * 0.62f - sa * s * 0.74f, ap.y - sa * s * 0.62f + ca * s * 0.74f),
        PointF(ap.x - ca * s * 0.62f + sa * s * 0.74f, ap.y - sa * s * 0.62f - ca * s * 0.74f),
    };
    Pen outline(Color(alpha_byte(0.72f * alpha), 0, 0, 0), 3.2f);
    outline.SetLineJoin(LineJoinRound);
    g.DrawPolygon(&outline, tri, 3);
    SolidBrush fill(rgba(color, alpha));
    g.FillPolygon(&fill, tri, 3);
    if (label.empty()) return;
    const SizeF ts = measure_text(g, label, fonts.chip);
    const float pw = ts.Width + 12.0f;
    const float ph = 16.0f;
    // 1.24.0: the label sits behind the arrow base and stays inside the game
    // view, so a long label never covers the arrow head or the screen edge.
    const Vec2 lc = edge_arrow_label_center(ap, pw, ph);
    const EspRect pill =
        clamp_rect_to_view(EspRect{lc.x - pw * 0.5f, lc.y - ph * 0.5f, pw, ph}, view_w, view_h);
    SolidBrush pfill(Color(alpha_byte((196.0f / 255.0f) * alpha), 10, 12, 17));
    fill_round(g, pfill, pill, ph * 0.5f);
    Pen ppen(rgba(color, alpha * 0.75f), 1.0f);
    stroke_round(g, ppen, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f},
                 ph * 0.5f);
    draw_text(g, label, fonts.chip, rgba(color, alpha), pill, StringAlignmentCenter,
              StringAlignmentCenter);
}

// 1.15.0: death marker at the spot where a player died. A small X badge
// with the name, HS for a headshot and the distance.
void draw_death_marker(Graphics& g, const RenderFonts& fonts, float x, float y, const DeadEsp& d,
                       float alpha, float dist) {
    if (alpha <= 0.01f) return;
    const Rgba c = d.teammate ? Rgba{120, 180, 255, 255} : Rgba{255, 120, 110, 255};
    const float r = 9.0f;
    SolidBrush halo(rgba(c, alpha * 0.18f));
    g.FillEllipse(&halo, x - r - 4.0f, y - r - 4.0f, (r + 4.0f) * 2.0f, (r + 4.0f) * 2.0f);
    SolidBrush fill(Color(alpha_byte(0.82f * alpha), 12, 14, 20));
    g.FillEllipse(&fill, x - r, y - r, r * 2.0f, r * 2.0f);
    Pen ring(rgba(c, alpha * 0.85f), 1.6f);
    g.DrawEllipse(&ring, x - r, y - r, r * 2.0f, r * 2.0f);
    Pen xp(rgba(c, alpha), 2.0f);
    xp.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawLine(&xp, x - r * 0.45f, y - r * 0.45f, x + r * 0.45f, y + r * 0.45f);
    g.DrawLine(&xp, x + r * 0.45f, y - r * 0.45f, x - r * 0.45f, y + r * 0.45f);

    const std::wstring label = death_marker_text(d, dist);
    const SizeF ts = measure_text(g, label, fonts.chip);
    const float pw = ts.Width + 12.0f;
    const float ph = 15.0f;
    const EspRect pill{x - pw * 0.5f, y + r + 4.0f, pw, ph};
    SolidBrush pfill(Color(alpha_byte((190.0f / 255.0f) * alpha), 10, 12, 17));
    fill_round(g, pfill, pill, ph * 0.5f);
    Pen ppen(rgba(c, alpha * 0.7f), 1.0f);
    stroke_round(g, ppen, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f},
                 ph * 0.5f);
    draw_text(g, label, fonts.chip, rgba(c, alpha), pill, StringAlignmentCenter,
              StringAlignmentCenter);
}

// 1.33.0: fading last seen box for an enemy hidden by the filters.
void draw_last_seen_marker(Graphics& g, const RenderFonts& fonts, const BoxGeometry& box,
                           const char* name, float age, float alpha, const Rgba& accent) {
    if (alpha <= 0.01f) return;
    Pen pen(rgba(accent, alpha * 0.55f), 1.4f);
    pen.SetDashStyle(DashStyleDash);
    pen.SetLineJoin(LineJoinRound);
    stroke_round(g, pen, EspRect{box.left, box.top, box.width, box.height}, 6.0f);
    const std::wstring label = last_seen_label(name, age);
    const SizeF ts = measure_text(g, label, fonts.chip);
    const float pw = ts.Width + 14.0f;
    const float ph = 17.0f;
    const EspRect pill{box.left + box.width * 0.5f - pw * 0.5f, box.top - ph - 6.0f, pw, ph};
    SolidBrush pfill(Color(alpha_byte((200.0f / 255.0f) * alpha), 10, 12, 17));
    fill_round(g, pfill, pill, ph * 0.5f);
    Pen ppen(rgba(accent, alpha * 0.70f), 1.0f);
    stroke_round(g, ppen, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f},
                 ph * 0.5f);
    draw_text(g, label, fonts.chip, rgba(accent, alpha), pill, StringAlignmentCenter,
              StringAlignmentCenter);
}

// 1.8.0: marker for a world entity: dot at the point, icon badge above,
// label pill below. 1.44.0: optional thrower pill under the label.
void draw_world_marker(Graphics& g, const RenderFonts& fonts, float x, float y, WorldKind kind,
                       const Rgba& color, float alpha, const std::wstring& label,
                       const std::wstring& time_text, float time, bool animate,
                       WeaponClass cls = WeaponClass::None, bool danger = false,
                       const std::wstring& thrower_text = L"",
                       const Rgba& thrower_color = Rgba{255, 255, 255, 255}) {
    if (alpha <= 0.01f) return;
    const float pulse = animate ? 0.5f + 0.5f * std::sin(time * 5.0f) : 0.5f;
    SolidBrush halo(rgba(color, alpha * (0.16f + 0.10f * pulse)));
    g.FillEllipse(&halo, x - 7.0f, y - 7.0f, 14.0f, 14.0f);
    SolidBrush dot(rgba(color, alpha));
    g.FillEllipse(&dot, x - 3.0f, y - 3.0f, 6.0f, 6.0f);
    Pen ring(Color(alpha_byte(0.65f * alpha), 0, 0, 0), 1.4f);
    g.DrawEllipse(&ring, x - 3.0f, y - 3.0f, 6.0f, 6.0f);
    // 1.17.0: pulsing ring when a damaging grenade is close to you.
    if (danger) {
        const float wr = 9.0f + 4.0f * pulse;
        Pen warn(rgba(Rgba{255, 70, 60, 255}, alpha * (0.55f + 0.45f * pulse)), 1.8f);
        g.DrawEllipse(&warn, x - wr, y - wr, wr * 2.0f, wr * 2.0f);
    }

    const float badge = 24.0f;
    const EspRect br{x - badge * 0.5f, y - 14.0f - badge, badge, badge};
    Pen stem(rgba(color, alpha * 0.55f), 1.2f);
    g.DrawLine(&stem, x, y - 14.0f, x, y - 4.0f);
    draw_shadow(g, br, 8.0f, alpha * 0.8f);
    draw_glass(g, br, 8.0f, alpha, 208.0f);
    Pen bpen(rgba(color, alpha * 0.85f), 1.2f);
    stroke_round(g, bpen, EspRect{br.x + 0.6f, br.y + 0.6f, br.w - 1.2f, br.h - 1.2f}, 8.0f);
    draw_world_icon(g, kind, br.x + badge * 0.5f, br.y + badge * 0.5f, 6.2f, color, alpha, cls);

    std::wstring text = label;
    if (!time_text.empty()) {
        if (!text.empty()) text += L" ";
        text += time_text;
    }
    if (text.empty()) return;
    const SizeF ts = measure_text(g, text, fonts.chip);
    const float pw = ts.Width + 14.0f;
    const float ph = 17.0f;
    const EspRect pill{x - pw * 0.5f, y + 7.0f, pw, ph};
    SolidBrush pfill(Color(alpha_byte((206.0f / 255.0f) * alpha), 10, 12, 17));
    fill_round(g, pfill, pill, ph * 0.5f);
    Pen ppen(rgba(color, alpha * 0.70f), 1.0f);
    stroke_round(g, ppen, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f},
                 ph * 0.5f);
    draw_text(g, text, fonts.chip, rgba(color, alpha), pill, StringAlignmentCenter,
              StringAlignmentCenter);
    if (!thrower_text.empty()) {
        const SizeF ws = measure_text(g, thrower_text, fonts.chip);
        const float ww = ws.Width + 12.0f;
        const float wh = 15.0f;
        const EspRect wpill{x - ww * 0.5f, pill.y + pill.h + 3.0f, ww, wh};
        SolidBrush wfill(Color(alpha_byte((190.0f / 255.0f) * alpha), 10, 12, 17));
        fill_round(g, wfill, wpill, wh * 0.5f);
        Pen wpen(rgba(thrower_color, alpha * 0.70f), 1.0f);
        stroke_round(g, wpen,
                     EspRect{wpill.x + 0.5f, wpill.y + 0.5f, wpill.w - 1.0f, wpill.h - 1.0f},
                     wh * 0.5f);
        draw_text(g, thrower_text, fonts.chip, rgba(thrower_color, alpha), wpill,
                  StringAlignmentCenter, StringAlignmentCenter);
    }
}

// 1.16.0: soft ground circle for smoke and fire areas.
void draw_ground_circle(Graphics& g, const ViewMatrix& view, float W, float H, const Vec3& center,
                        float radius, const Rgba& color, float alpha) {
    if (alpha <= 0.01f || !(radius > 0.0f)) return;
    constexpr int kSeg = 24;
    PointF pts[kSeg];
    for (int i = 0; i < kSeg; ++i) {
        const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kSeg);
        Vec2 sp{};
        if (!view.world_to_screen(ground_circle_point(center, radius, a), W, H, sp)) return;
        pts[i] = PointF(sp.x, sp.y);
    }
    SolidBrush fill(rgba(color, alpha * 0.12f));
    g.FillPolygon(&fill, pts, kSeg);
    Pen pen(rgba(color, alpha), 1.6f);
    pen.SetLineJoin(LineJoinRound);
    g.DrawPolygon(&pen, pts, kSeg);
}

// 1.33.0: dotted arc, landing ring and effect radius for a grenade in the air.
void draw_nade_prediction(Graphics& g, const ViewMatrix& view, float W, float H,
                          const WorldEsp& w, const NadeLanding& land, const Rgba& color,
                          float alpha, const RenderFonts& fonts, float time, bool animate) {
    if (!land.valid || land.count < 2 || alpha <= 0.01f) return;
    PointF pts[kNadePathPoints];
    bool ok[kNadePathPoints]{};
    const int n = std::min(land.count, kNadePathPoints);
    for (int i = 0; i < n; ++i) {
        Vec2 sp{};
        ok[i] = view.world_to_screen(land.path[i], W, H, sp);
        pts[i] = PointF(sp.x, sp.y);
    }
    for (int i = 0; i + 1 < n; ++i) {
        if (!ok[i] || !ok[i + 1]) continue;
        const float fade = 1.0f - 0.55f * static_cast<float>(i) / static_cast<float>(n - 1);
        Pen seg(rgba(color, alpha * 0.55f * fade), 1.6f);
        seg.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        g.DrawLine(&seg, pts[i].X, pts[i].Y, pts[i + 1].X, pts[i + 1].Y);
    }
    for (int i = 0; i < n; ++i) {
        if (!ok[i]) continue;
        const float fade = 1.0f - 0.55f * static_cast<float>(i) / static_cast<float>(n - 1);
        const float r = 1.4f + 1.2f * fade;
        SolidBrush dot(rgba(color, alpha * 0.75f * fade));
        g.FillEllipse(&dot, pts[i].X - r, pts[i].Y - r, r * 2.0f, r * 2.0f);
    }
    const Vec3 ground{land.point.x, land.point.y, land.point.z + 2.0f};
    const float er = nade_effect_radius(w.kind);
    if (er > 0.0f) {
        draw_ground_circle(g, view, W, H, ground, er, color, alpha * 0.30f);
    }
    const float pulse = animate ? 0.5f + 0.5f * std::sin(time * 5.0f) : 0.5f;
    draw_ground_circle(g, view, W, H, ground, kNadeLandingRadius, color,
                       alpha * (0.65f + 0.25f * pulse));
    Vec2 lp{};
    if (view.world_to_screen(Vec3{land.point.x, land.point.y, land.point.z + 8.0f}, W, H, lp)) {
        const std::wstring text = nade_landing_text(land.time);
        const SizeF ts = measure_text(g, text, fonts.chip);
        const float pw = ts.Width + 14.0f;
        const float ph = 16.0f;
        const EspRect pill{lp.x - pw * 0.5f, lp.y - ph - 4.0f, pw, ph};
        SolidBrush pfill(Color(alpha_byte((200.0f / 255.0f) * alpha), 10, 12, 17));
        fill_round(g, pfill, pill, ph * 0.5f);
        Pen ppen(rgba(color, alpha * 0.75f), 1.0f);
        stroke_round(g, ppen, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f},
                     ph * 0.5f);
        draw_text(g, text, fonts.chip, rgba(color, alpha), pill, StringAlignmentCenter,
                  StringAlignmentCenter);
    }
}

void draw_corners(Graphics& g, const Pen& pen, float left, float top, float width, float height) {
    const float arm = std::clamp(std::min(width, height) * 0.26f, 7.0f, 22.0f);
    g.DrawLine(&pen, left, top, left + arm, top);
    g.DrawLine(&pen, left, top, left, top + arm);
    g.DrawLine(&pen, left + width - arm, top, left + width, top);
    g.DrawLine(&pen, left + width, top, left + width, top + arm);
    g.DrawLine(&pen, left, top + height, left + arm, top + height);
    g.DrawLine(&pen, left, top + height - arm, left, top + height);
    g.DrawLine(&pen, left + width - arm, top + height, left + width, top + height);
    g.DrawLine(&pen, left + width, top + height - arm, left + width, top + height);
}

// 1.21.0: name pill with a small team dot and the player name.
void draw_name_pill(Graphics& g, const RenderFonts& fonts, const char* name, const char* clan_tag,
                    bool is_bot, const Config& cfg, const Rgba& accent, const Rgba& text,
                    float alpha, float cx, float bottom_y) {
    if (!name || name[0] == '\0') return;
    const std::wstring wname = widen_ascii(name);
    // 1.41.0: clan tag prefix before the name. 1.42.0: BOT tag for bots.
    const std::wstring wtag = is_bot ? std::wstring(L"BOT") : player_table_clan_text(clan_tag);
    const SizeF ts = measure_text(g, wname, fonts.name);
    const SizeF tag_sz = wtag.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, wtag, fonts.name);
    const float dot = 4.0f;
    const float tag_w = wtag.empty() ? 0.0f : tag_sz.Width + 3.0f;
    const float pill_w = std::min(ts.Width + tag_w + 14.0f + dot + 6.0f, 250.0f);
    const EspRect pill{cx - pill_w * 0.5f, bottom_y - 20.0f, pill_w, 20.0f};
    draw_pill(g, pill, 6.0f, alpha, accent, 0.35f);
    SolidBrush db(rgba(accent, alpha));
    g.FillEllipse(&db, pill.x + 7.0f, pill.y + (pill.h - dot) * 0.5f, dot, dot);
    const float text_x = pill.x + 7.0f + dot + 6.0f;
    const float text_w = pill.w - (7.0f + dot + 6.0f) - 7.0f;
    float name_x = text_x;
    float name_w = text_w;
    if (!wtag.empty()) {
        const float tw = std::min(tag_w, std::max(0.0f, text_w - 24.0f));
        const Rgba tag_color = is_bot ? Rgba{150, 190, 230, 255} : muted_text(cfg);
        draw_text(g, wtag, fonts.name, rgba(tag_color, alpha),
                  EspRect{text_x, pill.y, tw, pill.h}, StringAlignmentNear,
                  StringAlignmentCenter, true, true);
        name_x = text_x + tw;
        name_w = std::max(0.0f, text_w - tw);
    }
    draw_text(g, wname, fonts.name, rgba(text, alpha), EspRect{name_x, pill.y, name_w, pill.h},
              StringAlignmentCenter, StringAlignmentCenter, true, true);
}

void draw_player_visual(Graphics& g, const Snapshot& snap, const Config& cfg, const PlayerAnim& a,
                        const RenderFonts& fonts, float W, float H, float time, bool animate) {
    const PlayerEsp& p = a.player;
    const BoxGeometry& b = a.box;
    const float dist = distance_3d(p.origin, snap.local_origin);
    // 1.20.0: fade far players down to 40% near the max distance.
    const float fade = cfg.distance_fade ? distance_fade_alpha(dist, cfg.max_distance) : 1.0f;
    // 1.21.0: fade a player's ESP near the crosshair.
    const float cross_fade =
        cfg.crosshair_fade
            ? crosshair_fade_alpha(std::hypot(b.left + b.width * 0.5f - W * 0.5f,
                                              b.top + b.height * 0.5f - H * 0.5f))
            : 1.0f;
    const float alpha = a.alpha * fade * cross_fade;
    if (alpha <= 0.01f) return;

    const float left = b.left;
    const float top = b.top;
    const float width = b.width;
    const float height = b.height;
    const float cx = left + width * 0.5f;

    const Rgba base = p.teammate ? cfg.team_color : cfg.enemy_color;
    const Rgba accent = blend_color(base, cfg.visible_color, a.spotted_mix);
    const Rgba text = cfg.text_color;
    const Rgba muted = muted_text(cfg);

    // 1.21.0: very far players draw as a small dot and the name only.
    if (cfg.far_dot && height < kFarDotHeight) {
        const float cy = top + height * 0.5f;
        SolidBrush halo(rgba(accent, alpha * 0.22f));
        g.FillEllipse(&halo, cx - 8.0f, cy - 8.0f, 16.0f, 16.0f);
        SolidBrush dot(rgba(accent, alpha));
        g.FillEllipse(&dot, cx - 4.0f, cy - 4.0f, 8.0f, 8.0f);
        Pen ring(Color(alpha_byte(0.72f * alpha), 0, 0, 0), 1.2f);
        g.DrawEllipse(&ring, cx - 4.0f, cy - 4.0f, 8.0f, 8.0f);
        if (cfg.name) {
            draw_name_pill(g, fonts, p.name, p.clan_tag, p.is_bot, cfg, accent, text, alpha, cx,
                           cy - 10.0f);
        }
        return;
    }

    // 1.10.0: short line from the player's eyes showing where they look.
    if (cfg.look_lines && p.has_angles) {
        const Vec3 dir = look_dir(p.pitch, p.yaw);
        const Vec3 start = p.head;
        const Vec3 end{start.x + dir.x * kLookLineLen, start.y + dir.y * kLookLineLen,
                       start.z + dir.z * kLookLineLen};
        Vec2 s{};
        Vec2 e{};
        if (snap.view.world_to_screen(start, W, H, s) && snap.view.world_to_screen(end, W, H, e)) {
            const float lx = e.x - s.x;
            const float ly = e.y - s.y;
            const float len = std::sqrt(lx * lx + ly * ly);
            if (len > 4.0f) {
                const Rgba lc = p.aiming_at_you ? Rgba{255, 90, 90, 255} : accent;
                const float la = alpha * (p.aiming_at_you ? 0.95f : 0.72f);
                Pen outline(Color(alpha_byte(0.55f * la), 0, 0, 0), 3.4f);
                outline.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                g.DrawLine(&outline, s.x, s.y, e.x, e.y);
                Pen line(rgba(lc, la), p.aiming_at_you ? 1.9f : 1.5f);
                line.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                g.DrawLine(&line, s.x, s.y, e.x, e.y);
                const float ux = lx / len;
                const float uy = ly / len;
                const float ah = 7.0f;
                const float aw = 3.6f;
                PointF tri[3] = {PointF(e.x + ux * ah, e.y + uy * ah),
                                 PointF(e.x - uy * aw, e.y + ux * aw),
                                 PointF(e.x + uy * aw, e.y - ux * aw)};
                SolidBrush head(rgba(lc, la));
                g.FillPolygon(&head, tri, 3);
            }
        }
    }

    // 1.26.0: short arrow along the direction a moving player runs.
    if (cfg.velocity_vectors) {
        const float vlen = velocity_len(a.speed);
        const float vdx = a.speed_tracker.dir_x;
        const float vdy = a.speed_tracker.dir_y;
        if (vlen > 0.0f && (vdx != 0.0f || vdy != 0.0f)) {
            const Vec3 start{p.origin.x, p.origin.y, p.origin.z + 36.0f};
            const Vec3 end{start.x + vdx * vlen, start.y + vdy * vlen, start.z};
            Vec2 s{};
            Vec2 e{};
            if (snap.view.world_to_screen(start, W, H, s) &&
                snap.view.world_to_screen(end, W, H, e)) {
                const float lx = e.x - s.x;
                const float ly = e.y - s.y;
                const float len = std::sqrt(lx * lx + ly * ly);
                if (len > 3.0f) {
                    const Rgba vc{111, 211, 255, 255};
                    const float va = alpha * 0.92f;
                    Pen outline(Color(alpha_byte(0.55f * va), 0, 0, 0), 3.4f);
                    outline.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                    g.DrawLine(&outline, s.x, s.y, e.x, e.y);
                    Pen line(rgba(vc, va), 1.8f);
                    line.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                    g.DrawLine(&line, s.x, s.y, e.x, e.y);
                    const float ux = lx / len;
                    const float uy = ly / len;
                    const float ah = 7.0f;
                    const float aw = 3.6f;
                    PointF tri[3] = {PointF(e.x + ux * ah, e.y + uy * ah),
                                     PointF(e.x - uy * aw, e.y + ux * aw),
                                     PointF(e.x + uy * aw, e.y - ux * aw)};
                    SolidBrush head(rgba(vc, va));
                    g.FillPolygon(&head, tri, 3);
                }
            }
        }
    }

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

    // 1.14.0: footstep sound ring at the feet. Grows and fades over 0.7s.
    if (cfg.sound_esp && a.sound_pulse > 0.01f) {
        const float sp = clamp01(a.sound_pulse);
        const float grow = 1.0f - sp;
        const float base_r = std::clamp(height * 0.24f, 10.0f, 46.0f);
        const float rx = base_r * (0.55f + 1.25f * grow);
        const float ry = rx * 0.38f;
        const Rgba sc = sound_color(a.sound_kind);
        Pen outer(rgba(sc, alpha * sp * 0.85f), 2.0f);
        g.DrawEllipse(&outer, b.feet_x - rx, b.feet_y - ry, rx * 2.0f, ry * 2.0f);
        const float rx2 = rx * 0.62f;
        const float ry2 = ry * 0.62f;
        Pen inner(rgba(sc, alpha * sp * 0.45f), 1.4f);
        g.DrawEllipse(&inner, b.feet_x - rx2, b.feet_y - ry2, rx2 * 2.0f, ry2 * 2.0f);
    }

    if (height > 2.0f) {
        LinearGradientBrush fill(PointF(left, top), PointF(left, top + height),
                                 Color(0, accent.r, accent.g, accent.b),
                                 Color(alpha_byte((28.0f / 255.0f) * alpha), accent.r, accent.g, accent.b));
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

    // 1.26.0: bright dot on the center of the head.
    if (cfg.head_dot) {
        Vec2 hs{};
        if (snap.view.world_to_screen(head_point(p), W, H, hs)) {
            const float hr = 3.6f;
            SolidBrush hk(Color(alpha_byte(0.75f * alpha), 0, 0, 0));
            g.FillEllipse(&hk, hs.x - hr - 1.2f, hs.y - hr - 1.2f, (hr + 1.2f) * 2.0f,
                          (hr + 1.2f) * 2.0f);
            SolidBrush hf(rgba(lighten(accent, 0.35f), alpha));
            g.FillEllipse(&hf, hs.x - hr, hs.y - hr, hr * 2.0f, hr * 2.0f);
            Pen hp(rgba(accent, alpha * 0.95f), 1.3f);
            g.DrawEllipse(&hp, hs.x - hr, hs.y - hr, hr * 2.0f, hr * 2.0f);
        }
    }

    const Color accent_c = rgba(accent, alpha);
    if (cfg.corner_box) {
        if (a.spotted_mix > 0.02f) {
            Pen glow(Color(alpha_byte((72.0f / 255.0f) * alpha * a.spotted_mix), accent.r, accent.g, accent.b),
                     6.0f);
            glow.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            draw_corners(g, glow, left, top, width, height);
        }
        Pen key(Color(alpha_byte((118.0f / 255.0f) * alpha), 0, 0, 0), 4.2f);
        key.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        Pen pen(accent_c, 2.0f);
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        draw_corners(g, key, left, top, width, height);
        draw_corners(g, pen, left, top, width, height);
    } else if (cfg.box) {
        if (a.spotted_mix > 0.02f) {
            Pen glow(Color(alpha_byte((72.0f / 255.0f) * alpha * a.spotted_mix), accent.r, accent.g, accent.b),
                     6.0f);
            stroke_round(g, glow, EspRect{left, top, width, height}, 4.0f);
        }
        Pen key(Color(alpha_byte((118.0f / 255.0f) * alpha), 0, 0, 0), 4.2f);
        Pen pen(accent_c, 2.0f);
        stroke_round(g, key, EspRect{left, top, width, height}, 4.0f);
        stroke_round(g, pen, EspRect{left, top, width, height}, 4.0f);
    }

    if (cfg.health_bar) {
        const EspRect track{left - 9.0f, top, 5.0f, height};
        const bool low = p.health <= 30;
        draw_bar(g, track, a.health_frac, a.health_trail, health_color(p.health), alpha, time, animate, low);
        if (height >= 46.0f) {
            const std::wstring hp = std::to_wstring(p.health);
            const SizeF hs = measure_text(g, hp, fonts.mono);
            const float bw = std::max(26.0f, hs.Width + 12.0f);
            const float bh = 16.0f;
            const EspRect badge{track.x - 6.0f - bw, top - 1.0f, bw, bh};
            draw_pill(g, badge, 5.0f, alpha, health_color(p.health), 0.45f);
            draw_text(g, hp, fonts.mono, rgba(health_color(p.health), alpha), badge,
                      StringAlignmentCenter, StringAlignmentCenter);
        }
    }

    if (cfg.armor_bar) {
        const EspRect track{left + width + 5.0f, top, 4.0f, height};
        draw_bar(g, track, a.armor_frac, a.armor_frac, Rgba{169, 199, 232, 255}, alpha, time, animate, false);
        const float ix = track.x + 2.0f;
        if (p.has_helmet) {
            draw_helmet_icon(g, ix, top + 6.0f, 4.0f, Rgba{169, 199, 232, 255}, alpha);
            draw_shield_icon(g, ix, top + 18.0f, 4.2f, Rgba{169, 199, 232, 255}, alpha);
        } else {
            draw_shield_icon(g, ix, top + 6.0f, 4.2f, Rgba{169, 199, 232, 255}, alpha);
        }
    }

    const int max_clip = weapon_max_clip(p.weapon_id);
    const bool ammo_on = cfg.ammo_bar && p.clip >= 0 && max_clip > 0;
    if (ammo_on) {
        const EspRect track{left, top + height + 3.0f, width, 4.0f};
        draw_ammo_bar(g, track, ammo_frac(p.clip, max_clip), ammo_color(p.clip, max_clip), alpha);
    }

    if (cfg.name) {
        draw_name_pill(g, fonts, p.name, p.clan_tag, p.is_bot, cfg, accent, text, alpha, cx,
                       top - 8.0f);
    }

    // 1.22.0: floating damage number when this enemy lost health.
    if (cfg.damage_numbers && a.damage_show && a.damage_amount > 0) {
        const float da = damage_popup_alpha(a.damage_age);
        if (da > 0.01f) {
            const float rise = damage_popup_rise(a.damage_age);
            const float py = top - (cfg.name ? 36.0f : 18.0f) - rise;
            const std::wstring dl = damage_popup_label(a.damage_amount);
            const SizeF ds = measure_text(g, dl, fonts.name);
            const EspRect dr{cx - ds.Width * 0.5f - 4.0f, py - 9.0f, ds.Width + 8.0f, 18.0f};
            draw_text(g, dl, fonts.name, rgba(damage_popup_color(a.damage_amount), alpha * da), dr,
                      StringAlignmentCenter, StringAlignmentCenter);
        }
    }

    float info_bottom = top + height + (ammo_on ? 5.0f : 0.0f);
    const std::vector<InfoSegment> segs = info_segments(p, cfg, units_to_meters(dist));
    if (!segs.empty()) {
        const float pad_x = 9.0f;
        const float sep = 13.0f;
        const float info_h = 20.0f;
        const float icon_w = 14.0f;
        const float icon_gap = 4.0f;
        std::vector<SizeF> sizes;
        sizes.reserve(segs.size());
        float content_w = 0.0f;
        for (const auto& s : segs) {
            const SizeF sz = measure_text(g, s.text, fonts.small_font);
            sizes.push_back(sz);
            content_w += sz.Width;
            if (s.icon != WeaponClass::None) content_w += icon_w + icon_gap;
        }
        content_w += sep * static_cast<float>(segs.size() - 1);
        const float pill_w = content_w + pad_x * 2.0f;
        const EspRect pill{cx - pill_w * 0.5f, top + height + 7.0f, pill_w, info_h};
        draw_pill(g, pill, 6.0f, alpha, accent, 0.30f);
        float x = pill.x + pad_x;
        for (std::size_t i = 0; i < segs.size(); ++i) {
            if (i > 0) {
                SolidBrush div(Color(alpha_byte((64.0f / 255.0f) * alpha), 255, 255, 255));
                g.FillRectangle(&div, x + sep * 0.5f - 0.5f, pill.y + 6.0f, 1.0f, pill.h - 12.0f);
                x += sep;
            }
            Rgba c = text;
            if (segs[i].role == InfoRole::Accent) c = lighten(accent, 0.18f);
            else if (segs[i].role == InfoRole::Muted) c = muted;
            if (segs[i].icon != WeaponClass::None) {
                draw_weapon_icon(g, segs[i].icon, x + icon_w * 0.5f, pill.y + pill.h * 0.5f, 5.8f,
                                 c, alpha);
                x += icon_w + icon_gap;
            }
            draw_text(g, segs[i].text, fonts.small_font, rgba(c, alpha),
                      EspRect{x, pill.y, sizes[i].Width + 2.0f, pill.h},
                      StringAlignmentNear, StringAlignmentCenter);
            x += sizes[i].Width;
        }
        info_bottom = pill.y + pill.h;
    }

    float chips_bottom = info_bottom;
    if (cfg.status_flags) {
        ChipDef chips[kMaxChips];
        const int n = player_chips(p, true, chips, cfg.aim_warning, cfg.callout);
        struct ChipLayout {
            const ChipDef* def;
            float w;
            float alpha;
            float slide;
        };
        std::vector<ChipLayout> vis;
        const float chip_h = 18.0f;
        const float chip_pad = 7.0f;
        const float icon_r = 4.6f;
        const float icon_gap = 5.0f;
        const float chip_gap = 5.0f;
        for (int i = 0; i < n; ++i) {
            const int slot = chips[i].slot;
            const float ca = a.chip_alpha[slot];
            if (ca <= 0.01f) continue;
            const SizeF ts = measure_text(g, chips[i].label, fonts.chip);
            const float w = chip_pad * 2.0f + icon_r * 2.0f + icon_gap + ts.Width;
            vis.push_back(ChipLayout{&chips[i], w, ca, a.chip_slide[slot]});
        }
        if (!vis.empty()) {
            float total = 0.0f;
            for (const auto& c : vis) total += c.w;
            total += chip_gap * static_cast<float>(vis.size() - 1);
            float x = cx - total * 0.5f;
            const float base_y = info_bottom + 5.0f;
            chips_bottom = base_y + chip_h;
            for (const auto& c : vis) {
                const float slide = (1.0f - c.slide) * 4.0f;
                const EspRect pill{x, base_y + slide, c.w, chip_h};
                const Rgba cc = c.def->color;
                const float ca = c.alpha * alpha;
                SolidBrush glow(Color(alpha_byte((38.0f / 255.0f) * ca), cc.r, cc.g, cc.b));
                fill_round(g, glow, EspRect{pill.x - 1.5f, pill.y - 1.5f, pill.w + 3.0f, pill.h + 3.0f},
                           chip_h * 0.5f + 1.5f);
                LinearGradientBrush fill(PointF(pill.x, pill.y), PointF(pill.x, pill.y + pill.h),
                                         Color(alpha_byte((214.0f / 255.0f) * ca), 18, 22, 32),
                                         Color(alpha_byte((190.0f / 255.0f) * ca), 8, 10, 16));
                fill_round(g, fill, pill, chip_h * 0.5f);
                Pen pen(rgba(cc, ca * 0.80f), 1.0f);
                stroke_round(g, pen, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f},
                             chip_h * 0.5f);
                draw_chip_icon(g, c.def->icon, pill.x + chip_pad + icon_r, pill.y + chip_h * 0.5f, icon_r, cc, ca);
                // 1.22.0: defuse progress ring around the DEFUSING chip icon.
                // 1.28.0: plant progress ring around the PLANTING chip icon.
                float ring_progress = -1.0f;
                if (c.def->slot == 2) {
                    ring_progress = defuse_ring_progress(snap.bomb, snap.curtime);
                } else if (c.def->slot == 4 && a.player.plant_remaining > 0.05f) {
                    ring_progress = plant_ring_progress(a.player.plant_remaining);
                }
                if (ring_progress >= 0.0f) {
                    const float ix = pill.x + chip_pad + icon_r;
                    const float iy = pill.y + chip_h * 0.5f;
                    const float rr = icon_r + 2.2f;
                    Pen track(rgba(cc, ca * 0.25f), 1.4f);
                    g.DrawEllipse(&track, ix - rr, iy - rr, rr * 2.0f, rr * 2.0f);
                    if (ring_progress > 0.005f) {
                        Pen arc(rgba(cc, ca * 0.95f), 1.8f);
                        arc.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                        g.DrawArc(&arc, ix - rr, iy - rr, rr * 2.0f, rr * 2.0f, -90.0f,
                                  360.0f * ring_progress);
                    }
                }
                draw_text(g, c.def->label, fonts.chip, rgba(cc, ca),
                          EspRect{pill.x + chip_pad + icon_r * 2.0f + icon_gap, pill.y, c.w, chip_h},
                          StringAlignmentNear, StringAlignmentCenter);
                x += c.w + chip_gap;
            }
        }
    }

    // 1.30.0: equipment icon row under the box.
    if (cfg.equipment) {
        EquipKind eq[7];
        const int ne = equipment_list(p.utility, eq);
        if (ne > 0) {
            const float badge = 18.0f;
            const float gap = 4.0f;
            const float total = badge * static_cast<float>(ne) + gap * static_cast<float>(ne - 1);
            float ex = cx - total * 0.5f;
            const float ey = chips_bottom + 5.0f;
            for (int i = 0; i < ne; ++i) {
                const Rgba ec = equipment_color(eq[i]);
                const EspRect br{ex, ey, badge, badge};
                draw_pill(g, br, 5.0f, alpha, ec, 0.45f);
                draw_world_icon(g, equip_world_kind(eq[i]), ex + badge * 0.5f,
                                ey + badge * 0.5f, 5.2f, ec, alpha);
                ex += badge + gap;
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

// 1.28.0: top-center round card. Shows the round number, team score,
// alive players and the round timer (or freeze / warmup state).
void draw_round_hud(Graphics& g, const Snapshot& snap, const RenderFonts& fonts, float W,
                    float alpha, float time, bool animate) {
    if (alpha <= 0.01f || !snap.match.valid) return;
    const MatchInfo& m = snap.match;
    const float card_w = 340.0f;
    const float card_h = 44.0f;
    const float x = W * 0.5f - card_w * 0.5f;
    const float y = 54.0f;
    const EspRect card{x, y, card_w, card_h};
    const Rgba muted{170, 180, 196, 255};
    const Rgba t_col{255, 170, 90, 255};
    const Rgba ct_col{111, 211, 255, 255};

    draw_shadow(g, card, 12.0f, alpha * 0.9f);
    draw_glass(g, card, 12.0f, alpha, 200.0f);
    Pen border(rgba(Rgba{255, 255, 255, 255}, alpha * 0.14f), 1.0f);
    stroke_round(g, border, EspRect{x + 0.5f, y + 0.5f, card_w - 1.0f, card_h - 1.0f}, 12.0f);
    Pen sep(rgba(Rgba{255, 255, 255, 255}, alpha * 0.10f), 1.0f);
    g.DrawLine(&sep, x + 124.0f, y + 10.0f, x + 124.0f, y + card_h - 10.0f);
    g.DrawLine(&sep, x + 236.0f, y + 10.0f, x + 236.0f, y + card_h - 10.0f);

    draw_text(g, match_round_text(m), fonts.chip, rgba(muted, alpha),
              EspRect{x + 14.0f, y + 5.0f, 104.0f, 14.0f}, StringAlignmentNear, StringAlignmentCenter);
    if (m.have_scores) {
        // 1.43.0: bigger score line.
        const std::wstring ts = L"T " + std::to_wstring(m.score_t);
        const std::wstring cs = std::to_wstring(m.score_ct) + L" CT";
        const SizeF tsz = measure_text(g, ts, fonts.header);
        const SizeF csz = measure_text(g, cs, fonts.header);
        const float gap = 10.0f;
        const float total = tsz.Width + gap + csz.Width;
        const float sx = x + 14.0f + std::max(0.0f, (104.0f - total) * 0.5f);
        draw_text(g, ts, fonts.header, rgba(t_col, alpha),
                  EspRect{sx, y + 18.0f, tsz.Width + 2.0f, 20.0f}, StringAlignmentNear,
                  StringAlignmentCenter);
        draw_text(g, L"-", fonts.header, rgba(muted, alpha),
                  EspRect{sx + tsz.Width, y + 18.0f, gap, 20.0f}, StringAlignmentCenter,
                  StringAlignmentCenter);
        draw_text(g, cs, fonts.header, rgba(ct_col, alpha),
                  EspRect{sx + tsz.Width + gap, y + 18.0f, csz.Width + 2.0f, 20.0f},
                  StringAlignmentNear, StringAlignmentCenter);
    } else {
        draw_text(g, L"SCORE --", fonts.small_font, rgba(muted, alpha * 0.8f),
                  EspRect{x + 14.0f, y + 18.0f, 104.0f, 20.0f}, StringAlignmentNear,
                  StringAlignmentCenter);
    }

    const std::wstring tt = match_time_text(m, snap.curtime);
    const bool clock = match_time_is_clock(m);
    const Rgba tc = match_time_color(m, snap.curtime);
    float ta = alpha;
    if (match_urgent(m, snap.curtime) && animate) {
        const float pulse = 0.5f + 0.5f * std::sin(time * 9.0f);
        ta *= 0.72f + 0.28f * pulse;
    }
    draw_text(g, tt, clock ? fonts.bomb_time : fonts.bomb_label, rgba(tc, ta),
              EspRect{x + 128.0f, y + 4.0f, 104.0f, card_h - 8.0f}, StringAlignmentCenter,
              StringAlignmentCenter);

    int alive_t = 0;
    int alive_ct = 0;
    match_alive_counts(snap, alive_t, alive_ct);
    const float dot_x = x + 246.0f;
    const float row1 = y + 6.0f;
    const float row2 = y + 23.0f;
    SolidBrush tdot(rgba(t_col, alpha));
    g.FillEllipse(&tdot, dot_x, row1 + 5.0f, 5.0f, 5.0f);
    draw_text(g, L"T " + std::to_wstring(alive_t), fonts.small_font, rgba(t_col, alpha),
              EspRect{dot_x + 9.0f, row1, 76.0f, 15.0f}, StringAlignmentNear,
              StringAlignmentCenter);
    SolidBrush ctdot(rgba(ct_col, alpha));
    g.FillEllipse(&ctdot, dot_x, row2 + 5.0f, 5.0f, 5.0f);
    draw_text(g, L"CT " + std::to_wstring(alive_ct), fonts.small_font, rgba(ct_col, alpha),
              EspRect{dot_x + 9.0f, row2, 76.0f, 15.0f}, StringAlignmentNear,
              StringAlignmentCenter);
}

// 1.37.0: small pill under the round HUD for overtime and match point.
// 1.38.0: also timeout, pause and match over.
void draw_match_status_pill(Graphics& g, const Snapshot& snap, const RenderFonts& fonts, float W,
                            float alpha, float time, bool animate) {
    if (alpha <= 0.01f) return;
    MatchStatusPart parts[4];
    const int n = match_status_parts(snap.match, parts);
    if (n <= 0) return;
    const std::wstring sep = L"\u00B7";
    const float pad_x = 10.0f;
    const float h = 22.0f;
    const float r = h * 0.5f;
    const float gap = 6.0f;
    const SizeF sep_sz = measure_text(g, sep, fonts.chip);
    SizeF sizes[4];
    float total = 0.0f;
    for (int i = 0; i < n; ++i) {
        sizes[i] = measure_text(g, parts[i].text, fonts.chip);
        total += sizes[i].Width;
        if (i > 0) total += gap * 2.0f + sep_sz.Width;
    }
    const float w = pad_x + total + pad_x;
    const float x = W * 0.5f - w * 0.5f;
    const float y = 104.0f;
    const EspRect pill{x, y, w, h};
    const Rgba muted{170, 180, 196, 255};
    const Rgba accent = parts[n - 1].color;
    bool any_pulse = false;
    for (int i = 0; i < n; ++i) any_pulse = any_pulse || parts[i].pulse;
    const float pulse = (any_pulse && animate) ? 0.5f + 0.5f * std::sin(time * 6.0f) : 0.5f;
    draw_shadow(g, pill, r, alpha * 0.85f);
    draw_glass(g, pill, r, alpha, 190.0f);
    Pen border(rgba(accent, alpha * (any_pulse ? 0.55f + 0.35f * pulse : 0.45f)), 1.0f);
    stroke_round(g, border, EspRect{x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f}, r);
    float cx = x + pad_x;
    for (int i = 0; i < n; ++i) {
        if (i > 0) {
            cx += gap;
            draw_text(g, sep, fonts.chip, rgba(muted, alpha),
                      EspRect{cx, y, sep_sz.Width + 2.0f, h}, StringAlignmentNear,
                      StringAlignmentCenter, false);
            cx += sep_sz.Width + gap;
        }
        const float pa = alpha * (parts[i].pulse ? 0.78f + 0.22f * pulse : 1.0f);
        draw_text(g, parts[i].text, fonts.chip, rgba(parts[i].color, pa),
                  EspRect{cx, y, sizes[i].Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += sizes[i].Width;
    }
}

// 1.34.0: thin strip under the round HUD with the last rounds: T orange, CT
// blue, draw or unknown gray. The newest round has a brighter pill.
void draw_round_history(Graphics& g, const Snapshot& snap, const RenderFonts& fonts, float W,
                        float top, float alpha) {
    if (alpha <= 0.01f) return;
    const std::vector<RoundHistoryItem> items = round_history_items(snap.match);
    if (items.empty()) return;
    const float pad_x = 10.0f;
    const float pill_w = 22.0f;
    const float pill_h = 14.0f;
    const float gap = 3.0f;
    const float strip_h = 24.0f;
    const std::wstring label = L"ROUNDS";
    const SizeF label_sz = measure_text(g, label, fonts.chip);
    // 1.39.0: half scores after the round pills.
    const std::wstring halves = round_half_score_text(snap.match);
    const SizeF halves_sz =
        halves.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, halves, fonts.chip);
    const int n = static_cast<int>(items.size());
    const float pills_w = static_cast<float>(n) * pill_w + static_cast<float>(n - 1) * gap;
    const float halves_w = halves.empty() ? 0.0f : 8.0f + halves_sz.Width;
    const float strip_w = pad_x + label_sz.Width + 8.0f + pills_w + halves_w + pad_x;
    const float x = W * 0.5f - strip_w * 0.5f;
    const float y = top;
    const EspRect strip{x, y, strip_w, strip_h};
    const Rgba muted{170, 180, 196, 255};

    draw_shadow(g, strip, 10.0f, alpha * 0.85f);
    draw_glass(g, strip, 10.0f, alpha, 190.0f);
    Pen border(Color(alpha_byte((56.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{x + 0.5f, y + 0.5f, strip_w - 1.0f, strip_h - 1.0f}, 10.0f);
    draw_text(g, label, fonts.chip, rgba(muted, alpha),
              EspRect{x + pad_x, y, label_sz.Width + 2.0f, strip_h}, StringAlignmentNear,
              StringAlignmentCenter, false);

    float px = x + pad_x + label_sz.Width + 8.0f;
    const float py = y + (strip_h - pill_h) * 0.5f;
    for (int i = 0; i < n; ++i) {
        const bool latest = i == n - 1;
        const Rgba c = round_history_color(items[i].winner);
        const EspRect pill{px, py, pill_w, pill_h};
        SolidBrush fill(rgba(c, alpha * (latest ? 0.30f : 0.14f)));
        fill_round(g, fill, pill, 4.0f);
        Pen pen(rgba(c, alpha * (latest ? 0.95f : 0.45f)), latest ? 1.4f : 1.0f);
        stroke_round(g, pen, EspRect{px + 0.5f, py + 0.5f, pill_w - 1.0f, pill_h - 1.0f}, 4.0f);
        draw_text(g, round_history_letter(items[i].winner), fonts.chip,
                  rgba(c, alpha * (latest ? 1.0f : 0.85f)),
                  EspRect{px, py, pill_w, pill_h}, StringAlignmentCenter, StringAlignmentCenter,
                  false);
        px += pill_w + gap;
    }
    if (!halves.empty()) {
        draw_text(g, halves, fonts.chip, rgba(muted, alpha),
                  EspRect{px - gap + 8.0f, y, halves_sz.Width + 2.0f, strip_h},
                  StringAlignmentNear, StringAlignmentCenter, false);
    }
}

// 1.34.0: big banner at the top middle when the round ends: winner, reason
// and round number. Fades in fast and fades out when the next round starts.
void draw_round_end_banner(Graphics& g, const Snapshot& snap, const Config& cfg,
                           const EspAnimator& anim, const RenderFonts& fonts, float W, float H,
                           float alpha, float time, bool animate) {
    if (alpha <= 0.01f) return;
    // 1.40.0: the match summary card replaces the round end banner at match over.
    if (cfg.match_summary && match_over_visible(snap.match)) return;
    const MatchInfo& m = snap.match;
    const int winner = round_end_winner(m);
    if (winner == 0) return;
    const Rgba accent = winner == 2 ? Rgba{255, 170, 90, 255}
                                    : (winner == 3 ? Rgba{111, 211, 255, 255}
                                                   : Rgba{200, 206, 216, 255});
    const Rgba muted{170, 180, 196, 255};
    const bool show_dmg = cfg.round_damage && snap.has_local && snap.local_round_damage >= 0.0f;
    const bool show_score = round_end_score_visible(m);
    const bool show_mvp =
        anim.mvp_valid && anim.mvp_round == m.round_number && anim.mvp_name[0] != '\0';
    const float card_w = 360.0f;
    const float card_h = 100.0f + (show_score ? 20.0f : 0.0f) + (show_dmg ? 18.0f : 0.0f) +
                          (show_mvp ? 18.0f : 0.0f) + 8.0f;
    const float x = W * 0.5f - card_w * 0.5f;
    const float y = H * 0.30f - card_h * 0.5f;
    const float pulse = animate ? 0.5f + 0.5f * std::sin(time * 4.0f) : 0.5f;
    const EspRect card{x, y, card_w, card_h};

    draw_shadow(g, card, 16.0f, alpha * 0.9f);
    SolidBrush glow(rgba(accent, alpha * (0.08f + 0.05f * pulse)));
    fill_round(g, glow, EspRect{x - 4.0f, y - 4.0f, card_w + 8.0f, card_h + 8.0f}, 20.0f);
    draw_glass(g, card, 16.0f, alpha, 205.0f);
    Pen border(rgba(accent, alpha * (0.55f + 0.35f * pulse)), 1.4f);
    stroke_round(g, border, EspRect{x + 0.7f, y + 0.7f, card_w - 1.4f, card_h - 1.4f}, 16.0f);
    // 1.43.0: accent bar at the top of the card.
    SolidBrush bar(rgba(accent, alpha * 0.95f));
    fill_round(g, bar, EspRect{x + card_w * 0.5f - 24.0f, y + 10.0f, 48.0f, 3.0f}, 1.5f);

    if (m.round_number > 0) {
        const std::wstring round = L"ROUND " + std::to_wstring(m.round_number);
        draw_text(g, round, fonts.chip, rgba(muted, alpha),
                  EspRect{x + 12.0f, y + 18.0f, card_w - 24.0f, 14.0f}, StringAlignmentCenter,
                  StringAlignmentCenter, false);
    }
    draw_text(g, round_end_title(winner), fonts.banner, rgba(accent, alpha),
              EspRect{x + 12.0f, y + 32.0f, card_w - 24.0f, 38.0f}, StringAlignmentCenter,
              StringAlignmentCenter);
    draw_text(g, round_end_reason_text(round_end_reason_code(m)), fonts.small_font,
              rgba(Rgba{245, 247, 250, 255}, alpha),
              EspRect{x + 12.0f, y + 72.0f, card_w - 24.0f, 18.0f}, StringAlignmentCenter,
              StringAlignmentCenter);
    // 1.43.0: divider under the reason.
    Pen sep(rgba(Rgba{255, 255, 255, 255}, alpha * 0.10f), 1.0f);
    g.DrawLine(&sep, x + 24.0f, y + 94.0f, x + card_w - 24.0f, y + 94.0f);
    float line_y = y + 100.0f;
    if (show_score) {
        // 1.36.0: match score under the reason.
        const std::wstring t_label = L"T";
        const std::wstring mid = std::to_wstring(std::max(0, m.score_t)) + L" - " +
                                 std::to_wstring(std::max(0, m.score_ct));
        const std::wstring ct_label = L"CT";
        const SizeF t_sz = measure_text(g, t_label, fonts.header);
        const SizeF mid_sz = measure_text(g, mid, fonts.header);
        const SizeF ct_sz = measure_text(g, ct_label, fonts.header);
        const float seg_gap = 6.0f;
        float sx =
            x + (card_w - (t_sz.Width + seg_gap + mid_sz.Width + seg_gap + ct_sz.Width)) * 0.5f;
        draw_text(g, t_label, fonts.header, rgba(Rgba{255, 180, 90, 255}, alpha),
                  EspRect{sx, line_y, t_sz.Width + 2.0f, 20.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        sx += t_sz.Width + seg_gap;
        draw_text(g, mid, fonts.header, rgba(Rgba{245, 247, 250, 255}, alpha),
                  EspRect{sx, line_y, mid_sz.Width + 2.0f, 20.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        sx += mid_sz.Width + seg_gap;
        draw_text(g, ct_label, fonts.header, rgba(Rgba{111, 211, 255, 255}, alpha),
                  EspRect{sx, line_y, ct_sz.Width + 2.0f, 20.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        line_y += 20.0f;
    }
    if (show_dmg) {
        // 1.35.0: your damage and kills for the round that just ended.
        draw_text(g, round_damage_banner_text(snap.local_round_damage, snap.local_round_kills,
                                              snap.local_round_hs),
                  fonts.small_font, rgba(Rgba{255, 205, 74, 255}, alpha),
                  EspRect{x + 12.0f, line_y, card_w - 24.0f, 18.0f}, StringAlignmentCenter,
                  StringAlignmentCenter);
        line_y += 18.0f;
    }
    if (show_mvp) {
        // 1.37.0: round MVP name and reason. 1.43.0: star icon before MVP.
        const float mvp_y = line_y;
        const std::wstring mvp_label = L"MVP";
        const std::wstring mvp_name = widen_ascii(anim.mvp_name);
        const std::wstring mvp_reason = mvp_reason_text(anim.mvp_reason);
        const std::wstring dot = L"\u00B7";
        const SizeF l_sz = measure_text(g, mvp_label, fonts.small_font);
        const SizeF n_sz = measure_text(g, mvp_name, fonts.small_font);
        const SizeF r_sz = mvp_reason.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, mvp_reason, fonts.small_font);
        const SizeF d_sz = mvp_reason.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, dot, fonts.small_font);
        const float gap = 5.0f;
        const float star = 12.0f;
        const float total = star + gap + l_sz.Width + gap + n_sz.Width +
                            (mvp_reason.empty() ? 0.0f : gap + d_sz.Width + gap + r_sz.Width);
        float sx = x + (card_w - total) * 0.5f;
        draw_chip_icon(g, 23, sx + star * 0.5f, mvp_y + 9.0f, 5.0f, Rgba{255, 205, 74, 255}, alpha);
        sx += star + gap;
        draw_text(g, mvp_label, fonts.small_font, rgba(Rgba{255, 205, 74, 255}, alpha),
                  EspRect{sx, mvp_y, l_sz.Width + 2.0f, 18.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        sx += l_sz.Width + gap;
        draw_text(g, mvp_name, fonts.small_font, rgba(Rgba{245, 247, 250, 255}, alpha),
                  EspRect{sx, mvp_y, n_sz.Width + 2.0f, 18.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        sx += n_sz.Width;
        if (!mvp_reason.empty()) {
            sx += gap;
            draw_text(g, dot, fonts.small_font, rgba(Rgba{170, 180, 196, 255}, alpha),
                      EspRect{sx, mvp_y, d_sz.Width + 2.0f, 18.0f}, StringAlignmentNear,
                      StringAlignmentCenter, false);
            sx += d_sz.Width + gap;
            draw_text(g, mvp_reason, fonts.small_font, rgba(Rgba{170, 180, 196, 255}, alpha),
                      EspRect{sx, mvp_y, r_sz.Width + 2.0f, 18.0f}, StringAlignmentNear,
                      StringAlignmentCenter, false);
        }
    }
}

void draw_bomb_card(Graphics& g, const BombEsp& bomb, float curtime, float alpha, float time,
                    bool animate, const RenderFonts& fonts, float W, const char* defuser_name,
                    float top = 54.0f, float bomb_distance = -1.0f) {
    if (alpha <= 0.01f) return;
    const bool defused = bomb.defused;
    const bool defusing = bomb.being_defused && !defused;
    const bool too_late = defusing && bomb_defuse_outcome(bomb) == DefuseOutcome::TooLate;
    const Rgba accent = defused ? Rgba{86, 224, 122, 255}
                                : (defusing && !too_late ? Rgba{111, 211, 255, 255}
                                                         : Rgba{255, 90, 90, 255});
    const float card_w = 252.0f;
    const float card_h = 64.0f;
    const float x = W * 0.5f - card_w * 0.5f;
    const float y = top;
    const bool urgent = bomb_urgent(bomb, curtime);
    const float pulse = (urgent && animate) ? 0.5f + 0.5f * std::sin(time * 9.0f) : 0.0f;
    const EspRect card{x, y, card_w, card_h};

    draw_shadow(g, card, 12.0f, alpha * 0.9f);
    if (urgent) {
        SolidBrush glow(Color(alpha_byte(((30.0f + 30.0f * pulse) / 255.0f) * alpha), accent.r, accent.g,
                              accent.b));
        fill_round(g, glow, EspRect{x - 3.0f, y - 3.0f, card_w + 6.0f, card_h + 6.0f}, 15.0f);
    }
    draw_glass(g, card, 12.0f, alpha, 200.0f);
    Pen border(rgba(accent, alpha * (0.55f + 0.45f * pulse)), 1.4f);
    stroke_round(g, border, EspRect{x + 0.7f, y + 0.7f, card_w - 1.4f, card_h - 1.4f}, 12.0f);

    const EspRect badge{x + 12.0f, y + 10.0f, 28.0f, 28.0f};
    SolidBrush bfill(rgba(accent, alpha * 0.16f));
    fill_round(g, bfill, badge, 8.0f);
    Pen bpen(rgba(accent, alpha * 0.40f), 1.0f);
    stroke_round(g, bpen, EspRect{badge.x + 0.5f, badge.y + 0.5f, badge.w - 1.0f, badge.h - 1.0f}, 8.0f);
    draw_bomb_icon(g, badge.x + badge.w * 0.5f, badge.y + badge.h * 0.5f + 1.0f, 7.5f, accent, alpha);

    const std::wstring title = bomb_title(bomb);
    draw_text(g, title, fonts.bomb_label, rgba(accent, alpha),
              EspRect{x + 48.0f, y + 8.0f, 110.0f, 18.0f}, StringAlignmentNear, StringAlignmentCenter);
    const std::wstring t = bomb_time_text(bomb, curtime);
    const Rgba time_c = blend_color(Rgba{245, 247, 250, 255}, accent, urgent ? 0.20f + 0.25f * pulse : 0.0f);
    draw_text(g, t, fonts.bomb_time, rgba(time_c, alpha),
              EspRect{x + card_w - 14.0f - 84.0f, y + 4.0f, 84.0f, 28.0f}, StringAlignmentFar,
              StringAlignmentCenter);

    float row_x = x + 48.0f;
    const float row_y = y + 29.0f;
    const float row_h = 14.0f;
    const BombTag tag = bomb_tag(bomb);
    if (tag.show) {
        const SizeF tag_sz = measure_text(g, tag.text, fonts.chip);
        const float tag_w = tag_sz.Width + 12.0f;
        const EspRect tr{row_x, row_y, tag_w, row_h};
        SolidBrush tfill(Color(alpha_byte((190.0f / 255.0f) * alpha), 10, 12, 17));
        fill_round(g, tfill, tr, row_h * 0.5f);
        Pen tpen(rgba(tag.color, alpha * 0.85f), 1.0f);
        stroke_round(g, tpen, EspRect{tr.x + 0.5f, tr.y + 0.5f, tr.w - 1.0f, tr.h - 1.0f}, row_h * 0.5f);
        draw_text(g, tag.text, fonts.chip, rgba(tag.color, alpha), tr, StringAlignmentCenter,
                  StringAlignmentCenter);
        row_x += tag_w + 6.0f;
    }
    if (defusing && defuser_name && defuser_name[0] != '\0') {
        const float avail = x + card_w - 14.0f - row_x;
        if (avail > 24.0f) {
            SolidBrush dd(rgba(accent, alpha * 0.9f));
            g.FillEllipse(&dd, row_x, row_y + (row_h - 4.0f) * 0.5f, 4.0f, 4.0f);
            const std::wstring who = L"by " + widen_ascii(defuser_name);
            draw_text(g, who, fonts.small_font, rgba(Rgba{170, 180, 196, 255}, alpha * 0.95f),
                      EspRect{row_x + 9.0f, row_y, avail - 9.0f, row_h}, StringAlignmentNear,
                      StringAlignmentCenter, true, true);
        }
    }
    // 1.33.0: distance from you to the planted C4.
    if (!defusing && !bomb.defused && bomb_distance >= 0.0f) {
        const std::wstring dt = bomb_distance_text(bomb_distance);
        const SizeF ds = measure_text(g, dt, fonts.small_font);
        const float dw = ds.Width + 9.0f;
        const float dx = x + card_w - 14.0f - dw;
        if (dx > row_x + 4.0f) {
            SolidBrush dd(rgba(Rgba{170, 180, 196, 255}, alpha * 0.9f));
            g.FillEllipse(&dd, dx, row_y + (row_h - 4.0f) * 0.5f, 4.0f, 4.0f);
            draw_text(g, dt, fonts.small_font, rgba(Rgba{170, 180, 196, 255}, alpha * 0.95f),
                      EspRect{dx + 9.0f, row_y, dw - 9.0f, row_h}, StringAlignmentNear,
                      StringAlignmentCenter);
        }
    }

    const EspRect track{x + 14.0f, y + card_h - 13.0f, card_w - 28.0f, 5.0f};
    SolidBrush tbg(Color(alpha_byte((52.0f / 255.0f) * alpha), 255, 255, 255));
    fill_round(g, tbg, track, 2.5f);
    const float frac = bomb_progress(bomb, curtime);
    if (frac > 0.005f) {
        const float fw = std::max(track.h, track.w * frac);
        const EspRect fillr{track.x, track.y, fw, track.h};
        LinearGradientBrush grad(PointF(fillr.x, fillr.y), PointF(fillr.x + fillr.w, fillr.y),
                                 rgba(lighten(accent, 0.28f), alpha), rgba(accent, alpha));
        fill_round(g, grad, fillr, 2.5f);
        const float hx = track.x + std::clamp(track.w * frac, track.h * 0.5f, track.w - track.h * 0.5f);
        const float hy = track.y + track.h * 0.5f;
        const float dr = 3.2f + ((urgent && animate) ? 0.5f * pulse : 0.0f);
        SolidBrush halo(rgba(accent, alpha * 0.40f));
        g.FillEllipse(&halo, hx - dr * 2.0f, hy - dr * 2.0f, dr * 4.0f, dr * 4.0f);
        SolidBrush head(rgba(Rgba{255, 255, 255, 255}, alpha));
        g.FillEllipse(&head, hx - dr, hy - dr, dr * 2.0f, dr * 2.0f);
    }
}

void draw_paused_pill(Graphics& g, const Config& cfg, const RenderFonts& fonts, float W, float alpha,
                      float time, bool animate) {
    if (alpha <= 0.01f) return;
    const std::wstring label = L"paused";
    const std::wstring key = widen_ascii(cfg.toggle_key);
    const std::wstring hint = L"to resume";
    const SizeF label_sz = measure_text(g, label, fonts.small_font);
    const SizeF key_sz = measure_text(g, key, fonts.key);
    const SizeF hint_sz = measure_text(g, hint, fonts.small_font);
    const float pad = 12.0f;
    const float dot = 6.0f;
    const float gap = 8.0f;
    const float key_pad = 5.0f;
    const float key_h = 17.0f;
    const float key_w = key_sz.Width + key_pad * 2.0f;
    const float h = 30.0f;
    const float w = pad + dot + gap + label_sz.Width + gap + key_w + 6.0f + hint_sz.Width + pad;
    const float x = W * 0.5f - w * 0.5f;
    const float y = 54.0f;
    const float cy = y + h * 0.5f;
    const Rgba amber{255, 205, 74, 255};

    draw_shadow(g, EspRect{x, y, w, h}, h * 0.5f, alpha * 0.9f);
    draw_glass(g, EspRect{x, y, w, h}, h * 0.5f, alpha, 200.0f);
    Pen border(rgba(amber, alpha * 0.42f), 1.0f);
    stroke_round(g, border, EspRect{x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f}, h * 0.5f);

    const float pulse = animate ? 0.5f + 0.5f * std::sin(time * 4.0f) : 0.5f;
    float cx = x + pad;
    SolidBrush halo(rgba(amber, alpha * (0.12f + 0.14f * (1.0f - pulse))));
    g.FillEllipse(&halo, cx - 3.0f, cy - 6.0f, 12.0f, 12.0f);
    SolidBrush dotb(rgba(amber, alpha * 0.95f));
    g.FillEllipse(&dotb, cx, cy - dot * 0.5f, dot, dot);
    cx += dot + gap;
    draw_text(g, label, fonts.small_font, rgba(cfg.text_color, alpha),
              EspRect{cx, y, label_sz.Width + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter);
    cx += label_sz.Width + gap;
    const EspRect kr{cx, cy - key_h * 0.5f, key_w, key_h};
    LinearGradientBrush kfill(PointF(kr.x, kr.y), PointF(kr.x, kr.y + kr.h),
                              Color(alpha_byte((64.0f / 255.0f) * alpha), 255, 255, 255),
                              Color(alpha_byte((26.0f / 255.0f) * alpha), 255, 255, 255));
    fill_round(g, kfill, kr, 5.0f);
    Pen kpen(Color(alpha_byte((96.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, kpen, EspRect{kr.x + 0.5f, kr.y + 0.5f, kr.w - 1.0f, kr.h - 1.0f}, 5.0f);
    draw_text(g, key, fonts.key, rgba(cfg.text_color, alpha), kr, StringAlignmentCenter,
              StringAlignmentCenter);
    cx += key_w + 6.0f;
    draw_text(g, hint, fonts.small_font, rgba(muted_text(cfg), alpha),
              EspRect{cx, y, hint_sz.Width + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter);
}

void draw_header(Graphics& g, const Snapshot& snap, const Config& cfg, const RenderOptions& opt,
                 const RenderFonts& fonts, float time, int target_count) {
    if (!opt.draw_header) return;
    const float W = opt.width > 0.0f ? opt.width : 1920.0f;
    const float pad_x = 12.0f;
    const float h = 32.0f;
    const float y = 12.0f;
    const float x = 14.0f;
    const float mark = 18.0f;
    const float gap = 8.0f;
    const float sep = 12.0f;
    const float key_pad = 6.0f;
    const float key_h = 19.0f;
    const float key_label_gap = 5.0f;
    const float key_group_gap = 10.0f;
    const float badge_pad = 7.0f;
    const float badge_h = 18.0f;
    const float dot_r = 3.0f;
    const float dot_gap = 6.0f;

    const std::wstring brand = L"cs2-wraith";
    const SizeF brand_sz = measure_text(g, brand, fonts.brand);
    const std::wstring state = cfg.enabled ? L"ON" : L"OFF";
    const SizeF state_sz = measure_text(g, state, fonts.key);
    const float badge_w = state_sz.Width + badge_pad * 2.0f;
    // 1.8.0: Simple / Advanced segmented badge in the header.
    const std::wstring mode_simple = L"SIMPLE";
    const std::wstring mode_adv = L"ADVANCED";
    const SizeF simple_sz = measure_text(g, mode_simple, fonts.chip);
    const SizeF adv_sz = measure_text(g, mode_adv, fonts.chip);
    const float seg_pad = 8.0f;
    const float seg_h = 16.0f;
    const float seg_gap = 2.0f;
    const float seg_outer = 2.0f;
    const float simple_w = simple_sz.Width + seg_pad * 2.0f;
    const float adv_w = adv_sz.Width + seg_pad * 2.0f;
    const float mode_h = seg_h + seg_outer * 2.0f;
    const float mode_w = seg_outer * 2.0f + simple_w + seg_gap + adv_w;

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
    add_key(cfg.mode_key, L"mode");
    // 1.43.0: Simple mode keeps the header short.
    if (cfg.advanced_ui) {
        add_key(cfg.reload_key, L"reload");
        add_key(cfg.exit_key, L"exit");
    }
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
    // 1.38.0: overlay FPS in the header when show_fps is on.
    if (cfg.show_fps) {
        const std::wstring with_fps = header_status_with_fps(status, opt.fps, true);
        if (status.empty() && !with_fps.empty()) status_c = Rgba{170, 180, 196, 230};
        status = with_fps;
    }
    const SizeF status_sz = measure_text(g, status, fonts.small_font);
    std::wstring note(opt.update_note);
    const SizeF note_sz = measure_text(g, note, fonts.small_font);
    const float dot_part = dot_r * 2.0f + dot_gap;
    float status_text_w = status_sz.Width;
    float status_w = status.empty() ? 0.0f : dot_part + status_text_w;
    float note_text_w = note_sz.Width;
    float note_w = note.empty() ? 0.0f : dot_part + note_text_w;

    float w = pad_x + mark + gap + brand_sz.Width + gap + badge_w + sep + mode_w;
    w += sep * 2.0f;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        w += keys[i].key_sz.Width + key_pad * 2.0f + key_label_gap + keys[i].label_sz.Width;
        if (i + 1 < keys.size()) w += key_group_gap;
    }
    if (!status.empty()) w += sep + status_w;
    if (!note.empty()) w += sep + note_w;
    w += pad_x;

    const float radar_reserve = cfg.radar ? (cfg.radar_size + 14.0f) : 0.0f;
    const float max_w = std::max(120.0f, W - 28.0f - radar_reserve);
    if (w > max_w && !note.empty()) {
        const float avail = max_w - (w - note_w);
        if (avail < 24.0f + dot_part) {
            note.clear();
            w -= sep + note_w;
            note_w = 0.0f;
        } else {
            note_w = avail;
            note_text_w = avail - dot_part;
            w = max_w;
        }
    }
    if (w > max_w && !status.empty()) {
        const float avail = max_w - (w - status_w);
        if (avail < 24.0f + dot_part) {
            status.clear();
            w -= sep + status_w;
            status_w = 0.0f;
        } else {
            status_w = avail;
            status_text_w = avail - dot_part;
            w = max_w;
        }
    }
    if (w > max_w) w = max_w;

    const EspRect pill{x, y, w, h};
    draw_shadow(g, pill, 10.0f, 0.85f);
    draw_glass(g, pill, 10.0f, 1.0f, 190.0f);
    Pen border(Color(56, 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f}, 10.0f);

    float cx = x + pad_x;
    const float cy = y + h * 0.5f;
    const Rgba muted = muted_text(cfg);
    draw_brand_mark(g, cx, cy - mark * 0.5f, mark, 1.0f);
    cx += mark + gap;
    draw_text(g, brand, fonts.brand, rgba(cfg.text_color, 1.0f),
              EspRect{cx, y, brand_sz.Width + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter);
    cx += brand_sz.Width + gap;
    const Rgba state_c = cfg.enabled ? Rgba{110, 231, 160, 255} : Rgba{255, 205, 74, 255};
    const EspRect badge{cx, cy - badge_h * 0.5f, badge_w, badge_h};
    SolidBrush bfill(rgba(state_c, 0.16f));
    fill_round(g, bfill, badge, badge_h * 0.5f);
    Pen bpen(rgba(state_c, 0.50f), 1.0f);
    stroke_round(g, bpen, EspRect{badge.x + 0.5f, badge.y + 0.5f, badge.w - 1.0f, badge.h - 1.0f},
                 badge_h * 0.5f);
    draw_text(g, state, fonts.key, rgba(state_c, 1.0f), badge, StringAlignmentCenter,
              StringAlignmentCenter, false);
    cx += badge_w;

    auto draw_sep = [&]() {
        cx += sep * 0.5f;
        SolidBrush sb(Color(58, 255, 255, 255));
        g.FillRectangle(&sb, cx - 0.5f, y + 8.0f, 1.0f, h - 16.0f);
        cx += sep * 0.5f;
    };
    draw_sep();
    {
        const EspRect mode_r{cx, cy - mode_h * 0.5f, mode_w, mode_h};
        SolidBrush mfill(Color(alpha_byte((150.0f / 255.0f)), 10, 12, 17));
        fill_round(g, mfill, mode_r, mode_h * 0.5f);
        Pen mpen(Color(72, 255, 255, 255), 1.0f);
        stroke_round(g, mpen, EspRect{mode_r.x + 0.5f, mode_r.y + 0.5f, mode_r.w - 1.0f, mode_r.h - 1.0f},
                     mode_h * 0.5f);
        const bool adv = cfg.advanced_ui;
        const Rgba mode_c = adv ? Rgba{186, 170, 255, 255} : Rgba{111, 211, 255, 255};
        const float simple_x = mode_r.x + seg_outer;
        const float adv_x = simple_x + simple_w + seg_gap;
        const EspRect active = adv ? EspRect{adv_x, mode_r.y + seg_outer, adv_w, seg_h}
                                   : EspRect{simple_x, mode_r.y + seg_outer, simple_w, seg_h};
        SolidBrush afill(rgba(mode_c, 0.24f));
        fill_round(g, afill, active, seg_h * 0.5f);
        Pen apen(rgba(mode_c, 0.70f), 1.0f);
        stroke_round(g, apen, EspRect{active.x + 0.5f, active.y + 0.5f, active.w - 1.0f, active.h - 1.0f},
                     seg_h * 0.5f);
        draw_text(g, mode_simple, fonts.chip, rgba(adv ? muted : mode_c, 1.0f),
                  EspRect{simple_x, mode_r.y, simple_w, mode_h}, StringAlignmentCenter,
                  StringAlignmentCenter, !adv);
        draw_text(g, mode_adv, fonts.chip, rgba(adv ? mode_c : muted, 1.0f),
                  EspRect{adv_x, mode_r.y, adv_w, mode_h}, StringAlignmentCenter, StringAlignmentCenter,
                  adv);
        cx += mode_w;
    }
    draw_sep();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const auto& k = keys[i];
        const float kw = k.key_sz.Width + key_pad * 2.0f;
        const EspRect kr{cx, cy - key_h * 0.5f, kw, key_h};
        LinearGradientBrush kfill(PointF(kr.x, kr.y), PointF(kr.x, kr.y + kr.h),
                                  Color(66, 255, 255, 255), Color(24, 255, 255, 255));
        fill_round(g, kfill, kr, 5.0f);
        Pen kpen(Color(92, 255, 255, 255), 1.0f);
        stroke_round(g, kpen, EspRect{kr.x + 0.5f, kr.y + 0.5f, kr.w - 1.0f, kr.h - 1.0f}, 5.0f);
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
        const float pulse = cfg.animations ? 0.5f + 0.5f * std::sin(time * 4.0f) : 0.5f;
        SolidBrush halo(rgba(status_c, 0.10f + 0.16f * (1.0f - pulse)));
        g.FillEllipse(&halo, cx - dot_r, cy - dot_r * 2.0f, dot_r * 4.0f, dot_r * 4.0f);
        SolidBrush sd(rgba(status_c, 0.95f));
        g.FillEllipse(&sd, cx, cy - dot_r, dot_r * 2.0f, dot_r * 2.0f);
        cx += dot_part;
        draw_text(g, status, fonts.small_font, rgba(status_c, 0.95f),
                  EspRect{cx, y, status_text_w + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter,
                  true, status_text_w < status_sz.Width - 0.5f);
        cx += status_text_w;
    }
    if (!note.empty()) {
        draw_sep();
        SolidBrush nd(rgba(opt.note_color, 0.95f));
        g.FillEllipse(&nd, cx, cy - dot_r, dot_r * 2.0f, dot_r * 2.0f);
        cx += dot_part;
        draw_text(g, note, fonts.small_font, rgba(opt.note_color, 0.95f),
                  EspRect{cx, y, note_text_w + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter, true,
                  note_text_w < note_sz.Width - 0.5f);
    }
}

// 1.46.0: repo agent line under the header in Advanced mode. Same glass pill
// look as the other top-left cards, with an amber dot and the "agent:" tag.
void draw_agent_pill(Graphics& g, const Config& cfg, const RenderOptions& opt,
                     const RenderFonts& fonts, float time) {
    if (!cfg.advanced_ui || opt.agent_line.empty()) return;
    const float x = 14.0f;
    const float y = 50.0f;
    const float h = 24.0f;
    const float r = h * 0.5f;
    const float pad_x = 10.0f;
    const float dot = 6.0f;
    const float gap = 7.0f;
    const std::wstring prefix = L"agent:";
    std::wstring rest = opt.agent_line;
    if (rest.rfind(L"agent: ", 0) == 0) {
        rest = rest.substr(7);
    }
    const SizeF prefix_sz = measure_text(g, prefix, fonts.chip);
    const SizeF rest_sz = measure_text(g, rest, fonts.small_font);
    const float w = pad_x + dot + gap + prefix_sz.Width + gap + rest_sz.Width + pad_x;
    const EspRect pill{x, y, w, h};
    const Rgba amber{255, 205, 74, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, pill, r, 0.85f);
    draw_glass(g, pill, r, 1.0f, 190.0f);
    Pen border(Color(56, 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{x + 0.5f, y + 0.5f, w - 1.0f, h - 1.0f}, r);

    const float cy = y + h * 0.5f;
    float cx = x + pad_x;
    const float pulse = cfg.animations ? 0.5f + 0.5f * std::sin(time * 3.0f) : 0.5f;
    SolidBrush halo(rgba(amber, 0.10f + 0.16f * (1.0f - pulse)));
    g.FillEllipse(&halo, cx - dot * 0.5f, cy - dot, dot * 2.0f, dot * 2.0f);
    SolidBrush dotb(rgba(amber, 0.95f));
    g.FillEllipse(&dotb, cx, cy - dot * 0.5f, dot, dot);
    cx += dot + gap;
    draw_text(g, prefix, fonts.chip, rgba(amber, 0.95f),
              EspRect{cx, y, prefix_sz.Width + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter,
              false);
    cx += prefix_sz.Width + gap;
    draw_text(g, rest, fonts.small_font, rgba(cfg.text_color, 0.92f),
              EspRect{cx, y, rest_sz.Width + 2.0f, h}, StringAlignmentNear, StringAlignmentCenter);
}

// 1.9.0: top-right radar. The local player sits at the center facing up and
// the radar turns with the player yaw. Shows players, the bomb, smokes,
// fires, grenades and dropped items.
void draw_radar(Graphics& g, const Snapshot& snap, const Config& cfg, const RenderFonts& fonts,
                float W, float alpha, float time, bool animate, const EspAnimator& anim) {
    if (alpha <= 0.01f) return;
    // 1.41.0: full-map radar when radar_map is on and the game gives the bounds.
    // 1.43.0: the full-map radar gets a bigger panel.
    const MinimapBounds bounds = minimap_bounds(snap.match);
    const bool map_mode = cfg.radar_map && bounds.valid;
    const float panel_size = map_mode ? std::max(cfg.radar_size, 240.0f) : cfg.radar_size;
    const EspRect r = radar_rect(W, panel_size);
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;
    const float radius = r.w * 0.5f - 6.0f;
    const float range = std::max(1.0f, cfg.radar_range);
    const bool clutch = cfg.clutch_esp && is_clutch(snap);
    const bool square = cfg.radar_square;  // 1.19.0: square radar frame
    RadarView view;
    view.panel = r;
    view.map_mode = map_mode;
    view.bounds = bounds;
    view.local = snap.local_origin;
    view.yaw_used = map_mode ? 90.0f : radar_yaw(snap.local_yaw, cfg.radar_rotate);
    view.range = range;
    view.square = square;
    if (map_mode) view.map = radar_map_rect(r, bounds, 8.0f);
    const float yaw_used = view.yaw_used;
    const EspRect area = map_mode ? view.map : r;
    const float corner = (square || map_mode) ? std::min(14.0f, r.w * 0.08f) : r.w * 0.5f;

    draw_shadow(g, r, corner, alpha * 0.9f);
    LinearGradientBrush bg(PointF(r.x, r.y), PointF(r.x, r.y + r.h),
                           Color(alpha_byte((208.0f / 255.0f) * alpha), 16, 20, 30),
                           Color(alpha_byte((188.0f / 255.0f) * alpha), 7, 9, 14));
    Pen border(Color(alpha_byte((66.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    if (map_mode) {
        fill_round(g, bg, r, corner);
        stroke_round(g, border, EspRect{r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f}, corner);
        SolidBrush map_fill(Color(alpha_byte((40.0f / 255.0f) * alpha), 255, 255, 255));
        fill_round(g, map_fill, view.map, 6.0f);
        Pen grid(Color(alpha_byte((26.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
        for (int i = 1; i < 4; ++i) {
            const float gx = view.map.x + view.map.w * (static_cast<float>(i) / 4.0f);
            const float gy = view.map.y + view.map.h * (static_cast<float>(i) / 4.0f);
            g.DrawLine(&grid, gx, view.map.y, gx, view.map.y + view.map.h);
            g.DrawLine(&grid, view.map.x, gy, view.map.x + view.map.w, gy);
        }
        Pen map_border(Color(alpha_byte((48.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
        stroke_round(g, map_border,
                     EspRect{view.map.x + 0.5f, view.map.y + 0.5f, view.map.w - 1.0f,
                             view.map.h - 1.0f},
                     6.0f);
    } else if (square) {
        fill_round(g, bg, r, corner);
        stroke_round(g, border, EspRect{r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f}, corner);
    } else {
        g.FillEllipse(&bg, r.x, r.y, r.w, r.h);
        g.DrawEllipse(&border, r.x + 0.5f, r.y + 0.5f, r.w - 1.0f, r.h - 1.0f);
    }

    if (!map_mode) {
        Pen ring(Color(alpha_byte((34.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
        if (square) {
            stroke_round(g, ring, EspRect{cx - radius * 0.5f, cy - radius * 0.5f, radius, radius},
                         corner * 0.5f);
            stroke_round(g, ring, EspRect{cx - radius, cy - radius, radius * 2.0f, radius * 2.0f},
                         corner);
        } else {
            g.DrawEllipse(&ring, cx - radius * 0.5f, cy - radius * 0.5f, radius, radius);
            g.DrawEllipse(&ring, cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
        }
        Pen cross(Color(alpha_byte((22.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
        g.DrawLine(&cross, cx - radius, cy, cx + radius, cy);
        g.DrawLine(&cross, cx, cy - radius, cx, cy + radius);
    }

    // 1.10.0: keep every marker inside the radar circle (or square).
    // 1.41.0: the full-map radar clips to the map rect.
    GraphicsPath clip;
    if (map_mode) {
        build_round_rect(clip, view.map, 6.0f);
    } else if (square) {
        build_round_rect(clip, r, corner);
    } else {
        clip.AddEllipse(r.x, r.y, r.w, r.h);
    }
    g.SetClip(&clip);

    // 1.29.0: local view cone on the radar.
    const RadarPoint local_pt = radar_view_point(view, snap.local_origin);
    const float local_x = map_mode ? local_pt.x : cx;
    const float local_y = map_mode ? local_pt.y : cy;
    if (cfg.radar_fov) {
        const float cone_r = map_mode
                                 ? std::max(16.0f, 500.0f * radar_map_scale(view.map, bounds))
                                 : radius * 0.98f;
        const bool cone_rotate = cfg.radar_rotate && !map_mode;
        const float start = radar_fov_start_deg(snap.local_yaw, cone_rotate);
        const float center = radar_fov_center_deg(snap.local_yaw, cone_rotate) * kDeg2Rad;
        const float half = kRadarFovHalfDeg * kDeg2Rad;
        SolidBrush cone(rgba(cfg.text_color, alpha * 0.16f));
        g.FillPie(&cone, local_x - cone_r, local_y - cone_r, cone_r * 2.0f, cone_r * 2.0f, start,
                  kRadarFovHalfDeg * 2.0f);
        Pen edge(rgba(cfg.text_color, alpha * 0.34f), 1.0f);
        g.DrawLine(&edge, local_x, local_y, local_x + std::cos(center - half) * cone_r,
                   local_y + std::sin(center - half) * cone_r);
        g.DrawLine(&edge, local_x, local_y, local_x + std::cos(center + half) * cone_r,
                   local_y + std::sin(center + half) * cone_r);
    }

    // 1.12.0: radar names skip the local arrow, the dots and the bomb.
    std::vector<EspRect> taken;
    taken.push_back(EspRect{local_x - 8.0f, local_y - 8.0f, 16.0f, 16.0f});
    // 1.21.0: timer labels skip other labels and move above the icon.
    auto label_free = [&](const EspRect& box) {
        for (const EspRect& t : taken) {
            if (radar_label_overlap(box, t)) return false;
        }
        return true;
    };

    // World entities: smokes and fires as soft circles, the rest as dots.
    for (int i = 0; i < snap.world_count && i < kMaxWorldEsp; ++i) {
        const WorldEsp& w = snap.world[i];
        if (!radar_world_visible(w, cfg, snap.bomb.valid)) continue;
        const RadarPoint rp = radar_view_point(view, w.origin);
        if (!rp.show) continue;
        const bool danger = cfg.nade_warning && nade_danger(w, snap.local_origin, snap.curtime);
        const Rgba c = danger ? Rgba{255, 70, 60, 255}
                              : (w.kind == WorldKind::Hostage ? hostage_state_color(w.hostage_state)
                                                              : world_color(w.kind));
        float icon_r = 0.0f;
        if (w.kind == WorldKind::Smoke || w.kind == WorldKind::Fire) {
            // 1.43.0: use the map scale on the full-map radar.
            const float world_scale = map_mode ? radar_map_scale(view.map, bounds) : (radius / range);
            const float wr = (w.kind == WorldKind::Smoke ? kSmokeRadius : fire_radius(w.fire_type)) *
                             world_scale;
            icon_r = wr;
            SolidBrush fill(rgba(c, alpha * 0.26f));
            g.FillEllipse(&fill, rp.x - wr, rp.y - wr, wr * 2.0f, wr * 2.0f);
            Pen pen(rgba(c, alpha * 0.70f), 1.0f);
            g.DrawEllipse(&pen, rp.x - wr, rp.y - wr, wr * 2.0f, wr * 2.0f);
            taken.push_back(EspRect{rp.x - wr, rp.y - wr, wr * 2.0f, wr * 2.0f});
        } else {
            const float dr = (w.kind == WorldKind::DroppedC4 || w.kind == WorldKind::DefuseKit ||
                              w.kind == WorldKind::Hostage)
                                 ? 3.4f
                                 : 2.4f;
            icon_r = dr;
            SolidBrush dot(rgba(c, alpha));
            g.FillEllipse(&dot, rp.x - dr, rp.y - dr, dr * 2.0f, dr * 2.0f);
            if (w.kind == WorldKind::Hostage) {
                Pen hring(rgba(c, alpha * 0.85f), 1.2f);
                g.DrawEllipse(&hring, rp.x - dr - 2.4f, rp.y - dr - 2.4f, (dr + 2.4f) * 2.0f,
                              (dr + 2.4f) * 2.0f);
            }
            taken.push_back(EspRect{rp.x - dr, rp.y - dr, dr * 2.0f, dr * 2.0f});
        }
        // 1.44.0: team-colored ring around a grenade or fire dot shows who threw it.
        if (cfg.nade_thrower && w.has_thrower) {
            const float tr = icon_r + 2.0f;
            Pen thrower_ring(rgba(world_thrower_color(cfg, w), alpha * 0.85f), 1.4f);
            g.DrawEllipse(&thrower_ring, rp.x - tr, rp.y - tr, tr * 2.0f, tr * 2.0f);
        }
        if (danger) {
            const float pulse = animate ? 0.5f + 0.5f * std::sin(time * 8.0f) : 0.5f;
            const float rr = icon_r + 3.0f + 2.0f * pulse;
            Pen wp(rgba(Rgba{255, 70, 60, 255}, alpha * (0.55f + 0.45f * pulse)), 1.4f);
            g.DrawEllipse(&wp, rp.x - rr, rp.y - rr, rr * 2.0f, rr * 2.0f);
        }
        // 1.17.0: seconds left under smoke and fire icons. 1.21.0: move the
        // text above the icon when it would overlap another label.
        if (cfg.radar_timers && (w.kind == WorldKind::Smoke || w.kind == WorldKind::Fire)) {
            const float left = world_time_left(w, snap.curtime);
            if (left > 0.0f) {
                const std::wstring tt = radar_timer_text(left);
                const SizeF ts = measure_text(g, tt, fonts.chip);
                EspRect tr = radar_timer_rect(rp.x, rp.y, icon_r, ts.Width, false);
                if (!label_free(tr)) tr = radar_timer_rect(rp.x, rp.y, icon_r, ts.Width, true);
                if (label_free(tr)) {
                    draw_text(g, tt, fonts.chip, rgba(lighten(c, 0.35f), alpha * 0.95f), tr,
                              StringAlignmentCenter, StringAlignmentCenter);
                    taken.push_back(tr);
                }
            }
        }
    }

    // 1.33.0: predicted landing dot for grenades in the air.
    if (cfg.nade_predict && cfg.grenades) {
        for (int i = 0; i < snap.world_count && i < kMaxWorldEsp; ++i) {
            const WorldEsp& w = snap.world[i];
            if (!nade_predict_kind(w.kind) || !w.has_velocity) continue;
            const float left = world_time_left(w, snap.curtime);
            if (left <= 0.0f) continue;
            const NadeLanding land =
                predict_nade_landing(w.origin, w.velocity, nade_ground_z(snap, w), left);
            if (!land.valid) continue;
            const RadarPoint rp = radar_view_point(view, land.point);
            if (!rp.show) continue;
            const Rgba c = world_color(w.kind);
            Pen land_ring(rgba(c, alpha * 0.85f), 1.4f);
            g.DrawEllipse(&land_ring, rp.x - 3.5f, rp.y - 3.5f, 7.0f, 7.0f);
            SolidBrush land_dot(rgba(c, alpha * 0.45f));
            g.FillEllipse(&land_dot, rp.x - 1.5f, rp.y - 1.5f, 3.0f, 3.0f);
        }
    }

    // 1.28.0: A and B bombsite letters from the player manager.
    if (cfg.radar_sites) {
        auto draw_site = [&](const Vec3& pos, const wchar_t* letter, const Rgba& color) {
            const RadarPoint rp = radar_view_point(view, pos);
            if (!rp.show) return;
            const float sa = alpha * (rp.clamped ? 0.55f : 0.90f);
            const float sr = 7.0f;
            SolidBrush fill(rgba(Rgba{10, 12, 17, 255}, sa * 0.78f));
            g.FillEllipse(&fill, rp.x - sr, rp.y - sr, sr * 2.0f, sr * 2.0f);
            Pen pen(rgba(color, sa * 0.85f), 1.2f);
            g.DrawEllipse(&pen, rp.x - sr, rp.y - sr, sr * 2.0f, sr * 2.0f);
            draw_text(g, letter, fonts.chip, rgba(color, sa),
                      EspRect{rp.x - sr, rp.y - sr, sr * 2.0f, sr * 2.0f}, StringAlignmentCenter,
                      StringAlignmentCenter);
            taken.push_back(EspRect{rp.x - sr, rp.y - sr, sr * 2.0f, sr * 2.0f});
        };
        if (snap.sites.have_a) draw_site(snap.sites.a, L"A", Rgba{255, 205, 74, 255});
        if (snap.sites.have_b) draw_site(snap.sites.b, L"B", Rgba{111, 211, 255, 255});
    }

    // 1.45.0: hostage rescue zone badges from the player manager.
    if (cfg.rescue_zones) {
        const Rgba rz_color = world_color(WorldKind::RescueZone);
        for (int i = 0; i < snap.rescue.count && i < kMaxRescueZones; ++i) {
            const RadarPoint rp = radar_view_point(view, snap.rescue.pos[i]);
            if (!rp.show) continue;
            const float sa = alpha * (rp.clamped ? 0.55f : 0.90f);
            const float sr = 6.4f;
            SolidBrush fill(rgba(Rgba{10, 12, 17, 255}, sa * 0.78f));
            g.FillEllipse(&fill, rp.x - sr, rp.y - sr, sr * 2.0f, sr * 2.0f);
            Pen pen(rgba(rz_color, sa * 0.85f), 1.2f);
            g.DrawEllipse(&pen, rp.x - sr, rp.y - sr, sr * 2.0f, sr * 2.0f);
            draw_text(g, L"R", fonts.chip, rgba(rz_color, sa),
                      EspRect{rp.x - sr, rp.y - sr, sr * 2.0f, sr * 2.0f}, StringAlignmentCenter,
                      StringAlignmentCenter);
            taken.push_back(EspRect{rp.x - sr, rp.y - sr, sr * 2.0f, sr * 2.0f});
        }
    }

    // Planted bomb: pulsing dot colored by state.
    if (cfg.bomb && snap.bomb.valid) {
        const RadarPoint rp = radar_view_point(view, snap.bomb.origin);
        if (rp.show) {
            const bool defused = snap.bomb.defused;
            const bool defusing = snap.bomb.being_defused && !defused;
            const bool too_late = defusing && bomb_defuse_outcome(snap.bomb) == DefuseOutcome::TooLate;
            const Rgba bc = defused ? Rgba{86, 224, 122, 255}
                                    : (defusing && !too_late ? Rgba{111, 211, 255, 255}
                                                             : Rgba{255, 90, 90, 255});
            const float pulse = animate ? 0.5f + 0.5f * std::sin(time * 6.0f) : 0.5f;
            SolidBrush halo(rgba(bc, alpha * (0.18f + 0.20f * pulse)));
            g.FillEllipse(&halo, rp.x - 8.0f, rp.y - 8.0f, 16.0f, 16.0f);
            SolidBrush dot(rgba(bc, alpha));
            g.FillEllipse(&dot, rp.x - 4.0f, rp.y - 4.0f, 8.0f, 8.0f);
            Pen pen(Color(alpha_byte(0.72f * alpha), 0, 0, 0), 1.2f);
            g.DrawEllipse(&pen, rp.x - 4.0f, rp.y - 4.0f, 8.0f, 8.0f);
            taken.push_back(EspRect{rp.x - 8.0f, rp.y - 8.0f, 16.0f, 16.0f});
            // 1.17.0: seconds left under the bomb dot. 1.21.0: move the text
            // above the dot when it would overlap another label.
            if (cfg.radar_timers && !defused) {
                const float left = std::max(0.0f, snap.bomb.blow_time - snap.curtime);
                const std::wstring tt = radar_timer_text(left);
                const SizeF ts = measure_text(g, tt, fonts.chip);
                EspRect tr = radar_timer_rect(rp.x, rp.y, 8.0f, ts.Width, false);
                if (!label_free(tr)) {
                    const EspRect up = radar_timer_rect(rp.x, rp.y, 8.0f, ts.Width, true);
                    if (label_free(up)) tr = up;
                }
                draw_text(g, tt, fonts.chip, rgba(lighten(bc, 0.35f), alpha * 0.95f), tr,
                          StringAlignmentCenter, StringAlignmentCenter);
                taken.push_back(tr);
            }
        }
    }

    // 1.15.0: death markers on the radar.
    if (cfg.death_markers) {
        for (int i = 0; i < snap.dead_count && i < kMaxPlayers; ++i) {
            const DeadEsp& d = snap.dead[i];
            const float age = snap.curtime - d.death_time;
            if (age < 0.0f || age > kDeathMarkerSeconds) continue;
            const RadarPoint rp = radar_view_point(view, d.origin);
            if (!rp.show) continue;
            const Rgba c = d.teammate ? Rgba{120, 180, 255, 255} : Rgba{255, 120, 110, 255};
            const float fade = animate ? clamp01((kDeathMarkerSeconds - age) / 1.5f) : 1.0f;
            Pen xp(rgba(c, alpha * 0.85f * fade), 1.6f);
            xp.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            const float s = 3.2f;
            g.DrawLine(&xp, rp.x - s, rp.y - s, rp.x + s, rp.y + s);
            g.DrawLine(&xp, rp.x + s, rp.y - s, rp.x - s, rp.y + s);
            taken.push_back(EspRect{rp.x - s, rp.y - s, s * 2.0f, s * 2.0f});
        }
    }

    // 1.18.0: last seen spot for enemies hidden by the spotted-only filter.
    if (cfg.radar_last_seen && cfg.spotted_only && cfg.show_enemies) {
        for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
            const PlayerEsp& p = snap.players[i];
            if (p.teammate || p.spotted || clutch) continue;
            if (p.index < 0 || p.index >= kMaxPlayers) continue;
            const LastSeen& ls = anim.last_seen[p.index];
            if (!ls.valid) continue;
            const float age = snap.curtime - ls.time;
            if (age < 0.0f || age > kLastSeenSeconds) continue;
            const RadarPoint rp = radar_view_point(view, ls.pos);
            if (!rp.show) continue;
            const float fade = animate ? clamp01((kLastSeenSeconds - age) / 1.5f) : 1.0f;
            const Rgba c = cfg.enemy_color;
            const float dr = 3.0f;
            SolidBrush fill(rgba(c, alpha * 0.16f * fade));
            g.FillEllipse(&fill, rp.x - dr, rp.y - dr, dr * 2.0f, dr * 2.0f);
            Pen pen(rgba(c, alpha * 0.75f * fade), 1.3f);
            g.DrawEllipse(&pen, rp.x - dr, rp.y - dr, dr * 2.0f, dr * 2.0f);
            taken.push_back(EspRect{rp.x - dr, rp.y - dr, dr * 2.0f, dr * 2.0f});
        }
    }

    // Players: teammates and enemies, clamped to the rim when far away.
    struct RadarPlayer {
        const PlayerEsp* p;
        RadarPoint rp;
        Rgba color;
        float dr;
    };
    std::vector<RadarPlayer> dots;
    dots.reserve(static_cast<std::size_t>(snap.player_count));
    for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
        const PlayerEsp& p = snap.players[i];
        if (p.teammate && !cfg.show_team) continue;
        if (!p.teammate && !cfg.show_enemies) continue;
        const float pulse = (p.index >= 0 && p.index < kMaxPlayers) ? anim.sound_pulse[p.index] : 0.0f;
        if (!legit_known(p, pulse, cfg.legit_mode && !clutch)) continue;
        if (cfg.spotted_only && !p.teammate && !p.spotted && !clutch) continue;
        const RadarPoint rp = radar_view_point(view, p.origin);
        if (!rp.show) continue;
        Rgba c = p.teammate ? cfg.team_color : cfg.enemy_color;
        if (!p.teammate && cfg.spotted_color && p.spotted) {
            c = blend_color(c, cfg.visible_color, 0.65f);
        }
        dots.push_back(RadarPlayer{&p, rp, c, rp.clamped ? 2.6f : 3.6f});
    }
    // 1.12.0: names never overlap the dots.
    for (const auto& d : dots) {
        taken.push_back(EspRect{d.rp.x - d.dr - 1.0f, d.rp.y - d.dr - 1.0f, d.dr * 2.0f + 2.0f,
                                d.dr * 2.0f + 2.0f});
        // 1.25.0: the height chevron also takes its own room.
        if (cfg.radar_height) {
            const int mark = radar_height_mark(d.p->origin.z, snap.local_origin.z);
            const RadarHeightArrow ha = radar_height_arrow(d.rp, mark, d.dr);
            if (ha.show) {
                const float lx = std::min(ha.tip.x, std::min(ha.left.x, ha.right.x));
                const float rx = std::max(ha.tip.x, std::max(ha.left.x, ha.right.x));
                const float ty = std::min(ha.tip.y, ha.left.y);
                const float by = std::max(ha.tip.y, ha.left.y);
                taken.push_back(EspRect{lx - 1.0f, ty - 1.0f, rx - lx + 2.0f, by - ty + 2.0f});
            }
        }
    }
    // 1.30.0: enemy view cones on the radar.
    if (cfg.radar_enemy_fov) {
        for (const auto& d : dots) {
            const PlayerEsp& p = *d.p;
            if (p.teammate || !p.has_angles) continue;
            const float center = radar_cone_center_deg(yaw_used, p.yaw);
            const float cr = 16.0f;
            SolidBrush cone(rgba(d.color, alpha * 0.20f));
            g.FillPie(&cone, d.rp.x - cr, d.rp.y - cr, cr * 2.0f, cr * 2.0f,
                      center - kRadarEnemyFovHalfDeg, kRadarEnemyFovHalfDeg * 2.0f);
        }
    }
    for (const auto& d : dots) {
        const PlayerEsp& p = *d.p;
        const RadarPoint& rp = d.rp;
        const Rgba& c = d.color;
        const float dr = d.dr;
        if (cfg.radar_look && p.has_angles) {
            const RadarPoint tip = radar_look_tip(rp, yaw_used, p.yaw, dr + 6.0f);
            if (tip.show) {
                Pen lpen(rgba(c, alpha * 0.85f), 1.6f);
                lpen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                g.DrawLine(&lpen, rp.x, rp.y, tip.x, tip.y);
            }
        }
        const RadarArrow ra = map_mode ? RadarArrow{} : radar_edge_arrow(rp, cx, cy);
        if (ra.show) {
            // 1.24.0: clamped dots point outward like an edge arrow.
            PointF tri[3] = {PointF(ra.tip.x, ra.tip.y), PointF(ra.left.x, ra.left.y),
                             PointF(ra.right.x, ra.right.y)};
            Pen aout(Color(alpha_byte(0.72f * alpha), 0, 0, 0), 2.4f);
            aout.SetLineJoin(LineJoinRound);
            g.DrawPolygon(&aout, tri, 3);
            SolidBrush afill(rgba(c, alpha));
            g.FillPolygon(&afill, tri, 3);
        } else {
            SolidBrush dot(rgba(c, alpha));
            g.FillEllipse(&dot, rp.x - dr, rp.y - dr, dr * 2.0f, dr * 2.0f);
            Pen pen(Color(alpha_byte(0.75f * alpha), 0, 0, 0), 1.2f);
            g.DrawEllipse(&pen, rp.x - dr, rp.y - dr, dr * 2.0f, dr * 2.0f);
        }
        const int p_ring = radar_player_ring(p);
        if (p_ring != 0) {
            const Rgba rc = p_ring == 2 ? Rgba{255, 90, 90, 255}
                                        : (p_ring == 3 ? Rgba{255, 205, 74, 255}
                                                       : Rgba{255, 150, 70, 255});
            const float ring_a =
                p_ring == 3 ? alpha * arrow_pulse_alpha(anim.time, cfg.animations) : alpha * 0.9f;
            Pen rpen(rgba(rc, ring_a), p_ring == 3 ? 1.8f : 1.4f);
            const float rr = dr + (p_ring == 3 ? 3.4f : 2.4f);
            g.DrawEllipse(&rpen, rp.x - rr, rp.y - rr, rr * 2.0f, rr * 2.0f);
        }
        // 1.25.0: above / below chevron on the radar dot.
        if (cfg.radar_height) {
            const int mark = radar_height_mark(p.origin.z, snap.local_origin.z);
            const RadarHeightArrow ha = radar_height_arrow(rp, mark, dr);
            if (ha.show) {
                PointF htri[3] = {PointF(ha.tip.x, ha.tip.y), PointF(ha.left.x, ha.left.y),
                                  PointF(ha.right.x, ha.right.y)};
                Pen hout(Color(alpha_byte(0.72f * alpha), 0, 0, 0), 1.8f);
                hout.SetLineJoin(LineJoinRound);
                g.DrawPolygon(&hout, htri, 3);
                SolidBrush hfill(rgba(lighten(c, 0.30f), alpha));
                g.FillPolygon(&hfill, htri, 3);
            }
        }
        // 1.14.0: sound ping on the radar when the player makes a sound.
        // 1.26.0: works for off-screen enemies too, with a color per sound.
        if (cfg.sound_esp && p.index >= 0 && p.index < kMaxPlayers) {
            const float sp = anim.sound_pulse[p.index];
            if (sp > 0.01f) {
                const float grow = 1.0f - clamp01(sp);
                const float pr = dr + 3.0f + 12.0f * grow;
                Pen spen(rgba(sound_color(anim.sound_kind[p.index]), alpha * sp * 0.85f), 1.4f);
                g.DrawEllipse(&spen, rp.x - pr, rp.y - pr, pr * 2.0f, pr * 2.0f);
            }
        }
        const std::wstring label = radar_label_text(p, cfg.radar_names, cfg.radar_health);
        if (!label.empty() && (map_mode ? !rp.clamped : radar_name_visible(r, rp, square))) {
            const SizeF ts = measure_text(g, label, fonts.chip);
            const int first = radar_name_side(r, rp.x);
            auto collides = [&](const EspRect& box) {
                for (const EspRect& t : taken) {
                    if (radar_label_overlap(box, t)) return true;
                }
                return false;
            };
            EspRect nr = radar_name_rect_side(rp.x, rp.y, dr, ts.Width, first);
            if (collides(nr)) {
                const EspRect other = radar_name_rect_side(rp.x, rp.y, dr, ts.Width, -first);
                const bool inside =
                    other.x >= area.x + 6.0f && other.x + other.w <= area.x + area.w - 6.0f;
                nr = inside && !collides(other) ? other : EspRect{};
            }
            if (nr.w > 0.0f) {
                draw_text(g, label, fonts.chip, rgba(lighten(c, 0.35f), alpha), nr,
                          StringAlignmentNear, StringAlignmentCenter);
                taken.push_back(nr);
            }
        }
    }
    g.ResetClip();

    // North tick: north is +Y, so it sits at rel = yaw - 90 deg.
    // 1.41.0: on the full-map radar it sits at the top of the map.
    float nx = 0.0f;
    float ny = 0.0f;
    if (map_mode) {
        nx = view.map.x + view.map.w * 0.5f;
        ny = view.map.y + 8.0f;
    } else {
        const float nrel = yaw_used * kDeg2Rad - 1.5707963f;
        const float ndx = std::sin(nrel);
        const float ndy = -std::cos(nrel);
        float nrim = radius - 9.0f;
        if (square) {
            const float m = std::max(std::fabs(ndx), std::fabs(ndy));
            if (m > 0.001f) nrim = (r.w * 0.5f) / m - 12.0f;
        }
        nx = cx + ndx * nrim;
        ny = cy + ndy * nrim;
    }
    draw_text(g, L"N", fonts.chip, rgba(muted_text(cfg), alpha * 0.9f),
              EspRect{nx - 8.0f, ny - 8.0f, 16.0f, 16.0f}, StringAlignmentCenter,
              StringAlignmentCenter, false);

    // Local player arrow at the center. It points up when the radar turns
    // with the player, and turns with the yaw when north is fixed.
    // 1.41.0: on the full-map radar it sits at the local world position.
    const float rot = radar_arrow_rot(snap.local_yaw, map_mode ? false : cfg.radar_rotate) * kDeg2Rad;
    const float cr = std::cos(rot);
    const float sr = std::sin(rot);
    auto rot_pt = [&](float x, float y) {
        return PointF(local_x + x * cr - y * sr, local_y + x * sr + y * cr);
    };
    PointF tri[3] = {rot_pt(0.0f, -6.5f), rot_pt(-4.5f, 4.5f), rot_pt(4.5f, 4.5f)};
    Pen loutline(Color(alpha_byte(0.72f * alpha), 0, 0, 0), 2.6f);
    loutline.SetLineJoin(LineJoinRound);
    g.DrawPolygon(&loutline, tri, 3);
    SolidBrush lfill(rgba(cfg.text_color, alpha));
    g.FillPolygon(&lfill, tri, 3);
}

// 1.10.0: small card under the header with the players watching you.
// 1.23.0: enemy team money and alive count pill under the header.
// 1.32.0: compact player table card at the top left.
void draw_player_table(Graphics& g, const Snapshot& snap, const Config& cfg,
                       const RenderFonts& fonts, float alpha, float agent_offset) {
    if (alpha <= 0.01f) return;
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    if (rows.empty()) return;
    const int teams = player_table_team_count(rows);
    const bool stats = cfg.table_stats;
    const bool rank = cfg.table_rank;
    const float card_w = player_table_width(stats, rank);
    const float card_h = player_table_height(static_cast<int>(rows.size()), teams);
    const EspRect card{14.0f, 52.0f + agent_offset, card_w, card_h};
    const Rgba accent{111, 211, 255, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, card, 10.0f, alpha * 0.85f);
    draw_glass(g, card, 10.0f, alpha, 190.0f);
    Pen border(Color(alpha_byte((56.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{card.x + 0.5f, card.y + 0.5f, card.w - 1.0f, card.h - 1.0f},
                 10.0f);

    const float pad_x = 12.0f;
    const float title_h = 14.0f;
    const float header_h = 14.0f;
    const float row_h = 16.0f;
    // 1.39.0: UTIL and FLASH columns with stats, RANK column with table_rank.
    const float name_x = card.x + pad_x;
    const float kda_x = card.x + 114.0f;
    const float adr_x = card.x + 172.0f;
    const float hs_x = card.x + 212.0f;
    const float util_x = card.x + 252.0f;
    const float flash_x = card.x + 294.0f;
    const float mvp_x = stats ? card.x + 336.0f : card.x + 172.0f;
    const float rank_x = mvp_x + 36.0f;
    const float money_x = rank ? rank_x + 50.0f : mvp_x + 36.0f;
    const float hp_x = money_x + 62.0f;
    const float weapon_x = hp_x + 62.0f;
    const float name_w = 96.0f;
    const float kda_w = 52.0f;
    const float adr_w = 34.0f;
    const float hs_w = 34.0f;
    const float util_w = 36.0f;
    const float flash_w = 36.0f;
    const float mvp_w = 30.0f;
    const float rank_w = 44.0f;
    const float money_w = 56.0f;
    const float hp_w = 56.0f;
    const float weapon_w = 72.0f;

    const std::wstring title = L"PLAYERS";
    const std::wstring count = std::to_wstring(rows.size());
    const SizeF title_sz = measure_text(g, title, fonts.chip);
    const SizeF count_sz = measure_text(g, count, fonts.chip);
    draw_text(g, title, fonts.chip, rgba(muted, alpha),
              EspRect{name_x, card.y + 8.0f, title_sz.Width + 2.0f, title_h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    draw_text(g, count, fonts.chip, rgba(accent, alpha),
              EspRect{name_x + title_sz.Width + 6.0f, card.y + 8.0f, count_sz.Width + 2.0f, title_h},
              StringAlignmentNear, StringAlignmentCenter, false);

    const float header_y = card.y + 8.0f + title_h;
    const Color head_c = rgba(muted, alpha * 0.85f);
    // 1.43.0: numbers align to the right edge of each column.
    auto head = [&](const wchar_t* text, float x, float w, StringAlignment align) {
        draw_text(g, text, fonts.chip, head_c, EspRect{x, header_y, w, header_h}, align,
                  StringAlignmentCenter, false);
    };
    head(L"NAME", name_x, name_w, StringAlignmentNear);
    head(L"K/D/A", kda_x, kda_w, StringAlignmentFar);
    if (stats) {
        head(L"ADR", adr_x, adr_w, StringAlignmentFar);
        head(L"HS%", hs_x, hs_w, StringAlignmentFar);
        head(L"UTIL", util_x, util_w, StringAlignmentFar);
        head(L"FLASH", flash_x, flash_w, StringAlignmentFar);
    }
    head(L"MVP", mvp_x, mvp_w, StringAlignmentFar);
    if (rank) head(L"RANK", rank_x, rank_w, StringAlignmentFar);
    head(L"MONEY", money_x, money_w, StringAlignmentFar);
    head(L"HP/AR", hp_x, hp_w, StringAlignmentFar);
    head(L"WEAPON", weapon_x, weapon_w, StringAlignmentFar);
    // 1.43.0: thin divider under the header row.
    {
        Pen hsep(rgba(Rgba{255, 255, 255, 255}, alpha * 0.08f), 1.0f);
        g.DrawLine(&hsep, card.x + 8.0f, header_y + header_h, card.x + card_w - 8.0f,
                   header_y + header_h);
    }

    float y = header_y + header_h;
    int last_team = -1;
    const std::wstring bot_label = L"BOT";
    const float bot_w = measure_text(g, bot_label, fonts.chip).Width + 8.0f;
    const float bot_h = 12.0f;
    for (const PlayerTableRow& row : rows) {
        if (row.team != last_team) {
            last_team = row.team;
            const Rgba tc = player_table_team_color(row.team);
            const std::wstring label = player_table_team_label(row.team);
            const std::wstring alive =
                std::to_wstring(player_table_alive(rows, row.team)) + L" alive";
            SolidBrush dot(rgba(tc, alpha));
            g.FillEllipse(&dot, name_x, y + row_h * 0.5f - 3.0f, 6.0f, 6.0f);
            draw_text(g, label, fonts.chip, rgba(tc, alpha),
                      EspRect{name_x + 10.0f, y, 24.0f, row_h}, StringAlignmentNear,
                      StringAlignmentCenter, false);
            draw_text(g, alive, fonts.small_font, rgba(muted, alpha * 0.9f),
                      EspRect{name_x + 36.0f, y, 80.0f, row_h}, StringAlignmentNear,
                      StringAlignmentCenter, false);
            y += row_h;
        }
        if (row.local) {
            // 1.43.0: accent bar and soft fill on the local player row.
            SolidBrush hl(rgba(accent, alpha * 0.10f));
            fill_round(g, hl, EspRect{card.x + 6.0f, y, card_w - 12.0f, row_h}, 5.0f);
            SolidBrush bar(rgba(accent, alpha * 0.95f));
            fill_round(g, bar, EspRect{card.x + 6.0f, y + 2.0f, 2.0f, row_h - 4.0f}, 1.0f);
        }
        const Rgba name_color = row.local ? accent
                                          : (row.team == snap.local_team ? cfg.team_color
                                                                         : cfg.enemy_color);
        const std::wstring name = widen_ascii(row.name);
        // 1.40.0: clan tag prefix before the name.
        const std::wstring clan = player_table_clan_text(row.clan_tag);
        float name_draw_x = name_x;
        float name_draw_w = name_w;
        // 1.42.0: BOT badge at the right edge of the name column.
        if (row.is_bot) name_draw_w = std::max(0.0f, name_draw_w - bot_w - 4.0f);
        if (!clan.empty()) {
            const float clan_w = measure_text(g, clan, fonts.small_font).Width;
            if (clan_w < name_draw_w - 21.0f) {
                draw_text(g, clan, fonts.small_font, rgba(muted, alpha),
                          EspRect{name_x, y, clan_w + 2.0f, row_h}, StringAlignmentNear,
                          StringAlignmentCenter, false);
                name_draw_x = name_x + clan_w + 3.0f;
                name_draw_w = name_draw_w - clan_w - 3.0f;
            }
        }
        const std::wstring kda = player_table_kda_text(row.kills, row.deaths, row.assists);
        const std::wstring money = money_text(row.money);
        const std::wstring hp = player_table_health_text(row.health, row.armor);
        const std::wstring weapon = player_table_weapon_text(row.weapon);
        const Rgba hp_color = row.health <= 0 ? Rgba{255, 90, 90, 255}
                                              : (row.health <= 25 ? Rgba{255, 205, 74, 255}
                                                                  : cfg.text_color);
        draw_text(g, name, fonts.small_font, rgba(name_color, alpha),
                  EspRect{name_draw_x, y, name_draw_w, row_h}, StringAlignmentNear,
                  StringAlignmentCenter, true, true);
        if (row.is_bot) {
            // 1.43.0: BOT badge pill.
            const Rgba bc{150, 190, 230, 255};
            const EspRect br{name_x + name_w - bot_w, y + (row_h - bot_h) * 0.5f, bot_w, bot_h};
            SolidBrush bfill(rgba(bc, alpha * 0.16f));
            fill_round(g, bfill, br, bot_h * 0.5f);
            Pen bpen(rgba(bc, alpha * 0.45f), 1.0f);
            stroke_round(g, bpen, EspRect{br.x + 0.5f, br.y + 0.5f, br.w - 1.0f, br.h - 1.0f},
                         bot_h * 0.5f);
            draw_text(g, bot_label, fonts.chip, rgba(bc, alpha), br, StringAlignmentCenter,
                      StringAlignmentCenter, false);
        }
        draw_text(g, kda, fonts.small_font, rgba(cfg.text_color, alpha),
                  EspRect{kda_x, y, kda_w, row_h}, StringAlignmentFar, StringAlignmentCenter,
                  true, true);
        if (stats) {
            const std::wstring adr = player_table_adr_text(row.damage, row.rounds);
            const std::wstring hs = player_table_hs_text(row.kills, row.headshots);
            draw_text(g, adr, fonts.small_font, rgba(cfg.text_color, alpha),
                      EspRect{adr_x, y, adr_w, row_h}, StringAlignmentFar, StringAlignmentCenter,
                      true, true);
            draw_text(g, hs, fonts.small_font, rgba(muted, alpha),
                      EspRect{hs_x, y, hs_w, row_h}, StringAlignmentFar, StringAlignmentCenter,
                      true, true);
            draw_text(g, player_table_util_text(row.utility_damage), fonts.small_font,
                      rgba(muted, alpha), EspRect{util_x, y, util_w, row_h},
                      StringAlignmentFar, StringAlignmentCenter, true, true);
            draw_text(g, player_table_flash_text(row.enemies_flashed), fonts.small_font,
                      rgba(muted, alpha), EspRect{flash_x, y, flash_w, row_h},
                      StringAlignmentFar, StringAlignmentCenter, true, true);
        }
        draw_text(g, player_table_mvp_text(row.mvps), fonts.small_font, rgba(muted, alpha),
                  EspRect{mvp_x, y, mvp_w, row_h}, StringAlignmentFar, StringAlignmentCenter,
                  true, true);
        if (rank) {
            draw_text(g, player_table_rank_text(row.rank_type, row.ranking),
                      fonts.small_font, rgba(player_table_rank_color(row.rank_type), alpha),
                      EspRect{rank_x, y, rank_w, row_h}, StringAlignmentFar,
                      StringAlignmentCenter, true, true);
        }
        draw_text(g, money, fonts.small_font, rgba(muted, alpha),
                  EspRect{money_x, y, money_w, row_h}, StringAlignmentFar, StringAlignmentCenter,
                  true, true);
        draw_text(g, hp, fonts.small_font, rgba(hp_color, alpha),
                  EspRect{hp_x, y, hp_w, row_h}, StringAlignmentFar, StringAlignmentCenter,
                  true, true);
        draw_text(g, weapon, fonts.small_font, rgba(muted, alpha),
                  EspRect{weapon_x, y, weapon_w, row_h}, StringAlignmentFar,
                  StringAlignmentCenter, true, true);
        y += row_h;
    }
}

void draw_economy_pill(Graphics& g, const Snapshot& snap, const Config& cfg, const RenderFonts& fonts,
                       float alpha, float agent_offset) {
    if (alpha <= 0.01f) return;
    const EnemyEconomy eco = enemy_economy(snap);
    const EnemyBuy buy = enemy_buy(eco.money, eco.alive);
    const std::wstring title = L"ENEMY";
    const std::wstring money = money_text(eco.money);
    const std::wstring sep = L"\u00B7";
    const std::wstring alive = std::to_wstring(eco.alive) + L" alive";
    const SizeF title_sz = measure_text(g, title, fonts.chip);
    const SizeF money_sz = measure_text(g, money, fonts.chip);
    const SizeF sep_sz = measure_text(g, sep, fonts.chip);
    const SizeF alive_sz = measure_text(g, alive, fonts.small_font);
    const SizeF buy_sz = buy.show ? measure_text(g, buy.label, fonts.chip) : SizeF(0.0f, 0.0f);
    // 1.35.0: loss bonus the enemy team gets if they lose this round.
    const std::wstring loss = loss_bonus_text(enemy_loss_counter(snap));
    const SizeF loss_sz = loss.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, loss, fonts.chip);
    // 1.36.0: total gear value of the alive enemies.
    const std::wstring gear = enemy_gear_text(eco.gear, eco.have_gear);
    const SizeF gear_sz = gear.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, gear, fonts.chip);
    // 1.37.0: cash the enemy team spent this round.
    const std::wstring spent = enemy_spent_text(eco.spent, eco.have_spent);
    const SizeF spent_sz = spent.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, spent, fonts.chip);
    const float pad_x = 11.0f;
    const float h = 28.0f;
    const float r = h * 0.5f;
    const float dot = 6.0f;
    const float gap = 7.0f;
    const float w = pad_x + dot + gap + title_sz.Width + gap + money_sz.Width + gap + sep_sz.Width +
                    gap + alive_sz.Width +
                    (gear.empty() ? 0.0f : gap + sep_sz.Width + gap + gear_sz.Width) +
                    (spent.empty() ? 0.0f : gap + sep_sz.Width + gap + spent_sz.Width) +
                    (buy.show ? gap + sep_sz.Width + gap + buy_sz.Width : 0.0f) +
                    (loss.empty() ? 0.0f : gap + sep_sz.Width + gap + loss_sz.Width) + pad_x;
    const EspRect pill{14.0f, player_table_bottom(snap, cfg.player_table) + agent_offset, w, h};
    const Rgba amber{255, 205, 74, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, pill, r, alpha * 0.85f);
    draw_glass(g, pill, r, alpha, 190.0f);
    Pen border(Color(alpha_byte((56.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f}, r);

    const float cy = pill.y + h * 0.5f;
    float cx = pill.x + pad_x;
    SolidBrush dotb(rgba(amber, alpha));
    g.FillEllipse(&dotb, cx, cy - dot * 0.5f, dot, dot);
    cx += dot + gap;
    draw_text(g, title, fonts.chip, rgba(muted, alpha),
              EspRect{cx, pill.y, title_sz.Width + 2.0f, h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    cx += title_sz.Width + gap;
    draw_text(g, money, fonts.chip, rgba(amber, alpha),
              EspRect{cx, pill.y, money_sz.Width + 2.0f, h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    cx += money_sz.Width + gap;
    draw_text(g, sep, fonts.chip, rgba(muted, alpha),
              EspRect{cx, pill.y, sep_sz.Width + 2.0f, h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    cx += sep_sz.Width + gap;
    draw_text(g, alive, fonts.small_font, rgba(cfg.text_color, alpha),
              EspRect{cx, pill.y, alive_sz.Width + 2.0f, h}, StringAlignmentNear,
              StringAlignmentCenter);
    cx += alive_sz.Width;
    if (!gear.empty()) {
        cx += gap;
        draw_text(g, sep, fonts.chip, rgba(muted, alpha),
                  EspRect{cx, pill.y, sep_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += sep_sz.Width + gap;
        draw_text(g, gear, fonts.chip, rgba(Rgba{150, 220, 255, 255}, alpha),
                  EspRect{cx, pill.y, gear_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += gear_sz.Width;
    }
    if (!spent.empty()) {
        cx += gap;
        draw_text(g, sep, fonts.chip, rgba(muted, alpha),
                  EspRect{cx, pill.y, sep_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += sep_sz.Width + gap;
        draw_text(g, spent, fonts.chip, rgba(Rgba{186, 170, 255, 255}, alpha),
                  EspRect{cx, pill.y, spent_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += spent_sz.Width;
    }
    if (buy.show) {
        cx += gap;
        draw_text(g, sep, fonts.chip, rgba(muted, alpha),
                  EspRect{cx, pill.y, sep_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += sep_sz.Width + gap;
        // 1.24.0: likely next buy of the enemy team.
        draw_text(g, buy.label, fonts.chip, rgba(buy.color, alpha),
                  EspRect{cx, pill.y, buy_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += buy_sz.Width;
    }
    if (!loss.empty()) {
        cx += gap;
        draw_text(g, sep, fonts.chip, rgba(muted, alpha),
                  EspRect{cx, pill.y, sep_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += sep_sz.Width + gap;
        draw_text(g, loss, fonts.chip, rgba(Rgba{169, 199, 232, 255}, alpha),
                  EspRect{cx, pill.y, loss_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
    }
}

// 1.35.0: enemy utility pill under the economy pill. Counts the grenades
// held by the enemies still alive: HE, flash, smoke, molotov and decoy.
void draw_team_utility_pill(Graphics& g, const Snapshot& snap, const Config& cfg,
                            const RenderFonts& fonts, float alpha, float agent_offset) {
    if (alpha <= 0.01f) return;
    const TeamUtility util = team_utility(snap);
    if (util.alive <= 0) return;
    EquipKind kinds[5];
    int counts[5]{};
    const int n = team_utility_items(util, kinds, counts);
    const std::wstring title = L"ENEMY UTIL";
    const std::wstring none = L"NONE";
    const SizeF title_sz = measure_text(g, title, fonts.chip);
    const SizeF none_sz = n == 0 ? measure_text(g, none, fonts.small_font) : SizeF(0.0f, 0.0f);
    const float pad_x = 11.0f;
    const float h = 28.0f;
    const float r = h * 0.5f;
    const float dot = 6.0f;
    const float gap = 7.0f;
    const float icon_r = 5.2f;
    const float icon_d = icon_r * 2.0f;
    const float icon_gap = 5.0f;
    const float item_gap = 9.0f;
    std::wstring count_text[5];
    SizeF count_sz[5]{};
    float items_w = 0.0f;
    if (n == 0) {
        items_w = none_sz.Width;
    } else {
        for (int i = 0; i < n; ++i) {
            count_text[i] = team_utility_count_text(counts[i]);
            count_sz[i] = measure_text(g, count_text[i], fonts.small_font);
            items_w += icon_d + icon_gap + count_sz[i].Width;
            if (i + 1 < n) items_w += item_gap;
        }
    }
    const float w = pad_x + dot + gap + title_sz.Width + gap + items_w + pad_x;
    const float y = player_table_bottom(snap, cfg.player_table) + agent_offset +
                    (cfg.enemy_economy ? 34.0f : 0.0f);
    const EspRect pill{14.0f, y, w, h};
    const Rgba accent{150, 220, 255, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, pill, r, alpha * 0.85f);
    draw_glass(g, pill, r, alpha, 190.0f);
    Pen border(Color(alpha_byte((56.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f}, r);

    const float cy = pill.y + h * 0.5f;
    float cx = pill.x + pad_x;
    SolidBrush dotb(rgba(accent, alpha));
    g.FillEllipse(&dotb, cx, cy - dot * 0.5f, dot, dot);
    cx += dot + gap;
    draw_text(g, title, fonts.chip, rgba(muted, alpha),
              EspRect{cx, pill.y, title_sz.Width + 2.0f, h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    cx += title_sz.Width + gap;
    if (n == 0) {
        draw_text(g, none, fonts.small_font, rgba(muted, alpha * 0.9f),
                  EspRect{cx, pill.y, none_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter);
        return;
    }
    for (int i = 0; i < n; ++i) {
        const Rgba c = equipment_color(kinds[i]);
        draw_world_icon(g, equip_world_kind(kinds[i]), cx + icon_r, cy, icon_r, c, alpha);
        cx += icon_d + icon_gap;
        draw_text(g, count_text[i], fonts.small_font, rgba(cfg.text_color, alpha),
                  EspRect{cx, pill.y, count_sz[i].Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter);
        cx += count_sz[i].Width + item_gap;
    }
}

// 1.35.0: round damage pill at the bottom center, above the movement HUD
// when it is on. Shows the damage, kills and headshot kills of this round.
void draw_round_damage_pill(Graphics& g, const Snapshot& snap, const Config& cfg,
                            const EspAnimator& anim, const RenderFonts& fonts, float W, float H,
                            float alpha) {
    if (alpha <= 0.01f) return;
    if (!snap.has_local || snap.local_round_damage < 0.0f) return;
    const std::wstring title = L"ROUND DMG";
    const std::wstring value = round_damage_value_text(snap.local_round_damage);
    const std::wstring kills = round_damage_kills_text(snap.local_round_kills);
    const std::wstring hs = round_damage_hs_text(snap.local_round_kills, snap.local_round_hs);
    const std::wstring sep = L"\u00B7";
    const SizeF title_sz = measure_text(g, title, fonts.chip);
    const SizeF value_sz = measure_text(g, value, fonts.chip);
    const SizeF kills_sz = kills.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, kills, fonts.small_font);
    const SizeF hs_sz = hs.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, hs, fonts.small_font);
    const SizeF sep_sz = measure_text(g, sep, fonts.chip);
    const float pad_x = 11.0f;
    const float h = 28.0f;
    const float r = h * 0.5f;
    const float dot = 6.0f;
    const float gap = 7.0f;
    float w = pad_x + dot + gap + title_sz.Width + gap + value_sz.Width;
    if (!kills.empty()) w += gap + sep_sz.Width + gap + kills_sz.Width;
    if (!hs.empty()) w += gap + sep_sz.Width + gap + hs_sz.Width;
    w += pad_x;
    const float speed_h = jump_stats_show(anim.jump_airborne, anim.jump_hold) ? 114.0f : 96.0f;
    const float y = H - 22.0f - (cfg.movement_hud ? speed_h + 8.0f : 0.0f) - h;
    const EspRect pill{W * 0.5f - w * 0.5f, y, w, h};
    const Rgba accent{255, 166, 96, 255};
    const Rgba amber{255, 205, 74, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, pill, r, alpha * 0.85f);
    draw_glass(g, pill, r, alpha, 190.0f);
    Pen border(Color(alpha_byte((56.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{pill.x + 0.5f, pill.y + 0.5f, pill.w - 1.0f, pill.h - 1.0f}, r);

    const float cy = pill.y + h * 0.5f;
    float cx = pill.x + pad_x;
    SolidBrush dotb(rgba(accent, alpha));
    g.FillEllipse(&dotb, cx, cy - dot * 0.5f, dot, dot);
    cx += dot + gap;
    draw_text(g, title, fonts.chip, rgba(muted, alpha),
              EspRect{cx, pill.y, title_sz.Width + 2.0f, h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    cx += title_sz.Width + gap;
    draw_text(g, value, fonts.chip, rgba(cfg.text_color, alpha),
              EspRect{cx, pill.y, value_sz.Width + 2.0f, h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    cx += value_sz.Width + gap;
    if (!kills.empty()) {
        draw_text(g, sep, fonts.chip, rgba(muted, alpha),
                  EspRect{cx, pill.y, sep_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += sep_sz.Width + gap;
        draw_text(g, kills, fonts.small_font, rgba(amber, alpha),
                  EspRect{cx, pill.y, kills_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter);
        cx += kills_sz.Width + gap;
    }
    if (!hs.empty()) {
        draw_text(g, sep, fonts.chip, rgba(muted, alpha),
                  EspRect{cx, pill.y, sep_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        cx += sep_sz.Width + gap;
        draw_text(g, hs, fonts.small_font, rgba(muted, alpha),
                  EspRect{cx, pill.y, hs_sz.Width + 2.0f, h}, StringAlignmentNear,
                  StringAlignmentCenter);
    }
}

void draw_spectators(Graphics& g, const Snapshot& snap, const Config& cfg, const RenderFonts& fonts,
                     float alpha, float time, bool animate, float agent_offset) {
    if (alpha <= 0.01f || snap.spectator_count <= 0) return;
    const float pad_x = 10.0f;
    const float pad_y = 8.0f;
    const float title_h = 14.0f;
    const float row_h = 15.0f;
    const int max_rows = 5;
    const int shown = std::min(snap.spectator_count, max_rows);
    const int extra = snap.spectator_count - shown;
    const std::wstring title = L"SPECTATORS";
    const std::wstring count = std::to_wstring(snap.spectator_count);
    const SizeF title_sz = measure_text(g, title, fonts.chip);
    const SizeF count_sz = measure_text(g, count, fonts.chip);
    const float eye_w = 12.0f;
    const float title_w = eye_w + 5.0f + title_sz.Width + 6.0f + count_sz.Width;
    float name_w = 0.0f;
    for (int i = 0; i < shown; ++i) {
        float row_w = measure_text(g, widen_ascii(snap.spectators[i]), fonts.small_font).Width;
        if (cfg.spectator_mode) {
            const std::wstring mt = spectator_mode_text(snap.spectator_mode[i]);
            if (!mt.empty()) row_w += 8.0f + measure_text(g, mt, fonts.small_font).Width;
        }
        name_w = std::max(name_w, row_w);
    }
    std::wstring more;
    if (extra > 0) {
        more = L"+" + std::to_wstring(extra) + L" more";
        name_w = std::max(name_w, measure_text(g, more, fonts.small_font).Width);
    }
    const float inner_w = std::clamp(std::max(title_w, name_w), 96.0f, 260.0f);
    const float w = inner_w + pad_x * 2.0f;
    const int rows = shown + (extra > 0 ? 1 : 0);
    const float h = pad_y * 2.0f + title_h + static_cast<float>(rows) * row_h;
    const float table_offset = player_table_bottom(snap, cfg.player_table) - 52.0f;
    const EspRect card{14.0f, spectators_card_top(cfg.enemy_economy) + table_offset + agent_offset,
                       w, h};

    draw_shadow(g, card, 10.0f, alpha * 0.85f);
    draw_glass(g, card, 10.0f, alpha, 190.0f);
    Pen border(Color(alpha_byte((56.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, border, EspRect{card.x + 0.5f, card.y + 0.5f, card.w - 1.0f, card.h - 1.0f}, 10.0f);

    const Rgba amber{255, 205, 74, 255};
    const Rgba muted = muted_text(cfg);
    const float pulse = animate ? 0.5f + 0.5f * std::sin(time * 3.0f) : 0.5f;
    const float ex = card.x + pad_x + eye_w * 0.5f;
    const float ey = card.y + pad_y + title_h * 0.5f;
    Pen eye(rgba(amber, alpha * (0.75f + 0.25f * pulse)), 1.3f);
    g.DrawEllipse(&eye, ex - 5.5f, ey - 3.4f, 11.0f, 6.8f);
    SolidBrush pupil(rgba(amber, alpha));
    g.FillEllipse(&pupil, ex - 2.0f, ey - 2.0f, 4.0f, 4.0f);

    const float tx = card.x + pad_x + eye_w + 5.0f;
    draw_text(g, title, fonts.chip, rgba(muted, alpha),
              EspRect{tx, card.y + pad_y, title_sz.Width + 2.0f, title_h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    draw_text(g, count, fonts.chip, rgba(amber, alpha),
              EspRect{tx + title_sz.Width + 6.0f, card.y + pad_y, count_sz.Width + 2.0f, title_h},
              StringAlignmentNear, StringAlignmentCenter, false);

    float y = card.y + pad_y + title_h;
    for (int i = 0; i < shown; ++i) {
        const std::wstring name = widen_ascii(snap.spectators[i]);
        const std::wstring mt = cfg.spectator_mode ? spectator_mode_text(snap.spectator_mode[i]) : L"";
        const float mw = mt.empty() ? 0.0f : measure_text(g, mt, fonts.small_font).Width;
        const float name_room = inner_w - (mw > 0.0f ? mw + 8.0f : 0.0f);
        draw_text(g, name, fonts.small_font, rgba(cfg.text_color, alpha),
                  EspRect{card.x + pad_x, y, name_room, row_h}, StringAlignmentNear,
                  StringAlignmentCenter, true, true);
        if (mw > 0.0f) {
            draw_text(g, mt, fonts.small_font, rgba(muted, alpha),
                      EspRect{card.x + pad_x + inner_w - mw, y, mw + 1.0f, row_h},
                      StringAlignmentFar, StringAlignmentCenter, false);
        }
        y += row_h;
    }
    if (extra > 0) {
        draw_text(g, more, fonts.small_font, rgba(muted, alpha),
                  EspRect{card.x + pad_x, y, inner_w, row_h}, StringAlignmentNear,
                  StringAlignmentCenter, false);
    }
}

// 1.25.0: crosshair hitmarker. A white X for a hit, red for a kill.
void draw_hitmarker(Graphics& g, float W, float H, bool kill, float age) {
    const float a = hitmarker_alpha(age);
    if (a <= 0.01f) return;
    const float spread = hitmarker_spread(age) * (kill ? 1.12f : 1.0f);
    const float inner = 4.6f * spread;
    const float outer = 11.5f * spread;
    const float cx = W * 0.5f;
    const float cy = H * 0.5f;
    const Rgba c = hitmarker_color(kill);
    auto stroke = [&](const Pen& pen) {
        g.DrawLine(&pen, cx + inner, cy + inner, cx + outer, cy + outer);
        g.DrawLine(&pen, cx - inner, cy + inner, cx - outer, cy + outer);
        g.DrawLine(&pen, cx + inner, cy - inner, cx + outer, cy - outer);
        g.DrawLine(&pen, cx - inner, cy - inner, cx - outer, cy - outer);
    };
    Pen outline(Color(alpha_byte(0.62f * a), 0, 0, 0), 4.4f);
    outline.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    stroke(outline);
    Pen core(rgba(c, a), 2.0f);
    core.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    stroke(core);
}

// 1.25.0: movement HUD at the bottom center: big speed digits and a 3 s graph.
void draw_speed_hud(Graphics& g, const EspAnimator& anim, const Config& cfg,
                    const RenderFonts& fonts, float W, float H, float alpha) {
    if (alpha <= 0.01f) return;
    const float card_w = 252.0f;
    const bool show_jump = jump_stats_show(anim.jump_airborne, anim.jump_hold);
    const float card_h = show_jump ? 114.0f : 96.0f;
    const float x = W * 0.5f - card_w * 0.5f;
    const float y = H - 22.0f - card_h;
    const EspRect card{x, y, card_w, card_h};
    const Rgba accent{111, 211, 255, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, card, 12.0f, alpha * 0.9f);
    draw_glass(g, card, 12.0f, alpha, 198.0f);
    Pen border(rgba(accent, alpha * 0.42f), 1.2f);
    stroke_round(g, border, EspRect{x + 0.6f, y + 0.6f, card_w - 1.2f, card_h - 1.2f}, 12.0f);

    const std::wstring digits = speed_digits(anim.local_speed);
    const std::wstring unit = L"u/s";
    const SizeF ds = measure_text(g, digits, fonts.bomb_time);
    draw_text(g, digits, fonts.bomb_time, rgba(cfg.text_color, alpha),
              EspRect{x + 14.0f, y + 8.0f, ds.Width + 2.0f, 30.0f}, StringAlignmentNear,
              StringAlignmentCenter);
    draw_text(g, unit, fonts.small_font, rgba(muted, alpha),
              EspRect{x + 16.0f + ds.Width, y + 16.0f, 40.0f, 22.0f}, StringAlignmentNear,
              StringAlignmentCenter);
    const std::wstring title = L"SPEED";
    const SizeF ts = measure_text(g, title, fonts.chip);
    const std::wstring win = L"3 s";
    const SizeF ws = measure_text(g, win, fonts.chip);
    const float right = x + card_w - 14.0f;
    draw_text(g, win, fonts.chip, rgba(muted, alpha * 0.9f),
              EspRect{right - ws.Width - 2.0f, y + 10.0f, ws.Width + 2.0f, 16.0f},
              StringAlignmentFar, StringAlignmentCenter, false);
    draw_text(g, title, fonts.chip, rgba(accent, alpha * 0.9f),
              EspRect{right - ws.Width - 8.0f - ts.Width - 2.0f, y + 10.0f, ts.Width + 2.0f, 16.0f},
              StringAlignmentFar, StringAlignmentCenter, false);

    if (show_jump) {
        const std::wstring takeoff = jump_takeoff_text(anim.jump_takeoff_speed);
        const std::wstring gain = L"GAIN " + jump_gain_text(anim.jump_gain);
        const Rgba gain_color = jump_gain_color(anim.jump_gain);
        draw_text(g, takeoff, fonts.chip, rgba(muted, alpha * 0.95f),
                  EspRect{x + 14.0f, y + 38.0f, 120.0f, 16.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        draw_text(g, gain, fonts.chip, rgba(gain_color, alpha),
                  EspRect{right - 100.0f, y + 38.0f, 100.0f, 16.0f}, StringAlignmentFar,
                  StringAlignmentCenter, false);
    }

    const float gx = x + 14.0f;
    const float gy = show_jump ? y + 58.0f : y + 44.0f;
    const float gw = card_w - 28.0f;
    const float gh = card_h - (gy - y) - 12.0f;
    const EspRect graph{gx, gy, gw, gh};
    SolidBrush gbg(Color(alpha_byte(0.30f * alpha), 8, 10, 16));
    fill_round(g, gbg, graph, 7.0f);
    Pen gborder(Color(alpha_byte((36.0f / 255.0f) * alpha), 255, 255, 255), 1.0f);
    stroke_round(g, gborder, EspRect{gx + 0.5f, gy + 0.5f, gw - 1.0f, gh - 1.0f}, 7.0f);

    const int n = std::min(anim.speed_graph_count, kSpeedSamples);
    if (n > 0) {
        const float top = speed_graph_top(anim.speed_graph, n);
        const float dx = gw / static_cast<float>(kSpeedSamples);
        auto px_for = [&](int i) {
            const int age_index = n - 1 - i;
            return gx + gw - dx * 0.5f - static_cast<float>(age_index) * dx;
        };
        auto py_for = [&](float v) {
            const float f = clamp01(v / top);
            return gy + gh - 2.0f - f * (gh - 4.0f);
        };
        if (n >= 2) {
            PointF pts[kSpeedSamples]{};
            for (int i = 0; i < n; ++i) pts[i] = PointF(px_for(i), py_for(anim.speed_graph[i]));
            PointF poly[kSpeedSamples + 2]{};
            for (int i = 0; i < n; ++i) poly[i] = pts[i];
            poly[n] = PointF(pts[n - 1].X, gy + gh - 1.0f);
            poly[n + 1] = PointF(pts[0].X, gy + gh - 1.0f);
            LinearGradientBrush fill(PointF(0.0f, gy), PointF(0.0f, gy + gh),
                                     Color(alpha_byte(0.32f * alpha), accent.r, accent.g, accent.b),
                                     Color(alpha_byte(0.02f * alpha), accent.r, accent.g, accent.b));
            g.FillPolygon(&fill, poly, n + 2);
            Pen line(rgba(accent, alpha * 0.95f), 1.8f);
            line.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            g.DrawLines(&line, pts, n);
        }
        const float lx = px_for(n - 1);
        const float ly = py_for(anim.speed_graph[n - 1]);
        SolidBrush ld(rgba(Rgba{235, 248, 255, 255}, alpha));
        g.FillEllipse(&ld, lx - 2.6f, ly - 2.6f, 5.2f, 5.2f);
        Pen lo(rgba(accent, alpha * 0.9f), 1.4f);
        g.DrawEllipse(&lo, lx - 3.4f, ly - 3.4f, 6.8f, 6.8f);
    }
}

// 1.27.0: bottom-left card with the enemies you just heard.
void draw_heard_list(Graphics& g, const EspAnimator& anim, const Config& cfg, const RenderFonts& fonts,
                     float H, float alpha) {
    if (alpha <= 0.01f) return;
    int order[kMaxPlayers]{};
    int count = 0;
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (anim.heard_active[i]) order[count++] = i;
    }
    if (count == 0) return;
    for (int i = 1; i < count; ++i) {
        const int key = order[i];
        const float key_age = anim.heard_age[key];
        int j = i - 1;
        while (j >= 0 && anim.heard_age[order[j]] > key_age) {
            order[j + 1] = order[j];
            --j;
        }
        order[j + 1] = key;
    }
    const int shown = std::min(count, kHeardListMaxRows);
    const int extra = count - shown;
    const float pad_x = 10.0f;
    const float pad_y = 8.0f;
    const float title_h = 14.0f;
    const float row_h = 16.0f;
    const float dot = 6.0f;
    const float gap = 6.0f;
    const float col_gap = 7.0f;
    const std::wstring title = L"HEARD";
    const std::wstring count_text = std::to_wstring(count);
    const SizeF title_sz = measure_text(g, title, fonts.chip);
    const SizeF count_sz = measure_text(g, count_text, fonts.chip);
    const float icon_w = 12.0f;
    const float title_w = icon_w + 5.0f + title_sz.Width + 6.0f + count_sz.Width;
    float name_w = 0.0f;
    float kind_w = 0.0f;
    float dist_w = 0.0f;
    float ago_w = 0.0f;
    std::wstring names[kHeardListMaxRows];
    std::wstring kinds[kHeardListMaxRows];
    std::wstring dists[kHeardListMaxRows];
    std::wstring agos[kHeardListMaxRows];
    for (int i = 0; i < shown; ++i) {
        const int idx = order[i];
        names[i] = anim.heard_name[idx][0] != '\0' ? widen_ascii(anim.heard_name[idx]) : L"?";
        if (names[i].size() > 14) names[i] = names[i].substr(0, 13) + L"\u2026";
        kinds[i] = heard_kind_label(anim.heard_kind[idx]);
        dists[i] = heard_distance_text(anim.heard_dist[idx]);
        agos[i] = heard_time_text(anim.heard_age[idx]);
        name_w = std::max(name_w, measure_text(g, names[i], fonts.small_font).Width);
        kind_w = std::max(kind_w, measure_text(g, kinds[i], fonts.chip).Width);
        dist_w = std::max(dist_w, measure_text(g, dists[i], fonts.small_font).Width);
        ago_w = std::max(ago_w, measure_text(g, agos[i], fonts.small_font).Width);
    }
    const float row_w = dot + gap + name_w + col_gap + kind_w + col_gap + dist_w + col_gap + ago_w;
    std::wstring more;
    if (extra > 0) {
        more = L"+" + std::to_wstring(extra) + L" more";
        name_w = std::max(name_w, measure_text(g, more, fonts.small_font).Width);
    }
    const float inner_w = std::clamp(std::max(title_w, std::max(row_w, name_w)), 132.0f, 300.0f);
    const float w = inner_w + pad_x * 2.0f;
    const int rows = shown + (extra > 0 ? 1 : 0);
    const float h = pad_y * 2.0f + title_h + static_cast<float>(rows) * row_h;
    const EspRect card{14.0f, H - 14.0f - h, w, h};
    const Rgba accent{150, 220, 255, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, card, 10.0f, alpha * 0.85f);
    draw_glass(g, card, 10.0f, alpha, 190.0f);
    Pen border(rgba(accent, alpha * 0.35f), 1.0f);
    stroke_round(g, border, EspRect{card.x + 0.5f, card.y + 0.5f, card.w - 1.0f, card.h - 1.0f}, 10.0f);

    const float cx0 = card.x + pad_x;
    const float ty = card.y + pad_y;
    const float bar_cy = ty + title_h * 0.5f;
    const float bar_h[3] = {5.0f, 9.0f, 6.0f};
    Pen bar(rgba(accent, alpha * 0.95f), 1.8f);
    bar.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    for (int i = 0; i < 3; ++i) {
        const float bx = cx0 + 2.0f + static_cast<float>(i) * 3.6f;
        g.DrawLine(&bar, bx, bar_cy - bar_h[i] * 0.5f, bx, bar_cy + bar_h[i] * 0.5f);
    }
    draw_text(g, title, fonts.chip, rgba(accent, alpha * 0.95f),
              EspRect{cx0 + icon_w + 5.0f, ty, title_sz.Width + 2.0f, title_h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    draw_text(g, count_text, fonts.chip, rgba(muted, alpha * 0.9f),
              EspRect{cx0 + icon_w + 5.0f + title_sz.Width + 6.0f, ty, count_sz.Width + 2.0f, title_h},
              StringAlignmentNear, StringAlignmentCenter, false);

    float ry = ty + title_h;
    for (int i = 0; i < shown; ++i) {
        const int idx = order[i];
        const float row_a = alpha * heard_row_alpha(anim.heard_age[idx]);
        if (row_a <= 0.01f) {
            ry += row_h;
            continue;
        }
        const Rgba sc = sound_color(anim.heard_kind[idx]);
        const float cy = ry + row_h * 0.5f;
        SolidBrush db(rgba(sc, row_a));
        g.FillEllipse(&db, cx0, cy - dot * 0.5f, dot, dot);
        float x = cx0 + dot + gap;
        draw_text(g, names[i], fonts.small_font, rgba(cfg.text_color, row_a),
                  EspRect{x, ry, name_w + 2.0f, row_h}, StringAlignmentNear, StringAlignmentCenter);
        x += name_w + col_gap;
        draw_text(g, kinds[i], fonts.chip, rgba(sc, row_a),
                  EspRect{x, ry, kind_w + 2.0f, row_h}, StringAlignmentNear, StringAlignmentCenter, false);
        x += kind_w + col_gap;
        draw_text(g, dists[i], fonts.small_font, rgba(muted, row_a),
                  EspRect{x, ry, dist_w + 2.0f, row_h}, StringAlignmentNear, StringAlignmentCenter, false);
        x += dist_w + col_gap;
        draw_text(g, agos[i], fonts.small_font, rgba(muted, row_a),
                  EspRect{x, ry, ago_w + 2.0f, row_h}, StringAlignmentNear, StringAlignmentCenter, false);
        ry += row_h;
    }
    if (extra > 0) {
        draw_text(g, more, fonts.small_font, rgba(muted, alpha * 0.9f),
                  EspRect{cx0, ry, inner_w + 2.0f, row_h}, StringAlignmentNear, StringAlignmentCenter, false);
    }
}

// 1.36.0: persistent kill feed card. Newest kill first, up to 5 rows:
// killer, streak, weapon icon and name, victim, HS tag and age.
void draw_kill_feed(Graphics& g, const EspAnimator& anim, const Config& cfg, const RenderFonts& fonts,
                    float W, float alpha) {
    if (alpha <= 0.01f || anim.kill_count <= 0) return;
    const int shown = std::min(anim.kill_count, kKillFeedMax);
    const float pad_x = 10.0f;
    const float pad_y = 8.0f;
    const float title_h = 14.0f;
    const float row_h = 18.0f;
    const float dot = 6.0f;
    const float gap = 6.0f;
    const float col_gap = 8.0f;
    const float icon_r = 5.0f;
    const float icon_d = icon_r * 2.0f;
    const float icon_gap = 4.0f;
    const std::wstring title = L"KILLS";
    const std::wstring count_text = std::to_wstring(shown);
    const SizeF title_sz = measure_text(g, title, fonts.chip);
    const SizeF count_sz = measure_text(g, count_text, fonts.chip);
    const float icon_w = 12.0f;
    const float title_w = icon_w + 5.0f + title_sz.Width + 6.0f + count_sz.Width;

    std::wstring streaks[kKillFeedMax];
    std::wstring weapons[kKillFeedMax];
    std::wstring ages[kKillFeedMax];
    float killer_w = 0.0f;
    float weapon_w = 0.0f;
    float victim_w = 0.0f;
    float hs_w = 0.0f;
    float age_w = 0.0f;
    bool any_weapon = false;
    bool any_hs = false;
    for (int i = 0; i < shown; ++i) {
        const KillFeedEntry& e = anim.kills[i];
        streaks[i] = kill_feed_streak_text(e.streak);
        weapons[i] = e.weapon;
        ages[i] = kill_feed_age_text(e.age);
        float kw = measure_text(g, e.killer, fonts.chip).Width;
        if (!streaks[i].empty()) {
            kw += 4.0f + measure_text(g, streaks[i], fonts.small_font).Width;
        }
        killer_w = std::max(killer_w, kw);
        if (!weapons[i].empty()) {
            any_weapon = true;
            weapon_w = std::max(weapon_w, icon_d + icon_gap +
                                               measure_text(g, weapons[i], fonts.small_font).Width);
        }
        victim_w = std::max(victim_w, measure_text(g, e.victim, fonts.chip).Width);
        if (e.headshot) {
            any_hs = true;
            hs_w = std::max(hs_w, measure_text(g, L"HS", fonts.chip).Width);
        }
        age_w = std::max(age_w, measure_text(g, ages[i], fonts.small_font).Width);
    }
    float row_w = dot + gap + killer_w;
    if (any_weapon) row_w += gap + weapon_w;
    row_w += gap + victim_w;
    if (any_hs) row_w += gap + hs_w;
    row_w += col_gap + age_w;
    const float inner_w = std::clamp(std::max(title_w, row_w), 170.0f, 340.0f);
    const float w = inner_w + pad_x * 2.0f;
    const float h = pad_y * 2.0f + title_h + static_cast<float>(shown) * row_h;
    const EspRect card{W - 14.0f - w, kill_feed_top(cfg.radar, cfg.radar_size), w, h};
    const Rgba accent{255, 120, 110, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, card, 10.0f, alpha * 0.85f);
    draw_glass(g, card, 10.0f, alpha, 190.0f);
    Pen border(rgba(accent, alpha * 0.35f), 1.0f);
    stroke_round(g, border, EspRect{card.x + 0.5f, card.y + 0.5f, card.w - 1.0f, card.h - 1.0f}, 10.0f);

    const float cx0 = card.x + pad_x;
    const float ty = card.y + pad_y;
    const float bar_cy = ty + title_h * 0.5f;
    Pen bar(rgba(accent, alpha * 0.95f), 1.8f);
    bar.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawLine(&bar, cx0 + 2.0f, bar_cy, cx0 + 10.0f, bar_cy);
    g.DrawLine(&bar, cx0 + 6.0f, bar_cy - 4.0f, cx0 + 6.0f, bar_cy + 4.0f);
    draw_text(g, title, fonts.chip, rgba(accent, alpha * 0.95f),
              EspRect{cx0 + icon_w + 5.0f, ty, title_sz.Width + 2.0f, title_h}, StringAlignmentNear,
              StringAlignmentCenter, false);
    draw_text(g, count_text, fonts.chip, rgba(muted, alpha * 0.9f),
              EspRect{cx0 + icon_w + 5.0f + title_sz.Width + 6.0f, ty, count_sz.Width + 2.0f, title_h},
              StringAlignmentNear, StringAlignmentCenter, false);

    float ry = ty + title_h;
    for (int i = 0; i < shown; ++i) {
        const KillFeedEntry& e = anim.kills[i];
        const float cy = ry + row_h * 0.5f;
        const Rgba kc = kill_feed_killer_color(cfg, e);
        SolidBrush db(rgba(kc, alpha));
        g.FillEllipse(&db, cx0, cy - dot * 0.5f, dot, dot);
        float x = cx0 + dot + gap;
        draw_text(g, e.killer, fonts.chip, rgba(kc, alpha),
                  EspRect{x, ry, killer_w + 2.0f, row_h}, StringAlignmentNear, StringAlignmentCenter,
                  false);
        if (!streaks[i].empty()) {
            const float kw = measure_text(g, e.killer, fonts.chip).Width;
            draw_text(g, streaks[i], fonts.small_font, rgba(Rgba{255, 205, 74, 255}, alpha),
                      EspRect{x + kw + 4.0f, ry, killer_w - kw, row_h}, StringAlignmentNear,
                      StringAlignmentCenter, false);
        }
        x += killer_w + gap;
        if (any_weapon) {
            if (!weapons[i].empty()) {
                draw_weapon_icon(g, e.weapon_cls, x + icon_r, cy, icon_r, muted, alpha);
                draw_text(g, weapons[i], fonts.small_font, rgba(muted, alpha),
                          EspRect{x + icon_d + icon_gap, ry, weapon_w, row_h}, StringAlignmentNear,
                          StringAlignmentCenter, false);
            }
            x += weapon_w + gap;
        }
        draw_text(g, e.victim, fonts.chip, rgba(kill_feed_victim_color(cfg, e), alpha),
                  EspRect{x, ry, victim_w + 2.0f, row_h}, StringAlignmentNear, StringAlignmentCenter,
                  false);
        x += victim_w;
        if (any_hs) {
            x += gap;
            if (e.headshot) {
                draw_text(g, L"HS", fonts.chip, rgba(Rgba{255, 120, 110, 255}, alpha),
                          EspRect{x, ry, hs_w + 2.0f, row_h}, StringAlignmentNear,
                          StringAlignmentCenter, false);
            }
            x += hs_w;
        }
        x += col_gap;
        draw_text(g, ages[i], fonts.small_font, rgba(muted, alpha * 0.85f),
                  EspRect{x, ry, age_w + 2.0f, row_h}, StringAlignmentNear, StringAlignmentCenter,
                  false);
        ry += row_h;
    }
}

// 1.29.0: bottom-right event log card with round, bomb and death events.
void draw_event_log(Graphics& g, const EspAnimator& anim, const Config& cfg, const RenderFonts& fonts,
                    float W, float H, float alpha) {
    if (alpha <= 0.01f || anim.event_count <= 0) return;
    const int shown = std::min(anim.event_count, kEventLogMax);
    const float pad_x = 10.0f;
    const float pad_y = 8.0f;
    const float title_h = 14.0f;
    const float row_h = 16.0f;
    const float dot = 6.0f;
    const float gap = 6.0f;
    const float col_gap = 7.0f;
    const std::wstring title = L"EVENTS";
    const SizeF title_sz = measure_text(g, title, fonts.chip);
    float text_w = 0.0f;
    float age_w = 0.0f;
    std::wstring ages[kEventLogMax];
    for (int i = 0; i < shown; ++i) {
        text_w = std::max(text_w, measure_text(g, anim.events[i].text, fonts.chip).Width);
        ages[i] = event_age_text(anim.events[i].age);
        age_w = std::max(age_w, measure_text(g, ages[i], fonts.small_font).Width);
    }
    const float icon_w = 12.0f;
    const float title_w = icon_w + 5.0f + title_sz.Width;
    const float row_w = dot + gap + text_w + col_gap + age_w;
    const float inner_w = std::clamp(std::max(title_w, row_w), 150.0f, 300.0f);
    const float w = inner_w + pad_x * 2.0f;
    const float h = pad_y * 2.0f + title_h + static_cast<float>(shown) * row_h;
    const EspRect card{W - 14.0f - w, H - 14.0f - h, w, h};
    const Rgba accent{255, 205, 74, 255};
    const Rgba muted = muted_text(cfg);

    draw_shadow(g, card, 10.0f, alpha * 0.85f);
    draw_glass(g, card, 10.0f, alpha, 190.0f);
    Pen border(rgba(accent, alpha * 0.35f), 1.0f);
    stroke_round(g, border, EspRect{card.x + 0.5f, card.y + 0.5f, card.w - 1.0f, card.h - 1.0f}, 10.0f);

    const float cx0 = card.x + pad_x;
    const float ty = card.y + pad_y;
    const float bar_cy = ty + title_h * 0.5f;
    Pen bar(rgba(accent, alpha * 0.95f), 1.8f);
    bar.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    g.DrawLine(&bar, cx0 + 2.0f, bar_cy - 3.0f, cx0 + 10.0f, bar_cy - 3.0f);
    g.DrawLine(&bar, cx0 + 2.0f, bar_cy, cx0 + 10.0f, bar_cy);
    g.DrawLine(&bar, cx0 + 2.0f, bar_cy + 3.0f, cx0 + 10.0f, bar_cy + 3.0f);
    draw_text(g, title, fonts.chip, rgba(accent, alpha * 0.95f),
              EspRect{cx0 + icon_w + 5.0f, ty, title_sz.Width + 2.0f, title_h}, StringAlignmentNear,
              StringAlignmentCenter, false);

    float ry = ty + title_h;
    for (int i = 0; i < shown; ++i) {
        const LogEvent& e = anim.events[i];
        const float ra = alpha * event_row_alpha(e.age);
        if (ra > 0.01f) {
            const float row_cy = ry + row_h * 0.5f;
            SolidBrush dotb(rgba(e.color, ra));
            g.FillEllipse(&dotb, cx0, row_cy - dot * 0.5f, dot, dot);
            const float tx = cx0 + dot + gap;
            const float age_x = card.x + card.w - pad_x - age_w;
            draw_text(g, e.text, fonts.chip, rgba(e.color, ra),
                      EspRect{tx, ry, std::max(0.0f, age_x - col_gap - tx), row_h},
                      StringAlignmentNear, StringAlignmentCenter, false);
            draw_text(g, ages[i], fonts.small_font, rgba(muted, ra * 0.85f),
                      EspRect{age_x, ry, age_w + 2.0f, row_h}, StringAlignmentNear,
                      StringAlignmentCenter, false);
        }
        ry += row_h;
    }
}

// 1.40.0: match summary card at match over. Shows the winner, the score,
// the half scores, the top fragger and your stats.
void draw_match_summary(Graphics& g, const Snapshot& snap, const RenderFonts& fonts, float W,
                        float H, float alpha, float time, bool animate) {
    if (alpha <= 0.01f) return;
    const MatchInfo& m = snap.match;
    const std::wstring winner = match_summary_winner_text(m);
    if (winner.empty()) return;
    const Rgba accent = match_summary_accent(m);
    const Rgba muted{170, 180, 196, 255};
    const Rgba white{245, 247, 250, 255};
    const Rgba amber{255, 205, 74, 255};
    const Rgba cyan{111, 211, 255, 255};
    const std::vector<PlayerTableRow> rows = player_table_rows(snap);
    const int top = match_summary_top_index(rows);
    std::wstring top_name;
    std::wstring top_stats;
    if (top >= 0) {
        top_name = match_summary_name(rows[top].name);
        top_stats = match_summary_top_text(rows[top]);
    }
    const int rounds = m.valid && !m.warmup ? std::max(1, m.round_number) : 0;
    const std::wstring local_stats = match_summary_local_text(snap, rounds);
    const std::wstring halves = match_summary_halves_text(m);
    const std::wstring rating = match_summary_rating_text(snap, m);
    const std::wstring wins = match_summary_wins_text(snap);
    const std::wstring match_time = match_summary_time_text(snap, m);
    int dom_n = 0;
    int dom_me_n = 0;
    match_summary_domination_counts(snap, dom_n, dom_me_n);
    const bool have_dom = dom_n > 0 || dom_me_n > 0;
    const int row_count = (top_name.empty() ? 0 : 1) + (local_stats.empty() ? 0 : 1) +
                          ((rating.empty() && wins.empty()) ? 0 : 1) + (match_time.empty() ? 0 : 1);
    const float halves_h = halves.empty() ? 0.0f : 14.0f;
    const float rows_y = 88.0f + halves_h + 12.0f;
    const float card_w = 380.0f;
    const float card_h = rows_y + static_cast<float>(row_count) * 18.0f +
                         (have_dom ? 22.0f : 0.0f) + 8.0f;
    const float x = W * 0.5f - card_w * 0.5f;
    const float y = H * 0.30f - card_h * 0.5f;
    const float pulse = animate ? 0.5f + 0.5f * std::sin(time * 4.0f) : 0.5f;
    const EspRect card{x, y, card_w, card_h};

    draw_shadow(g, card, 16.0f, alpha * 0.9f);
    SolidBrush glow(rgba(accent, alpha * (0.08f + 0.05f * pulse)));
    fill_round(g, glow, EspRect{x - 4.0f, y - 4.0f, card_w + 8.0f, card_h + 8.0f}, 20.0f);
    draw_glass(g, card, 16.0f, alpha, 205.0f);
    Pen border(rgba(accent, alpha * (0.55f + 0.35f * pulse)), 1.4f);
    stroke_round(g, border, EspRect{x + 0.7f, y + 0.7f, card_w - 1.4f, card_h - 1.4f}, 16.0f);

    // 1.43.0: accent bar, header and big winner title.
    SolidBrush bar(rgba(accent, alpha * 0.95f));
    fill_round(g, bar, EspRect{x + card_w * 0.5f - 24.0f, y + 10.0f, 48.0f, 3.0f}, 1.5f);
    draw_text(g, L"MATCH OVER", fonts.chip, rgba(muted, alpha),
              EspRect{x + 12.0f, y + 18.0f, card_w - 24.0f, 14.0f}, StringAlignmentCenter,
              StringAlignmentCenter, false);
    draw_text(g, winner, fonts.banner, rgba(accent, alpha),
              EspRect{x + 12.0f, y + 32.0f, card_w - 24.0f, 36.0f}, StringAlignmentCenter,
              StringAlignmentCenter);
    {
        // 1.43.0: score line under the winner.
        const std::wstring t_label = L"T";
        const std::wstring mid = std::to_wstring(std::max(0, m.score_t)) + L" - " +
                                 std::to_wstring(std::max(0, m.score_ct));
        const std::wstring ct_label = L"CT";
        const SizeF t_sz = measure_text(g, t_label, fonts.header);
        const SizeF mid_sz = measure_text(g, mid, fonts.header);
        const SizeF ct_sz = measure_text(g, ct_label, fonts.header);
        const float gap = 8.0f;
        float sx = x + (card_w - (t_sz.Width + gap + mid_sz.Width + gap + ct_sz.Width)) * 0.5f;
        draw_text(g, t_label, fonts.header, rgba(Rgba{255, 170, 90, 255}, alpha),
                  EspRect{sx, y + 68.0f, t_sz.Width + 2.0f, 20.0f}, StringAlignmentNear,
                  StringAlignmentCenter);
        sx += t_sz.Width + gap;
        draw_text(g, mid, fonts.header, rgba(white, alpha),
                  EspRect{sx, y + 68.0f, mid_sz.Width + 2.0f, 20.0f}, StringAlignmentNear,
                  StringAlignmentCenter);
        sx += mid_sz.Width + gap;
        draw_text(g, ct_label, fonts.header, rgba(Rgba{111, 211, 255, 255}, alpha),
                  EspRect{sx, y + 68.0f, ct_sz.Width + 2.0f, 20.0f}, StringAlignmentNear,
                  StringAlignmentCenter);
    }
    if (!halves.empty()) {
        draw_text(g, halves, fonts.chip, rgba(muted, alpha),
                  EspRect{x + 12.0f, y + 88.0f, card_w - 24.0f, 14.0f}, StringAlignmentCenter,
                  StringAlignmentCenter, false);
    }
    {
        // 1.43.0: divider between the score and the stat rows.
        const float div_y = y + 88.0f + halves_h + 4.0f;
        Pen sep(rgba(Rgba{255, 255, 255, 255}, alpha * 0.10f), 1.0f);
        g.DrawLine(&sep, x + 16.0f, div_y, x + card_w - 16.0f, div_y);
    }
    const float label_x = x + 16.0f;
    const float value_right = x + card_w - 16.0f;
    const float label_w = 96.0f;
    float line_y = y + rows_y;
    auto draw_row = [&](const wchar_t* label, const Rgba& label_color, const std::wstring& value,
                        const Rgba& value_color) {
        draw_text(g, label, fonts.chip, rgba(label_color, alpha),
                  EspRect{label_x, line_y, label_w, 18.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        const SizeF v_sz = measure_text(g, value, fonts.small_font);
        draw_text(g, value, fonts.small_font, rgba(value_color, alpha),
                  EspRect{value_right - v_sz.Width - 2.0f, line_y, v_sz.Width + 2.0f, 18.0f},
                  StringAlignmentNear, StringAlignmentCenter, false);
    };
    if (!top_name.empty()) {
        // 1.43.0: top fragger row with name and stats.
        draw_text(g, L"TOP FRAGGER", fonts.chip, rgba(amber, alpha),
                  EspRect{label_x, line_y, label_w, 18.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        const SizeF n_sz = measure_text(g, top_name, fonts.small_font);
        const SizeF s_sz = top_stats.empty() ? SizeF(0.0f, 0.0f)
                                             : measure_text(g, top_stats, fonts.small_font);
        const float gap = 6.0f;
        float vx = value_right - (n_sz.Width + (top_stats.empty() ? 0.0f : gap + s_sz.Width));
        draw_text(g, top_name, fonts.small_font, rgba(white, alpha),
                  EspRect{vx, line_y, n_sz.Width + 2.0f, 18.0f}, StringAlignmentNear,
                  StringAlignmentCenter, false);
        vx += n_sz.Width;
        if (!top_stats.empty()) {
            vx += gap;
            draw_text(g, top_stats, fonts.small_font, rgba(muted, alpha),
                      EspRect{vx, line_y, s_sz.Width + 2.0f, 18.0f}, StringAlignmentNear,
                      StringAlignmentCenter, false);
        }
        line_y += 18.0f;
    }
    if (!local_stats.empty()) {
        draw_row(L"YOU", cyan, local_stats, white);
        line_y += 18.0f;
    }
    if (!rating.empty() || !wins.empty()) {
        // 1.41.0: predicted rating delta for the local player. 1.42.0: ranked wins.
        const int delta = match_summary_rating_delta(snap, m);
        const Rgba rc = delta > 0 ? Rgba{120, 230, 140, 255}
                                  : (delta < 0 ? Rgba{255, 107, 94, 255} : muted);
        std::wstring value = rating.empty() ? wins : rating;
        if (!rating.empty() && !wins.empty()) value += L" \u00B7 " + wins;
        draw_row(rating.empty() ? L"WINS" : L"RATING", muted, value,
                 rating.empty() ? white : rc);
        line_y += 18.0f;
    }
    if (!match_time.empty()) {
        // 1.42.0: match duration.
        draw_row(L"TIME", muted, match_time, white);
        line_y += 18.0f;
    }
    if (have_dom) {
        // 1.42.0: domination counts.
        const std::wstring dom_text = dom_n > 0 ? L"DOMINATING " + std::to_wstring(dom_n) : L"";
        const std::wstring dom_me_text =
            dom_me_n > 0 ? L"DOMINATED " + std::to_wstring(dom_me_n) : L"";
        const std::wstring sep = L"\u00B7";
        const bool both = !dom_text.empty() && !dom_me_text.empty();
        const SizeF a_sz = dom_text.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, dom_text, fonts.chip);
        const SizeF b_sz = dom_me_text.empty() ? SizeF(0.0f, 0.0f) : measure_text(g, dom_me_text, fonts.chip);
        const SizeF s_sz = both ? measure_text(g, sep, fonts.chip) : SizeF(0.0f, 0.0f);
        const float gap = 6.0f;
        const float total = a_sz.Width + b_sz.Width + (both ? gap * 2.0f + s_sz.Width : 0.0f);
        float sx = x + (card_w - total) * 0.5f;
        line_y += 4.0f;
        if (!dom_text.empty()) {
            draw_text(g, dom_text, fonts.chip, rgba(amber, alpha),
                      EspRect{sx, line_y, a_sz.Width + 2.0f, 16.0f}, StringAlignmentNear,
                      StringAlignmentCenter, false);
            sx += a_sz.Width;
        }
        if (both) {
            sx += gap;
            draw_text(g, sep, fonts.chip, rgba(muted, alpha),
                      EspRect{sx, line_y, s_sz.Width + 2.0f, 16.0f}, StringAlignmentNear,
                      StringAlignmentCenter, false);
            sx += s_sz.Width + gap;
        }
        if (!dom_me_text.empty()) {
            draw_text(g, dom_me_text, fonts.chip, rgba(Rgba{255, 107, 94, 255}, alpha),
                      EspRect{sx, line_y, b_sz.Width + 2.0f, 16.0f}, StringAlignmentNear,
                      StringAlignmentCenter, false);
        }
        line_y += 16.0f;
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

    // 1.16.0: smoke radius and fire shape on the ground.
    if (cfg.area_effects && cfg.grenades) {
        for (int i = 0; i < snap.world_count && i < kMaxWorldEsp; ++i) {
            const WorldEsp& w = snap.world[i];
            if (w.kind != WorldKind::Smoke && w.kind != WorldKind::Fire) continue;
            if (!w.active_effect) continue;
            const float dist = distance_3d(w.origin, snap.local_origin);
            if (dist > cfg.max_distance) continue;
            const Vec3 center{w.origin.x, w.origin.y, w.origin.z + 2.0f};
            if (w.kind == WorldKind::Smoke) {
                draw_ground_circle(g, snap.view, W, H, center, kSmokeRadius,
                                   Rgba{205, 212, 224, 255}, 0.55f);
                continue;
            }
            const Rgba fc{255, 140, 60, 255};
            draw_ground_circle(g, snap.view, W, H, center, fire_radius(w.fire_type), fc, 0.55f);
            for (int c = 0; c < w.fire_cells && c < kMaxFireCells; ++c) {
                if (w.fire_burning[c] == 0) continue;
                const Vec3 cp{w.fire_pos[c].x, w.fire_pos[c].y, w.fire_pos[c].z + 4.0f};
                Vec2 sp{};
                if (!snap.view.world_to_screen(cp, W, H, sp)) continue;
                float rpx = 8.0f;
                Vec2 edge{};
                if (snap.view.world_to_screen(Vec3{cp.x + 24.0f, cp.y, cp.z}, W, H, edge)) {
                    const float dx = edge.x - sp.x;
                    const float dy = edge.y - sp.y;
                    rpx = std::clamp(std::sqrt(dx * dx + dy * dy), 3.0f, 60.0f);
                }
                SolidBrush dot(rgba(fc, 0.30f));
                g.FillEllipse(&dot, sp.x - rpx, sp.y - rpx, rpx * 2.0f, rpx * 2.0f);
                Pen dp(rgba(fc, 0.55f), 1.2f);
                g.DrawEllipse(&dp, sp.x - rpx, sp.y - rpx, rpx * 2.0f, rpx * 2.0f);
            }
        }
    }

    // 1.22.0: fading trail behind each grenade in the air.
    if (cfg.projectile_trails) {
        for (const WorldTrail& wt : anim.world_trails) {
            if (wt.id == 0 || wt.count < 2) continue;
            const float base_alpha = clamp01(1.0f - wt.hold / kWorldTrailHoldSeconds);
            if (base_alpha <= 0.01f) continue;
            const Rgba c = world_color(wt.kind);
            PointF pts[kMaxWorldTrailPoints];
            bool ok[kMaxWorldTrailPoints]{};
            const int n = std::min(wt.count, kMaxWorldTrailPoints);
            for (int p = 0; p < n; ++p) {
                Vec2 sp{};
                ok[p] = snap.view.world_to_screen(wt.pts[p], W, H, sp);
                pts[p] = PointF(sp.x, sp.y);
            }
            for (int p = 0; p + 1 < n; ++p) {
                if (!ok[p] || !ok[p + 1]) continue;
                const float fade = 1.0f - static_cast<float>(p) / static_cast<float>(kMaxWorldTrailPoints);
                Pen seg(rgba(c, base_alpha * (0.10f + 0.45f * fade)), 1.8f);
                seg.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                g.DrawLine(&seg, pts[p].X, pts[p].Y, pts[p + 1].X, pts[p + 1].Y);
            }
            for (int p = 0; p < n; ++p) {
                if (!ok[p]) continue;
                const float fade = 1.0f - static_cast<float>(p) / static_cast<float>(kMaxWorldTrailPoints);
                const float r = 1.5f + 1.3f * fade;
                SolidBrush dot(rgba(c, base_alpha * (0.15f + 0.55f * fade)));
                g.FillEllipse(&dot, pts[p].X - r, pts[p].Y - r, r * 2.0f, r * 2.0f);
            }
        }
    }

    // 1.33.0: predicted landing arc and ring for grenades in the air.
    if (cfg.nade_predict && cfg.grenades) {
        for (int i = 0; i < snap.world_count && i < kMaxWorldEsp; ++i) {
            const WorldEsp& w = snap.world[i];
            if (!nade_predict_kind(w.kind) || !w.has_velocity) continue;
            const float dist = distance_3d(w.origin, snap.local_origin);
            if (dist > cfg.max_distance) continue;
            const float left = world_time_left(w, snap.curtime);
            if (left <= 0.0f) continue;
            const NadeLanding land =
                predict_nade_landing(w.origin, w.velocity, nade_ground_z(snap, w), left);
            if (!land.valid) continue;
            const bool danger = cfg.nade_warning && nade_danger(w, snap.local_origin, snap.curtime);
            const Rgba wc = danger ? Rgba{255, 70, 60, 255} : world_color(w.kind);
            draw_nade_prediction(g, snap.view, W, H, w, land, wc, 1.0f, fonts, anim.time,
                                 cfg.animations);
        }
    }

    // 1.8.0: world markers for grenades, fire and the dropped C4.
    // 1.9.0: dropped defuse kit marker. 1.11.0: dropped weapons. 1.43.0: hostages.
    if (cfg.grenades || cfg.kits || cfg.weapons || (cfg.bomb && cfg.bomb_marker) || cfg.hostages) {
        for (int i = 0; i < snap.world_count && i < kMaxWorldEsp; ++i) {
            const WorldEsp& w = snap.world[i];
            if (w.kind == WorldKind::Hostage) {
                if (!cfg.hostages) continue;
                const float dist = distance_3d(w.origin, snap.local_origin);
                if (dist > cfg.max_distance) continue;
                Vec2 pos{};
                if (!snap.view.world_to_screen(Vec3{w.origin.x, w.origin.y, w.origin.z + 8.0f}, W, H,
                                               pos)) {
                    continue;
                }
                wchar_t buf[32]{};
                std::swprintf(buf, 32, L"%.0fm", units_to_meters(dist));
                const std::wstring carrier = world_hostage_grabber_text(w);
                const Rgba carrier_c = world_hostage_grabber_color(cfg, w);
                draw_world_marker(g, fonts, pos.x, pos.y, w.kind,
                                  hostage_state_color(w.hostage_state), 1.0f,
                                  hostage_state_label(w.hostage_state), buf, anim.time,
                                  cfg.animations, WeaponClass::None, false, carrier, carrier_c);
                continue;
            }
            if (w.kind == WorldKind::DroppedC4 || w.kind == WorldKind::DefuseKit ||
                w.kind == WorldKind::Weapon) {
                const bool is_c4 = w.kind == WorldKind::DroppedC4;
                const bool is_kit = w.kind == WorldKind::DefuseKit;
                if (is_c4 && (!cfg.bomb || !cfg.bomb_marker || snap.bomb.valid)) continue;
                if (is_kit && !cfg.kits) continue;
                if (w.kind == WorldKind::Weapon && !cfg.weapons) continue;
                const float dist = distance_3d(w.origin, snap.local_origin);
                if (dist > cfg.max_distance) continue;
                Vec2 pos{};
                if (!snap.view.world_to_screen(Vec3{w.origin.x, w.origin.y, w.origin.z + 8.0f}, W, H,
                                               pos)) {
                    continue;
                }
                wchar_t buf[32]{};
                std::swprintf(buf, 32, L"%.0fm", units_to_meters(dist));
                const std::wstring label =
                    is_c4 ? L"C4" : (is_kit ? L"KIT" : dropped_weapon_label(w, cfg.dropped_ammo));
                draw_world_marker(g, fonts, pos.x, pos.y, w.kind, world_color(w.kind), 1.0f, label,
                                  buf, anim.time, cfg.animations, w.cls);
                continue;
            }
            if (!cfg.grenades) continue;
            const float dist = distance_3d(w.origin, snap.local_origin);
            if (dist > cfg.max_distance) continue;
            if (world_time_left(w, snap.curtime) <= 0.0f) continue;
            const bool danger = cfg.nade_warning && nade_danger(w, snap.local_origin, snap.curtime);
            const Rgba wc = danger ? Rgba{255, 70, 60, 255} : world_color(w.kind);
            const std::wstring thrower = cfg.nade_thrower ? world_thrower_text(w) : L"";
            const Rgba thrower_c = world_thrower_color(cfg, w);
            const Vec3 marker_pos{w.origin.x, w.origin.y, w.origin.z + 10.0f};
            // 1.23.0: a grenade or effect off screen gets an edge arrow with its timer.
            if (cfg.offscreen_arrows) {
                const ArrowPos ap = offscreen_arrow(snap.view, W, H, marker_pos, 46.0f);
                if (ap.show) {
                    const float aa = danger ? arrow_pulse_alpha(anim.time, cfg.animations) : 1.0f;
                    draw_edge_arrow(g, fonts, ap, wc, aa,
                                    world_arrow_label(w, snap.curtime, cfg.nade_thrower), W, H);
                    continue;
                }
            }
            Vec2 pos{};
            if (!snap.view.world_to_screen(marker_pos, W, H, pos)) continue;
            draw_world_marker(g, fonts, pos.x, pos.y, w.kind, wc, 1.0f,
                              world_label(w.kind), world_time_text(w, snap.curtime), anim.time,
                              cfg.animations, WeaponClass::None, danger, thrower, thrower_c);
        }
    }

    // 1.45.0: hostage rescue zones in the world, with their distance.
    if (cfg.rescue_zones) {
        const Rgba rz_color = world_color(WorldKind::RescueZone);
        for (int i = 0; i < snap.rescue.count && i < kMaxRescueZones; ++i) {
            const Vec3& rz = snap.rescue.pos[i];
            const float dist = distance_3d(rz, snap.local_origin);
            if (dist > cfg.max_distance) continue;
            Vec2 pos{};
            if (!snap.view.world_to_screen(Vec3{rz.x, rz.y, rz.z + 8.0f}, W, H, pos)) continue;
            wchar_t buf[32]{};
            std::swprintf(buf, 32, L"%.0fm", units_to_meters(dist));
            draw_world_marker(g, fonts, pos.x, pos.y, WorldKind::RescueZone, rz_color, 1.0f,
                              L"RESCUE", buf, anim.time, cfg.animations);
        }
    }

    // 1.15.0: death markers at the spot where a player died.
    if (cfg.death_markers) {
        for (int i = 0; i < snap.dead_count && i < kMaxPlayers; ++i) {
            const DeadEsp& d = snap.dead[i];
            const float age = snap.curtime - d.death_time;
            if (age < 0.0f || age > kDeathMarkerSeconds) continue;
            const float dist = distance_3d(d.origin, snap.local_origin);
            if (dist > cfg.max_distance) continue;
            Vec2 pos{};
            if (!snap.view.world_to_screen(Vec3{d.origin.x, d.origin.y, d.origin.z + 6.0f}, W, H,
                                           pos)) {
                continue;
            }
            float alpha = 1.0f;
            if (cfg.animations) {
                alpha = std::min(clamp01(age / 0.15f),
                                 clamp01((kDeathMarkerSeconds - age) / 1.5f));
            }
            draw_death_marker(g, fonts, pos.x, pos.y, d, alpha, units_to_meters(dist));
        }
    }

    // 1.17.0: ghost trail behind each player.
    if (cfg.trails) {
        for (int i = 0; i < kMaxPlayers; ++i) {
            const PlayerAnim& a = anim.players[i];
            if (!a.active || a.alpha <= 0.01f || a.trail_count < 2) continue;
            const PlayerEsp& p = a.player;
            const Rgba base = p.teammate ? cfg.team_color : cfg.enemy_color;
            const Rgba accent = blend_color(base, cfg.visible_color, a.spotted_mix);
            PointF pts[kMaxTrailPoints];
            bool ok[kMaxTrailPoints]{};
            const int n = std::min(a.trail_count, kMaxTrailPoints);
            for (int t = 0; t < n; ++t) {
                Vec2 sp{};
                ok[t] = snap.view.world_to_screen(
                    Vec3{a.trail[t].x, a.trail[t].y, a.trail[t].z + 4.0f}, W, H, sp);
                pts[t] = PointF(sp.x, sp.y);
            }
            for (int t = 0; t + 1 < n; ++t) {
                if (!ok[t] || !ok[t + 1]) continue;
                const float fade = 1.0f - static_cast<float>(t) / static_cast<float>(kMaxTrailPoints);
                Pen seg(rgba(accent, a.alpha * (0.12f + 0.42f * fade)), 1.6f);
                seg.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
                g.DrawLine(&seg, pts[t].X, pts[t].Y, pts[t + 1].X, pts[t + 1].Y);
            }
            for (int t = 0; t < n; ++t) {
                if (!ok[t]) continue;
                const float fade = 1.0f - static_cast<float>(t) / static_cast<float>(kMaxTrailPoints);
                const float r = 1.6f + 1.4f * fade;
                SolidBrush dot(rgba(accent, a.alpha * (0.18f + 0.55f * fade)));
                g.FillEllipse(&dot, pts[t].X - r, pts[t].Y - r, r * 2.0f, r * 2.0f);
            }
        }
    }

    // 1.24.0: fading tracer streak for a shot that just left a player.
    if (cfg.bullet_tracers) {
        for (int i = 0; i < kMaxPlayers; ++i) {
            const PlayerAnim& a = anim.players[i];
            if (!a.active || a.alpha <= 0.01f || !a.tracer_show) continue;
            const float ta = tracer_alpha(a.tracer_age);
            if (ta <= 0.01f) continue;
            Vec2 s{};
            if (!snap.view.world_to_screen(a.tracer_origin, W, H, s)) continue;
            const Vec3 end{a.tracer_origin.x + a.tracer_dir.x * kTracerLength,
                           a.tracer_origin.y + a.tracer_dir.y * kTracerLength,
                           a.tracer_origin.z + a.tracer_dir.z * kTracerLength};
            Vec2 e{};
            if (!snap.view.world_to_screen(end, W, H, e)) {
                const ArrowPos ap = offscreen_arrow(snap.view, W, H, end, 0.0f);
                if (!ap.show) continue;
                e = Vec2{ap.x, ap.y};
            }
            const Rgba base = a.player.teammate ? cfg.team_color : cfg.enemy_color;
            const Rgba accent = blend_color(base, cfg.visible_color, a.spotted_mix);
            const float al = a.alpha * ta;
            Pen glow(rgba(accent, al * 0.30f), 5.0f);
            glow.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            g.DrawLine(&glow, s.x, s.y, e.x, e.y);
            Pen core(rgba(lighten(accent, 0.30f), al), 1.6f);
            core.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            g.DrawLine(&core, s.x, s.y, e.x, e.y);
        }
    }

    std::array<int, kMaxPlayers> order{};
    int count = 0;
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (anim.players[i].active && anim.players[i].alpha > 0.01f) order[count++] = i;
    }
    std::sort(order.begin(), order.begin() + count, [&](int a, int b) {
        return anim.players[a].box.height < anim.players[b].box.height;
    });

    const int targets = count_targets(anim);
    for (int k = 0; k < count; ++k) {
        const PlayerAnim& a = anim.players[order[k]];
        draw_player_visual(g, snap, cfg, a, fonts, W, H, anim.time, cfg.animations);
    }

    // 1.33.0: last seen marker for enemies hidden by the filters.
    if (cfg.last_seen && cfg.show_enemies) {
        for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
            const PlayerEsp& p = snap.players[i];
            if (p.teammate || p.health <= 0) continue;
            if (p.index < 0 || p.index >= kMaxPlayers) continue;
            if (anim.players[p.index].active && anim.players[p.index].alpha > 0.01f) continue;
            const LastSeen& ls = anim.last_seen[p.index];
            if (!ls.valid) continue;
            const float age = snap.curtime - ls.time;
            if (age < 0.0f || age > kLastSeenSeconds) continue;
            const float dist = distance_3d(ls.pos, snap.local_origin);
            if (dist > cfg.max_distance) continue;
            Vec2 feet{};
            Vec2 eye{};
            if (!snap.view.world_to_screen(ls.pos, W, H, feet) ||
                !snap.view.world_to_screen(ls.head, W, H, eye)) {
                continue;
            }
            const BoxGeometry box = compute_box(feet, eye, W, H);
            if (!box.visible) continue;
            const float fade = last_seen_alpha(age, cfg.animations);
            draw_last_seen_marker(g, fonts, box, p.name, age, fade, cfg.enemy_color);
        }
    }

    // 1.19.0: pulsing halo on the enemy nearest the crosshair.
    if (cfg.focus_target) {
        const int fi = focus_target_index(anim, W, H);
        if (fi >= 0) {
            const PlayerAnim& fa = anim.players[fi];
            const float pulse = cfg.animations ? 0.5f + 0.5f * std::sin(anim.time * 6.0f) : 0.5f;
            const Rgba base = fa.player.teammate ? cfg.team_color : cfg.enemy_color;
            const Rgba accent = blend_color(base, cfg.visible_color, fa.spotted_mix);
            const float fade = cfg.distance_fade
                                   ? distance_fade_alpha(distance_3d(fa.player.origin, snap.local_origin),
                                                         cfg.max_distance)
                                   : 1.0f;
            const float ha = fa.alpha * fade;
            const float grow = 6.0f + 2.0f * pulse;
            const EspRect hr{fa.box.left - grow, fa.box.top - grow, fa.box.width + grow * 2.0f,
                             fa.box.height + grow * 2.0f};
            Pen glow(rgba(accent, ha * (0.10f + 0.12f * pulse)), 6.0f);
            glow.SetLineJoin(LineJoinRound);
            stroke_round(g, glow, hr, 8.0f);
            Pen halo(rgba(accent, ha * (0.55f + 0.40f * pulse)), 2.0f);
            halo.SetLineJoin(LineJoinRound);
            stroke_round(g, halo, hr, 8.0f);
        }
    }

    // 1.8.0: planted C4 marker in the world, or an edge arrow when off screen.
    if (cfg.bomb && cfg.bomb_marker && anim.bomb_alpha > 0.01f) {
        const BombEsp& b = anim.last_bomb;
        const bool defused = b.defused;
        const bool defusing = b.being_defused && !defused;
        const bool too_late = defusing && bomb_defuse_outcome(b) == DefuseOutcome::TooLate;
        const Rgba accent = defused ? Rgba{86, 224, 122, 255}
                                    : (defusing && !too_late ? Rgba{111, 211, 255, 255}
                                                             : Rgba{255, 90, 90, 255});
        const Vec3 marker_pos{b.origin.x, b.origin.y, b.origin.z + 14.0f};
        const ArrowPos ap = offscreen_arrow(snap.view, W, H, marker_pos, 46.0f);
        if (ap.show) {
            // 1.23.0: the arrow also shows when the bomb is off screen.
            draw_edge_arrow(g, fonts, ap, accent, anim.bomb_alpha,
                            bomb_arrow_label(b, anim.last_curtime), W, H);
        } else {
            Vec2 pos{};
            if (snap.view.world_to_screen(marker_pos, W, H, pos)) {
                std::wstring label = L"C4 \u00B7 ";
                label += (b.site == 1 ? L"B" : L"A");
                draw_world_marker(g, fonts, pos.x, pos.y, WorldKind::DroppedC4, accent, anim.bomb_alpha,
                                  label, bomb_time_text(b, anim.last_curtime), anim.time, cfg.animations);
            }
        }
    }

    // 1.8.0: edge arrows for enemies outside the view.
    // 1.26.0: sound arrows show only enemies you heard, and also work when
    // the normal off-screen arrows are off.
    if (cfg.offscreen_arrows || cfg.sound_arrows) {
        for (int i = 0; i < snap.player_count && i < kMaxPlayers; ++i) {
            const PlayerEsp& p = snap.players[i];
            if (p.index < 0 || p.index >= kMaxPlayers) continue;
            if (p.teammate) continue;
            const float alpha = anim.arrow_alpha[p.index];
            if (alpha <= 0.01f) continue;
            const float pulse = anim.sound_pulse[p.index];
            const bool heard = pulse > 0.01f;
            if (cfg.sound_arrows) {
                if (!heard) continue;
            } else if (!cfg.offscreen_arrows) {
                continue;
            }
            const Vec3 mid{(p.origin.x + p.head.x) * 0.5f, (p.origin.y + p.head.y) * 0.5f,
                           (p.origin.z + p.head.z) * 0.5f};
            const ArrowPos ap = offscreen_arrow(snap.view, W, H, mid, 46.0f);
            if (!ap.show) continue;
            const float dist = distance_3d(p.origin, snap.local_origin);
            // 1.24.0: an enemy whose crosshair is on you gets a pulsing red
            // arrow with the AIMING tag.
            const bool aiming = p.aiming_at_you;
            Rgba accent = (cfg.spotted_color && p.spotted)
                              ? blend_color(cfg.enemy_color, cfg.visible_color, 0.65f)
                              : cfg.enemy_color;
            float arrow_a = alpha;
            if (aiming) {
                accent = Rgba{255, 90, 90, 255};
                arrow_a *= arrow_pulse_alpha(anim.time, cfg.animations);
            } else if (cfg.sound_arrows) {
                accent = sound_color(anim.sound_kind[p.index]);
                arrow_a *= sound_arrow_alpha(pulse);
            }
            const int arrow_health = cfg.arrow_info ? p.health : -1;
            const char* arrow_weapon = cfg.arrow_info ? p.weapon : nullptr;
            draw_edge_arrow(g, fonts, ap, accent, arrow_a,
                            edge_arrow_label(p.name, units_to_meters(dist), aiming, arrow_health,
                                             arrow_weapon),
                            W, H);
        }
    }

    if (anim.radar_alpha > 0.01f) {
        draw_radar(g, snap, cfg, fonts, W, anim.radar_alpha, anim.time, cfg.animations, anim);
    }

    // 1.25.0: crosshair hitmarker for the last hit on an enemy.
    if (cfg.hitmarker && anim.hitmarker_show) {
        draw_hitmarker(g, W, H, anim.hitmarker_kill, anim.hitmarker_age);
    }

    const bool show_agent = cfg.advanced_ui && !opt.agent_line.empty();
    const float agent_offset = show_agent ? 28.0f : 0.0f;
    if (show_agent) {
        draw_agent_pill(g, cfg, opt, fonts, anim.time);
    }

    if (anim.table_alpha > 0.01f) {
        draw_player_table(g, snap, cfg, fonts, anim.table_alpha, agent_offset);
    }

    if (anim.spectator_alpha > 0.01f) {
        draw_spectators(g, snap, cfg, fonts, anim.spectator_alpha, anim.time, cfg.animations,
                        agent_offset);
    }

    if (anim.economy_alpha > 0.01f) {
        draw_economy_pill(g, snap, cfg, fonts, anim.economy_alpha, agent_offset);
    }

    if (anim.utility_alpha > 0.01f) {
        draw_team_utility_pill(g, snap, cfg, fonts, anim.utility_alpha, agent_offset);
    }

    if (anim.heard_alpha > 0.01f) {
        draw_heard_list(g, anim, cfg, fonts, H, anim.heard_alpha);
    }

    if (anim.event_alpha > 0.01f) {
        draw_event_log(g, anim, cfg, fonts, W, H, anim.event_alpha);
    }

    // 1.36.0: persistent kill feed card at the top right.
    if (anim.kill_feed_alpha > 0.01f) {
        draw_kill_feed(g, anim, cfg, fonts, W, anim.kill_feed_alpha);
    }

    if (anim.match_alpha > 0.01f) {
        draw_round_hud(g, snap, fonts, W, anim.match_alpha, anim.time, cfg.animations);
    }

    if (anim.match_status_alpha > 0.01f) {
        draw_match_status_pill(g, snap, fonts, W, anim.match_status_alpha, anim.time, cfg.animations);
    }

    if (anim.history_alpha > 0.01f) {
        const float history_top = 54.0f + 50.0f * (cfg.round_hud ? anim.match_alpha : 0.0f) +
                                  26.0f * anim.match_status_alpha;
        draw_round_history(g, snap, fonts, W, history_top, anim.history_alpha);
    }

    if (anim.bomb_alpha > 0.01f) {
        const float bomb_top = 54.0f + 50.0f * (cfg.round_hud ? anim.match_alpha : 0.0f) +
                               26.0f * anim.match_status_alpha +
                               30.0f * (cfg.round_history ? anim.history_alpha : 0.0f);
        const float bomb_dist =
            snap.has_local ? distance_3d(anim.last_bomb.origin, snap.local_origin) : -1.0f;
        draw_bomb_card(g, anim.last_bomb, anim.last_curtime, anim.bomb_alpha, anim.time, cfg.animations,
                       fonts, W, anim.defuser_name, bomb_top, bomb_dist);
    }

    if (anim.round_end_alpha > 0.01f) {
        draw_round_end_banner(g, snap, cfg, anim, fonts, W, H, anim.round_end_alpha, anim.time,
                              cfg.animations);
    }

    // 1.40.0: match summary card at match over.
    if (anim.summary_alpha > 0.01f) {
        draw_match_summary(g, snap, fonts, W, H, anim.summary_alpha, anim.time, cfg.animations);
    }

    // 1.25.0: movement HUD at the bottom center.
    if (anim.speed_hud_alpha > 0.01f) {
        draw_speed_hud(g, anim, cfg, fonts, W, H, anim.speed_hud_alpha);
    }

    // 1.35.0: round damage pill above the movement HUD.
    if (anim.round_damage_alpha > 0.01f) {
        draw_round_damage_pill(g, snap, cfg, anim, fonts, W, H, anim.round_damage_alpha);
    }

    if (anim.paused_alpha > 0.01f) {
        draw_paused_pill(g, cfg, fonts, W, anim.paused_alpha, anim.time, cfg.animations);
    }

    draw_header(g, snap, cfg, opt, fonts, anim.time, targets);
}

}  // namespace wraith
