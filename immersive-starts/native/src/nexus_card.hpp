// Alerts while an overlay addon hides the game's race HUD notifications. The same file is in Immersive Pitstops and
// Immersive Starts; each defines NEXUS_CARD_NAME, NEXUS_CARD_SAMPLE_TITLE, NEXUS_CARD_SAMPLE_TEXT, NEXUS_CARD_FONT
// and NEXUS_CARD_LOG before including it, and calls nexus_card::init() from its SWOFTY_ON_LOAD.
//
// Our alerts are the game's race HUD toasts (swofty::hud::toast). Two overlay addons replace that part of the HUD and
// have no way for another addon to add a card of its own:
//  - Nexus Hub (nexus.banners) draws its own notification popup; players who use it don't see the game's toasts.
//  - Swofty's F1 Broadcast Overlay (swofty.f1-broadcast-overlay) hides the race HUD's "notifications" part (its log:
//    "stock HUD hidden: ... notifications ...") and draws its own Race Control card.
// While one of them is loaded the alert is drawn as our own card instead, in the F1TV race control style both use
// (navy panel, white sheen, red "!" badge, F1 Display type), the same card whichever overlay it is. It is a real HUD
// element: hud/alerts.json is a hud.slot record, so the game's HUD editor has one row for it ("<addon> Alerts")
// where the player moves, resizes, fades or switches it off. With no such overlay loaded it draws nothing (the
// editor still shows its preview) and the alerts are the game's toasts.
// Left at its default place the card follows the overlay: under Nexus's popup box (its note_x, note_y and note_size
// in <game>\swofty\nexus_banners.cfg, which nexus_banners_ingame.cfg overrides; a 1920 x 154 box at
// ui_scale * size / 100) or under the Broadcast Overlay's Race Control and Incident boxes (its race_control and
// incident HUD slots, read through the core's SwoftyCoreHudSlotRead with an address in its DLL as the caller). Once
// the player has placed it in the editor, that place wins.
// The F1 Display fonts are read from the overlay addon's own folder at load; we ship none.
// With neither overlay loaded, toast() is the game's HUD toast as before.
#pragma once
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <swofty/hud.hpp>
#include <swofty/hud_slot.hpp>
#include <swofty/mixin.hpp>
#include <swofty/overlay.hpp>

namespace nexus_card {
namespace ov = swofty::overlay;
namespace hs = swofty::hud_slot;

enum Mode { kNone, kNexus, kBroadcast };

// the HUD editor row (the same id, rect and anchor as hud/alerts.json)
inline const hs::Slot kSlot{"alerts", NEXUS_CARD_NAME, 0.275f, 0.19f, 0.45f, 0.05f, hs::Anchor::top};

struct Card {
    std::string title, text;
    float secs = 6;
};
struct NexusBox {
    bool on = false;
    float x = 50, y = 3, size = 60; // percent
};

inline std::mutex g_mu;
inline std::deque<Card> g_queue;  // under g_mu
inline NexusBox g_nexus;          // under g_mu
inline std::atomic<int> g_mode{kNone};
inline std::atomic<uint64_t> g_mode_at{0};
inline bool g_font_bold = false, g_font_reg = false;

constexpr uint32_t kNavy = 0x071f32ffu, kRed = 0xc71b2bffu, kGrey = 0xd2d6e0ffu;

inline uint64_t now_ms()
{
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
}

// the game's folder (where swofty\ and the deployed addons are)
inline std::wstring game_dir()
{
    wchar_t w[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, w, MAX_PATH);
    std::wstring exe(w, n);
    size_t cut = exe.find_last_of(L"\\/");
    return cut == std::wstring::npos ? std::wstring() : exe.substr(0, cut + 1);
}

inline void read_kv(const std::wstring &path, std::map<std::string, int> &kv)
{
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        size_t eq = line.find('=');
        if (eq != std::string::npos)
            kv[line.substr(0, eq)] = std::atoi(line.c_str() + eq + 1);
    }
}

inline NexusBox read_nexus()
{
    std::map<std::string, int> kv;
    std::wstring p = game_dir() + L"swofty\\nexus_banners";
    read_kv(p + L".cfg", kv);
    read_kv(p + L"_ingame.cfg", kv);
    auto get = [&](const char *k, int def) {
        auto it = kv.find(k);
        return it == kv.end() ? def : it->second;
    };
    NexusBox b;
    b.on = get("note_on", 0) != 0;
    b.x = float(std::clamp(get("note_x", 50), 0, 100));
    b.y = float(std::clamp(get("note_y", 3), 0, 100));
    b.size = float(std::clamp(get("note_size", 60), 10, 200));
    return b;
}

inline HMODULE fbo_module() { return GetModuleHandleW(L"f1_broadcast_overlay.dll"); }

