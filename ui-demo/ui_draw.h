// Small GDI+ drawing layer for the YuanAgent UI-v2 preview.
// Geometry is authored in logical pixels; the caller installs a DPI transform.
#ifndef YUANAGENT_UI_DRAW_H
#define YUANAGENT_UI_DRAW_H

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace uidraw {

using namespace Gdiplus;

inline Color Hex(unsigned int rgb, unsigned char alpha = 255) {
    return Color(alpha, (BYTE)((rgb >> 16) & 255), (BYTE)((rgb >> 8) & 255), (BYTE)(rgb & 255));
}

inline RectF Box(float x, float y, float w, float h) { return RectF(x, y, w, h); }

inline Font* FontOf(const wchar_t* family, float pixels, int style = FontStyleRegular) {
    static std::map<std::wstring, Font*> cache;
    std::wostringstream key;
    key << family << L'|' << (int)(pixels * 100.0f) << L'|' << style;
    std::map<std::wstring, Font*>::iterator it = cache.find(key.str());
    if (it != cache.end()) return it->second;
    Font* f = new Font(family, pixels, style, UnitPixel);
    cache[key.str()] = f;
    return f;
}

inline RectF TextBounds(Graphics& g, const std::wstring& text, Font* font) {
    if (text.empty()) return RectF(0, 0, 0, 0);
    StringFormat fmt(StringFormat::GenericTypographic());
    RectF layout(0, 0, 20000, 20000), box;
    g.MeasureString(text.c_str(), (INT)text.size(), font, layout, &fmt, &box);
    return box;
}

inline void Text(Graphics& g, const std::wstring& text, Font* font, float x, float y,
                 const Color& color, bool noWrap = true) {
    if (text.empty()) return;
    SolidBrush brush(color);
    StringFormat fmt(noWrap ? StringFormat::GenericTypographic() : StringFormat::GenericDefault());
    if (noWrap) {
        g.DrawString(text.c_str(), (INT)text.size(), font, PointF(x, y), &fmt, &brush);
    } else {
        RectF layout(x, y, 10000, 10000);
        g.DrawString(text.c_str(), (INT)text.size(), font, layout, &fmt, &brush);
    }
}

inline void TextCentered(Graphics& g, const std::wstring& text, Font* font,
                         const RectF& r, const Color& color, float dy = 0.0f) {
    RectF b = TextBounds(g, text, font);
    float x = r.X + (r.Width - b.Width) * 0.5f;
    float y = r.Y + (r.Height - b.Height) * 0.5f + dy;
    Text(g, text, font, x, y, color);
}

inline void TextRight(Graphics& g, const std::wstring& text, Font* font,
                      float right, float y, const Color& color) {
    RectF b = TextBounds(g, text, font);
    Text(g, text, font, right - b.Width, y, color);
}

inline std::wstring FitText(Graphics& g, const std::wstring& text, Font* font, float maxWidth) {
    if (text.empty() || TextBounds(g, text, font).Width <= maxWidth) return text;
    const std::wstring tail = L"\u2026";
    size_t lo = 0, hi = text.size();
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        if (TextBounds(g, text.substr(0, mid) + tail, font).Width <= maxWidth) lo = mid;
        else hi = mid - 1;
    }
    return text.substr(0, lo) + tail;
}

inline std::vector<std::wstring> WrapText(Graphics& g, const std::wstring& text, Font* font,
                                          float maxWidth) {
    std::vector<std::wstring> lines;
    std::wstring line;
    for (size_t i = 0; i < text.size(); ++i) {
        wchar_t ch = text[i];
        if (ch == L'\r') continue;
        if (ch == L'\n') {
            lines.push_back(line);
            line.clear();
            continue;
        }
        std::wstring candidate = line + ch;
        if (!line.empty() && TextBounds(g, candidate, font).Width > maxWidth) {
            lines.push_back(line);
            line.clear();
            if (ch != L' ') line += ch;
        } else {
            line = candidate;
        }
    }
    if (!line.empty() || lines.empty()) lines.push_back(line);
    return lines;
}

inline void RoundPath(GraphicsPath& path, const RectF& r, float radius) {
    float d = radius * 2.0f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    path.AddArc(r.X, r.Y, d, d, 180, 90);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    path.CloseFigure();
}

inline void FillRound(Graphics& g, const RectF& r, float radius, const Color& c) {
    if (r.Width <= 0 || r.Height <= 0) return;
    GraphicsPath path;
    RoundPath(path, r, radius);
    SolidBrush brush(c);
    g.FillPath(&brush, &path);
}

inline void StrokeRound(Graphics& g, const RectF& r, float radius, const Color& c, float width = 1.0f) {
    if (r.Width <= 0 || r.Height <= 0) return;
    GraphicsPath path;
    RoundPath(path, r, radius);
    Pen pen(c, width);
    g.DrawPath(&pen, &path);
}

inline void Panel(Graphics& g, const RectF& r, float radius, const Color& fill,
                  const Color& border, float borderWidth = 1.0f) {
    FillRound(g, r, radius, fill);
    if (border.GetA() != 0) StrokeRound(g, r, radius, border, borderWidth);
}

inline void FillCircle(Graphics& g, float cx, float cy, float radius, const Color& c) {
    SolidBrush brush(c);
    g.FillEllipse(&brush, cx - radius, cy - radius, radius * 2, radius * 2);
}

inline void StrokeCircle(Graphics& g, float cx, float cy, float radius, const Color& c, float width = 1.0f) {
    Pen pen(c, width);
    g.DrawEllipse(&pen, cx - radius, cy - radius, radius * 2, radius * 2);
}

inline void Line(Graphics& g, float x1, float y1, float x2, float y2, const Color& c, float width = 1.0f) {
    Pen pen(c, width);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawLine(&pen, x1, y1, x2, y2);
}

inline void SoftShadow(Graphics& g, const RectF& r, float radius, int spread, BYTE alpha) {
    for (int i = spread; i >= 1; --i) {
        BYTE a = (BYTE)(alpha * (spread - i + 1) / (spread * (spread + 1) / 2));
        RectF rr(r.X - i, r.Y - i + 3, r.Width + i * 2, r.Height + i * 2);
        FillRound(g, rr, radius + i, Color(a, 0, 0, 0));
    }
}

}  // namespace uidraw

#endif
