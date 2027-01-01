// YuanAgent UI-v2 preview.
//
// This is a standalone, self-contained visual prototype. It does not call a
// model and does not read or write user data. The sample workspace path and
// conversations are illustrative. Everything is drawn with Win32 + GDI+ so
// the preview can be built with the project's existing Win7 toolchain.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

#include "ui_draw.h"

using namespace Gdiplus;
using namespace uidraw;

namespace {

const wchar_t* kUi = L"Microsoft YaHei";
const wchar_t* kBrand = L"Segoe UI";
const wchar_t* kMono = L"Consolas";
const int kSendCommand = 41001;
const int kSessionCount = 4;
const float kPi = 3.14159265358979f;

// The prototype stays inside the existing YuanAgent palette (agent_ui.inc:
// U_BG / U_SIDEBAR / U_SURFACE / U_ACCENT). The review is about a crisper,
// calmer composition, not a new brand or a light "editorial notebook" skin.
const unsigned int COL_BG_TOP = 0x141619;
const unsigned int COL_BG_BOTTOM = 0x141619;
const unsigned int COL_SIDEBAR = 0x101215;
const unsigned int COL_SURFACE = 0x1B1E23;
const unsigned int COL_SURFACE_HOVER = 0x23272E;
const unsigned int COL_USER_BUBBLE = 0x223249;
const unsigned int COL_USER_BORDER = 0x2E4662;
const unsigned int COL_BORDER = 0x2A2F37;
const unsigned int COL_BORDER_STRONG = 0x3A414C;
const unsigned int COL_BORDER_SOFT = 0x232830;
const unsigned int COL_ACCENT = 0x6EA8FE;
const unsigned int COL_ACCENT_BRIGHT = 0x5C94EC;
const unsigned int COL_ACCENT_INK = 0xFFFFFF;
const unsigned int COL_TEXT = 0xECEFF4;
const unsigned int COL_TEXT_2 = 0xC7CDD6;
const unsigned int COL_TEXT_3 = 0x8A93A0;
const unsigned int COL_AMBER = 0xF8D284;
const unsigned int COL_RED = 0xE8777E;
const unsigned int COL_OK = 0x5CC99A;

inline Color col(unsigned int rgb, unsigned char alpha = 255) { return Hex(rgb, alpha); }

enum ActionId {
    ACT_NONE = 0,
    ACT_NEW,
    ACT_SEARCH,
    ACT_SESSION = 10,
    ACT_SETTINGS = 20,
    ACT_EXPORT,
    ACT_CHANGES,
    ACT_UNDO,
    ACT_SEND,
    ACT_ATTACH,
    ACT_MODEL,
    ACT_MODAL_OUTSIDE = 60,
    ACT_MODAL_CANCEL,
    ACT_MODAL_CONFIRM
};

struct DemoSession {
    const wchar_t* title;
    const wchar_t* preview;
    const wchar_t* stamp;
    const wchar_t* prompt;
    const wchar_t* answer;
    const wchar_t* status;
    bool pending;
};

const DemoSession kSessions[kSessionCount] = {
    {L"完善撤销体验", L"让文件改动更安全、更易理解", L"刚刚",
     L"帮我把文件撤销的体验理清楚，让冲突原因一眼能看懂。",
     L"把“能否撤销”和“为什么不能撤销”放在你决定的地方。文件改动、备份状态和冲突原因都应该在同一张卡片里。\n确认前如果文件又被改动，我会先提示冲突，不会直接覆盖新内容。",
     L"离线回归 228 项通过   ·   用时 1 分 12 秒", false},
    {L"Win7 兼容清单", L"核对公开版的运行依赖", L"昨天",
     L"公开版在 Win7 上已经验证过了吗？",
     L"还没有。当前机器没有可用的 Windows 7 环境。Windows 11 上的离线回归和窗口实测不能替代目标系统验收。\n下一步是拿到合法的 Win7 x86 隔离环境，从公开包开始跑最短关键路径。",
     L"证据状态   ·   目标环境待验证", true},
    {L"发布 v1.2.0", L"文件撤销功能已上线", L"周三",
     L"这版发布包含哪些内容？",
     L"v1.2.0 加入了同一任务内的文件自动备份、最终状态核对与冲突保护，并已发布到 GitHub。旧版 v1.1.0 保持可下载。",
     L"已发布   ·   公开 Release 可下载", false},
    {L"模型连接排查", L"完成最小真实回归", L"12/26",
     L"最小真实回归跑通了吗？",
     L"跑通了。受预算保护的隔离探针完成了一次真实 DeepSeek 请求，模型调用 read_file 并返回了文件里的种子值。",
     L"已实测   ·   仅代表核心探针", false}
};

struct Layout {
    float w, h, sidebar, mainW, cx, cw, cardX, cardY, cardW;
    RectF newBtn, searchBtn, session[kSessionCount], workspace, settingsBtn;
    RectF exportBtn, changesChip, card, undoBtn, composer, editRect, sendBtn;
    RectF modal, modalClose, modalCancel, modalConfirm;
};

struct AppState {
    float scale;
    int dpi;
    float clientW, clientH;
    int activeSession;
    bool customConversation;
    bool newBlank;
    bool undone;
    std::wstring customPrompt;
    int modal;  // 1 = undo confirmation
    int hover;
    std::wstring toast;
    DWORD toastUntil;
    bool tracking;
    HWND window, edit;
    WNDPROC oldEditProc;
    HBRUSH editBrush;
    int minTrackW, minTrackH;
    AppState()
        : scale(1.0f), dpi(96), clientW(1440), clientH(900), activeSession(0),
          customConversation(false), newBlank(false), undone(false), modal(0), hover(0),
          toastUntil(0), tracking(false), window(0), edit(0), oldEditProc(0), editBrush(0),
          minTrackW(0), minTrackH(0) {}
};

AppState S;

inline float Px(float logical) { return logical * S.scale; }
inline int Pi(float logical) { return (int)std::floor(logical * S.scale + 0.5f); }

// ---------------------------------------------------------------------------
// Vector icons. No icon font or runtime asset is required.

void DrawSparkle(Graphics& g, float cx, float cy, float r, const Color& c) {
    PointF pts[8];
    for (int i = 0; i < 8; ++i) {
        float rr = (i % 2 == 0) ? r : r * 0.29f;
        double a = -kPi / 2.0 + i * kPi / 4.0;
        pts[i] = PointF(cx + (float)std::cos(a) * rr, cy + (float)std::sin(a) * rr);
    }
    SolidBrush b(c);
    g.FillPolygon(&b, pts, 8);
}

void DrawLogo(Graphics& g, float x, float y, float size, float radius) {
    // A quiet name seal instead of a glittering "AI" sparkle.
    float r = std::min(3.0f, radius * 0.28f);
    Panel(g, Box(x, y, size, size), r, col(COL_ACCENT), col(COL_ACCENT));
    TextCentered(g, L"原", FontOf(kUi, std::max(10.0f, size * 0.46f), FontStyleBold),
                 Box(x, y - size * 0.025f, size, size), col(COL_ACCENT_INK));
}

void DrawPlus(Graphics& g, float cx, float cy, float r, const Color& c, float width = 1.8f) {
    Line(g, cx - r, cy, cx + r, cy, c, width);
    Line(g, cx, cy - r, cx, cy + r, c, width);
}

void DrawSearch(Graphics& g, float cx, float cy, const Color& c) {
    Pen pen(c, 1.65f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawEllipse(&pen, cx - 5.5f, cy - 5.5f, 10.0f, 10.0f);
    g.DrawLine(&pen, cx + 3.0f, cy + 3.0f, cx + 7.0f, cy + 7.0f);
}

void DrawUndo(Graphics& g, float cx, float cy, const Color& c, float width = 1.75f) {
    Pen pen(c, width);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    GraphicsPath path;
    // A compact U-turn: tail rises on the right, the arrow points left.
    path.AddBezier(cx + 6.0f, cy + 5.0f, cx + 6.0f, cy - 1.0f,
                   cx + 3.0f, cy - 4.0f, cx - 5.5f, cy - 4.0f);
    g.DrawPath(&pen, &path);
    g.DrawLine(&pen, cx - 5.5f, cy - 4.0f, cx - 1.0f, cy - 8.0f);
    g.DrawLine(&pen, cx - 5.5f, cy - 4.0f, cx - 1.0f, cy + 0.2f);
}

void DrawDocument(Graphics& g, float cx, float cy, const Color& c) {
    Pen pen(c, 1.35f);
    pen.SetLineJoin(LineJoinRound);
    GraphicsPath p;
    p.AddLine(cx - 4.0f, cy - 6.0f, cx + 1.0f, cy - 6.0f);
    p.AddLine(cx + 1.0f, cy - 6.0f, cx + 4.5f, cy - 2.5f);
    p.AddLine(cx + 4.5f, cy - 2.5f, cx + 4.5f, cy + 6.0f);
    p.AddLine(cx + 4.5f, cy + 6.0f, cx - 4.0f, cy + 6.0f);
    p.AddLine(cx - 4.0f, cy + 6.0f, cx - 4.0f, cy - 6.0f);
    g.DrawPath(&pen, &p);
    Line(g, cx + 1.0f, cy - 6.0f, cx + 1.0f, cy - 2.5f, c, 1.25f);
    Line(g, cx + 1.0f, cy - 2.5f, cx + 4.5f, cy - 2.5f, c, 1.25f);
    Line(g, cx - 1.8f, cy + 1.5f, cx + 2.2f, cy + 1.5f, c, 1.15f);
    Line(g, cx - 1.8f, cy + 4.0f, cx + 1.0f, cy + 4.0f, c, 1.15f);
}

void DrawDownload(Graphics& g, float cx, float cy, const Color& c) {
    Pen pen(c, 1.6f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawLine(&pen, cx, cy - 6.0f, cx, cy + 2.0f);
    g.DrawLine(&pen, cx, cy + 2.0f, cx - 3.3f, cy - 1.3f);
    g.DrawLine(&pen, cx, cy + 2.0f, cx + 3.3f, cy - 1.3f);
    g.DrawLine(&pen, cx - 6.0f, cy + 3.5f, cx - 6.0f, cy + 5.5f);
    g.DrawLine(&pen, cx - 6.0f, cy + 5.5f, cx + 6.0f, cy + 5.5f);
    g.DrawLine(&pen, cx + 6.0f, cy + 3.5f, cx + 6.0f, cy + 5.5f);
}

void DrawFolder(Graphics& g, float cx, float cy, const Color& c) {
    Pen pen(c, 1.45f);
    pen.SetLineJoin(LineJoinRound);
    GraphicsPath p;
    p.AddLine(cx - 7.5f, cy - 5.0f, cx - 2.0f, cy - 5.0f);
    p.AddLine(cx - 2.0f, cy - 5.0f, cx + 0.3f, cy - 2.8f);
    p.AddLine(cx + 0.3f, cy - 2.8f, cx + 7.5f, cy - 2.8f);
    p.AddLine(cx + 7.5f, cy - 2.8f, cx + 7.5f, cy + 5.3f);
    p.AddLine(cx + 7.5f, cy + 5.3f, cx - 7.5f, cy + 5.3f);
    p.AddLine(cx - 7.5f, cy + 5.3f, cx - 7.5f, cy - 5.0f);
    g.DrawPath(&pen, &p);
    Line(g, cx - 7.5f, cy - 0.5f, cx + 7.5f, cy - 0.5f, c, 1.1f);
}

void DrawSliders(Graphics& g, float cx, float cy, const Color& c, const Color& bg) {
    float ys[3] = {cy - 4.5f, cy, cy + 4.5f};
    float knobs[3] = {cx + 2.5f, cx - 3.0f, cx + 1.0f};
    for (int i = 0; i < 3; ++i) Line(g, cx - 7.0f, ys[i], cx + 7.0f, ys[i], c, 1.45f);
    for (int i = 0; i < 3; ++i) {
        FillCircle(g, knobs[i], ys[i], 2.25f, bg);
        StrokeCircle(g, knobs[i], ys[i], 2.25f, c, 1.45f);
    }
}

void DrawCheck(Graphics& g, float cx, float cy, float r, const Color& c, float width = 1.65f) {
    Pen pen(c, width);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawLine(&pen, cx - r, cy, cx - r * 0.25f, cy + r * 0.72f);
    g.DrawLine(&pen, cx - r * 0.25f, cy + r * 0.72f, cx + r, cy - r * 0.62f);
}

void DrawChevronDown(Graphics& g, float cx, float cy, const Color& c) {
    Pen pen(c, 1.5f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    g.DrawLine(&pen, cx - 3.5f, cy - 1.5f, cx, cy + 2.0f);
    g.DrawLine(&pen, cx, cy + 2.0f, cx + 3.5f, cy - 1.5f);
}

void DrawClose(Graphics& g, float cx, float cy, const Color& c) {
    Line(g, cx - 5.0f, cy - 5.0f, cx + 5.0f, cy + 5.0f, c, 1.7f);
    Line(g, cx + 5.0f, cy - 5.0f, cx - 5.0f, cy + 5.0f, c, 1.7f);
}

// ---------------------------------------------------------------------------
// Layout: all numbers are logical pixels; the Graphics transform handles DPI.

Layout MakeLayout(float w, float h) {
    Layout L;
    L.w = w;
    L.h = h;
    L.sidebar = 252.0f;
    L.mainW = w - L.sidebar;
    L.cw = std::min(900.0f, L.mainW - 80.0f);
    if (L.cw < 640.0f) L.cw = std::max(480.0f, L.mainW - 48.0f);
    L.cx = L.sidebar + (L.mainW - L.cw) * 0.5f;

    L.newBtn = Box(18, 92, 216, 44);
    L.searchBtn = Box(18, 148, 216, 34);
    for (int i = 0; i < kSessionCount; ++i) L.session[i] = Box(10, 216 + i * 64, 232, 58);
    L.workspace = Box(18, h - 174, 216, 92);
    L.settingsBtn = Box(10, h - 60, 232, 44);

    L.exportBtn = Box(w - 30 - 88, 19, 88, 36);
    L.changesChip = Box(L.exportBtn.X - 12 - 132, 19, 132, 36);

    // Assistant replies share the composer's left edge instead of sitting in
    // an indented column that only looks aligned near the centre.
    L.cardX = L.cx;
    L.cardY = 304;
    L.cardW = std::min(760.0f, L.cw);
    L.card = Box(L.cardX, L.cardY, L.cardW, 258);
    L.undoBtn = Box(L.card.X + L.card.Width - 22 - 150, L.card.Y + 202, 150, 38);

    L.composer = Box(L.cx, h - 154, L.cw, 116);
    L.editRect = Box(L.cx + 18, L.composer.Y + 14, L.cw - 36, 36);
    L.sendBtn = Box(L.composer.X + L.composer.Width - 14 - 38, L.composer.Y + 64, 38, 38);

    L.modal = Box((w - 548) * 0.5f, (h - 426) * 0.5f, 548, 426);
    L.modalConfirm = Box(L.modal.X + L.modal.Width - 28 - 138,
                         L.modal.Y + L.modal.Height - 68, 138, 40);
    L.modalCancel = Box(L.modalConfirm.X - 12 - 108, L.modalConfirm.Y, 108, 40);
    L.modalClose = Box(L.modal.X + L.modal.Width - 48, L.modal.Y + 12, 36, 36);
    return L;
}

bool Inside(const RectF& r, float x, float y) {
    return x >= r.X && x <= r.X + r.Width && y >= r.Y && y <= r.Y + r.Height;
}

bool IsHandAction(int a) {
    if (a == ACT_NONE || a == ACT_MODAL_OUTSIDE) return false;
    return true;
}

std::wstring Fit(const std::wstring& s, size_t maxChars) {
    if (s.size() <= maxChars) return s;
    return s.substr(0, maxChars - 1) + L"\u2026";
}

void ShowToast(const std::wstring& text, DWORD ms = 3000) {
    S.toast = text;
    S.toastUntil = GetTickCount() + ms;
    if (S.window) SetTimer(S.window, 1, 250, NULL);
    if (S.window) InvalidateRect(S.window, NULL, FALSE);
}

// ---------------------------------------------------------------------------
// Painting.

void DrawSidebar(Graphics& g, const Layout& L) {
    SolidBrush sideBrush(col(COL_SIDEBAR));
    g.FillRectangle(&sideBrush, 0.0f, 0.0f, L.sidebar, L.h);
    Line(g, L.sidebar - 0.5f, 0.0f, L.sidebar - 0.5f, L.h, col(COL_BORDER), 1.0f);

    DrawLogo(g, 22, 22, 34, 11);
    Text(g, L"YuanAgent", FontOf(kBrand, 19.0f, FontStyleBold), 68, 21, col(COL_TEXT));
    Text(g, L"本机工作台", FontOf(kUi, 10.8f), 69, 46, col(COL_TEXT_3));

    Color newFill = (S.hover == ACT_NEW) ? col(COL_ACCENT_BRIGHT) : col(COL_ACCENT);
    Panel(g, L.newBtn, 8, newFill, col(COL_ACCENT_BRIGHT));
    float newMid = L.newBtn.Y + L.newBtn.Height * 0.5f;
    DrawPlus(g, L.newBtn.X + 21, newMid, 5.0f, col(COL_ACCENT_INK), 1.7f);
    Font* nf = FontOf(kUi, 14.0f, FontStyleBold);
    RectF nb = TextBounds(g, L"新对话", nf);
    Text(g, L"新对话", nf, L.newBtn.X + 37, L.newBtn.Y + (L.newBtn.Height - nb.Height) * 0.5f,
         col(COL_ACCENT_INK));
    Font* sf = FontOf(kMono, 10.0f);
    RectF sc = TextBounds(g, L"Ctrl N", sf);
    TextRight(g, L"Ctrl N", sf, L.newBtn.X + L.newBtn.Width - 12,
              L.newBtn.Y + (L.newBtn.Height - sc.Height) * 0.5f - 0.5f,
              col(COL_ACCENT_INK, 175));

    if (S.hover == ACT_SEARCH) Panel(g, L.searchBtn, 8, col(COL_SURFACE_HOVER), col(COL_SURFACE_HOVER));
    float searchMid = L.searchBtn.Y + L.searchBtn.Height * 0.5f;
    DrawSearch(g, L.searchBtn.X + 18, searchMid, col(COL_TEXT_3));
    Font* searchFont = FontOf(kUi, 12.0f);
    RectF sb = TextBounds(g, L"搜索会话", searchFont);
    Text(g, L"搜索会话", searchFont, L.searchBtn.X + 34,
         L.searchBtn.Y + (L.searchBtn.Height - sb.Height) * 0.5f, col(COL_TEXT_2));
    Font* sk = FontOf(kMono, 9.8f);
    RectF skb = TextBounds(g, L"Ctrl K", sk);
    TextRight(g, L"Ctrl K", sk, L.searchBtn.X + L.searchBtn.Width - 11,
              L.searchBtn.Y + (L.searchBtn.Height - skb.Height) * 0.5f, col(COL_TEXT_3));

    Text(g, L"最近会话", FontOf(kUi, 11.0f, FontStyleBold), 24, 195, col(COL_TEXT_3));

    for (int i = 0; i < kSessionCount; ++i) {
        const RectF& r = L.session[i];
        bool active = !S.customConversation && !S.newBlank && S.activeSession == i;
        bool hover = (S.hover == ACT_SESSION + i && S.modal == 0);
        if (active) {
            Panel(g, r, 8, col(COL_SURFACE), col(COL_BORDER));
            Panel(g, Box(r.X + 2, r.Y + 10, 3, r.Height - 20), 1, col(COL_ACCENT), col(COL_ACCENT));
        } else if (hover) {
            Panel(g, r, 8, col(COL_SURFACE_HOVER), col(COL_SURFACE_HOVER));
        }

        std::wstring title = FitText(g, kSessions[i].title, FontOf(kUi, 13.8f, active ? FontStyleBold : FontStyleRegular),
                                     r.Width - 88);
        Text(g, title, FontOf(kUi, 13.8f, active ? FontStyleBold : FontStyleRegular), r.X + 17, r.Y + 8,
             col(COL_TEXT));
        TextRight(g, kSessions[i].stamp, FontOf(kUi, 10.3f), r.X + r.Width - 12, r.Y + 10,
                  col(active ? COL_ACCENT : COL_TEXT_3));
        std::wstring preview = FitText(g, kSessions[i].preview, FontOf(kUi, 11.3f), r.Width - 38);
        Text(g, preview, FontOf(kUi, 11.3f), r.X + 17, r.Y + 31,
             col(active ? COL_TEXT_2 : COL_TEXT_3));
    }

    Line(g, L.workspace.X, L.workspace.Y, L.workspace.X + L.workspace.Width, L.workspace.Y,
         col(COL_BORDER), 1.0f);
    DrawFolder(g, L.workspace.X + 8, L.workspace.Y + 24, col(COL_TEXT_3));
    Text(g, L"当前工作区", FontOf(kUi, 10.8f), L.workspace.X + 23, L.workspace.Y + 15, col(COL_TEXT_3));
    TextRight(g, L"可写", FontOf(kUi, 10.3f), L.workspace.X + L.workspace.Width,
              L.workspace.Y + 15, col(COL_OK));
    Text(g, L"win7agent", FontOf(kBrand, 14.0f, FontStyleBold), L.workspace.X + 2,
         L.workspace.Y + 40, col(COL_TEXT));
    Text(g, FitText(g, L"D:\\deepseek hardness\\win7agent", FontOf(kUi, 10.3f), 208),
         FontOf(kUi, 10.3f), L.workspace.X + 2, L.workspace.Y + 65, col(COL_TEXT_3));

    bool sh = (S.hover == ACT_SETTINGS && S.modal == 0);
    if (sh) Panel(g, L.settingsBtn, 8, col(COL_SURFACE_HOVER), col(COL_SURFACE_HOVER));
    Panel(g, Box(L.settingsBtn.X + 10, L.settingsBtn.Y + 8, 28, 28), 8, col(COL_ACCENT), col(COL_ACCENT));
    TextCentered(g, L"Y", FontOf(kBrand, 11.7f, FontStyleBold),
                 Box(L.settingsBtn.X + 10, L.settingsBtn.Y + 7, 28, 28), col(COL_ACCENT_INK));
    Text(g, L"YuanDian", FontOf(kUi, 12.6f, FontStyleBold), L.settingsBtn.X + 47,
         L.settingsBtn.Y + 5, col(COL_TEXT));
    Text(g, L"模型与设置", FontOf(kUi, 10.3f), L.settingsBtn.X + 47,
         L.settingsBtn.Y + 24, col(COL_TEXT_3));
    DrawSliders(g, L.sidebar - 32, L.settingsBtn.Y + 22, col(COL_TEXT_2),
                sh ? col(COL_SURFACE_HOVER) : col(COL_SIDEBAR));
}

void DrawHeader(Graphics& g, const Layout& L) {
    std::wstring title;
    if (S.customConversation || S.newBlank) title = L"新对话";
    else title = kSessions[S.activeSession].title;

    float left = L.sidebar + 36;
    Font* titleFont = FontOf(kUi, 18.0f, FontStyleBold);
    Text(g, title, titleFont, left, 16, col(COL_TEXT));
    float tw = TextBounds(g, title, titleFont).Width;
    Text(g, L"/ 演示", FontOf(kUi, 11.0f), left + tw + 13, 25, col(COL_TEXT_3));

    Text(g, L"界面预览 · 不连接模型 · 不写入工作区", FontOf(kUi, 11.0f), left, 46,
         col(COL_TEXT_3));

    bool showChanges = !S.customConversation && !S.newBlank && S.activeSession == 0;
    if (showChanges) {
        Color tone = S.undone ? col(COL_OK) : col(COL_ACCENT);
        if (S.hover == ACT_CHANGES && !S.undone) {
            Panel(g, L.changesChip, 8, col(COL_SURFACE_HOVER), col(COL_SURFACE_HOVER));
        }
        TextCentered(g, S.undone ? L"本轮改动已撤销" : L"本轮 3 项改动  ›",
                     FontOf(kUi, 11.8f, FontStyleBold), L.changesChip, tone);
    }

    bool hx = S.hover == ACT_EXPORT;
    if (hx) Panel(g, L.exportBtn, 8, col(COL_SURFACE_HOVER), col(COL_SURFACE_HOVER));
    DrawDownload(g, L.exportBtn.X + 21, L.exportBtn.Y + 18, col(COL_TEXT_2));
    TextCentered(g, L"导出", FontOf(kUi, 12.0f), Box(L.exportBtn.X + 32, L.exportBtn.Y, 48,
                 L.exportBtn.Height), col(hx ? COL_TEXT : COL_TEXT_2));
    Line(g, L.sidebar, 75.5f, L.w - 1, 75.5f, col(COL_BORDER), 1.0f);
}

float DrawUserBubble(Graphics& g, const Layout& L, const std::wstring& raw, float top) {
    // Keep the familiar right-aligned message bubble from the main program.
    // It uses the same selected-blue surface family as U_SURFACE_SELECT.
    std::wstring text = Fit(raw, 220);
    Font* f = FontOf(kUi, 14.5f);
    float right = L.cx + L.cw;
    float maxWidth = std::min(680.0f, L.cw - 90);
    std::vector<std::wstring> lines = WrapText(g, text, f, maxWidth - 30);
    float textW = 0.0f;
    for (size_t i = 0; i < lines.size(); ++i) {
        textW = std::max(textW, TextBounds(g, lines[i], f).Width);
    }
    float lineH = 24.0f;
    float bubbleW = std::min(maxWidth, textW + 30);
    float bubbleH = (float)lines.size() * lineH + 18.0f;
    float bx = right - bubbleW;
    Panel(g, Box(bx, top, bubbleW, bubbleH), 10, col(COL_USER_BUBBLE), col(COL_USER_BORDER), 1.0f);
    for (size_t i = 0; i < lines.size(); ++i) {
        Text(g, lines[i], f, bx + 15, top + 8 + (float)i * lineH, col(COL_TEXT));
    }
    return top + bubbleH;
}

float DrawAssistantHeader(Graphics& g, const Layout& L, float top, const std::wstring& note) {
    DrawLogo(g, L.cx, top + 1, 24, 10);
    Text(g, L"YuanAgent", FontOf(kBrand, 13.4f, FontStyleBold), L.cx + 33, top + 2, col(COL_TEXT));
    if (!note.empty()) Text(g, note, FontOf(kUi, 10.6f), L.cx + 121, top + 4, col(COL_TEXT_3));
    return top + 38.0f;
}

float DrawWrappedParagraph(Graphics& g, const Layout& L, const std::wstring& text, float top, Font* f,
                           float width, const Color& color, float lineH) {
    // Split explicit paragraphs while preserving intentional blank lines.
    size_t start = 0;
    float y = top;
    while (start <= text.size()) {
        size_t nl = text.find(L'\n', start);
        std::wstring p = text.substr(start, nl == std::wstring::npos ? std::wstring::npos : nl - start);
        if (p.empty()) {
            y += lineH * 0.52f;
        } else {
            std::vector<std::wstring> lines = WrapText(g, p, f, width);
            for (size_t i = 0; i < lines.size(); ++i) {
                // The composer's visible text is inset by its 18px left pad.
                // Use the same text column for every assistant paragraph.
                Text(g, lines[i], f, L.editRect.X, y, color);
                y += lineH;
            }
        }
        if (nl == std::wstring::npos) break;
        start = nl + 1;
    }
    return y;
}

void DrawStatusLine(Graphics& g, const Layout& L, float top, const std::wstring& text, bool warn) {
    Color tone = warn ? col(COL_AMBER) : col(COL_OK);
    // Match the text column inside the composer, not its outer border.
    const float x = L.editRect.X;
    if (!warn) DrawCheck(g, x + 6, top + 8.5f, 3.8f, tone, 1.5f);
    else Line(g, x + 2, top + 8.5f, x + 10, top + 8.5f, tone, 1.5f);
    Text(g, text, FontOf(kUi, 11.1f), x + 18, top, col(warn ? COL_AMBER : COL_TEXT_3));
}

void DrawChangeCard(Graphics& g, const Layout& L) {
    Color tone = S.undone ? col(COL_OK) : col(COL_ACCENT);
    Color fill = S.undone ? col(0x1B2924) : col(COL_SURFACE);
    Panel(g, L.card, 10, fill, col(COL_BORDER));
    float x = L.card.X, y = L.card.Y, w = L.card.Width, h = L.card.Height;
    // The card frame shares the composer frame's left edge. Its content uses
    // the same left inset as the composer text so the two text columns line up.
    const float pad = 18.0f;
    // A flat file-change card: the same charcoal surface as the rest of the
    // app, with one restrained accent for the action and state.
    Panel(g, Box(x + 1, y + 1, 3, h - 2), 1, tone, tone);

    Text(g, S.undone ? L"本轮文件改动已撤销" : L"本轮文件改动",
         FontOf(kUi, 15.6f, FontStyleBold), x + pad, y + 14, col(COL_TEXT));
    Text(g, S.undone ? L"3 个文件已回到本轮开始前的状态" : L"3 个文件 · 修改前版本已保存在本机",
         FontOf(kUi, 11.3f), x + pad, y + 41, col(COL_TEXT_2));

    Font* statusFont = FontOf(kUi, 11.3f, FontStyleBold);
    std::wstring status = S.undone ? L"已撤销" : L"可撤销";
    float statusRight = x + w - 24;
    TextRight(g, status, statusFont, statusRight, y + 19, tone);
    if (S.undone) DrawCheck(g, statusRight - 50, y + 27, 3.8f, tone, 1.5f);
    else DrawUndo(g, statusRight - 51, y + 27, tone, 1.6f);

    Line(g, x + pad, y + 70, x + w - 24, y + 70, col(COL_BORDER_SOFT), 1.0f);

    const wchar_t* names[3] = {L"ui_v2/session_view.cpp", L"ui_v2/theme.h", L"docs/ui-v2-plan.md"};
    const wchar_t* adds[3] = {L"+86", L"+42", L"+18"};
    const wchar_t* dels[3] = {L"-12", L"-3", L"-0"};
    Font* mono = FontOf(kMono, 12.6f);
    for (int i = 0; i < 3; ++i) {
        float ry = y + 81 + i * 29;
        DrawDocument(g, x + pad + 8, ry + 14, col(S.undone ? COL_TEXT_3 : COL_TEXT_2));
        Text(g, FitText(g, names[i], mono, w - 235), mono, x + pad + 27, ry + 3,
             col(S.undone ? COL_TEXT_3 : COL_TEXT_2));
        if (S.undone) {
            TextRight(g, L"已恢复", FontOf(kUi, 11.0f), x + w - 24, ry + 5, col(COL_OK));
        } else {
            TextRight(g, adds[i], mono, x + w - 112, ry + 3, col(COL_OK));
            TextRight(g, dels[i], mono, x + w - 28, ry + 3, i == 2 ? col(COL_TEXT_3) : col(COL_RED));
        }
    }

    Line(g, x + pad, y + 173, x + w - 24, y + 173, col(COL_BORDER_SOFT), 1.0f);
    if (!S.undone) {
        TextCentered(g, L"确认前会再次检查文件状态，冲突时不会覆盖。",
                     FontOf(kUi, 11.2f), Box(x + 24, L.undoBtn.Y, L.undoBtn.X - x - 38,
                     L.undoBtn.Height), col(COL_TEXT_3));
        bool hu = S.hover == ACT_UNDO && S.modal == 0;
        Panel(g, L.undoBtn, 8, hu ? col(COL_ACCENT_BRIGHT) : col(COL_ACCENT), col(COL_ACCENT_BRIGHT));
        Font* bf = FontOf(kUi, 12.6f, FontStyleBold);
        float textW = TextBounds(g, L"撤销本轮改动", bf).Width;
        float total = 18 + 7 + textW;
        float bx = L.undoBtn.X + (L.undoBtn.Width - total) * 0.5f;
        DrawUndo(g, bx + 8, L.undoBtn.Y + 20, col(COL_ACCENT_INK), 1.65f);
        TextCentered(g, L"撤销本轮改动", bf, Box(bx + 24, L.undoBtn.Y, textW + 8, L.undoBtn.Height),
                     col(COL_ACCENT_INK));
    } else {
        RectF done = Box(L.undoBtn.X, L.undoBtn.Y, L.undoBtn.Width, L.undoBtn.Height);
        Panel(g, done, 8, col(0x1D2C26), col(0x2F5948));
        Font* doneFont = FontOf(kUi, 12.6f, FontStyleBold);
        float labelW = TextBounds(g, L"已撤销", doneFont).Width;
        float total = 19 + 8 + labelW;
        float bx = done.X + (done.Width - total) * 0.5f;
        DrawCheck(g, bx + 8, done.Y + 20, 5.0f, col(COL_OK), 1.8f);
        // Centre within the measured label only. Using the control width here
        // would centre it against a second, shifted rectangle and push the
        // glyphs beyond the right edge of the button.
        TextCentered(g, L"已撤销", doneFont, Box(bx + 25, done.Y, labelW + 2, done.Height),
                     col(COL_OK));
    }
}

void DrawDefaultConversation(Graphics& g, const Layout& L) {
    // Date divider.
    Font* small = FontOf(kUi, 10.8f);
    RectF stamp = TextBounds(g, L"今天 16:20", small);
    float mid = L.cx + L.cw * 0.5f;
    Text(g, L"今天 16:20", small, mid - stamp.Width * 0.5f, 96, col(COL_TEXT_3));
    Line(g, L.cx + 60, 104, mid - stamp.Width * 0.5f - 18, 104, col(COL_BORDER_SOFT), 1.0f);
    Line(g, mid + stamp.Width * 0.5f + 18, 104, L.cx + L.cw - 60, 104, col(COL_BORDER_SOFT), 1.0f);

    float bottom = DrawUserBubble(g, L, kSessions[0].prompt, 126);
    float headerTop = bottom + 23;
    float y = DrawAssistantHeader(g, L, headerTop, L"刚刚");
    float width = std::min(730.0f, L.cw - 45);
    y = DrawWrappedParagraph(g, L, kSessions[0].answer, y, FontOf(kUi, 15.0f), width, col(COL_TEXT), 25.5f);
    DrawChangeCard(g, L);
    // The card has its own fixed, measured position in this prototype. Keep the
    // second explanatory paragraph anchored below it.
    y = L.card.Y + L.card.Height + 18;
    size_t second = std::wstring(kSessions[0].answer).find(L'\n');
    if (second != std::wstring::npos) {
        std::wstring p2 = std::wstring(kSessions[0].answer).substr(second + 1);
        y = DrawWrappedParagraph(g, L, p2, y, FontOf(kUi, 15.0f), width, col(COL_TEXT), 25.5f);
    }
    DrawStatusLine(g, L, y + 8, kSessions[0].status, false);
}

void DrawConversation(Graphics& g, const Layout& L) {
    if (S.newBlank) {
        // Keep the opening page on the same left grid as the composer.
        float x = L.editRect.X;
        float right = L.cx + L.cw;
        Text(g, L"空白会话", FontOf(kUi, 11.0f, FontStyleBold), x, 158, col(COL_ACCENT));
        Text(g, L"从一件具体的事开始。", FontOf(kUi, 27.0f, FontStyleBold), x - 1, 187, col(COL_TEXT));
        Text(g, L"写下你要处理的事情。这里只演示界面，不会调用模型，也不会改动工作区里的文件。",
             FontOf(kUi, 13.2f), x, 244, col(COL_TEXT_2));
        Line(g, x, 292, right, 292, col(COL_BORDER), 1.0f);
        Text(g, L"如果需要一点开头，可以试试", FontOf(kUi, 11.0f), x, 314, col(COL_TEXT_3));
        const wchar_t* tips[3] = {L"梳理一份项目计划", L"修改并验证一段代码", L"整理工作区里的文件"};
        const wchar_t* nums[3] = {L"01", L"02", L"03"};
        for (int i = 0; i < 3; ++i) {
            float ty = 354 + i * 52;
            Text(g, nums[i], FontOf(kMono, 11.4f), x, ty + 4, col(COL_ACCENT));
            Text(g, tips[i], FontOf(kUi, 15.3f), x + 44, ty, col(COL_TEXT));
            Line(g, x + 44, ty + 36, right, ty + 36, col(COL_BORDER_SOFT), 1.0f);
        }
        return;
    }

    const DemoSession& d = kSessions[S.activeSession < 0 ? 0 : S.activeSession];
    if (S.customConversation) {
        float bottom = DrawUserBubble(g, L, S.customPrompt, 126);
        float headerTop = bottom + 23;
        float y = DrawAssistantHeader(g, L, headerTop, L"演示回复");
        const wchar_t* reply = L"收到了。这只是界面演示：输入、发送和会话切换可用，但没有连接模型，也不会读取或写入工作区。切回左侧的样例会话，可以查看文件改动记录与撤销确认。";
        y = DrawWrappedParagraph(g, L, reply, y, FontOf(kUi, 15.0f), std::min(730.0f, L.cw - 45),
                                 col(COL_TEXT), 25.5f);
        DrawStatusLine(g, L, y + 10, L"演示回复 · 未连接模型 · 未写入文件", true);
        return;
    }

    if (S.activeSession == 0) {
        DrawDefaultConversation(g, L);
        return;
    }

    Font* small = FontOf(kUi, 10.8f);
    TextCentered(g, L"样例会话", small, Box(L.cx, 96, L.cw, 18), col(COL_TEXT_3));
    float bottom = DrawUserBubble(g, L, d.prompt, 126);
    float headerTop = bottom + 23;
    float y = DrawAssistantHeader(g, L, headerTop, L"刚刚");
    y = DrawWrappedParagraph(g, L, d.answer, y, FontOf(kUi, 15.0f), std::min(730.0f, L.cw - 45),
                             col(COL_TEXT), 25.5f);
    DrawStatusLine(g, L, y + 10, d.status, d.pending);
}

void DrawComposer(Graphics& g, const Layout& L) {
    // Composer: one solid input surface and the familiar blue send action.
    Line(g, L.cx, L.composer.Y - 8, L.cx + L.cw, L.composer.Y - 8, col(COL_BORDER_SOFT), 1.0f);
    Panel(g, L.composer, 10, col(0x181B20), col(COL_BORDER), 1.0f);

    // The right side of the lower control row.
    bool hasText = S.edit && GetWindowTextLengthW(S.edit) > 0;
    Color sendFill = hasText ? ((S.hover == ACT_SEND) ? col(COL_ACCENT_BRIGHT) : col(COL_ACCENT))
                             : col(COL_SURFACE_HOVER);
    Color sendInk = hasText ? col(COL_ACCENT_INK) : col(COL_TEXT_3);
    Panel(g, L.sendBtn, 8, sendFill, sendFill);
    // Upward arrow = send.
    float ax = L.sendBtn.X + 19, ay = L.sendBtn.Y + 20;
    Pen arrow(sendInk, 1.9f);
    arrow.SetStartCap(LineCapRound);
    arrow.SetEndCap(LineCapRound);
    g.DrawLine(&arrow, ax, ay + 5.5f, ax, ay - 5.5f);
    g.DrawLine(&arrow, ax, ay - 5.5f, ax - 4.1f, ay - 1.4f);
    g.DrawLine(&arrow, ax, ay - 5.5f, ax + 4.1f, ay - 1.4f);
    g.DrawLine(&arrow, ax - 5.8f, ay + 5.2f, ax + 5.8f, ay + 5.2f);

    Font* hint = FontOf(kUi, 10.5f);
    std::wstring hintText = L"Enter 发送  ·  Shift+Enter 换行";
    RectF hb = TextBounds(g, hintText, hint);
    Text(g, hintText, hint, L.sendBtn.X - 16 - hb.Width,
         L.sendBtn.Y + (L.sendBtn.Height - hb.Height) * 0.5f - 0.5f, col(COL_TEXT_3));

    float cy = L.sendBtn.Y + 19;
    bool ah = S.hover == ACT_ATTACH && S.modal == 0;
    DrawPlus(g, L.cx + 23, cy, 3.5f, col(ah ? COL_ACCENT : COL_TEXT_2), 1.35f);
    Font* cf = FontOf(kUi, 11.5f);
    RectF ab = TextBounds(g, L"添加文件", cf);
    Text(g, L"添加文件", cf, L.cx + 35, cy - ab.Height * 0.5f - 0.5f,
         col(ah ? COL_ACCENT : COL_TEXT_2));
    Line(g, L.cx + 111, cy - 9, L.cx + 111, cy + 9, col(COL_BORDER), 1.0f);
    bool mh = S.hover == ACT_MODEL && S.modal == 0;
    std::wstring modelText = L"模型：自动选择";
    RectF mb = TextBounds(g, modelText, cf);
    Text(g, modelText, cf, L.cx + 124, cy - mb.Height * 0.5f - 0.5f,
         col(mh ? COL_TEXT : COL_TEXT_2));
    DrawChevronDown(g, L.cx + 124 + mb.Width + 15, cy, col(mh ? COL_TEXT : COL_TEXT_3));

    // Footer under the composer.
    TextCentered(g, L"演示模式 · 不连接模型 · 回复和文件改动均为样例", FontOf(kUi, 10.3f),
                 Box(L.cx, L.h - 29, L.cw, 17), col(COL_TEXT_3));
}

void DrawToast(Graphics& g, const Layout& L) {
    if (S.toast.empty() || (long)(GetTickCount() - S.toastUntil) >= 0) return;
    Font* f = FontOf(kUi, 12.0f);
    float tw = TextBounds(g, S.toast, f).Width;
    float bw = std::min(L.w - 80.0f, tw + 44);
    RectF r((L.w - bw) * 0.5f, L.composer.Y - 50, bw, 36);
    Panel(g, r, 8, col(COL_SURFACE_HOVER), col(COL_BORDER_STRONG));
    TextCentered(g, FitText(g, S.toast, f, bw - 32), f, r, col(COL_TEXT));
}

void DrawUndoModal(Graphics& g, const Layout& L) {
    SolidBrush dim(Color(150, 0, 0, 0));
    g.FillRectangle(&dim, 0.0f, 0.0f, L.w, L.h);

    const RectF& r = L.modal;
    Panel(g, r, 10, col(0x1E2228), col(COL_BORDER_STRONG), 1.0f);
    Panel(g, Box(r.X + 1, r.Y + 1, r.Width - 2, 4), 1, col(COL_ACCENT), col(COL_ACCENT));

    Text(g, L"撤销本轮文件改动？", FontOf(kUi, 21.5f, FontStyleBold), r.X + 30, r.Y + 25, col(COL_TEXT));
    Text(g, L"这次修改涉及 3 个文件，撤销前会再次核对它们的状态。", FontOf(kUi, 11.8f),
         r.X + 31, r.Y + 59, col(COL_TEXT_2));

    RectF closeCell = L.modalClose;
    if (S.hover == ACT_MODAL_CANCEL && false) Panel(g, closeCell, 10, col(COL_SURFACE_HOVER), col(COL_BORDER_SOFT));
    DrawClose(g, r.X + r.Width - 30, r.Y + 30, col(COL_TEXT_2));
    Line(g, r.X + 28, r.Y + 94, r.X + r.Width - 28, r.Y + 94, col(COL_BORDER), 1.0f);

    Text(g, L"将恢复为修改前的版本", FontOf(kUi, 11.2f, FontStyleBold), r.X + 30, r.Y + 112, col(COL_TEXT_2));
    const wchar_t* names[3] = {L"ui_v2/session_view.cpp", L"ui_v2/theme.h", L"docs/ui-v2-plan.md"};
    for (int i = 0; i < 3; ++i) {
        float ry = r.Y + 138 + i * 34;
        DrawDocument(g, r.X + 40, ry + 12, col(COL_TEXT_2));
        Text(g, names[i], FontOf(kMono, 12.4f), r.X + 58, ry + 1, col(COL_TEXT));
        TextRight(g, L"恢复到修改前", FontOf(kUi, 10.8f), r.X + r.Width - 31, ry + 2, col(COL_OK));
        if (i < 2) Line(g, r.X + 58, ry + 30, r.X + r.Width - 30, ry + 30, col(COL_BORDER_SOFT), 1.0f);
    }

    RectF note = Box(r.X + 28, r.Y + 248, r.Width - 56, 44);
    Panel(g, note, 6, col(0x202830), col(COL_BORDER));
    Panel(g, Box(note.X, note.Y, 2, note.Height), 1, col(COL_OK), col(COL_OK));
    Text(g, L"当前没有冲突。确认后会保留一份可查看的撤销记录。", FontOf(kUi, 11.3f),
         note.X + 18, note.Y + 13, col(COL_TEXT_2));

    bool hc = S.hover == ACT_MODAL_CANCEL;
    Panel(g, L.modalCancel, 8, hc ? col(COL_SURFACE_HOVER) : col(COL_SURFACE), col(COL_BORDER_STRONG));
    TextCentered(g, L"保留现状", FontOf(kUi, 12.0f), L.modalCancel, col(COL_TEXT));

    bool hk = S.hover == ACT_MODAL_CONFIRM;
    Panel(g, L.modalConfirm, 8, hk ? col(COL_ACCENT_BRIGHT) : col(COL_ACCENT), col(COL_ACCENT_BRIGHT));
    Font* confirmFont = FontOf(kUi, 12.3f, FontStyleBold);
    RectF confirmText = TextBounds(g, L"确认撤销", confirmFont);
    float total = 18 + 7 + confirmText.Width;
    float bx = L.modalConfirm.X + (L.modalConfirm.Width - total) * 0.5f;
    DrawUndo(g, bx + 8, L.modalConfirm.Y + 20, col(COL_ACCENT_INK), 1.6f);
    Text(g, L"确认撤销", confirmFont, bx + 24,
         L.modalConfirm.Y + (L.modalConfirm.Height - confirmText.Height) * 0.5f,
         col(COL_ACCENT_INK));
}

void Paint(HWND hwnd, HDC targetDc) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int pw = rc.right - rc.left, ph = rc.bottom - rc.top;
    if (pw <= 0 || ph <= 0) return;
    Bitmap buffer(pw, ph, PixelFormat32bppPARGB);
    Graphics g(&buffer);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.ScaleTransform(S.scale, S.scale);

    Layout L = MakeLayout(S.clientW, S.clientH);
    SolidBrush paper(col(COL_BG_TOP));
    g.FillRectangle(&paper, 0.0f, 0.0f, L.w, L.h);

    DrawSidebar(g, L);
    DrawHeader(g, L);
    DrawConversation(g, L);
    DrawComposer(g, L);
    DrawToast(g, L);
    if (S.modal == 1) DrawUndoModal(g, L);

    Graphics screen(targetDc);
    screen.DrawImage(&buffer, 0, 0, pw, ph);
}

// ---------------------------------------------------------------------------
// Interaction and native edit control.

void RepositionEdit() {
    if (!S.edit) return;
    Layout L = MakeLayout(S.clientW, S.clientH);
    MoveWindow(S.edit, Pi(L.editRect.X), Pi(L.editRect.Y), Pi(L.editRect.Width), Pi(L.editRect.Height), TRUE);
}

void InvalidateAll() {
    if (S.window) {
        InvalidateRect(S.window, NULL, FALSE);
        if (S.edit) InvalidateRect(S.edit, NULL, FALSE);
    }
}

void CloseModal() {
    if (!S.modal) return;
    S.modal = 0;
    S.hover = ACT_NONE;
    if (S.edit) ShowWindow(S.edit, SW_SHOW);
    InvalidateAll();
    if (S.edit) SetFocus(S.edit);
}

void OpenUndoModal() {
    if (S.undone || S.customConversation || S.newBlank || S.activeSession != 0) return;
    S.modal = 1;
    S.hover = ACT_NONE;
    if (S.edit) ShowWindow(S.edit, SW_HIDE);
    InvalidateAll();
}

std::wstring DraftText() {
    if (!S.edit) return L"";
    int len = GetWindowTextLengthW(S.edit);
    if (len <= 0) return L"";
    std::vector<wchar_t> buf((size_t)len + 1, L'\0');
    GetWindowTextW(S.edit, &buf[0], len + 1);
    std::wstring text(&buf[0], (size_t)len);
    size_t first = text.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return L"";
    size_t last = text.find_last_not_of(L" \t\r\n");
    return text.substr(first, last - first + 1);
}

void SendDraft() {
    std::wstring text = DraftText();
    if (text.empty()) {
        if (S.edit) SetFocus(S.edit);
        return;
    }
    S.customPrompt = text;
    S.customConversation = true;
    S.newBlank = false;
    S.activeSession = -1;
    S.undone = false;
    if (S.edit) {
        SetWindowTextW(S.edit, L"");
        InvalidateRect(S.edit, NULL, FALSE);
    }
    InvalidateRect(S.window, NULL, FALSE);
    if (S.edit) SetFocus(S.edit);
    ShowToast(L"演示消息已发送到本地界面。");
}

void SetActiveSession(int index) {
    if (index < 0 || index >= kSessionCount) return;
    S.activeSession = index;
    S.customConversation = false;
    S.newBlank = false;
    S.undone = false;
    S.customPrompt.clear();
    if (S.edit) {
        SetWindowTextW(S.edit, L"");
        InvalidateRect(S.edit, NULL, FALSE);
    }
    InvalidateAll();
    if (S.edit) SetFocus(S.edit);
}

void NewConversation() {
    S.activeSession = -1;
    S.customConversation = false;
    S.newBlank = true;
    S.undone = false;
    S.customPrompt.clear();
    if (S.edit) {
        SetWindowTextW(S.edit, L"");
        InvalidateRect(S.edit, NULL, FALSE);
    }
    InvalidateAll();
    if (S.edit) SetFocus(S.edit);
}

void PerformAction(int a) {
    if (S.modal == 1) {
        if (a == ACT_MODAL_CONFIRM) {
            S.undone = true;
            S.modal = 0;
            S.hover = ACT_NONE;
            if (S.edit) ShowWindow(S.edit, SW_SHOW);
            ShowToast(L"已撤销 · 3 个文件已恢复到本轮开始前的状态。", 4200);
            InvalidateAll();
            if (S.edit) SetFocus(S.edit);
        } else if (a != ACT_NONE) {
            CloseModal();
        }
        return;
    }
    if (a >= ACT_SESSION && a < ACT_SESSION + kSessionCount) {
        SetActiveSession(a - ACT_SESSION);
    } else if (a == ACT_NEW) {
        NewConversation();
    } else if (a == ACT_SEARCH) {
        ShowToast(L"演示范围：会话搜索尚未接入。", 2600);
    } else if (a == ACT_EXPORT) {
        ShowToast(L"演示界面：这里会导出当前会话。", 2600);
    } else if (a == ACT_SETTINGS) {
        ShowToast(L"演示范围：设置与模型页将在下一轮展开。", 3000);
    } else if (a == ACT_UNDO || a == ACT_CHANGES) {
        OpenUndoModal();
    } else if (a == ACT_SEND) {
        SendDraft();
    } else if (a == ACT_ATTACH) {
        ShowToast(L"演示范围：文件引用入口将沿用现有能力。", 2600);
    } else if (a == ACT_MODEL) {
        ShowToast(L"演示范围：模型选择器将在设置页接入。", 2600);
    }
    InvalidateAll();
}

int HitAction(float x, float y) {
    Layout L = MakeLayout(S.clientW, S.clientH);
    if (S.modal == 1) {
        if (Inside(L.modalConfirm, x, y)) return ACT_MODAL_CONFIRM;
        if (Inside(L.modalCancel, x, y) || Inside(L.modalClose, x, y)) return ACT_MODAL_CANCEL;
        if (!Inside(L.modal, x, y)) return ACT_MODAL_OUTSIDE;
        return ACT_NONE;
    }
    if (Inside(L.newBtn, x, y)) return ACT_NEW;
    if (Inside(L.searchBtn, x, y)) return ACT_SEARCH;
    for (int i = 0; i < kSessionCount; ++i) if (Inside(L.session[i], x, y)) return ACT_SESSION + i;
    if (Inside(L.settingsBtn, x, y)) return ACT_SETTINGS;
    if (Inside(L.exportBtn, x, y)) return ACT_EXPORT;
    if (!S.customConversation && !S.newBlank && S.activeSession == 0 && Inside(L.changesChip, x, y)) {
        return S.undone ? ACT_NONE : ACT_CHANGES;
    }
    if (!S.newBlank) {
        if (!S.undone && !S.customConversation && S.activeSession == 0 && Inside(L.undoBtn, x, y)) return ACT_UNDO;
        if (Inside(L.sendBtn, x, y)) return ACT_SEND;
        if (Inside(L.composer, x, y) && !Inside(L.editRect, x, y)) {
            if (y >= L.composer.Y + 55 && x < L.cx + 118) return ACT_ATTACH;
            if (y >= L.composer.Y + 55 && x >= L.cx + 118 && x < L.cx + 285) return ACT_MODEL;
        }
    }
    return ACT_NONE;
}

void LogicalPointFromLParam(LPARAM lp, float& x, float& y) {
    x = (float)(short)LOWORD(lp) / S.scale;
    y = (float)(short)HIWORD(lp) / S.scale;
}

void PaintEditPlaceholder(HWND hwnd) {
    if (!hwnd || GetWindowTextLengthW(hwnd) > 0) return;
    HDC dc = GetDC(hwnd);
    if (!dc) return;
    RECT rc;
    GetClientRect(hwnd, &rc);
    Graphics g(dc);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(24, 27, 32));
    g.ScaleTransform(S.scale, S.scale);
    Text(g, L"输入消息…", FontOf(kUi, 14.5f), 0.0f, 0.0f, col(COL_TEXT_3));
    ReleaseDC(hwnd, dc);
}

LRESULT CALLBACK EditWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYDOWN && wParam == VK_RETURN) {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (!shift) {
            PostMessageW(S.window, WM_COMMAND, (WPARAM)kSendCommand, 0);
            return 0;
        }
    }
    if (msg == WM_CHAR && (wParam == L'\r' || wParam == L'\n')) {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (!shift) return 0;
    }
    LRESULT result = CallWindowProcW(S.oldEditProc, hwnd, msg, wParam, lParam);
    if (msg == WM_PAINT) PaintEditPlaceholder(hwnd);
    return result;
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE: {
            int cw = LOWORD(lParam), ch = HIWORD(lParam);
            S.clientW = (float)cw / S.scale;
            S.clientH = (float)ch / S.scale;
            RepositionEdit();
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = S.minTrackW;
            mmi->ptMinTrackSize.y = S.minTrackH;
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            Paint(hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_PRINTCLIENT: {
            Paint(hwnd, reinterpret_cast<HDC>(wParam));
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            if (reinterpret_cast<HWND>(lParam) == S.edit) {
                SetTextColor(dc, RGB(236, 239, 244));
                SetBkColor(dc, RGB(24, 27, 32));
                SetBkMode(dc, OPAQUE);
                return reinterpret_cast<LRESULT>(S.editBrush);
            }
            break;
        }
        case WM_COMMAND: {
            if (LOWORD(wParam) == kSendCommand) {
                SendDraft();
                return 0;
            }
            if (LOWORD(wParam) == 1001 && HIWORD(wParam) == EN_CHANGE) {
                InvalidateRect(hwnd, NULL, FALSE);
            }
            break;
        }
        case WM_MOUSEMOVE: {
            float x, y;
            LogicalPointFromLParam(lParam, x, y);
            int action = HitAction(x, y);
            if (action != S.hover) {
                S.hover = action;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            if (!S.tracking) {
                TRACKMOUSEEVENT tme;
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                tme.dwHoverTime = 0;
                TrackMouseEvent(&tme);
                S.tracking = true;
            }
            return 0;
        }
        case WM_MOUSELEAVE: {
            S.tracking = false;
            if (S.hover != ACT_NONE) {
                S.hover = ACT_NONE;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                int action = HitAction((float)pt.x / S.scale, (float)pt.y / S.scale);
                SetCursor(LoadCursorW(NULL, IsHandAction(action) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONUP: {
            float x, y;
            LogicalPointFromLParam(lParam, x, y);
            int action = HitAction(x, y);
            if (action != ACT_NONE) PerformAction(action);
            return 0;
        }
        case WM_KEYDOWN: {
            if (wParam == VK_ESCAPE && S.modal) {
                CloseModal();
                return 0;
            }
            break;
        }
        case WM_TIMER: {
            if (wParam == 1) {
                if ((long)(GetTickCount() - S.toastUntil) >= 0) {
                    S.toast.clear();
                    KillTimer(hwnd, 1);
                    InvalidateRect(hwnd, NULL, FALSE);
                }
            }
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, 1);
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ApplyDarkTitlebar(HWND window) {
    // The UI already owns all of its client painting. Ask DWM to use the same
    // charcoal surface for the system caption instead of letting the current
    // Windows theme put a bright strip above it. Older systems (including
    // Windows 7) simply ignore the newer attributes and keep the native frame.
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    typedef HRESULT (WINAPI *DwmSetAttributeProc)(HWND, DWORD, LPCVOID, DWORD);
    DwmSetAttributeProc setAttribute =
        reinterpret_cast<DwmSetAttributeProc>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    if (setAttribute) {
        BOOL dark = TRUE;
        HRESULT hr = setAttribute(window, 20, &dark, sizeof(dark));
        if (FAILED(hr)) setAttribute(window, 19, &dark, sizeof(dark));
        COLORREF caption = RGB(20, 22, 25);
        COLORREF text = RGB(236, 239, 244);
        COLORREF border = RGB(42, 47, 55);
        setAttribute(window, 35, &caption, sizeof(caption));
        setAttribute(window, 36, &text, sizeof(text));
        setAttribute(window, 34, &border, sizeof(border));
    }
    FreeLibrary(dwm);
}

bool CreateUi() {
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = inst;
    wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"YuanAgentUiV2DemoWindow";
    if (!RegisterClassExW(&wc)) return false;

    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    DWORD exStyle = 0;
    RECT wr = {0, 0, Pi(1440), Pi(900)};
    AdjustWindowRectEx(&wr, style, FALSE, exStyle);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;

    RECT minwr = {0, 0, Pi(1120), Pi(790)};
    AdjustWindowRectEx(&minwr, style, FALSE, exStyle);
    S.minTrackW = minwr.right - minwr.left;
    S.minTrackH = minwr.bottom - minwr.top;

    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int x = work.left + ((work.right - work.left) - ww) / 2;
    int y = work.top + ((work.bottom - work.top) - wh) / 2;
    if (x < work.left) x = work.left;
    if (y < work.top) y = work.top;

    S.window = CreateWindowExW(exStyle, wc.lpszClassName, L"YuanAgent · UI v2 交互预览",
                               style, x, y, ww, wh, NULL, NULL, inst, NULL);
    if (!S.window) return false;
    ApplyDarkTitlebar(S.window);

    S.clientW = (float)Pi(1440) / S.scale;
    S.clientH = (float)Pi(900) / S.scale;
    S.editBrush = CreateSolidBrush(RGB(24, 27, 32));
    S.edit = CreateWindowExW(0, L"EDIT", L"",
                             WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN |
                                 ES_LEFT | ES_NOHIDESEL,
                             0, 0, 10, 10, S.window, (HMENU)(INT_PTR)1001, inst, NULL);
    if (!S.edit) return false;
    S.oldEditProc = (WNDPROC)SetWindowLongPtrW(S.edit, GWLP_WNDPROC, (LONG_PTR)EditWindowProc);
    HFONT editFont = CreateFontW(-Pi(14.5f), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_DONTCARE, kUi);
    SendMessageW(S.edit, WM_SETFONT, (WPARAM)editFont, TRUE);
    SendMessageW(S.edit, EM_SETLIMITTEXT, (WPARAM)4000, 0);
    SendMessageW(S.edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
    RepositionEdit();
    ShowWindow(S.window, SW_SHOW);
    UpdateWindow(S.window);
    SetFocus(S.edit);
    return true;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    HDC screen = GetDC(NULL);
    S.dpi = screen ? GetDeviceCaps(screen, LOGPIXELSX) : 96;
    if (screen) ReleaseDC(NULL, screen);
    if (S.dpi < 96) S.dpi = 96;
    S.scale = (float)S.dpi / 96.0f;

    GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (GdiplusStartup(&token, &input, NULL) != Ok) return 1;
    if (!CreateUi()) return 2;

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