// Which overlay is in use, read again at most once a second: Nexus Hub with its popup on, else the Broadcast Overlay
inline Mode mode()
{
    uint64_t t = now_ms(), at = g_mode_at.load();
    if (at && t - at < 1000)
        return Mode(g_mode.load());
    g_mode_at = t;
    Mode m = kNone;
    NexusBox nb;
    if (GetModuleHandleW(L"nexus_banners.dll")) {
        nb = read_nexus();
        if (nb.on)
            m = kNexus;
    }
    if (m == kNone && fbo_module())
        m = kBroadcast;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_nexus = nb;
    }
    int was = g_mode.exchange(m);
    if (was != m)
        swofty::log(NEXUS_CARD_LOG " alerts: %s", m == kNexus      ? "own HUD card under Nexus Hub's notification popup"
                                                  : m == kBroadcast ? "own HUD card under the F1 Broadcast Overlay's race control"
                                                                    : "the game's HUD toasts");
    return m;
}

// The bottom of the F1 Broadcast Overlay's Race Control and Incident boxes (px), from its own HUD slots
inline float fbo_bottom(float W, float H)
{
    static const hs::Slot kSlots[] = {
        {"race_control", "Broadcast Race Control", 0.2f, 0.03f, 0.6f, 0.07f, hs::Anchor::top},
        {"incident", "Broadcast Incident", 0.37f, 0.11f, 0.26f, 0.07f, hs::Anchor::top},
    };
    using ReadFn = int (*)(const char *, const void *, SwoftyHudSlotState *);
    static ReadFn read = [] {
        HMODULE core = GetModuleHandleW(L"swofty_core.dll");
        return core ? reinterpret_cast<ReadFn>(GetProcAddress(core, "SwoftyCoreHudSlotRead")) : nullptr;
    }();
    HMODULE fbo = fbo_module();
    float bottom = 0;
    for (auto &s : kSlots) {
        SwoftyHudSlotState st{};
        st.size = sizeof st;
        hs::default_offset(s, st.default_x, st.default_y);
        st.has_default = 1;
        if (!read || !fbo || read(s.id, reinterpret_cast<const void *>(fbo), &st) != 0)
            st = SwoftyHudSlotState{}; // its default place
        hs::Placement p = hs::place(s, st, W, H);
        if (p.visible)
            bottom = std::max(bottom, p.y + p.h);
    }
    return bottom > 0 ? bottom : 0.18f * H;
}

// The F1 Display fonts from the overlay addon's own folder (Broadcast Overlay or Nexus Hub), kept for the process
inline bool load_font(const char *id, std::initializer_list<const wchar_t *> files)
{
    static std::vector<std::vector<char>> keep; // load_font_memory keeps a pointer to the bytes
    std::wstring dir = game_dir() + L"swofty\\addons\\";
    for (const wchar_t *f : files) {
        std::ifstream in(dir + f, std::ios::binary);
        if (!in)
            continue;
        std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (bytes.empty())
            continue;
        keep.push_back(std::move(bytes));
        auto &b = keep.back();
        if (ov::load_font_memory(id, b.data(), b.size()) == ov::Result::ok)
            return true;
    }
    return false;
}

inline std::string upper(std::string_view s)
{
    std::string o(s);
    for (char &c : o)
        if (c >= 'a' && c <= 'z')
            c = char(c - 'a' + 'A');
    return o;
}

inline void text_size(SwoftyPaint *paint, const ov::TextStyle &st, std::string_view s, float &w, float &h)
{
    w = h = 0;
    if (!s.empty())
        ov::measure(paint, st, s, &w, &h);
}

// One card in a box (px): the F1TV race control card. a = 0..1 shown (the wipe), o = opacity
inline void draw_card(SwoftyPaint *paint, float bx, float by, float bw, float bh, const std::string &title,
                      const std::string &text, float wipe, float o)
{
    float k = bh / 100.f; // the card is 100 units tall
    ov::TextStyle th, td;
    th.font = g_font_bold ? NEXUS_CARD_FONT "_b" : "";
    td.font = g_font_reg ? NEXUS_CARD_FONT "_r" : "";
    bool two = !text.empty();
    float hs_ = (two ? 38.f : 44.f) * k, ds = 30.f * k;
    th.size = hs_;
    td.size = ds;
    std::string T = upper(title), D = upper(text);
    float tw = 0, tht = 0, dw = 0, dht = 0;
    text_size(paint, th, T, tw, tht);
    text_size(paint, td, D, dw, dht);
    const float pad = 30.f * k, badge = 79.f * k;
    float cw = std::max(tw, dw) + 2 * pad + badge;
    float maxw = std::max(bw, 300.f * k);
    if (cw > maxw) { // too wide for the box: smaller type
        float f = (maxw - 2 * pad - badge) / std::max(1.f, std::max(tw, dw));
        th.size *= f, td.size *= f;
        text_size(paint, th, T, tw, tht);
        text_size(paint, td, D, dw, dht);
        cw = maxw;
    }
    cw = std::max(cw, 360.f * k);
    float cx = bx + (bw - cw) / 2, cy = by;
    float shown = cw * wipe; // opens from the middle
    ov::OpacityScope op(paint, o);
    ov::ClipScope clip(paint, cx + (cw - shown) / 2, cy, shown, bh);
    float body = cw - badge;
    ov::rect(paint, cx, cy, body, bh, (kNavy & 0xffffff00u) | 0xf0u);
    ov::gradient(paint, cx, cy, body, bh, 0xffffff14u, 0xffffff00u, false); // the sheen
    ov::rect(paint, cx, cy + bh - 3.f * k, body, 3.f * k, 0xffffff26u);
    ov::rect(paint, cx + body, cy, badge, bh, kRed);
    ov::TextStyle bang;
    bang.font = th.font;
    bang.size = 70.f * k;
    bang.align = ov::align::center | ov::align::middle;
    ov::text_in(paint, ov::Rect{cx + body, cy, badge, bh}, bang, "!");
    float tx = cx + pad;
    if (two) {
        th.rgba = 0xffffffffu;
        td.rgba = kGrey;
        float gap = 6.f * k, total = tht + gap + dht, ty = cy + (bh - total) / 2;
        ov::text(paint, tx, ty, th, T);
        ov::text(paint, tx, ty + tht + gap, td, D);
    } else {
        th.rgba = 0xffffffffu;
        ov::text(paint, tx, cy + (bh - tht) / 2, th, T);
    }
}

inline void paint(SwoftyPaint *paint, void *)
{
    static Card cur;
    static uint64_t start = 0;
    static bool named = false;
    const hs::Slot &slot = kSlot;
    if (!named)
        named = hs::declare(slot) == hs::Result::ok;
    Mode m = mode();
    if (m == kNone) { // the game's toasts show: nothing to draw but the editor's preview
        start = 0;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_queue.clear();
        }
        if (!hs::editor_open())
            return;
    }
    float W = 0, H = 0;
    ov::size(paint, &W, &H);
    if (W <= 0 || H <= 0)
        return;
    SwoftyHudSlotState st;
    bool have = hs::read(slot, st) == hs::Result::ok;
    hs::Placement p = hs::place(slot, st, W, H);
    if (!p.visible) { // switched off in the HUD editor
        start = 0;
        std::lock_guard<std::mutex> lk(g_mu);
        g_queue.clear();
        return;
    }
    // left at its default place: follow the overlay's own box
    float bx = p.x, by = p.y, bw = p.w, bh = p.h;
    if (!p.editor_open && !(have && st.found)) {
        float k = ov::ui_scale(paint);
        if (m == kNexus) {
            NexusBox nb;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                nb = g_nexus;
            }
            float kn = k * nb.size / 100.f, nw = 1920.f * kn, nh = 154.f * kn;
            float nx = (W - nw) * nb.x / 100.f, ny = (H - nh) * nb.y / 100.f;
            bx = nx + nw / 2 - bw / 2;
            by = ny + nh + 8.f * k;
        } else if (m == kBroadcast) {
            by = fbo_bottom(W, H) + 8.f * k;
        }
    }
    if (p.editor_open) { // the preview while the player places it
        draw_card(paint, bx, by, bw, bh, NEXUS_CARD_SAMPLE_TITLE, NEXUS_CARD_SAMPLE_TEXT, 1.f, p.opacity);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        uint64_t t = now_ms();
        if (start && t - start > uint64_t(cur.secs * 1000.f))
            start = 0;
        if (!start) {
            if (g_queue.empty())
                return;
            cur = g_queue.front();
            g_queue.pop_front();
            start = t;
        }
    }
    float el = float(now_ms() - start) / 1000.f;
    float open = std::min(1.f, el / 0.4f);
    open = 1 - (1 - open) * (1 - open) * (1 - open); // ease out
    float close = std::clamp((cur.secs - el) / 0.25f, 0.f, 1.f);
    draw_card(paint, bx, by, bw, bh, cur.title, cur.text, open, p.opacity * close);
}

// From the addon's SWOFTY_ON_LOAD: the paint callback (also for the HUD editor's preview) and the fonts
inline void init()
{
    g_font_bold = load_font(NEXUS_CARD_FONT "_b", {L"swofty.f1-broadcast-overlay\\fonts\\Formula1-Display-Bold.ttf",
                                                   L"nexus.banners\\fonts\\f1-bold.ttf"});
    g_font_reg = load_font(NEXUS_CARD_FONT "_r", {L"swofty.f1-broadcast-overlay\\fonts\\Formula1-Display-Regular.otf",
                                                  L"nexus.banners\\fonts\\f1-reg.ttf"});
    bool painting = ov::on_paint(&paint) == ov::Result::ok;
    swofty::log(NEXUS_CARD_LOG " alert card: paint %s, F1 fonts %s", painting ? "on" : "NOT AVAILABLE",
                g_font_bold && g_font_reg ? "loaded" : g_font_bold || g_font_reg ? "partly loaded" : "not found (built-in font)");
}

// The alert: our card while an overlay addon hides the game's notifications, else the game's HUD toast.
inline swofty::hud::Result toast(std::string_view title, std::string_view text = {}, float secs = 4.0f)
{
    if (mode() != kNone) {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_queue.size() < 8)
            g_queue.push_back(Card{std::string(title), std::string(text), std::clamp(secs, 2.f, 30.f)});
        return swofty::hud::Result::ok;
    }
    return swofty::hud::toast(title, text, secs);
}

} // namespace nexus_card
