// Driver Display: a steering wheel LCD for F1 25. Its layout and template (ui/, built by tools/build_ui.py) bind to
// HUD leaves under ui_menu_data.hud_rdash_ that this plugin writes every frame (put / put_flag), plus the game's
// own speed_str and laps_of_fuel_format.
//
// Data: the launcher's live state and race control / tyre damage libraries first; the game's UDP packets (read
// from the game's own sendto calls by udp_tap.hpp, nothing listens on the port) for what only they carry, and the
// launcher's telemetry when the tap has no packets.
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <map>
#include <thread>
#include <swofty/events.hpp>
#include <swofty/game_assets.hpp>
#include <swofty/hooks.hpp>
#include <swofty/hud.hpp>
#include <swofty/career.hpp>
#include <swofty/live.hpp>
#include <swofty/mem.hpp>
#include <swofty/mixin.hpp>
#include <swofty/services.hpp>
#include <swofty/systems/cars.hpp>
#include <swofty/systems/race_control.hpp>
#include <swofty/systems/sessions.hpp>
#include <swofty/systems/speech.hpp>
#include <swofty/systems/tyre_damage.hpp>
#include <swofty/telemetry.hpp>
#include <swofty/view.hpp>
#include "ip_link.hpp"
#include "screens.hpp"
#include "page_config.hpp" // 2.0.6: the settings from the Driver Display page
#include "tp_combos.hpp" // 2.0.0: the screen's page sets
#include "tp_shared.hpp" // 2.2.8: the switch copies shared across pages
#include <ctime>

#include "packet_values.hpp"
#include "team_logos.hpp"
#include "udp_tap.hpp"
#include "ver.h" // VER_STR, from swofty.json at each build (tools/version_h.ps1)

DD_SETTING(bool, verbose, false);
DD_SETTING(int, wear_amber, 40);
DD_SETTING(int, wear_red, 70);
DD_SETTING(std::string_view, shift_lights, "all"); // 2.2.10: the last five LEDs: "all" (the game's) or "progressive"
DD_SETTING(std::string_view, side_lights, "blue"); // 2.0.8: the side lights in overtake / boost: "blue", "white" or "off"
DD_SETTING(std::string_view, delta_ref, "previous"); // the delta against the previous lap or the best one
// 2.2.9: the flag screen setting is gone (each screen has its own flags): brief (4 s) as its default was
DD_SETTING(bool, undercut, true);    // 1.2.2: undercut / overcut calls
constexpr int undercut_window = 3; // seconds: the gap within which a stop next to you counts (1.5.8: no setting)
DD_SETTING(bool, radio_tags, true); // 1.2.3: the engineer's important calls as tags across the bottom row
DD_SETTING(bool, pace_targets, true); // 1.2.7: CATCH / HOLD lap time calls
DD_SETTING(bool, start_lights, true); // 1.2.15: the start lights screen and its GO (off: the normal page)
constexpr int tyre_cold = 17; // 2.2.1: 25 -> 17 (the MFD: Australia C3, ideal 90, still blue at 68, green ~70-75); fixed (the game decides the colours); 2.0.14: a tyre shows blue this many C under its compound's ideal
constexpr int tyre_hot = 20;  // 2.0.15: green up to this many C over it (the MFD: inters green to 90, ideal 70)
constexpr int tyre_red = 40;  // 2.0.15: fully red from this many C over it (the MFD: ~110 on inters)
// 2.3.1: each pop-up and alert can be turned off on the Settings page (Popups); every one on by default
DD_SETTING(bool, pop_formation, true);
DD_SETTING(bool, pop_red, true);
DD_SETTING(bool, pop_sc, true);
DD_SETTING(bool, pop_slow, true);
DD_SETTING(bool, pop_yellow, true);
DD_SETTING(bool, pop_blue, true);
DD_SETTING(bool, pop_green, true);
DD_SETTING(bool, pop_limiter, true);
DD_SETTING(bool, pop_penalties, true);
DD_SETTING(bool, pop_warnings, true);
DD_SETTING(bool, pop_invalid, true);
DD_SETTING(bool, pop_final, true);
DD_SETTING(bool, pop_chequered, true);
DD_SETTING(bool, pop_dnf, true);
DD_SETTING(bool, pop_overtake, true);
DD_SETTING(bool, pop_settings, true);
DD_SETTING(bool, pop_pitstop, true);
DD_SETTING(bool, pop_fastest, true);
DD_SETTING(bool, pop_retired, true);
DD_SETTING(bool, pop_contact, true);
DD_SETTING(bool, pop_backmarker, true);
DD_SETTING(bool, pop_pitwindow, true);
DD_SETTING(bool, pop_rain, true);
DD_SETTING(bool, pop_damage, true);
DD_SETTING(bool, pop_tyrewear, true);
DD_SETTING(bool, pop_puncture, true);
DD_SETTING(bool, pop_sectors, true);
// 2.3.2: the ERS mode pop-up back, off by default (2.0.1-2.3.1 had none: overtake changes it all the time)
DD_SETTING(bool, pop_ers, false);
DD_SETTING(int, page_action, 1); // "UDP Action" number from the game's controls (any device), 0 = off

namespace {

// ------------------------------------------------------------------ HUD leaves
// A leaf is written when its value changes and every 2 s anyway: when the game rebuilds its view model
// (a new session) the leaves start empty again.
struct Leaf {
    std::string path, last;
    int last_b = -1; // 0 / 1 a bool written, 2 a text written
    bool want = false; // 2.2.8: the switch's value as last asked (put_flag_one), written or not yet
    double age = 99.0;
    int logged = 0;
    int split = -1;                  // put_flag: -1 not looked up yet, 0 a plain switch, 1 with _n / _f copies
    Leaf *n = nullptr, *f = nullptr; // its copies when split
    Leaf *t = nullptr, *m = nullptr; // 1.2.27: any team's pages, the McLaren's
    Leaf *e = nullptr;               // 1.2.31: the Mercedes's
    Leaf *b = nullptr;               // 1.2.37: the Red Bull's
    Leaf *am = nullptr;              // 1.3.1: the Aston Martin's (suffix _am)
    Leaf *wi = nullptr;              // 1.3.4: the Williams's (suffix _wi)
    Leaf *au = nullptr;              // 1.3.7: the Audi's (suffix _au)
    Leaf *hs = nullptr;              // 1.3.9: the Haas's (suffix _hs)
    Leaf *al = nullptr;              // 1.3.10: the Alpine's (suffix _al)
    Leaf *cd = nullptr;              // 1.4.2: the Cadillac's (suffix _cd)
    Leaf *vc = nullptr;              // 1.4.3: the Racing Bulls' (suffix _vc)
    Leaf *g[4] = {};                 // 1.4.7: the shared car drawings: _g1 Red Bull + Williams, _g2 Aston Martin +
                                     // Audi, _g3 Haas + Cadillac, _g4 Mercedes + McLaren
};

struct NameHash {
    using is_transparent = void;
    size_t operator()(std::string_view v) const noexcept { return std::hash<std::string_view>{}(v); }
};

double g_step = 0.0;
// the player's car was handed to the human (session.player.control): the end of the race intro / cutscenes
std::atomic<bool> g_to_human{false};
// 2.3.16: no HUD writes from the game's session.end until the next session.start. Five crash reports with 2.3.15
// failed in the game's UI teardown 5-20 s after session.end (writing at F1_25.exe+0x133db6e2 while it flushes the
// elements waiting to be removed), and the dash went on writing the wheel screen through the whole unload (the data
// source falling back to telemetry). Every session.end is followed by a session.start, restarts and flashback-free
// session changes included (seen in the logs), so the dash comes back with the next session.
std::atomic<bool> g_session_over{false};
std::atomic<int64_t> g_player_vehicle{-1}; // the player's vehicle id (live state), for the control event
int g_page = 0; // the dash page shown: 0 race, 1 car
bool g_pop_on = false; // a pop-up box covers the info panel
bool g_overtake = false;
char g_track_flag = 'g'; // 1.2.37: 'r' red flag, 'y' yellow / SC / VSC, 'b' blue flag, 'g' clear (no blinking)
bool g_held_have = false;
double g_held_delta = 0.0; // overtake available or active (2026): ERS SOC shows blue

// the leaf by its name (1.2.1: a hash lookup; 1.2.0 and before built its path and searched every leaf, ~450 times
// a frame). Leaves live for the whole game.
Leaf &leaf(std::string_view name)
{
    static std::unordered_map<std::string, Leaf *, NameHash, std::equal_to<>> all;
    if (auto it = all.find(name); it != all.end())
        return *it->second;
    Leaf *l = new Leaf{"ui_menu_data.hud_rdash_" + std::string(name)};
    all.emplace(std::string(name), l);
    return *l;
}

// (1.2.4 held fast numbers for 0.2 s against the blur of the game's anti-aliasing / upscaling on the wheel
// screen: still blurred and no longer smooth, so 1.2.5 took it out; the game's own wheel screen blurs the same)
// 1.2.33: the 2 s refresh of unchanged values is spread out: at most kRefreshPerTick a tick (20 a second). With
// the team pages every split switch has five copies, and 1.2.31's refreshes all fell due in one tick: ~400 sets
// every 2 s against the launcher's 512-entry hud set queue ("set queue full ... dropping the oldest"), which
// dropped real updates and froze parts of the display. A changed value is always written at once.
constexpr int kRefreshPerTick = 60;
int g_refresh_left = kRefreshPerTick;
// 1.2.36: every write counts against a per-tick budget too. Getting into a team's car turns hundreds of switches
// over at once (1.2.35's log: 467 dropped in that one tick); a write past the budget waits for the next tick (its
// leaf keeps the old value, so it is retried), and switching over takes a few ticks instead of losing writes.
constexpr int kSetsPerTick = 300;
int g_sets_left = kSetsPerTick;

bool refresh_due(double age)
{
    if (age < 2.0 || g_refresh_left <= 0)
        return false;
    g_refresh_left--;
    return true;
}

void put(const char *name, const std::string &v)
{
    Leaf &l = leaf(name);
    l.age += g_step;
    if (l.last_b == 2 && v == l.last && !refresh_due(l.age))
        return;
    if (g_sets_left <= 0)
        return; // the next tick (1.2.36)
    g_sets_left--;
    auto r = swofty::hud::set(l.path, v);
    if (r != swofty::hud::Result::ok) {
        if (l.logged++ < 1)
            swofty::log("[driver-display] hud %s -> %s", l.path.c_str(), swofty::hud::name(r));
        return;
    }
    l.last = v;
    l.last_b = 2;
    l.age = 0.0;
}

void put(const char *name, const char *v)
{
    put(name, std::string(v ? v : ""));
}
void put(const char *, bool) = delete; // a bool goes through put_flag

// ------------------------------------------------------------------ real-driver rev lights (1.2.9)
// The user's report (and a player's): a created driver's steering wheel LEDs show the classic bar (the first five
// green as RPM lights), a real driver's in the same car keep the first group for single mode lights (straight
// mode, overtake). Found by static disassembly of Steam 1.0.145: Car_SteeringWheelLeds_Update (a launcher binding)
// keeps one entry per car (vehicle id order) from +0x70, 0xA8 apart, the count at +0x1180, and builds each car's 15
// LEDs as three groups of five from the entry's group settings at +0x68 / +0x6C / +0x70. The game fills those from
// the car's driver record (+0x588..+0x590) when its lookup finds one, else 2 / 2 / 2: the created driver's.
// Before each update the player's settings are copied from the team-mate's entry (a real driver in the same car;
// else the setting most other cars have). The offsets are our own (from the launcher's notes and the disassembly),
// so every read is guarded and anything unexpected leaves the game's own lights: a game patch that moves them
// turns this off (logged once), never the rest of the dash.
constexpr bool real_rev_lights = true; // 1.5.8: always on (the setting is gone)
namespace revlights {
constexpr uintptr_t kEntries = 0x70, kStride = 0xA8, kCount = 0x1180, kGroups = 0x68;
std::atomic<int> g_stable{-1};   // the player's vehicle id once steady for a second (1.2.12)
std::atomic<bool> g_created{false}; // the career's player driver is a created one (1.2.12)
std::atomic<int> g_applied{0};   // copies made this session (for the log)
std::atomic<bool> g_off{false};  // a check failed: hands off until the session changes
std::atomic<uint32_t> g_gen{0};  // the session the checks ran in
struct Triple {
    uint32_t v[3];
    bool operator==(const Triple &o) const { return v[0] == o.v[0] && v[1] == o.v[1] && v[2] == o.v[2]; }
    bool sane() const { return v[0] < 0x8000 && v[1] < 0x8000 && v[2] < 0x8000; } // 15 flag bits are used
};
bool read3(uintptr_t at, Triple &t)
{
    return swofty::mem::read(at, t.v[0]) && swofty::mem::read(at + 4, t.v[1]) && swofty::mem::read(at + 8, t.v[2]);
}
bool write3(uintptr_t at, const Triple &t)
{
    if (!swofty::mem::readable(at, 12))
        return false;
    __try {
        auto *p = reinterpret_cast<volatile uint32_t *>(at);
        p[0] = t.v[0], p[1] = t.v[1], p[2] = t.v[2];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void off(const char *why)
{
    if (!g_off.exchange(true))
        swofty::log("[driver-display] rev lights: left to the game (%s)", why);
}
void apply(void *self)
{
    if (!bool(real_rev_lights) || g_off.load() || !self)
        return;
    uintptr_t sys = reinterpret_cast<uintptr_t>(self);
    uint64_t count = 0;
    if (!swofty::mem::read(sys + kCount, count))
        return off("the LED system can't be read");
    if (count == 0)
        return; // between sessions
    if (count > 32)
        return off("the LED entry count isn't a car count");
    auto at = [&](uint64_t i) { return sys + kEntries + i * kStride + kGroups; };

    // 1.2.12: a car changed that turned out not to be the player's (a session load reported car 1 as the player for
    // one frame) gets its own settings back, when it still holds the copy
    static int wrote_car = -1;
    static Triple wrote{}, wrote_orig{};
    int me = g_stable.load(); // the player's car once it has been the same for a second (1.2.12)
    if (wrote_car >= 0 && wrote_car != me) {
        Triple now{};
        if (uint64_t(wrote_car) < count && read3(at(uint64_t(wrote_car)), now) && now == wrote) {
            write3(at(uint64_t(wrote_car)), wrote_orig);
            swofty::log("[driver-display] rev lights: car %d (not the player's) gets its own %u/%u/%u back", wrote_car,
                        wrote_orig.v[0], wrote_orig.v[1], wrote_orig.v[2]);
        }
        wrote_car = -1;
    }
    if (me < 0 || uint64_t(me) >= count)
        return;
    Triple mine{};
    if (!read3(at(uint64_t(me)), mine) || !mine.sane())
        return off("the player's LED settings don't look like LED settings");
    // 1.2.12: the copy only for a created player driver (the career's player driver id is a created one: the
    // launcher's career state). A real driver keeps the game's style, his own included (Leclerc's 49 flashes the
    // greens: the game's, which 1.2.9-1.2.11 took for a created driver's because it isn't the common style).
    // 2.2.10: the "progressive" shift lights setting changes any player's last group (below)
    const bool prog = std::string_view(shift_lights) == "progressive";
    if (!g_created.load() && !prog)
        return;
    // the player's style as the game gave it (never our own copy), read again when the game rebuilds the entry
    static uint32_t seen_gen = ~0u;
    static Triple created{};
    static bool have_created = false;
    bool ours = wrote_car == me && mine == wrote;
    if (seen_gen != g_gen.load()) {
        seen_gen = g_gen.load();
        if (!ours)
            created = mine, have_created = true;
    } else if (!ours && !(have_created && mine == created)) {
        created = mine, have_created = true;
    }
    if (!have_created)
        return;
    // the most common real-driver style: the other cars' settings, the player's own (created) style skipped
    Triple best = created;
    int best_n = 0, from = -1;
    for (uint64_t i = 0; g_created.load() && i < count; i++) {
        Triple t{};
        if (int(i) == me || !read3(at(i), t) || !t.sane() || t == created)
            continue;
        int n = 0;
        for (uint64_t k = 0; k < count; k++) {
            Triple u{};
            if (int(k) != me && read3(at(k), u) && u == t)
                n++;
        }
        if (n > best_n)
            best = t, best_n = n, from = int(i);
    }
    if (g_created.load() && from < 0)
        return;
    // 2.2.10: progressive shift lights: the last group (LEDs 11-15) fills one by one with the revs (flag bit 1, as the
    // middle group's greens) instead of all five at once (bit 2, the game's shift light); its other bits kept
    if (prog && (best.v[2] & 4u))
        best.v[2] = (best.v[2] & ~4u) | 2u;
    if (best == mine)
        return;
    if (!write3(at(uint64_t(me)), best))
        return off("the player's LED settings can't be written");
    if (wrote_car != me)
        wrote_orig = created;
    wrote_car = me, wrote = best;
    static int last_from = -2;
    if (from != last_from || g_applied.fetch_add(1) == 0) {
        last_from = from;
        swofty::log("[driver-display] rev lights: player's car %d %u/%u/%u -> %u/%u/%u (%s%s)", me, created.v[0],
                    created.v[1], created.v[2], best.v[0], best.v[1], best.v[2],
                    from >= 0 ? "a created driver: the most common real-driver style" : "the game's style",
                    prog ? ", progressive shift lights" : "");
    }
}
// 2.0.8: the wheel's side lights (three each side of the screen) in overtake / boost. Static disassembly of Steam
// 1.0.145+ (2026-11-16 build, Car_SteeringWheelLeds_Update 0x142f421b0): after the rev lights, each entry's car
// (entry +0xA0) gets the side lights' colour as floats 0..1 at car +0xCFC / +0xD00 / +0xD04 (from the entry's state:
// 3 yellow, else table 0x145805d98: 1 green, 2 blue, 3 magenta, 4 red; white while entry +4/+5 are set) and the left
// and right lights' brightness at +0xD08 / +0xD0C (entry +0x1C / +0x20: 1 or 0, flipped to flash in the pits and under
// the safety car). Written every update, so after the game's own update the player's car gets our colour and both
// sides on, only while the game itself hasn't lit them for 1.2 s: its own flashing always wins.
std::atomic<bool> g_side{false}; // overtake / boost on (the flow thread)
constexpr uintptr_t kCarPtr = 0xA0, kSideRgb = 0xCFC, kSideL = 0xD08, kSideR = 0xD0C;
// +0xCFC..+0xD04 the colour, +0xD08 / +0xD0C both sides on (its own function: __try can't share one with C++ objects)
bool write_side(uintptr_t at, float r, float g, float b)
{
    __try {
        auto *p = reinterpret_cast<volatile float *>(at);
        p[0] = r, p[1] = g, p[2] = b, p[3] = 1.f, p[4] = 1.f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void side(void *self)
{
    if (g_off.load() || !self)
        return;
    static ULONGLONG game_lit = 0;
    static bool logged = false;
    const ULONGLONG now = GetTickCount64();
    int me = g_stable.load();
    uintptr_t sys = reinterpret_cast<uintptr_t>(self);
    uint64_t count = 0;
    if (me < 0 || !swofty::mem::read(sys + kCount, count) || uint64_t(me) >= count || count > 32)
        return;
    uintptr_t car = 0;
    if (!swofty::mem::read(sys + kEntries + uint64_t(me) * kStride + kCarPtr, car) || !car || !swofty::mem::readable(car + kSideRgb, 0x14))
        return;
    float l = 0.f, r = 0.f;
    if (!swofty::mem::read(car + kSideL, l) || !swofty::mem::read(car + kSideR, r))
        return;
    if (!(l >= 0.f && l <= 1.f && r >= 0.f && r <= 1.f))
        return off("the side lights don't look like brightness values");
    if (l > 0.f || r > 0.f) // the game's own (pits, safety car): this frame's values are its own, ours are only after
        game_lit = now;
    std::string_view colour = side_lights;
    if (!g_side.load() || colour == "off" || now - game_lit < 1200)
        return;
    const float w = colour == "white" ? 1.f : 0.f;
    if (!write_side(car + kSideRgb, w, w, 1.f))
        return off("the side lights can't be written");
    if (!logged) {
        logged = true;
        swofty::log("[driver-display] side lights: on in overtake / boost (%s) on car %d", std::string(colour).c_str(), me);
    }
}
void (*orig)(void *, void *, void *, void *) = nullptr;
// the update's own arguments pass straight through (its prototype isn't in the launcher's bindings)
void wrap(void *self, void *a, void *b, void *c)
{
    apply(self);
    orig(self, a, b, c);
    side(self); // 2.0.8: after the game's own side lights
}
const swofty::detail::mixin reg{"Car_SteeringWheelLeds_Update", SWOFTY_MIXIN_WRAP, 0, (void *)&wrap, (void **)&orig};

// the frame side (the flow thread): the team-mate by team badge, a new session re-arms the checks
void frame()
{
    auto ses = swofty::live::session();
    uint32_t gen = ses ? ses->generation : 0;
    if (gen != g_gen.load()) {
        g_gen = gen;
        g_off = false;
        g_applied = 0;
    }
    // the player's car, published once it has been the same for a second (a session load can name another car for
    // a frame)
    static int cand = -1;
    static double held = 0.0;
    auto me = swofty::live::player();
    int v = me ? int(me->vehicle) : -1;
    if (v != cand) {
        cand = v;
        held = 0.0;
        g_stable = -1;
    } else if ((held += g_step) >= 1.0) {
        g_stable = v;
    }
    // 2.0.8: overtake (2026, the game's packets) or ERS mode 3 (2025 overtake, 2026 BOOST) for the side lights
    g_side = (udp_tap::fresh(udp_tap::g.t2_tick) && udp_tap::g.ot_active == 1) ||
             (udp_tap::fresh(udp_tap::g.status_tick) && udp_tap::g.ers_mode == 3);
    // a created player driver: the career's player driver id is a created one (a stock driver's is its stat id in the
    // high half, 0x70000; a created driver's carries its own table in the low half, 0x40001)
    swofty::career::State cs{};
    bool created = false;
    if (swofty::career::state(&cs) == swofty::career::Result::ok && cs.loaded && cs.has_player)
        created = cs.player_driver >= 0x10000 && (cs.player_driver & 0xFFFF) != 0;
    if (created != g_created.load()) {
        g_created = created;
        swofty::log("[driver-display] rev lights: %s (career player driver %#x)", created ? "a created player driver" :
                    "the player isn't a created driver: the game's lights", cs.player_driver);
    }
}
} // namespace revlights

bool g_fer = false;
bool g_car26 = true; // 2.0.14: a 2026 car (its badge ends _26): the 2026 compound file, else the 2025 one  // the car is a real Ferrari, by its badge (1.5.6: not the My Team display set to Ferrari)
char g_team = 0;     // 2.0.0: 's' once a car is loaded: the screen's pages are on
bool g_fp = false;  // 1.2.18: a Ferrari page is showing (1.2.22: every page on the 2026 Ferrari)
char g_fps = 0;     // 1.2.22: its layout: 'r' race, 'q' practice / qualifying, 's' race under a SC, 'd' car, 'p' pit

void put_flag_one(Leaf &l, bool v)
{
    l.want = v;
    l.age += g_step;
    // 1.2.34: a switch that is off is never refreshed (a reset of the game's HUD data leaves it off too); that is
    // every switch of the team pages not in use, and every hidden copy, so only what shows is refreshed
    if (l.last_b == int(v) && (!v || !refresh_due(l.age)))
        return;
    if (g_sets_left <= 0)
        return; // the next tick (1.2.36)
    g_sets_left--;
    if (swofty::hud::set(l.path, v) != swofty::hud::Result::ok)
        return;
    l.last_b = int(v);
    l.age = 0.0;
}

// A switch (2.0.0: one leaf; the multi-team layouts' _n / _f / team copies are gone).
void put_flag(const char *name, bool v) // a separate name: a char buffer would otherwise pick a bool overload over std::string (0.1.x wrote every text as true)
{
    put_flag_one(leaf(name), v);
}

// ------------------------------------------------------------------ the car's state
struct Reading {
    char src = 0; // 'L' live, 'T' telemetry, 0 none
    int speed_kmh = -1, rpm = -1, soc = -1, lap = -1, pos = -1, gap_ms = -1;
    int gear = -99; // -1 reverse, 0 neutral
    float lap_m = -1.f;
    float tel_last_s = -1.f; // the game's own last lap time (telemetry only)
    float fuel_laps = -999.f; // laps of fuel margin, as the game's MFD shows it (telemetry only)
    float tyre[4] = {-1.f, -1.f, -1.f, -1.f}; // FL FR RL RR, deg C (telemetry only)
    float wear[4] = {-1.f, -1.f, -1.f, -1.f}; // FL FR RL RR, % (telemetry only, as Wheel Dash had it)
    bool in_pit = false;
    float game_t = -1.f; // the game's session time (telemetry), seconds
    int ers_mode = -1;
    int gap_b_ms = -1;   // the car behind's gap to this one
    int sc = 0;          // 0 none, 1 safety car, 2 virtual safety car, 3 formation lap
    bool red_flag = false;
    bool red_out = false; // 2.3.30: the red flag is out on the track (not the restart's grid, where red_flag stays on)
    bool sector_yellow = false; // the sector the car is in is under yellow (live state)
    // penalty seconds, unserved drive throughs / stop-gos, warnings, track limit warnings; the result status (2
    // running, 3 finished); pit stops; the visual tyre compound and its age; the chequered flag is out
    int pen_s = -1, dt = -1, sg = -1, warns = -1, tl = -1, result = -1, stops = -1, tyre_vis = -1, tyre_age = -1;
    bool chequered = false;
};

void pit_extras(const swofty::telemetry::CarState &c, Reading &r);

// the telemetry's tyre temperatures keep the UDP order, RL RR FL FR (checked against the raw log line)
void tyres_from(const swofty::telemetry::CarState &c, Reading &r)
{
    static int logged = 0;
    if (logged++ < 2)
        swofty::log("[driver-display] telemetry tyre_temp raw [%.0f %.0f %.0f %.0f]", double(c.tyre_temp[0]),
                    double(c.tyre_temp[1]), double(c.tyre_temp[2]), double(c.tyre_temp[3]));
    r.tyre[2] = c.tyre_temp[0];
    r.tyre[3] = c.tyre_temp[1];
    r.tyre[0] = c.tyre_temp[2];
    r.tyre[1] = c.tyre_temp[3];
    // wear, same UDP order; all zero means no damage packet has arrived (fresh tyres read 0.x, rarely all 0)
    if (c.tyre_wear[0] > 0.f || c.tyre_wear[1] > 0.f || c.tyre_wear[2] > 0.f || c.tyre_wear[3] > 0.f) {
        r.wear[2] = c.tyre_wear[0];
        r.wear[3] = c.tyre_wear[1];
        r.wear[0] = c.tyre_wear[2];
        r.wear[1] = c.tyre_wear[3];
    }
}

Reading from_live()
{
    Reading r;
    auto car = swofty::live::player();
    if (!car)
        return r;
    using swofty::live::has;
    r.src = 'L';
    if (has(*car, SWOFTY_LIVE_HAVE_SPEED)) r.speed_kmh = int(std::lround(car->speed * 3.6f));
    if (has(*car, SWOFTY_LIVE_HAVE_RPM)) r.rpm = int(std::lround(car->rpm));
    if (has(*car, SWOFTY_LIVE_HAVE_GEAR)) r.gear = car->gear;
    if (has(*car, SWOFTY_LIVE_HAVE_ERS_STORE) && car->ers_capacity > 0.f)
        r.soc = int(std::lround(car->ers_store / car->ers_capacity * 100.f));
    if (has(*car, SWOFTY_LIVE_HAVE_PROGRESS)) {
        r.lap = car->lap; // laps completed (0 on the first lap: 0.1.3 log)
        r.lap_m = car->lap_m;
    }
    r.in_pit = swofty::live::in_pit(*car);
    if (auto o = swofty::live::order(); o.player_rank >= 0)
        if (auto b = o.behind(car->vehicle); b && has(*b, SWOFTY_LIVE_HAVE_GAP_AHEAD) && b->gap_ahead_ms != SWOFTY_LIVE_NO_GAP)
            r.gap_b_ms = b->gap_ahead_ms;
    if (auto s = swofty::live::session()) {
        auto sc = swofty::live::safety_car(*s);
        r.sc = sc == swofty::live::SafetyCar::unknown ? 0 : int(sc);
        r.red_flag = s->red_flag != 0;
        r.red_out = s->red_flag == 1; // 1 deployed, 2 suspended (from the strategy screen to the restart)
        // yellow_sectors: one bit per sector of the track under yellow; the car's sector from its live state
        if (has(*s, SWOFTY_LIVE_SHAVE_YELLOW) && has(*car, SWOFTY_LIVE_HAVE_SECTOR) && car->sector < 8)
            r.sector_yellow = (s->yellow_sectors >> car->sector) & 1;
    }
    if (has(*car, SWOFTY_LIVE_HAVE_PENALTIES)) {
        r.pen_s = int(std::lround(car->time_penalty_s));
        r.dt = car->drive_through;
        r.sg = car->stop_go;
        r.warns = car->warnings;
        r.tl = car->track_limit_warnings;
    }
    if (car->result_status) r.result = car->result_status;
    if (auto n = swofty::live::pit_stops(*car)) r.stops = *n;
    if (has(*car, SWOFTY_LIVE_HAVE_TYRE) && car->tyre_visual) r.tyre_vis = car->tyre_visual;
    if (auto s = swofty::live::session()) r.chequered = s->chequered != 0;
    if (has(*car, SWOFTY_LIVE_HAVE_ERS_MODE)) r.ers_mode = car->ers_mode;
    if (has(*car, SWOFTY_LIVE_HAVE_CLASS) && car->position > 0) r.pos = car->position;
    if (has(*car, SWOFTY_LIVE_HAVE_GAP_AHEAD) && car->gap_ahead_ms != SWOFTY_LIVE_NO_GAP) r.gap_ms = car->gap_ahead_ms;
    return r;
}

// the telemetry's player car, when the session state names it
bool telemetry_car(swofty::telemetry::CarState &c)
{
    swofty::telemetry::SessionState s{};
    s.version = swofty::telemetry::version;
    if (swofty::telemetry::session(&s) != swofty::telemetry::Result::ok || !s.udp_format)
        return false;
    c = {};
    c.version = swofty::telemetry::version;
    return swofty::telemetry::car(s.player_index, &c) == swofty::telemetry::Result::ok;
}

// a lap time from the telemetry in seconds; a value too big for seconds is taken as milliseconds
float seconds(float v)
{
    if (!(v > 0.f))
        return -1.f;
    return v > 1000.f ? v / 1000.f : v;
}

Reading from_telemetry()
{
    Reading r;
    swofty::telemetry::CarState c{};
    if (!telemetry_car(c))
        return r;
    r.src = 'T';
    r.speed_kmh = int(std::lround(c.speed * 3.6f)); // m/s (0.0.2's log: 62.9 in 6th gear at 10319 rpm)
    r.rpm = int(std::lround(c.rpm));
    r.gear = c.gear;
    if (c.ers_store >= 0.f) r.soc = int(std::lround(c.ers_store / 4.0e6f * 100.f)); // 4 MJ store
    r.lap = int(c.lap) - 1; // the UDP lap number is the current lap (1 on the first); laps completed, as live
    r.lap_m = c.lap_distance;
    if (c.position > 0) r.pos = c.position;
    if (c.gap_front_ms > 0) r.gap_ms = int(c.gap_front_ms);
    r.tel_last_s = seconds(c.last_lap_time);
    if (c.flags & SWOFTY_CAR_FLAG_STATUS) r.fuel_laps = c.fuel_laps; // only once a status packet filled it (0.1.3 showed +0.00)
    tyres_from(c, r);
    pit_extras(c, r);
    return r;
}

// the telemetry's tyre, stops and penalties where the reading has none (the launcher's decode of the packets)
void pit_extras(const swofty::telemetry::CarState &c, Reading &r)
{
    if (c.version < 2)
        return;
    if (c.flags & SWOFTY_CAR_FLAG_STATUS) {
        if (r.tyre_vis < 0 && c.tyre_visual) r.tyre_vis = c.tyre_visual;
        r.tyre_age = c.tyre_age_laps;
    }
    if (c.flags & SWOFTY_CAR_FLAG_LAP_DATA) {
        if (r.stops < 0) r.stops = c.pit_stops;
        if (r.pen_s < 0) {
            r.pen_s = c.penalty_seconds;
            r.dt = c.drive_through_pens;
            r.sg = c.stop_go_pens;
            r.warns = c.warnings;
            r.tl = c.corner_cut_warnings;
        }
        if (r.result < 0 && c.result_status) r.result = c.result_status;
    }
}

// the tap's lap data and car status where the reading has none (they come straight from the game's packets)
void tap_extras(Reading &r)
{
    auto &G = udp_tap::g;
    if (udp_tap::fresh(G.lap_tick) && G.stops >= 0) {
        if (r.stops < 0) r.stops = G.stops;
        if (r.pen_s < 0) {
            r.pen_s = G.pen_s;
            r.dt = G.unserved_dt;
            r.sg = G.unserved_sg;
            r.warns = G.warns;
            r.tl = G.tl_warns;
        }
        if (r.result < 0 && G.result > 0) r.result = G.result;
    }
    if (udp_tap::fresh(G.status_tick) && !G.from_launcher && G.tyre_visual > 0) {
        r.tyre_vis = G.tyre_visual;
        r.tyre_age = G.tyre_age;
    }
}

// A driver's three-letter code from the name the game's participants packet gives (the launcher's telemetry):
// the surname, written in capitals by the game ("Lewis HAMILTON" -> HAM, "Nyck DE VRIES" -> DEV), else the last
// word. Accented Latin letters lose their accent (PEREZ): the wheel's font has only plain ASCII.
std::string driver_code(const char *name)
{
    static const char latin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"; // U+00C0..U+00FF
    std::string plain;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(name); *p; p++) {
        if (*p < 0x80) plain += char(*p);
        else if (*p == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF) plain += latin1[*++p - 0x80]; // C3 80..BF = U+00C0..U+00FF
    }
    std::vector<std::string> words;
    std::string w;
    for (char c : plain + " ") {
        if (c == ' ' || c == '-') {
            if (!w.empty()) words.push_back(w);
            w.clear();
        } else if (std::isalpha(static_cast<unsigned char>(c))) {
            w += c;
        }
    }
    auto caps = [](const std::string &x) {
        if (x.size() < 2) return false;
        for (char c : x) if (!std::isupper(static_cast<unsigned char>(c))) return false;
        return true;
    };
    std::string surname;
    for (auto &x : words) // the capitalised words, joined (DE VRIES -> DEVRIES)
        if (caps(x)) surname += x;
    if (surname.empty() && !words.empty()) surname = words.back();
    std::string code;
    for (char c : surname) {
        if (code.size() == 3) break;
        code += char(std::toupper(static_cast<unsigned char>(c)));
    }
    return code;
}

// The codes of the cars one place ahead of and behind the player, by the positions in the telemetry's participants
// ("" where there is none, or no telemetry)
void neighbour_codes(std::string &ahead, std::string &behind)
{
    ahead.clear();
    behind.clear();
    swofty::telemetry::SessionState s{};
    s.version = swofty::telemetry::version;
    if (swofty::telemetry::session(&s) != swofty::telemetry::Result::ok || !s.udp_format)
        return;
    // each car's position from its car state (the lap data; 0.4.14-0.4.37 used the participant record's, which
    // never matched: AHEAD / BEHIND stayed words), its name from the participant record (the participants packet)
    auto position = [](uint32_t i) {
        swofty::telemetry::CarState c{};
        c.version = swofty::telemetry::version;
        if (swofty::telemetry::car(i, &c) == swofty::telemetry::Result::ok && c.position > 0)
            return int(c.position);
        swofty::telemetry::Participant p{};
        p.version = swofty::telemetry::version;
        if (swofty::telemetry::participant(i, &p) == swofty::telemetry::Result::ok && p.position > 0)
            return int(p.position);
        return 0;
    };
    int mine = position(s.player_index);
    int named = 0, placed = 0;
    for (uint32_t i = 0; i < 24; i++) {
        swofty::telemetry::Participant p{};
        p.version = swofty::telemetry::version;
        bool has_name = swofty::telemetry::participant(i, &p) == swofty::telemetry::Result::ok && p.name[0];
        int pos = position(i);
        named += has_name;
        placed += pos > 0;
        if (i == s.player_index || !has_name || mine <= 0)
            continue;
        if (pos == mine - 1) ahead = driver_code(p.name);
        else if (pos == mine + 1) behind = driver_code(p.name);
    }
    static int logged_named = -1, logged_placed = -1, logged_mine = -1;
    if (named != logged_named || placed != logged_placed || (mine > 0) != (logged_mine > 0)) {
        swofty::log("[driver-display] driver codes: %d named and %d placed of 24 (participants %u), player %u at P%d",
                    named, placed, s.participant_count, s.player_index, mine);
        logged_named = named;
        logged_placed = placed;
        logged_mine = mine;
    }
}

// The codes of the cars ahead of and behind the player from the live state: the cars by the classification order
// (where the gaps come from too), their names as the game shows them (live::driver_name, the launcher's own
// Sess_Get_CarDriverName lookup, SDK of 2026-11-19; Driver Momentum reads the same). False on a core without it.
bool live_neighbour_codes(std::string &ahead, std::string &behind)
{
    auto car = swofty::live::player();
    if (!car)
        return false;
    auto o = swofty::live::order();
    if (o.player_rank < 0)
        return false;
    bool any = false;
    if (auto a = o.ahead(car->vehicle))
        if (auto n = swofty::live::driver_name(a->vehicle); n && !n->empty()) {
            ahead = driver_code(n->c_str());
            any = true;
        }
    if (auto b = o.behind(car->vehicle))
        if (auto n = swofty::live::driver_name(b->vehicle); n && !n->empty()) {
            behind = driver_code(n->c_str());
            any = true;
        }
    static bool logged = false;
    if (any && !logged) {
        swofty::log("[driver-display] driver codes from the live state's driver names");
        logged = true;
    }
    return any;
}

// the telemetry's last lap time and fuel margin, also while the live state is the source
void telemetry_extras(Reading &r)
{
    swofty::telemetry::CarState c{};
    if (!telemetry_car(c))
        return;
    r.tel_last_s = seconds(c.last_lap_time);
    if (c.flags & SWOFTY_CAR_FLAG_STATUS) r.fuel_laps = c.fuel_laps; // only once a status packet filled it (0.1.3 showed +0.00)
    tyres_from(c, r);
    pit_extras(c, r);
}

// When the tap reads no packets but the launcher's telemetry decodes them (its own UDP hook is on), the values the
// telemetry has stand in: tyre temperatures and wear, brake temperatures, the fuel margin and the car's flag
// (packet order RL RR FL FR, as the tap's). Fuel mix, brake bias, the differential, the ERS mode and the page
// button come from the tap only.
void launcher_fill()
{
    if (udp_tap::fresh(udp_tap::g.udp_status_tick))
        return;
    swofty::telemetry::CarState c{};
    if (!telemetry_car(c) || !(c.flags & SWOFTY_CAR_FLAG_STATUS))
        return;
    static int logged = 0;
    if (!logged++)
        swofty::log("[driver-display] the tap reads no packets: tyres, brakes, fuel and flags from the launcher's telemetry");
    uint64_t now = GetTickCount64();
    static const int order[4] = {2, 3, 0, 1};
    bool temps = false, wear = false;
    for (int i = 0; i < 4; i++) {
        temps = temps || c.tyre_temp[i] > 0.f;
        wear = wear || c.tyre_wear[i] > 0.f;
    }
    for (int i = 0; i < 4; i++) {
        if (temps) udp_tap::g.tyre_inner[order[i]] = int(std::lround(c.tyre_temp[i]));
        if (temps) udp_tap::g.brake_temp[order[i]] = int(std::lround(c.brake_temp[i]));
        if (wear) udp_tap::g.wear[order[i]] = c.tyre_wear[i];
    }
    if (temps) udp_tap::g.tel_tick = now;
    if (wear) udp_tap::g.damage_tick = now;
    if (wear) udp_tap::g.wear_tick = now;
    udp_tap::g.fuel_laps = c.fuel_laps;
    udp_tap::g.fia_flag = c.fia_flag;
    udp_tap::g.status_tick = now;
    udp_tap::g.from_launcher = true;
}

// ------------------------------------------------------------------ the launcher's live state for UDP values (2.3.12)
// Launcher 1.10 reads much of what the game's UDP packets carry from the game's memory: lap times and sectors, the
// penalty counters, tyres and their wear, the ERS mode, the session's laps and time left, the suggested gear, and
// through the car ops brake bias, fuel mix, the differential and the fuel in the tank. While the tap gets no packets
// for a group (the game's UDP output off), live_fill writes those values where the tap would and keeps the group's
// tick fresh, so the dash shows them without UDP. The tap stays first while its packets come: it is what every screen
// was tested with. While both have a value, each pair is logged once (and once more if they disagree for 1.5 s), so a
// log shows whether the live reads match before they're trusted alone.
// Still UDP only: tyre carcass, brake and engine temperatures, the fuel margin and capacity, part damage, the page
// button (a UDP Action), the weather forecast, the pit window, DRS / straight mode / overtake, the penalty and start
// light events.
namespace livefill {
struct SecCar {
    bool init = false;
    uint32_t done = 0, s1 = 0, s2 = 0;
};
SecCar g_cars[SWOFTY_LIVE_MAX_CARS];
uint32_t g_gen = 0xffffffffu;
bool g_left_ok = false;

void check(const char *what, double udp, double live, double tol)
{
    struct St { int said = 0; uint64_t since = 0; };
    static std::map<std::string, St> st;
    St &k = st[what];
    bool agree = std::fabs(udp - live) <= tol;
    uint64_t now = GetTickCount64();
    if (agree) {
        k.since = 0;
        if (!(k.said & 1)) {
            k.said |= 1;
            swofty::log("[driver-display] live check %s: UDP %.3f, live %.3f (agree)", what, udp, live);
        }
    } else {
        if (!k.since) k.since = now;
        if (now - k.since > 1500 && !(k.said & 2)) {
            k.said |= 2;
            swofty::log("[driver-display] live check %s: UDP %.3f, live %.3f (DIFFER for 1.5 s)", what, udp, live);
        }
    }
}

// each car's sectors from its lap times, as the tap's sectors() takes them from the lap data packets: the player's
// latest sector and its colour against the player's best and every car's best (valid laps only)
void sectors(const SwoftyLiveSession &s, int me)
{
    if (s.generation != g_gen) {
        g_gen = s.generation;
        for (auto &c : g_cars) c = SecCar{};
        for (int k = 0; k < 3; k++) {
            udp_tap::g_sec_best[k] = udp_tap::g_sec_pb[k] = 0;
            udp_tap::g.sector_ms[k] = -1;
            udp_tap::g.sector_col[k] = 0;
        }
    }
    for (uint32_t v = 0; v < s.cars && v < SWOFTY_LIVE_MAX_CARS; v++) {
        auto d = swofty::live::car_detail(v);
        if (!d || !swofty::live::has(*d, SWOFTY_LIVE_HAVE_LAP_TIMES))
            continue;
        SecCar &c = g_cars[v];
        const uint32_t s1 = d->current_sector_ms[0], s2 = d->current_sector_ms[1];
        if (!c.init || (d->laps_completed != c.done && d->laps_completed != c.done + 1)) { // new, or a flashback
            c = SecCar{true, d->laps_completed, s1, s2};
            continue;
        }
        const bool cur_bad = !(d->lap_flags & SWOFTY_LIVE_LAP_CURRENT_VALID);
        if (d->laps_completed == c.done + 1) { // the lap ended: its third sector (and any this missed)
            const bool bad = !(d->lap_flags & SWOFTY_LIVE_LAP_LAST_VALID);
            if (!c.s1 && d->last_sector_ms[0]) udp_tap::sector_done(int(v), me, 0, int(d->last_sector_ms[0]), bad);
            if (!c.s2 && d->last_sector_ms[1]) udp_tap::sector_done(int(v), me, 1, int(d->last_sector_ms[1]), bad);
            udp_tap::sector_done(int(v), me, 2, int(d->last_sector_ms[2]), bad);
        } else {
            if (!c.s1 && s1) udp_tap::sector_done(int(v), me, 0, int(s1), cur_bad);
            if (!c.s2 && s2) udp_tap::sector_done(int(v), me, 1, int(s2), cur_bad);
        }
        c.done = d->laps_completed;
        c.s1 = s1;
        c.s2 = s2;
    }
}
} // namespace livefill

void live_fill()
{
    using swofty::live::has;
    auto &G = udp_tap::g;
    livefill::g_left_ok = false;
    auto ses = swofty::live::session();
    auto me = swofty::live::player();
    if (!ses || !me)
        return;
    auto d = swofty::live::car_detail(me->vehicle);
    const uint64_t now = GetTickCount64();
    using livefill::check;
    // a replay, photo mode or the pause menu: the game sends no lap packets there, and the dash holds its lap clock
    const bool held = has(*ses, SWOFTY_LIVE_SHAVE_HUD) &&
                      (ses->hud_hidden_by & (SWOFTY_LIVE_HUD_REPLAY | SWOFTY_LIVE_HUD_PHOTO | SWOFTY_LIVE_HUD_PAUSED));

    // lap data
    if (d && has(*d, SWOFTY_LIVE_HAVE_LAP_TIMES) && has(*me, SWOFTY_LIVE_HAVE_PROGRESS) && !held) {
        const float dist = me->total_m < 0.f ? me->total_m : me->lap_m; // negative before the line, as UDP
        const int lap = me->lap + 1;
        const bool invalid = !(d->lap_flags & SWOFTY_LIVE_LAP_CURRENT_VALID);
        if (udp_tap::fresh(G.udp_lap_tick)) {
            if (d->last_lap_ms) check("last lap ms", G.last_lap_ms, d->last_lap_ms, 1);
            check("lap number", G.lap_num, lap, 0);
            check("lap ms", G.cur_lap_ms, d->current_lap_ms, 150);
            check("lap distance", G.lap_dist, dist, 40);
            check("lap invalid", G.lap_invalid ? 1 : 0, invalid ? 1 : 0, 0);
            if (has(*d, SWOFTY_LIVE_HAVE_SC_DELTA)) check("sc delta", G.sc_delta, d->safety_car_delta_s, 0.05);
        } else {
            G.last_lap_ms = d->last_lap_ms;
            G.cur_lap_ms = d->current_lap_ms;
            G.lap_dist = dist;
            G.lap_num = lap;
            G.lap_invalid = invalid;
            if (has(*me, SWOFTY_LIVE_HAVE_PENALTIES)) {
                G.pen_s = int(std::lround(me->time_penalty_s));
                G.warns = me->warnings;
                G.tl_warns = me->track_limit_warnings;
                G.unserved_dt = me->drive_through;
                G.unserved_sg = me->stop_go;
            }
            if (auto n = swofty::live::pit_stops(*me)) G.stops = *n;
            if (has(*me, SWOFTY_LIVE_HAVE_CLASS) && me->result_status) G.result = me->result_status;
            G.sc_ok = has(*d, SWOFTY_LIVE_HAVE_SC_DELTA);
            if (G.sc_ok) G.sc_delta = d->safety_car_delta_s;
            if (has(*d, SWOFTY_LIVE_HAVE_PIT_TIMING)) G.stop_ms = int(d->pit_stop_ms);
            livefill::sectors(*ses, int(me->vehicle));
            G.lap_tick = now;
        }
    }

    // car status: tyres, ERS mode and deployment, fuel mix, brake bias, the fuel in the tank
    {
        swofty::cars::live::Car car(me->vehicle);
        int vis = -1, act = -1, age = -1, ers = -1, mix = -1, bbal = -1;
        float dep = -1.f, tank = -1.f;
        if (has(*me, SWOFTY_LIVE_HAVE_TYRE) && me->tyre_visual) {
            vis = me->tyre_visual;
            act = me->tyre_actual;
        }
        if (d && has(*d, SWOFTY_LIVE_HAVE_TYRE_AGE)) age = d->tyre_age_laps;
        if (has(*me, SWOFTY_LIVE_HAVE_ERS_MODE)) // live: 0 none, 1 medium, 2 overtake, 3 hotlap; UDP swaps the last two
            ers = me->ers_mode == 2 ? 3 : me->ers_mode == 3 ? 2 : me->ers_mode;
        if (has(*me, SWOFTY_LIVE_HAVE_ERS_LAP)) dep = me->ers_deployed_lap;
        if (auto m = swofty::cars::live::fuel_mix(me->vehicle))
            for (int i = 0; i < 4; i++)
                if (uint32_t(*m) == (1u << i)) mix = i;
        if (auto b = car.get(swofty::cars::live::Field::brakes_bias)) bbal = int(std::lround(*b * 100.f));
        if (auto f = car.get(swofty::cars::live::Field::fuel_mass)) tank = *f;
        if (udp_tap::fresh(G.udp_status_tick)) {
            if (vis >= 0) check("tyre visual", G.tyre_visual, vis, 0);
            if (act >= 0) check("tyre actual", G.tyre_actual, act, 0);
            if (age >= 0) check("tyre age", G.tyre_age, age, 0);
            if (ers >= 0) check("ers mode", G.ers_mode, ers, 0);
            if (dep >= 0.f && G.ers_deployed >= 0.f) check("ers deployed", G.ers_deployed, dep, 20000);
            if (mix >= 0) check("fuel mix", G.mix, mix, 0);
            if (bbal >= 0) check("brake bias", G.bbal, bbal, 1);
            if (tank >= 0.f) check("fuel kg", G.fuel_tank, tank, 0.5);
        } else if (vis >= 0 || ers >= 0 || mix >= 0 || bbal >= 0) {
            G.tyre_visual = vis;
            G.tyre_actual = act;
            G.tyre_age = age;
            G.ers_mode = ers;
            G.ers_deployed = dep;
            G.mix = mix;
            G.bbal = bbal;
            G.fuel_tank = tank;
            // the status values the live state hasn't: unknown (not the last packet's, which may be another session's)
            G.fuel_laps = -999.f;
            G.fuel_cap = -1.f;
            G.pit_limiter = -1;
            G.drs_allowed = 0;
            G.fia_flag = d && has(*d, SWOFTY_LIVE_HAVE_FIA_FLAG) ? int(d->fia_flag) : 0;
            G.status_tick = now;
            G.from_launcher = false;
        }
        // the differential (on throttle)
        if (auto v = car.get(swofty::cars::live::Field::diff_on_throttle)) {
            const int diff = int(std::lround(*v * 100.f));
            if (udp_tap::fresh(G.udp_setup_tick)) {
                check("diff", G.diff, diff, 1);
            } else {
                G.diff = diff;
                G.setup_tick = now;
            }
        }
    }

    // tyre wear (RL RR FL FR in the live state, FL FR RL RR here); the live state has no part damage
    if (d && has(*d, SWOFTY_LIVE_HAVE_TYRE_WEAR)) {
        static const int order[4] = {2, 3, 0, 1};
        if (udp_tap::fresh(G.udp_damage_tick)) {
            check("wear FL", G.wear[0], d->tyre_wear[2], 1.0);
        } else {
            for (int i = 0; i < 4; i++) G.wear[order[i]] = d->tyre_wear[i];
            G.wear_tick = now;
        }
    }

    // the session: its laps and time left
    {
        const bool udp = udp_tap::fresh(G.udp_session_tick);
        if (has(*ses, SWOFTY_LIVE_SHAVE_TOTAL_LAPS) && ses->total_laps > 0) {
            if (udp) check("total laps", G.total_laps, ses->total_laps, 0);
            else G.total_laps = int(ses->total_laps);
        }
        if (has(*ses, SWOFTY_LIVE_SHAVE_TIME_LEFT)) {
            if (udp) {
                check("time left", G.session_left, ses->time_left_s, 2);
            } else {
                G.session_left = int(ses->time_left_s);
                livefill::g_left_ok = true;
            }
        }
        if (has(*ses, SWOFTY_LIVE_SHAVE_SUGGESTED_GEAR) && udp_tap::fresh(G.tel_tick))
            check("suggested gear", G.suggested_gear, ses->suggested_gear, 0);
    }
}

// ------------------------------------------------------------------ lap timing and the live delta
// The lap clock runs on frame time while the game isn't paused. A lap ends when the lap counter goes up.
// The best lap's clock is kept every 5 m of lap distance; the delta is the current clock minus the best
// lap's at the same distance.
constexpr float kBin = 5.f;
constexpr int kBins = 2400; // 12 km
struct Laps {
    int lap = -1;
    double clock = 0.0;
    float last_s = -1.f, best_s = -1.f;
    std::vector<float> cur = std::vector<float>(kBins, -1.f), best = std::vector<float>(kBins, -1.f);
    bool have_delta = false;
    double delta = 0.0;
    // the current lap began on a lap counter change this plugin saw. The lap the data first arrives in does
    // not count: it started before (or, on a race grid, the clock ran from the grid; 0.1.3 timed the opening
    // lap from loading in, 107 s for a 83 s lap, and every later delta was 24 s "faster")
    bool whole = false;
    bool frozen_logged = false;
    bool on_grid = false;
    float grid_m = -1.f; // the lap distance of the grid slot
};
Laps g_laps;

void time_laps(const Reading &r, double dt)
{
    Laps &L = g_laps;
    if (r.lap < 0)
        return;
    // The clock follows the game's own session time when the launcher's telemetry has one that moves: it stops
    // in pauses and replays and goes back with a flashback by itself. Without it the clock runs on frame time,
    // stops while the game is paused and while the car is frozen (the instant replay doesn't pause the game but
    // holds the car still: the same lap distance and no speed for over a second, outside the pit lane, where a
    // stop's standing time counts).
    static float still_m = -1.f, prev_m = -1.f;
    static double still_s = 0.0, prev_gt = -1.0, gt_still = 0.0;
    bool use_gt = false;
    double gstep = 0.0;
    if (r.game_t > 0.f) {
        if (prev_gt > 0.0) {
            gstep = double(r.game_t) - prev_gt;
            gt_still = gstep == 0.0 ? gt_still + dt : 0.0;
        }
        prev_gt = r.game_t;
        // a session time stuck while frames run (the UDP feed stopped) is no clock
        use_gt = gt_still < 2.0 && gstep > -30.0 && gstep < 2.0;
    }
    static int gt_logged = -1;
    if (int(use_gt) != gt_logged) {
        gt_logged = int(use_gt);
        swofty::log("[driver-display] lap clock: %s", use_gt ? "the game's session time" : "frame time");
    }
    bool frozen = false;
    if (!use_gt) {
        if (r.lap_m >= 0.f && r.speed_kmh <= 0 && std::fabs(r.lap_m - still_m) < 0.05f && !r.in_pit) {
            still_s += dt;
            frozen = still_s > 1.0;
        } else {
            still_s = 0.0;
        }
        still_m = r.lap_m;
        if (frozen && !L.frozen_logged) {
            L.frozen_logged = true;
            swofty::log("[driver-display] lap clock held: the car is frozen at %.1f m (a replay?), pause reasons %#x",
                        double(r.lap_m), swofty::view::pause_reasons());
        } else if (!frozen) {
            L.frozen_logged = false;
        }
    }
    if (use_gt)
        L.clock += gstep;
    else if (!swofty::view::paused() && !frozen)
        L.clock += dt;

    // A flashback puts the car back on the track (same lap): the clock goes back to the time it had when the car
    // first passed that point, and what came after it is forgotten (0.1.4 kept running and the lap came out 10+ s
    // slow).
    if (r.lap == L.lap && prev_m >= 0.f && r.lap_m >= 0.f && r.lap_m < prev_m - 30.f && prev_m - r.lap_m < 2000.f) {
        int b = int(r.lap_m / kBin);
        if (b >= 0 && b < kBins) {
            // the clock goes back too, also on the game's session time: that doesn't rewind with a flashback
            // (0.2.1: the clock kept running through one and the delta came out +52 s)
            if (L.cur[b] >= 0.f)
                L.clock = L.cur[b];
            for (int i = b + 1; i < kBins; i++)
                L.cur[i] = -1.f;
            static double last_log = -10.0;
            if (L.clock < last_log - 5.0 || L.clock > last_log + 5.0) { // a flashback's rewind takes many frames
                last_log = L.clock;
                swofty::log("[driver-display] flashback: %.0f m -> %.0f m, lap clock back to %.2f", double(prev_m),
                            double(r.lap_m), L.clock);
            }
        }
    }
    prev_m = r.lap_m;

    // A race's opening lap counts from the moment the car leaves its grid slot (0.1.5 skipped it, so the first
    // lap time showed on lap 3). Only when the data arrived with the car standing still outside the pits on
    // lap 0: a garage start (practice, qualifying) is an out lap, not timed.
    // Leaving it takes real movement: 5 km/h and 3 m from the slot (0.4.27's log: "off the grid" half a second after
    // the data came, the car still on the grid; a car settling at load reads 1 km/h or so, and the lap clock ran).
    if (L.lap == 0 && r.lap == 0 && !L.whole) {
        if (r.speed_kmh <= 0 && !r.in_pit && r.lap_m >= 0.f) {
            if (!L.on_grid)
                L.grid_m = r.lap_m;
            L.on_grid = true;
        } else if (L.on_grid && r.speed_kmh >= 5 && std::fabs(r.lap_m - L.grid_m) > 3.f &&
                   r.sc != 3) { // not off on the formation lap: the real start
            L.on_grid = false;
            L.whole = true;
            L.clock = 0.0;
            std::fill(L.cur.begin(), L.cur.end(), -1.f);
            swofty::log("[driver-display] off the grid at %.1f m: the opening lap is timed from here", double(r.lap_m));
        }
    }

    if (r.lap != L.lap) {
        bool next = L.lap >= 0 && r.lap == L.lap + 1;
        if (next && L.whole) {
            L.last_s = float(L.clock);
            if (L.best_s < 0.f || L.last_s < L.best_s) {
                L.best_s = L.last_s;
                L.best = L.cur;
            }
        } else if (!next && L.lap >= 0 && r.lap == L.lap - 1) {
            // a flashback over the line, back into the previous lap: keep the best lap; this lap's start went by
            // before the rewind, so it isn't timed
            L.whole = false;
            L.lap = r.lap;
            L.clock = 0.0;
            std::fill(L.cur.begin(), L.cur.end(), -1.f);
            return;
        } else if (!next && L.lap >= 0) {
            // the counter jumped (a restart): start over
            L = Laps{};
        }
        L.whole = next;
        L.lap = r.lap;
        L.clock = 0.0;
        std::fill(L.cur.begin(), L.cur.end(), -1.f);
    }
    L.have_delta = false;
    if (r.lap_m >= 0.f) {
        int b = int(r.lap_m / kBin);
        if (b >= 0 && b < kBins) {
            if (L.cur[b] < 0.f)
                L.cur[b] = float(L.clock);
            if (L.best_s > 0.f && L.best[b] >= 0.f) {
                L.have_delta = true;
                L.delta = L.clock - L.best[b];
            }
        }
    }
}

// ------------------------------------------------------------------ the delta on the game's own lap clock
// From the game's lap data packets: the game's current lap time against the distance round the lap. The game's
// lap clock rewinds with a flashback and stops in pauses and replays, so nothing needs correcting (Wheel Dash
// worked this way; the addon's own clock above is the fallback while no packets arrive). Every 5 m the lap's time
// is written, overwriting on a second pass, so after a flashback the re-driven part replaces what was abandoned.
// A finished lap becomes the reference when the game's own last lap time for it beats the best one; an
// invalidated lap only while there is no valid reference yet.
struct GameLaps {
    int lap = -1;
    bool whole = false; // the lap was seen from its start
    bool invalid = false;
    std::vector<float> cur = std::vector<float>(kBins, -1.f), best = std::vector<float>(kBins, -1.f), held;
    float best_s = -1.f;
    bool best_invalid = false;
    bool pending = false, held_whole = false, held_invalid = false;
    uint32_t held_old_last = 0, prev_last = 0;
    int held_age = 0;
    bool have = false;
    double delta = 0.0;
    // the previous whole lap, the other reference the delta can use
    std::vector<float> prev = std::vector<float>(kBins, -1.f);
    float prev_s = -1.f;
    bool have_prev = false;
    double delta_prev = 0.0;
};
GameLaps g_game;

void game_laps()
{
    GameLaps &G = g_game;
    G.have = false;
    G.have_prev = false;
    if (!udp_tap::fresh(udp_tap::g.lap_tick))
        return;
    int lap = udp_tap::g.lap_num;
    float t = udp_tap::g.cur_lap_ms / 1000.f, d = udp_tap::g.lap_dist;
    uint32_t last = udp_tap::g.last_lap_ms;
    if (lap <= 0)
        return;
    if (lap != G.lap) {
        if (G.lap > 0 && lap == G.lap + 1) {
            G.held = G.cur;
            G.pending = true;
            G.held_whole = G.whole;
            G.held_invalid = G.invalid;
            G.held_old_last = G.prev_last;
            G.held_age = 0;
            G.whole = true;
        } else {
            // the first lap seen counts if it has only just begun (a race start, a session start)
            G.whole = G.lap < 0 && t < 2.f;
            G.pending = false;
        }
        G.lap = lap;
        G.invalid = false;
        std::fill(G.cur.begin(), G.cur.end(), -1.f);
    }
    // the finished lap's time arrives in a later packet than the lap change: wait for it (up to ~3 s)
    if (G.pending) {
        G.held_age++;
        if (last > 0 && last != G.held_old_last) {
            G.pending = false;
            float lap_s = last / 1000.f;
            if (G.held_whole) {
                G.prev = G.held;
                G.prev_s = lap_s;
            }
            bool better = G.best_s < 0.f || (G.best_invalid && !G.held_invalid) ||
                          (lap_s < G.best_s && (!G.held_invalid || G.best_invalid));
            if (G.held_whole && better) {
                G.best = G.held;
                G.best_s = lap_s;
                G.best_invalid = G.held_invalid;
                swofty::log("[driver-display] reference lap %.3f%s", double(lap_s), G.held_invalid ? " (invalid)" : "");
            }
        } else if (G.held_age > 60) {
            G.pending = false;
        }
    }
    G.prev_last = last;
    G.invalid = G.invalid || udp_tap::g.lap_invalid;
    if (d < 0.f)
        return; // before the line on a race's opening lap
    int b = int(d / kBin);
    if (b < 0 || b >= kBins)
        return;
    G.cur[b] = t;
    // against a reference lap: its time at the nearest point at or behind this one
    auto against = [&](const std::vector<float> &ref, float ref_s, bool &have, double &delta) {
        if (ref_s <= 0.f)
            return;
        for (int i = b; i >= 0 && i > b - 6; i--)
            if (ref[i] >= 0.f) {
                have = true;
                delta = double(t) - ref[i];
                return;
            }
    };
    against(G.best, G.best_s, G.have, G.delta);
    against(G.prev, G.prev_s, G.have_prev, G.delta_prev);
}

std::string laptime(float s)
{
    if (s <= 0.f)
        return "--:--.---";
    int ms = int(std::lround(s * 1000.f));
    char t[24];
    std::snprintf(t, sizeof t, "%d:%02d.%03d", ms / 60000, (ms / 1000) % 60, ms % 1000);
    return t;
}

// ------------------------------------------------------------------ the info panel's pop-ups
// Inside the bottom centre panel: red while a red flag is out, amber while a safety car / VSC is (formation
// laps too), else blue for 2 s after a change (the ERS mode). The ERS mode shows when no box is up.
const char *mix_name(int m)
{
    static const char *names[] = {"LEAN", "STD", "RICH", "MAX"};
    return m >= 0 && m < 4 ? names[m] : "-";
}

// the pop-up in the bottom middle cell: 'b' blue (a setting change), 'a' amber (a warning), 'r' red (the lap is
// invalid); the latest replaces the one up
std::string g_pop_title, g_pop_value;
char g_pop_colour = 'b';
double g_pop_left = 0.0;
void pop(const char *title, const std::string &value, char colour = 'b', double secs = 2.0)
{
    g_pop_title = title;
    g_pop_value = value;
    g_pop_colour = colour;
    g_pop_left = secs;
}

// the full screens for a penalty (white, 4 s) and the chequered flag (4 s when it comes out, 8 s at the finish)
std::string g_pen_title, g_pen_sub, g_chq_title, g_chq_sub;
double g_pen_left = 0.0, g_chq_left = 0.0;
// a warning (track limits, a collision, ...): white on black over the whole screen for 3 s (the black and white
// flag); the cell's small amber pop-up of 0.4.6-0.4.36 was hard to read
// under a safety car / VSC: below the game's SC delta (too fast), and the frame it went below (for SLOW DOWN)
bool g_sc_slow = false, g_sc_slow_rise = false;
bool g_sc_delta = false; // 2.3.21: the delta box shows the game's SC delta (+ is safe, - too fast)
bool g_quali = false;  // page 0's practice / qualifying layout (moved up in 1.2.0)
std::string g_lap_text = "-"; // the race page's LAP n/total, for the safety car screen (1.2.0)
bool g_fcy = false;    // 1.2.40: a safety car / VSC is out (whatever the page), for the team pages' layout
bool g_sc_scr = false; // 1.2.0: the race page's safety car layout is up (page 0, a race layout, SC / VSC out, no flag screen)
std::string g_warn_title = "WARNING", g_warn_sub;
double g_warn_left = 0.0;
void warn(const std::string &sub, const char *title = "WARNING", double secs = 3.0)
{
    g_warn_title = title;
    g_warn_sub = sub;
    g_warn_left = secs;
}
void warn_if(bool on, const std::string &sub) // 2.3.1: a warning its setting may turn off
{
    if (on)
        warn(sub);
}

// an infringement in a few words (the F1 25 UDP specification's list), "" for one without a short name
const char *infringement(int i)
{
    switch (i) {
    case 0: case 1: return "BLOCKING";
    case 2: return "REVERSING";
    case 3: case 4: return "CAUSING A COLLISION";
    case 5: case 6: return "POSITION NOT GIVEN BACK";
    case 7: case 8: case 9: case 27: case 28: case 29: case 52: return "LEAVING THE TRACK";
    case 10: return "CROSSING THE PIT EXIT LINE";
    case 11: return "IGNORING BLUE FLAGS";
    case 12: return "IGNORING YELLOW FLAGS";
    case 13: case 14: case 15: case 16: case 46: return "DRIVE THROUGH NOT SERVED";
    case 17: return "PIT LANE SPEEDING";
    case 18: return "PARKED TOO LONG";
    case 19: case 23: case 24: return "TYRE REGULATIONS";
    case 20: return "TOO MANY PENALTIES";
    case 21: return "MULTIPLE WARNINGS";
    case 22: return "APPROACHING DISQUALIFICATION";
    case 25: case 26: return "TRACK LIMITS";
    case 30: return "WALL RIDING";
    case 31: return "FLASHBACK USED";
    case 32: return "RESET TO TRACK";
    case 33: return "BLOCKING THE PIT LANE";
    case 34: return "JUMP START";
    case 35: return "SAFETY CAR COLLISION";
    case 36: return "OVERTAKING THE SAFETY CAR";
    case 37: case 43: return "SAFETY CAR PACE";
    case 38: return "VSC PACE";
    case 39: case 40: return "FORMATION LAP";
    case 45: return "STOP-GO NOT SERVED";
    case 53: return "MANDATORY PIT STOP";
    default: return "";
    }
}

// 2.1.3: the reason at most 13 letters, for the LAP INVALID pop-up (its value is sized for 13 letters, so it stays
// readable in a small pop-up box; tools/pop_fit.py)
std::string short_reason(const std::string &why)
{
    static const std::pair<const char *, const char *> k[] = {
        {"CAUSING A COLLISION", "COLLISION"}, {"POSITION NOT GIVEN BACK", "POSITION"}, {"LEAVING THE TRACK", "LEFT TRACK"},
        {"CROSSING THE PIT EXIT LINE", "PIT EXIT LINE"}, {"IGNORING BLUE FLAGS", "BLUE FLAGS"},
        {"IGNORING YELLOW FLAGS", "YELLOW FLAGS"}, {"DRIVE THROUGH NOT SERVED", "DT NOT SERVED"},
        {"PIT LANE SPEEDING", "PIT SPEEDING"}, {"PARKED TOO LONG", "PARKED"}, {"TYRE REGULATIONS", "TYRE RULES"},
        {"TOO MANY PENALTIES", "PENALTIES"}, {"MULTIPLE WARNINGS", "WARNINGS"},
        {"APPROACHING DISQUALIFICATION", "DSQ WARNING"}, {"FLASHBACK USED", "FLASHBACK"}, {"RESET TO TRACK", "TRACK RESET"},
        {"BLOCKING THE PIT LANE", "PIT BLOCKING"}, {"SAFETY CAR COLLISION", "SC COLLISION"},
        {"OVERTAKING THE SAFETY CAR", "PASSED THE SC"}, {"SAFETY CAR PACE", "SC PACE"},
        {"STOP-GO NOT SERVED", "SG NOT SERVED"}, {"MANDATORY PIT STOP", "PIT STOP RULE"}};
    for (auto &p : k)
        if (why == p.first)
            return p.second;
    return why.size() > 13 ? why.substr(0, 13) : why;
}

// Penalties and warnings: from the game's penalty events (the tap; they carry the reason) and, when no event came,
// from the counters (the live state or the packets) going up. A time penalty, drive through, stop-go or a
// disqualification takes the whole screen (white) for 4 s; a warning pops up amber in the cell, an invalidated
// lap red.
void penalties(const Reading &r, double dt)
{
    auto &G = udp_tap::g;
    static uint32_t seen = G.pen_seq;
    static double since_event = 99.0;
    auto full = [&](const std::string &title, const std::string &sub) {
        g_pen_title = title;
        g_pen_sub = sub;
        g_pen_left = bool(pop_penalties) ? 4.0 : 0.0;
    };
    since_event += dt;
    uint32_t seq = G.pen_seq;
    if (seq != seen) {
        seen = seq;
        since_event = 0.0;
        int type = G.pen_type, infr = G.pen_infr, secs = G.pen_time;
        std::string why = infringement(infr);
        swofty::log("[driver-display] penalty event: type %d infringement %d time %d", type, infr, secs);
        switch (type) {
        case 0: full("DRIVE THROUGH", why); break;
        case 1: full(secs > 0 ? "STOP-GO " + std::to_string(secs) + " SEC" : std::string("STOP-GO PENALTY"), why); break;
        case 2: full("GRID PENALTY", secs > 0 ? std::to_string(secs) + " PLACES" : why); break;
        case 3: full("SERVE PENALTY", why); break;
        case 4: full("+" + std::to_string(secs) + " SEC PENALTY", why); break;
        case 5: warn_if(bool(pop_warnings), why); break;
        case 6: full("DISQUALIFIED", why); break;
        case 10: case 11: case 12: case 13: case 14: case 15:
            if (bool(pop_invalid))
                pop("LAP INVALID", why.empty() ? std::string("-") : short_reason(why), 'r', 2.5);
            break;
        default: break;
        }
    }
    // the counters: a rise with no event in the last 3 s
    static int pen = -1, dts = -1, sgs = -1, warns = -1, tl = -1;
    bool quiet = since_event > 3.0;
    if (quiet && pen >= 0 && r.pen_s > pen)
        full("+" + std::to_string(r.pen_s - pen) + " SEC PENALTY", "");
    if (quiet && dts >= 0 && r.dt > dts)
        full("DRIVE THROUGH", "SERVE IT IN THE PIT LANE");
    if (quiet && sgs >= 0 && r.sg > sgs)
        full("STOP-GO PENALTY", "SERVE IT IN THE PIT LANE");
    if (quiet && tl >= 0 && r.tl > tl)
        warn_if(bool(pop_warnings), "TRACK LIMITS " + std::to_string(r.tl));
    else if (quiet && warns >= 0 && r.warns > warns)
        warn_if(bool(pop_warnings), "WARNINGS " + std::to_string(r.warns));
    pen = r.pen_s;
    dts = r.dt;
    sgs = r.sg;
    warns = r.warns;
    tl = r.tl;
    if (g_pen_left > 0.0)
        g_pen_left -= dt;
    if (g_warn_left > 0.0)
        g_warn_left -= dt;
}

// The chequered flag: when it comes out (the live state's flag, or the game's event) the whole screen shows it for
// 4 s, FINAL LAP; when the player finishes (result status 3) for 8 s with the finishing position.
void chequered(const Reading &r, double dt)
{
    static bool first = true, was = false;
    static int last_result = -1;
    static uint32_t seen = 0;
    uint32_t seq = udp_tap::g.chqf_seq;
    bool event = !first && seq != seen;
    seen = seq;
    bool rise = !first && ((r.chequered && !was) || event);
    if (rise && r.result != 3) {
        g_chq_title = "CHEQUERED FLAG";
        g_chq_sub = "";
        g_chq_left = bool(pop_chequered) ? 4.0 : 0.0;
        swofty::log("[driver-display] chequered flag out (%s)", event ? "event" : "live state");
    }
    if (!first && last_result == 2 && r.result == 3) {
        char t[32];
        if (r.pos > 0) std::snprintf(t, sizeof t, "FINISHED P%d", r.pos);
        else std::snprintf(t, sizeof t, "FINISHED");
        g_chq_title = "CHEQUERED FLAG";
        g_chq_sub = t;
        g_chq_left = bool(pop_chequered) ? 8.0 : 0.0;
        swofty::log("[driver-display] finished: %s", t);
    }
    // out of the race (1.0.7): DNF, not classified, retired, white on black for 5 s (a disqualification has its
    // own screen from the penalty event)
    // the screen stays up until the player races again (a new session) (1.0.20: 1.0.7-1.0.19 gave it 5 s; until
    // 1.0.18 it happened to stay, as nothing else wrote the screen)
    static const char *out = nullptr;
    if (!first && last_result == 2 && (r.result == 4 || r.result == 6 || r.result == 7)) {
        out = r.result == 4 ? "DNF" : r.result == 6 ? "NOT CLASSIFIED" : "RETIRED";
        swofty::log("[driver-display] out of the race: result status %d", r.result);
    }
    if (out && r.result == 2)
        out = nullptr;
    if (out && bool(pop_dnf))
        warn("", out, 1.0);
    if (r.result >= 0)
        last_result = r.result;
    was = r.chequered;
    first = false;
    if (g_chq_left > 0.0)
        g_chq_left -= dt;
}

// DRS / overtake enabled or disabled for the race: the game says so at the top of its HUD (from lap 2, after a
// safety car, when the track dries), which a player without the HUD or in VR doesn't see; it takes the whole screen
// for 3 s, in blue (the game's overtake colour; disabled with the reason), under any flag, penalty or limiter screen. 2026 content
// calls it overtake. Every other event code is logged once, to learn what the season pack sends.
// 1.0.21: the start lights on (0 none), the fastest lap's line and time left
int g_lights = 0;
double g_lights_left = 0.0, g_fl_left = 0.0;
std::string g_fl_text;
// a race message across the bottom row (1.0.22): 'b' blue (information), 'a' amber (an incident); the latest replaces
// the one up
std::string g_row_text;
char g_row_colour = 'b';
double g_row_left = 0.0;
bool g_row_big = true;
bool g_green_fcy = false; // 2.0.1: the green flag ends a SC / VSC // 2.0.1: the two-line alert's lines fit its big size
void row(const std::string &text, char colour, double secs = 3.0);
void row_if(bool on, const std::string &text, char colour, double secs = 3.0) // 2.3.1: an alert its setting may turn off
{
    if (on)
        row(text, colour, secs);
}
void row(const std::string &text, char colour, double secs)
{
    g_row_text = text;
    // 2.0.1: the alert's colour: 'w' white (information: was blue), 'a' yellow (yellow flags, incidents), 'r' red
    // (failures), 'g' green (track clear), 'f' blue (Ferrari Mode)
    g_row_colour = colour == 'b' ? 'w' : colour;
    g_row_left = secs;
}

// a car's driver code by its packet index (the live state's driver names: the packets' index is the live vehicle id)
std::string car_code(int idx)
{
    if (idx >= 0)
        if (auto n = swofty::live::driver_name(uint32_t(idx)); n && !n->empty())
            return driver_code(n->c_str());
    return idx >= 0 ? "CAR " + std::to_string(idx + 1) : std::string("-");
}

// fallbacks for a game with its UDP output off (the default, 1.1.8): launcher 1.10's race control events. Only
// used while the tap gets no lap packets, so a message never shows twice.
std::mutex g_rc_mu;
std::vector<int> g_rc_retired; // vehicle ids, from the flow thread's session.car.status
bool udp_events() { return udp_tap::fresh(udp_tap::g.udp_lap_tick); }

// ------------------------------------------------------------------ radio tags (1.2.3)
// The race engineer's important radio calls as a short tag across the bottom row (the user's design: the row
// holds three or four words, and the engineer says the rest in your ear). Launcher 1.10.20's speech.line events
// give each line's name (its subtitle key's stem, "eng_stratchange_box_02"); the game names its lines by subject,
// so the tag comes from the name, the first prefix that matches. What the dash already shows from its own data
// (punctures, the safety car / VSC / red flag, penalties, the pit window, wing damage) has no tag here. Every
// engineer line is logged with its tag (or none), to tune this list from a race's log.
struct RadioTag {
    const char *prefix;
    const char *tag; // nullptr: not shown
    char colour;     // 'b' blue (strategy, weather), 'a' amber (damage, faults), 'r' red (failure)
    bool box_if_pit; // damage: "  BOX" when the line's name says to pit for it (_pit / repair)
};
const RadioTag kRadioTags[] = {
    // strategy and pit calls
    {"eng_stratchange_box", "BOX THIS LAP", 'b', false},
    {"eng_vc_fl_box", "BOX THIS LAP", 'b', false},
    {"eng_pit_conf", "BOX CONFIRMED", 'b', false},
    {"eng_newstrat_damage", "NEW STRATEGY  DAMAGE", 'a', false},
    {"eng_newstrat_weather", nullptr, 0, false},
    {"eng_newstrat_lowtyrewear", "NEW STRATEGY  TYRES", 'b', false},
    {"eng_newstrat_wear", "NEW STRATEGY  TYRES", 'b', false},
    {"eng_strat_lowwear", "NEW STRATEGY  TYRES", 'b', false},
    {"eng_sc_pitstrat_good", "BOX UNDER THE SC", 'b', false},
    {"eng_sc_pitstrat_bad", "STAY OUT UNDER THE SC", 'b', false},
    {"eng_sc_pitstrat", "SC PIT STRATEGY", 'b', false},
    {"eng_tyre_weather_strat", nullptr, 0, false},
    {"eng_red_flag_entered_strat", "RED FLAG STRATEGY", 'b', false},
    // weather: 2.3.3 none shown (the user: a weather change brought several in a row; the dash's own RAIN IN .. MIN
    // forecast alert and OVERTAKE DISABLED: WET TRACK stay). Kept here, untagged, so the lines aren't matched by anything else
    {"eng_rainsoon", nullptr, 0, false},
    {"eng_dry_rain", nullptr, 0, false},
    {"eng_drysoon", nullptr, 0, false},
    {"eng_rain_dry", nullptr, 0, false},
    {"eng_poorweather", nullptr, 0, false},
    {"eng_wetness_", nullptr, 0, false},
    // failures and faults
    {"eng_mechfailure", "MECHANICAL FAILURE", 'r', false},
    {"eng_pu_fault_mgu", "MGU FAULT", 'a', false},
    {"eng_pu_fault_turbo", "TURBO FAULT", 'a', false},
    {"eng_pu_fault_energystore", "ENERGY STORE FAULT", 'a', false},
    {"eng_pu_fault_controlelectronics", "ELECTRONICS FAULT", 'a', false},
    {"eng_pu_fault_gb", "GEARBOX FAULT", 'a', false},
    {"eng_pu_fault", "POWER UNIT FAULT", 'a', false},
    {"eng_enginefault", "ENGINE FAULT", 'a', false},
    {"eng_gearbox_jam", "GEARBOX FAULT", 'a', false},
    {"eng_dam_gb", "GEARBOX DAMAGE", 'a', false},
    {"eng_randomfault_brakes", "BRAKE FAULT", 'a', false},
    {"eng_randomfault_cooling", "COOLING FAULT", 'a', false},
    {"eng_randomfault", "CAR FAULT", 'a', false},
    {"eng_drs_faultahd", nullptr, 0, false}, // the car ahead's DRS
    {"eng_drs_fault", "DRS FAULT", 'a', false},
    {"eng_faultfixed", "FAULT FIXED", 'b', false},
    // damage the dash has no own alert for
    {"eng_pldf_dam", "DIFFUSER DAMAGE", 'a', true},
    {"eng_plub_dam", "FLOOR DAMAGE", 'a', true},
    {"eng_plbw_dam", "BODYWORK DAMAGE", 'a', true},
    {"eng_pl_sus_dam", "SUSPENSION DAMAGE", 'a', true},
    // wing damage: only the calls to pit for it (the dash shows the damage itself)
    {"eng_plrw_dam", "REAR WING", 'a', true},
    {"eng_plfw_dam", "FRONT WING", 'a', true},
};

// the tag of an engineer line's name; nullptr when it has none
const RadioTag *radio_tag(std::string_view stem)
{
    for (const RadioTag &t : kRadioTags)
        if (stem.rfind(t.prefix, 0) == 0)
            return t.tag ? &t : nullptr;
    return nullptr;
}

std::vector<std::string> g_radio_stems; // engineer lines posted, from the flow thread (g_rc_mu)

std::string g_msg_title, g_msg_sub;
int g_msg_tone = 6; // the blue screen: the game's overtake colour
double g_msg_left = 0.0;

const char *session_name(int type); // below


// 2.0.0: the screen (one a build, chosen by the Screen setting: the game only loads that screen). Its values are
// the shared leaves; its switches: tp_<pages> (which pages a widget shows on), tp<page>_s<n>_<y|g|p> (a sector's
// box), tp<page>_ls_<y|g|p> (the last sector's box), tp<page>_fu_ / _dl_<g|r|n> (the fuel / delta box: plus,
// minus, none), tp<page>_md_<p|n> (the straight mode box), tp<page>_seg / _sob<i> (the battery, blue in the
// overtake zone), and am_fuelpct (the fuel in the tank, %).
bool g_tp_mode = false; // the straight mode active (set by the mode badge code)

// ------------------------------------------------------------------ the installed screen (2.1.1)
// The Screen setting is a build setting: the launcher installs one screen's files, and a plugin can't read the
// setting. Each screen's build adds a marker texture (rd_scr_<first 4 letters of its id>, screens.hpp); the plugin
// looks for them once through the launcher's game assets library (off the frame thread) and then runs only that
// screen's switches. Until it knows (or if no marker is found) it runs them all, as 2.1.0 did.
std::atomic<int> g_screen{-1};          // index into kScreens, -1 not known
std::atomic<bool> g_screen_looked{false};
// 2.2.9: the screen has whole-screen copies of its flag screens (a screen with its own flag area: the build's marker
// rd_fullw0): the formation lap, retirement, final lap and chequered flag use them (the fullw_ switches)
std::atomic<bool> g_has_whole{false};
// 2.0.4: the custom screen's shared switch copies (built by the launcher helper from a Dash Editor layout): read from its
// rd_tps_cust texture, a bit a pixel, "pages switch colour" lines
std::mutex g_tps_mu;
std::vector<std::array<std::string, 3>> g_tps;
std::atomic<int> g_tps_ver{0};

void read_custom_switches()
{
    namespace ga = swofty::game_assets;
    ga::Image img;
    ga::Result res = ga::rgba("eaid://ui_package/art/textures/rd_tps_cust.tif.image", 0, img);
    if (res != ga::Result::ok || img.rgba.size() < size_t(img.width) * img.height * 4) {
        swofty::log("[driver-display] custom screen: its shared switch list isn't readable (%s)", ga::name(res));
        return;
    }
    std::vector<uint8_t> bytes((size_t(img.width) * img.height) / 8, 0);
    for (size_t i = 0; i < bytes.size() * 8; i++)
        if (img.rgba[i * 4 + 3] >= 128)
            bytes[i / 8] |= uint8_t(1u << (i % 8));
    size_t len = bytes.size() >= 2 ? size_t(bytes[0] | (bytes[1] << 8)) : 0;
    if (len + 2 > bytes.size()) {
        swofty::log("[driver-display] custom screen: its shared switch list is cut short");
        return;
    }
    std::vector<std::array<std::string, 3>> list;
    std::string text(bytes.begin() + 2, bytes.begin() + 2 + len), line;
    for (char c : text) {
        if (c != 0x0A) { // a line ends at the newline
            line += c;
            continue;
        }
        std::array<std::string, 3> e;
        size_t a = line.find(' '), b = a == std::string::npos ? a : line.find(' ', a + 1);
        if (b != std::string::npos) {
            e = {line.substr(0, a), line.substr(a + 1, b - a - 1), line.substr(b + 1)};
            list.push_back(e);
        }
        line.clear();
    }
    {
        std::lock_guard<std::mutex> l(g_tps_mu);
        g_tps = std::move(list);
    }
    g_tps_ver++;
    swofty::log("[driver-display] custom screen: %d shared switch copies", int(g_tps.size()));
}

void find_screen()
{
    namespace ga = swofty::game_assets;
    int found = -1, n_found = 0;
    std::string seen;
    if (ga::available())
        for (int i = 0; i < int(std::size(kScreens)); i++) {
            size_t n = 0;
            ga::Result res = ga::size(kScreens[i].uri, &n);
            seen += std::string(" ") + kScreens[i].id + "=" + ga::name(res);
            if (res == ga::Result::ok) {
                found = i;
                n_found++;
            }
        }
    {
        size_t n = 0;
        g_has_whole = ga::available() && ga::size("eaid://ui_package/art/textures/rd_fullw0.tif", &n) == ga::Result::ok;
    }
    if (n_found == 1) {
        if (std::strcmp(kScreens[found].id, "custom") == 0)
            read_custom_switches(); // before the screen is known, so the switches start with the list
        g_screen = found;
    }
    swofty::log("[driver-display] screen: %s (markers:%s)%s", n_found == 1 ? kScreens[found].id : "not known, running every screen's switches",
                seen.empty() ? " game assets not available" : seen.c_str(), n_found > 1 ? " - more than one marker" : "");
}

// which screen's switches to write: a grid screen's (the tp_ page switches, the fp_ values), the classic one's, the
// Ferrari's mode switch. Every one while the screen isn't known.
bool scr_kind(const char *kind)
{
    if (!g_screen_looked.exchange(true))
        std::thread(find_screen).detach();
    int i = g_screen;
    return i < 0 || std::strcmp(kScreens[i].kind, kind) == 0;
}
bool scr_grid() { return scr_kind("grid"); }
bool scr_classic() { return scr_kind("classic"); }
bool scr_id(const char *id)
{
    int i = g_screen;
    return i < 0 || std::strcmp(kScreens[i].id, id) == 0;
}
bool scr_is(const char *id) // 2.3.25: only once the screen is known (scr_id is also true before that)
{
    int i = g_screen;
    return i >= 0 && std::strcmp(kScreens[i].id, id) == 0;
}

// ------------------------------------------------------------------ tyre temperature colours (2.0.14)
// The game's own compound data (f1_2026_compounds.vcmpd / f1compounds.vcmpd, plain XML, read from the player's
// install through the launcher's game assets library: no game files shipped, and a tyre mod's file is the one read):
// each compound's TemperatureGrip spline (surface grip by temperature, Kelvin). The ideal is the middle of its plateau
// (the game's own optimum). A tyre's surface temperature shows blue under ideal - tyre_cold, red over
// ideal + tyre_hot, green between: the MFD colours by a value the game computes in code, so the margins are
// settings, calibrated against the MFD.
struct CompoundIdeal {
    float front = -1.f, rear = -1.f;     // C, the carcass (TemperatureGripCarcas): the screen shows inner temperatures
    float front_s = -1.f, rear_s = -1.f; // C, the surface (TemperatureGrip), logged
};
std::mutex g_cmp_mu;
std::map<std::string, CompoundIdeal> g_cmp; // by code: USO SUP SOF MED HAR HSO INT WET
std::atomic<int> g_cmp_year{0};             // the file loaded: 2025 / 2026, 0 none
std::atomic<bool> g_cmp_busy{false};

float spline_ideal(std::string_view block)
{
    // <SplineElement x="353.15" y="1"/> ...: the middle of the points at the top
    std::vector<std::pair<float, float>> pts;
    size_t at = 0;
    while ((at = block.find("<SplineElement", at)) != std::string_view::npos) {
        size_t xs = block.find("x=\"", at), ys = block.find("y=\"", at), end = block.find("/>", at);
        if (xs == std::string_view::npos || ys == std::string_view::npos || end == std::string_view::npos || xs > end)
            break;
        pts.push_back({std::strtof(std::string(block.substr(xs + 3, 16)).c_str(), nullptr),
                       std::strtof(std::string(block.substr(ys + 3, 16)).c_str(), nullptr)});
        at = end;
    }
    if (pts.empty())
        return -1.f;
    float top = -1e9f;
    for (auto &pt : pts)
        top = std::max(top, pt.second);
    float lo = 1e9f, hi = -1e9f;
    for (auto &pt : pts)
        if (pt.second >= top - 1e-4f) {
            lo = std::min(lo, pt.first);
            hi = std::max(hi, pt.first);
        }
    return (lo + hi) / 2.f - 273.15f;
}

void load_compounds(int year)
{
    namespace ga = swofty::game_assets;
    const char *uri = year == 2026 ? "eaid://f1_2026_vehicle_package/tyrecompounds/f1_2026_compounds.vcmpd"
                                   : "eaid://f1_2025_vehicle_package/tyrecompounds/f1compounds.vcmpd";
    std::string xml;
    ga::Result res = ga::available() ? ga::read(uri, xml) : ga::Result::unavailable;
    std::map<std::string, CompoundIdeal> got;
    if (res == ga::Result::ok) {
        size_t at = 0;
        while ((at = xml.find("<Compound name=\"", at)) != std::string::npos) {
            size_t ne = xml.find('"', at + 16);
            size_t end = xml.find("</Compound>", at);
            if (ne == std::string::npos || end == std::string::npos)
                break;
            std::string name = xml.substr(at + 16, ne - at - 16); // F1_2026_SOFF / 2025_SOFF
            std::string_view body(xml.data() + at, end - at);
            auto ideal_of = [&](const char *open, const char *close) {
                size_t a = body.find(open);
                size_t b = a == std::string_view::npos ? a : body.find(close, a);
                return a == std::string_view::npos || b == std::string_view::npos ? -1.f : spline_ideal(body.substr(a, b - a));
            };
            if (name.size() >= 4) {
                std::string code = name.substr(name.size() - 4, 3);
                const bool front = name.back() == 'F';
                (front ? got[code].front : got[code].rear) = ideal_of("<TemperatureGripCarcas ", "</TemperatureGripCarcas>");
                (front ? got[code].front_s : got[code].rear_s) = ideal_of("<TemperatureGrip ", "</TemperatureGrip>");
            }
            at = end;
        }
    }
    std::string line;
    for (auto &kv : got) {
        char b[80];
        std::snprintf(b, sizeof b, " %s %.0f/%.0f (surface %.0f/%.0f)", kv.first.c_str(), double(kv.second.front),
                      double(kv.second.rear), double(kv.second.front_s), double(kv.second.rear_s));
        line += b;
    }
    swofty::log("[driver-display] tyre ideals, carcass front/rear C (%d, %s):%s", year, ga::name(res), line.empty() ? " none" : line.c_str());
    {
        std::lock_guard<std::mutex> l(g_cmp_mu);
        g_cmp = std::move(got);
    }
    g_cmp_year = year;
    g_cmp_busy = false;
}

// each tyre's band: 'b' cold, 'g' ideal, then as the MFD fades to red: 'l' lime, 'y' yellow, 'a' amber, 'o' orange,
// 'r' red; 'n' not known (FL FR RL RR). 2.0.15: the steps from the user's inter screenshots (ideal 70): green to 90,
// lime 91-93, yellow 94-97, amber 98-103, orange 104-108, red ~110: spread between tyre_hot and tyre_red
void tyre_bands(char out[4])
{
    for (int i = 0; i < 4; i++)
        out[i] = 'n';
    const int year = g_car26 ? 2026 : 2025;
    if (g_cmp_year != year && !g_cmp_busy.exchange(true)) // off the frame thread (the first read indexes a package)
        std::thread([year] { load_compounds(year); }).detach();
    if (!udp_tap::fresh(udp_tap::g.tel_tick) || !udp_tap::fresh(udp_tap::g.status_tick))
        return;
    const char *code = nullptr;
    switch (int(udp_tap::g.tyre_actual)) {
    case 16: code = "USO"; break; // C5
    case 17: code = "SUP"; break; // C4
    case 18: code = "SOF"; break; // C3
    case 19: code = "MED"; break; // C2
    case 20: case 21: code = "HAR"; break; // C1 (C0: the hardest there is)
    case 22: code = "HSO"; break; // C6
    case 7: code = "INT"; break;
    case 8: code = "WET"; break;
    default: return;
    }
    CompoundIdeal ci;
    {
        std::lock_guard<std::mutex> l(g_cmp_mu);
        auto it = g_cmp.find(code);
        if (it == g_cmp.end())
            return;
        ci = it->second;
    }
    static char logged[4] = {0, 0, 0, 0};
    static const char *wn[] = {"FL", "FR", "RL", "RR"};
    for (int i = 0; i < 4; i++) {
        const int t = int(udp_tap::g.tyre_inner[i]);
        const float ideal = i < 2 ? ci.front : ci.rear;
        if (t <= 0 || ideal <= 0.f)
            continue;
        const float cold = ideal - float(int(tyre_cold)), hot = ideal + float(int(tyre_hot));
        const float red = std::max(hot + 1.f, ideal + float(int(tyre_red)));
        const float f = (float(t) - hot) / (red - hot); // 0 at the green edge, 1 fully red
        out[i] = t < cold ? 'b' : t <= hot ? 'g' : f <= 0.17f ? 'l' : f <= 0.37f ? 'y' : f <= 0.67f ? 'a' : f < 0.95f ? 'o' : 'r';
        if (out[i] != logged[i]) { // the band changes, for calibrating against the MFD
            static const char *bn[] = {"blue", "green", "lime", "yellow", "amber", "orange", "red"};
            const char *nm = bn[std::string_view("bglyaor").find(out[i])];
            swofty::log("[driver-display] tyre %s %d C: %s (%s ideal %.0f, blue under %.0f, green to %.0f, red from %.0f)",
                        wn[i], t, nm, code, double(ideal), double(cold), double(hot), double(red));
            logged[i] = out[i];
        }
    }
}

void tp_page(const Reading &r, int soc)
{
    const char st = g_fps;
    const bool on = st != 0;
    put("soc_pct", r.soc >= 0 ? std::to_string(soc) + "%" : std::string("-"));
    { // 2.2.7: the battery % dark on the bar from 60 %, white below it (the Ferrari's: the dark track behind it),
      // one copy for all pages (tp_socc_d / _w)
        static Leaf *sd = &leaf("tp_socc_d"), *sw = &leaf("tp_socc_w");
        const bool hi = r.soc < 0 || soc >= 60;
        put_flag_one(*sd, on && hi);
        put_flag_one(*sw, on && !hi);
    }
    // 2.1.1: the page-set switches' leaves looked up once
    static std::vector<std::pair<const char *, Leaf *>> combos;
    if (combos.empty())
        for (const char *c : kTpCombos)
            combos.push_back({c, &leaf(std::string("tp_") + c)});
    static bool sets_in = false;
    if (!sets_in) { // 2.3.30: and the sets with a red flag page in them (tp_shared.hpp)
        for (const char *c : kTpSets)
            if (*c)
                combos.push_back({c, &leaf(std::string("tp_") + c)});
        sets_in = true;
    }
    for (auto &cl : combos)
        put_flag_one(*cl.second, on && std::strchr(cl.first, st) != nullptr);
    auto sign = [](const std::string &v) {
        return v.empty() ? 'n' : v[0] == '+' ? 'g' : (v[0] == '-' && v.size() > 1 && v != "--.--") ? 'r' : 'n';
    };
    const char fu = sign(leaf("fuel").last);
    const std::string &dv = leaf("fp_delta").last;
    // 2.3.21: under a safety car / VSC the race's delta is the SC delta, whose signs mean the opposite of a lap delta's:
    // + above it (green), - too fast (red)
    const bool sc_signs = g_sc_delta && !g_quali;
    char dl = dv.empty() || dv == "--.--" ? 'n' : dv[0] == '-' ? (sc_signs ? 'r' : 'g') : dv[0] == '+' ? (sc_signs ? 'g' : 'r') : 'n';
    // 2.3.27: the Mercedes's safety car pages have the SC delta alone in that place: no red cell from a lap delta
    if (g_fcy && scr_is("mercedes") && !(sc_signs && udp_tap::g.sc_ok))
        dl = 'n';
    int last = -1;
    for (int i = 0; i < 3; i++)
        if (udp_tap::g.sector_ms[i] > 0)
            last = i;
    const int lcol = last >= 0 && udp_tap::fresh(udp_tap::g.lap_tick) ? int(udp_tap::g.sector_col[last]) : -1;
    static const char tags[] = {'y', 'g', 'p'};
    char t[40];
    // the next tyres' compound (a screen's tyre box takes its colour)
    char ty = 0;
    {
        const std::string &tn = leaf("tyre").last;
        ty = tn == "SOFT" ? 's' : tn == "MEDIUM" ? 'm' : tn == "HARD" ? 'h' : tn == "INTER" ? 'i' : tn == "WET" ? 'w' : 0;
    }
    char bands[4];
    tyre_bands(bands);
    // 2.1.1: the per-page switches' leaves looked up once (2.0.0-2.1.0 built each name as text every frame)
    // 2.3.30: then the Mercedes's red flag pages: x race, y practice / qualifying, u car, v pit
    static const char pgs[] = {'r', 'q', 's', 'd', 'e', 'p', 't', 'x', 'y', 'u', 'v'};
    const int np = scr_is("mercedes") ? 11 : 7;
    struct PageLeaves {
        Leaf *sec[3][3], *ls[3], *fu[3], *dl[3], *md[2], *ty[6], *tb[4][9], *wb[4][5];
    };
    static PageLeaves pl[11];
    static int pl_n = 0; // the pages whose leaves are looked up
    static const char gr[] = {'g', 'r', 'n'};
    static const char tys[] = {'s', 'm', 'h', 'i', 'w', 'n'};
    static const char *tw[] = {"tfl", "tfr", "trl", "trr"};
    static const char tbc[] = {'b', 'g', 'l', 'y', 'a', 'o', 'r', 'n', 'k'};
    static const char wbc[] = {'g', 'a', 'r', 'n', 'k'};
    static const char *wn[] = {"wfl", "wfr", "wrl", "wrr"};
    if (pl_n < np) {
        for (int k = pl_n; k < np; k++) {
            PageLeaves &L = pl[k];
            const char pg = pgs[k];
            for (int i = 0; i < 3; i++)
                for (int c = 0; c < 3; c++) {
                    std::snprintf(t, sizeof t, "tp%c_s%d_%c", pg, i + 1, tags[c]);
                    L.sec[i][c] = &leaf(t);
                }
            for (int c = 0; c < 3; c++) {
                std::snprintf(t, sizeof t, "tp%c_ls_%c", pg, tags[c]);
                L.ls[c] = &leaf(t);
                std::snprintf(t, sizeof t, "tp%c_fu_%c", pg, gr[c]);
                L.fu[c] = &leaf(t);
                std::snprintf(t, sizeof t, "tp%c_dl_%c", pg, gr[c]);
                L.dl[c] = &leaf(t);
            }
            std::snprintf(t, sizeof t, "tp%c_md_p", pg);
            L.md[0] = &leaf(t);
            std::snprintf(t, sizeof t, "tp%c_md_n", pg);
            L.md[1] = &leaf(t);
            for (int c = 0; c < 6; c++) {
                std::snprintf(t, sizeof t, "tp%c_ty_%c", pg, tys[c]);
                L.ty[c] = &leaf(t);
            }
            for (int i = 0; i < 4; i++)
                for (int c = 0; c < 9; c++) {
                    std::snprintf(t, sizeof t, "tp%c_%s_%c", pg, tw[i], tbc[c]);
                    L.tb[i][c] = &leaf(t);
                }
            for (int i = 0; i < 4; i++)
                for (int c = 0; c < 5; c++) {
                    std::snprintf(t, sizeof t, "tp%c_%s_%c", pg, wn[i], wbc[c]);
                    L.wb[i][c] = &leaf(t);
                }
        }
        pl_n = np;
    }
    for (int k = 0; k < np; k++) {
        const char pg = pgs[k];
        const bool here = on && pg == st;
        PageLeaves &L = pl[k];
        // 2.2.0: the tyre wear's band per corner (the wear limits in the settings), the number black on its cell
        for (int i = 0; i < 4; i++) {
            const float w = r.wear[i];
            const char wb = w < 0.f ? 'n' : w >= float(int(wear_red)) ? 'r' : w >= float(int(wear_amber)) ? 'a' : 'g';
            for (int c = 0; c < 4; c++)
                put_flag_one(*L.wb[i][c], here && wb == wbc[c]);
            put_flag_one(*L.wb[i][4], here && wb != 'n');
        }
        for (int i = 0; i < 3; i++) {
            int col = udp_tap::g.sector_ms[i] > 0 ? int(udp_tap::g.sector_col[i]) : -1;
            for (int c = 0; c < 3; c++)
                put_flag_one(*L.sec[i][c], here && col == c);
        }
        for (int c = 0; c < 3; c++) {
            put_flag_one(*L.ls[c], here && lcol == c);
            put_flag_one(*L.fu[c], here && fu == gr[c]);
            put_flag_one(*L.dl[c], here && dl == gr[c]);
        }
        put_flag_one(*L.md[0], here && g_tp_mode);
        put_flag_one(*L.md[1], here && !g_tp_mode);
        for (int c = 0; c < 6; c++)
            put_flag_one(*L.ty[c], here && (ty ? ty == tys[c] : tys[c] == 'n'));
        for (int i = 0; i < 4; i++) {
            for (int c = 0; c < 8; c++) // the cell's colour (2.0.15), the MFD's steps
                put_flag_one(*L.tb[i][c], here && bands[i] == tbc[c]);
            put_flag_one(*L.tb[i][8], here && bands[i] != 'n'); // black number on a coloured cell
        }
    }
    { // 2.2.8: the switch copies shared across pages (tp_shared.hpp): on while one of their pages shows and that
      // page's own copy is asked on
        struct Sh {
            Leaf *out, *src[11];
            std::string pages;
        };
        static std::vector<Sh> sh;
        static int sh_ver = -1;
        if (sh_ver != g_tps_ver) { // 2.0.4: again once the custom screen's own list is read
            sh_ver = g_tps_ver;
            sh.clear();
            std::vector<std::array<std::string, 3>> all;
            for (const TpShared &e : kTpShared)
                if (*e.pages)
                    all.push_back({e.pages, e.sw, e.c});
            {
                std::lock_guard<std::mutex> l(g_tps_mu);
                all.insert(all.end(), g_tps.begin(), g_tps.end());
            }
            for (const auto &e : all) {
                Sh x{};
                x.pages = e[0];
                x.out = &leaf("tp" + e[0] + "_" + e[1] + "_" + e[2]);
                for (int k = 0; k < 11; k++)
                    if (k < 7 || x.pages.find(pgs[k]) != std::string::npos)
                        x.src[k] = &leaf(std::string("tp") + pgs[k] + "_" + e[1] + "_" + e[2]);
                sh.push_back(x);
            }
        }
        int ki = -1;
        for (int k = 0; k < 11; k++)
            if (pgs[k] == st)
                ki = k;
        for (Sh &x : sh)
            put_flag_one(*x.out, on && ki >= 0 && x.pages.find(st) != std::string::npos && x.src[ki]->want);
    }
    // the battery: a segment is named by the % it lights from (tp<page>_b<pp> / _o<pp>, any segment count).
    // 2.0.13: every page's copy is written every tick (the page showing lit to the charge, the rest off). 2.0.0-2.0.12
    // cleared the page before only once, at the page change; a clear past that tick's write budget was never retried,
    // so the old page's segments stayed lit over the bar (stray green past the charge, the end segment stuck on).
    // Unchanged switches cost a compare (their leaves cached once).
    static Leaf *seg[7][2][100] = {};
    static const char pages[] = {'r', 'q', 's', 'd', 'e', 'p', 't'};
    if (!seg[0][0][0])
        for (int k = 0; k < 7; k++)
            for (int pp = 0; pp < 100; pp++) {
                std::snprintf(t, sizeof t, "tp%c_b%02d", pages[k], pp);
                seg[k][0][pp] = &leaf(t);
                std::snprintf(t, sizeof t, "tp%c_o%02d", pages[k], pp);
                seg[k][1][pp] = &leaf(t);
            }
    for (int k = 0; k < 7; k++) {
        const bool here = on && pages[k] == st;
        for (int pp = 0; pp < 100; pp++) {
            const bool lit = here && r.soc >= 0 && soc > pp;
            put_flag_one(*seg[k][0][pp], lit && !g_overtake);
            put_flag_one(*seg[k][1][pp], lit && g_overtake);
        }
    }
    { // 2.0.2: the Dash Editor's overtake light (tp<page>_ot_<o on | a available | n off>) and its ERS % that turns
      // blue in overtake (tp<page>_otv_<b | n>), a copy a page, every page written every tick like the battery
        static Leaf *otl[7][3] = {}, *otv[7][2] = {};
        static const char ots[] = {'o', 'a', 'n'};
        if (!otl[0][0])
            for (int k = 0; k < 7; k++) {
                for (int c = 0; c < 3; c++) {
                    std::snprintf(t, sizeof t, "tp%c_ot_%c", pages[k], ots[c]);
                    otl[k][c] = &leaf(t);
                }
                std::snprintf(t, sizeof t, "tp%c_otv_b", pages[k]);
                otv[k][0] = &leaf(t);
                std::snprintf(t, sizeof t, "tp%c_otv_n", pages[k]);
                otv[k][1] = &leaf(t);
            }
        const bool t2o = udp_tap::fresh(udp_tap::g.t2_tick);
        const char ost = t2o && udp_tap::g.ot_active == 1 ? 'o' : t2o && udp_tap::g.ot_available == 1 ? 'a' : 'n';
        for (int k = 0; k < 7; k++) {
            const bool here = on && pages[k] == st;
            for (int c = 0; c < 3; c++)
                put_flag_one(*otl[k][c], here && ost == ots[c]);
            put_flag_one(*otv[k][0], here && g_overtake);
            put_flag_one(*otv[k][1], here && !g_overtake);
        }
    }
    { // 2.3.11: the Dash Editor's throttle / brake light (tp<page>_pd_<t throttle | b brake | n neither>), from the
      // launcher's live pedals (the brake wins when both are pressed), a copy a page, every page written every tick
        static Leaf *pdl[7][3] = {};
        static const char pds[] = {'t', 'b', 'n'};
        if (!pdl[0][0])
            for (int k = 0; k < 7; k++)
                for (int c = 0; c < 3; c++) {
                    std::snprintf(t, sizeof t, "tp%c_pd_%c", pages[k], pds[c]);
                    pdl[k][c] = &leaf(t);
                }
        // 2.3.17: a pedal counts as pressed from 5 % and released under 2 % (it flipped at 5 % both ways, many times a
        // second with a foot resting near it), and the colour shown is switched on before the others go off (going
        // to neither, or throttle to brake, the old one went off first: a tick between the two writes left the box
        // empty, a flicker)
        static char pst = 'n';
        char now = 'n';
        if (auto me = swofty::live::player(); me && swofty::live::has(*me, SWOFTY_LIVE_HAVE_PEDALS)) {
            const float bk = me->brake, th = me->throttle;
            const bool b_on = bk > (pst == 'b' ? 0.02f : 0.05f), t_on = th > (pst == 't' ? 0.02f : 0.05f);
            now = b_on ? 'b' : t_on ? 't' : 'n';
        }
        pst = now;
        for (int k = 0; k < 7; k++) {
            const bool here = on && pages[k] == st;
            for (int c = 0; c < 3; c++) // the one shown first
                if (here && pst == pds[c])
                    put_flag_one(*pdl[k][c], true);
            for (int c = 0; c < 3; c++)
                if (!(here && pst == pds[c]))
                    put_flag_one(*pdl[k][c], false);
        }
    }
    // the fuel in the tank against its capacity (else the most seen this session)
    static uint32_t gen = ~0u;
    static float most = 0.f;
    auto ses = swofty::live::session();
    if (uint32_t g = ses ? ses->generation : 0; g != gen) {
        gen = g;
        most = 0.f;
    }
    float tank = udp_tap::fresh(udp_tap::g.status_tick) ? float(udp_tap::g.fuel_tank) : -1.f;
    float cap = float(udp_tap::g.fuel_cap);
    most = std::max(most, tank);
    float full = cap > 1.f ? cap : most;
    int pct = tank >= 0.f && full > 1.f ? std::clamp(int(std::lround(tank / full * 100.f)), 0, 100) : -1;
    put("am_fuelpct", pct >= 0 ? std::to_string(pct) + "%" : std::string("-"));
    // 2.2.0: the fuel gauge (the McLaren's): segments named by the % they light from, a copy a page, every page's
    // written every tick (as the battery's)
    static Leaf *fseg[7][100] = {};
    static const char fpg[] = {'r', 'q', 's', 'd', 'e', 'p', 't'};
    if (!fseg[0][0])
        for (int k = 0; k < 7; k++)
            for (int pp = 0; pp < 100; pp++) {
                char n[16];
                std::snprintf(n, sizeof n, "tp%c_f%02d", fpg[k], pp);
                fseg[k][pp] = &leaf(n);
            }
    for (int k = 0; k < 7; k++)
        for (int pp = 0; pp < 100; pp++)
            put_flag_one(*fseg[k][pp], on && fpg[k] == st && pct > pp);
}

void fp_page(const Reading &r, int soc)
{
    char t[64];
    const char st = g_fps;
    auto in = [st](const char *states) { return st != 0 && std::strchr(states, st) != nullptr; };
    tp_page(r, soc); // 2.0.0: the screen's switches
    if (!g_fp)
        return;
    // speed in km/h (2.2.9: the speed unit setting is gone: the screens show the game's own speed and unit), revs
    int kmh = r.speed_kmh < 0 ? 0 : r.speed_kmh;
    put("fp_spd", std::to_string(kmh));
    put("fp_rev", std::to_string(r.rpm < 0 ? 0 : r.rpm));
    // the lap alone, laps to go (race) or the session's time left (practice / qualifying)
    put("fp_lap", std::to_string(r.lap >= 0 ? r.lap + 1 : 0));
    if (g_quali) {
        put("fp_togo", leaf("sess_left").last.empty() ? std::string("--:--") : leaf("sess_left").last);
    } else {
        int total = udp_tap::g.total_laps;
        put("fp_togo", total > 0 && r.lap >= 0 ? std::to_string(std::max(0, total - (r.lap + 1))) : std::string("-"));
    }
    // the delta: the race's (the reference lap, or the SC delta) or, in practice / qualifying, to the best lap; its
    // box green gaining, red losing, grey before there is one, yellow under a SC
    const std::string &d = leaf(g_quali ? "qdelta" : "delta").last;
    put("fp_delta", d.empty() ? std::string("--.--") : d);
    put("fp_scname", r.sc == 2 ? "VIRTUAL SAFETY CAR" : "SAFETY CAR");
    put("fp_scshort", r.sc == 2 ? "VSC" : "SC"); // 1.4.4: here (was the Aston's page): shared by the team pages
    // the sector just finished and its colour (the game's lap packets: 0 yellow, 1 green, 2 purple): race, car page
    {
        int last = -1;
        for (int i = 0; i < 3; i++)
            if (udp_tap::g.sector_ms[i] > 0)
                last = i;
        bool on = in("rqdse") && last >= 0 && udp_tap::fresh(udp_tap::g.lap_tick);
        int col = on ? int(udp_tap::g.sector_col[last]) : -1;
        put("fp_sec", on ? "S" + std::to_string(last + 1) : std::string("-"));
        (void)col;
    }
    // practice / qualifying: the session (FP2, Q1), the laps on these tyres, the best lap
    {
        std::string sn = session_name(udp_tap::g.session_type);
        if (sn == "P1" || sn == "P2" || sn == "P3") sn = "F" + sn;
        else if (sn == "PRACTICE") sn = "FP";
        else if (sn == "QUALI") sn = "Q";
        else if (sn == "ONE-SHOT") sn = "OSQ";
        else if (sn.size() > 4) sn = sn.substr(0, 4);
        put("fp_sess", sn);
        // 1.5.6: the page's name on the teams that print one (was PRACTICE in qualifying too)
        const int ty = udp_tap::g.session_type;
        put("fp_word", ty >= 1 && ty <= 4    ? "PRACTICE"
                       : ty >= 10 && ty <= 13 ? "SHOOTOUT"
                       : ty >= 5 && ty <= 14  ? "QUALIFYING"
                       : ty == 18             ? "TIME TRIAL"
                                              : "");
        put("fp_stint", r.tyre_age >= 0 ? std::to_string(r.tyre_age) : std::string("-"));
        float best = g_game.best_s > 0.f ? g_game.best_s : g_laps.best_s;
        put("fp_pb", best > 0.f ? laptime(best) : std::string("-:--.---"));
    }
    put("soc_n", std::to_string(soc));
    // the car ahead and the car behind (race): their codes are code_a / code_b; the gaps with 2 decimals, the car
    // ahead negative and the car behind positive (Ferrari's own signs)
    {
        if (r.gap_ms > 0 && r.pos > 1) std::snprintf(t, sizeof t, "-%.2f", r.gap_ms / 1000.0);
        else std::snprintf(t, sizeof t, "-");
        put("fp_gap0", t);
        if (r.gap_b_ms > 0) std::snprintf(t, sizeof t, "+%.2f", r.gap_b_ms / 1000.0);
        else std::snprintf(t, sizeof t, "-");
        put("fp_gap1", t);
    }
    // 2.3.25: the 2026 Mercedes's own formats (its onboard): the brake bias 59.0, the last lap 1:10.63, the gaps 14.4
    // without a sign, bare numbers for the position and the differential
    if (scr_is("mercedes")) {
        const bool status = udp_tap::fresh(udp_tap::g.status_tick);
        put("mc_bb", status && udp_tap::g.bbal >= 0 ? std::to_string(int(udp_tap::g.bbal)) + ".0" : std::string("-"));
        put("mc_diff", udp_tap::fresh(udp_tap::g.setup_tick) && udp_tap::g.diff >= 0 ? std::to_string(int(udp_tap::g.diff))
                                                                                     : std::string("-"));
        put("mc_pos", r.pos > 0 ? std::to_string(r.pos) : std::string("-"));
        const std::string &lt = leaf("fp_last").last; // 1:10.630, or -:--.--- before the first lap
        put("mc_last", lt.size() > 6 ? lt.substr(0, lt.size() - 1) : std::string("-:--.--"));
        const bool ahead = r.gap_ms > 0 && r.pos > 1, behind = r.gap_b_ms > 0;
        // the wheel's text has no right alignment: two spaces are about a digit wide, so 6.4 ends under 14.4
        auto gap = [&t](int ms) {
            const double s = ms / 1000.0;
            std::snprintf(t, sizeof t, s >= 99.95 ? "%.0f" : s < 9.95 ? "  %.1f" : "%.1f", s);
            return std::string(t);
        };
        put("mc_ga", ahead ? gap(int(r.gap_ms)) : std::string("  -"));
        put("mc_gb", behind ? gap(int(r.gap_b_ms)) : std::string("  -"));
        const std::string &ca = leaf("code_a").last, &cb = leaf("code_b").last; // AHEAD / BEHIND when not known: too wide here
        put("mc_ca", ahead && ca.size() <= 3 && !ca.empty() ? ca : std::string(" "));
        put("mc_cb", behind && cb.size() <= 3 && !cb.empty() ? cb : std::string(" "));
    }
}

// ------------------------------------------------------------------ Immersive Pitstops link (1.2.16)
// When Immersive Pitstops (sedz.immersive-pitstops) is installed too, it publishes its stuck nuts, loose wheels and
// retirements as a launcher service (ip_link.hpp, the same file in both repos) and the display shows them. Without
// it the service never appears and nothing here runs: the display is exactly as before. Read only.
std::atomic<bool (*)(uint32_t, ip_link::Car *)> g_ip_car{nullptr};
std::atomic<bool (*)()> g_ip_fmode{nullptr}; // 1.2.25: Immersive Pitstops' Ferrari Mode option (1.0.23+)

// ------------------------------------------------------------------ Ferrari Mode (1.2.25, the user's joke)
// With Immersive Pitstops' Ferrari Mode on and the 2026 Ferrari's own pages showing, the dash plays along: K1 IS
// AVAILABLE whenever the battery is high, retirements MUST BE THE (a part), the pit page's numbers are off (a pit
// window a few laps late, a rejoin place a few places out, the wing call the wrong way round, another compound, a
// slower stop, shuffled wear), and the engineer's BOX CONFIRMED is WE ARE CHECKING. Nothing else changes.
bool g_meme = false;

uint32_t meme_hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

const char *meme_part(uint32_t seed)
{
    static const char *parts[] = {"ENGINE", "GEARBOX", "TURBO", "PU", "BRAKES", "CLUTCH", "HYDRAULICS", "MGU-K"};
    return parts[meme_hash(seed) % 8];
}

// a retirement across the bottom row: RETIRED  VER, or in Ferrari Mode VER: MUST BE THE GEARBOX
std::string retired_row(int car)
{
    if (!g_meme)
        return "RETIRED  " + car_code(car);
    auto ses = swofty::live::session();
    return car_code(car) + ": MUST BE THE " + meme_part(uint32_t(car) * 7919u + (ses ? ses->generation : 0));
}

inline bool on_page(int p, bool v); // below

void meme_frame(const Reading &r, int soc)
{
    auto fm = g_ip_fmode.load();
    bool on = g_fer && fm && fm();
    if (on != g_meme) {
        g_meme = on;
        swofty::log("[driver-display] Ferrari Mode %s", on ? "on: the dash plays along" : "off");
    }
    if (!g_meme)
        return;
    char t[48];
    auto ses = swofty::live::session();
    uint32_t gen = ses ? ses->generation : 0;
    // K1 IS AVAILABLE, every 20 s while the battery is at 80 % or more in a race (not in the pit lane, when the
    // bottom row is free)
    {
        static double since = 0.0;
        since += g_step;
        bool in_pit = false;
        if (auto me = swofty::live::player())
            in_pit = swofty::live::in_pit(*me);
        if (!g_quali && r.soc >= 0 && soc >= 80 && !in_pit && since >= 20.0 && g_row_left <= 0.0) {
            row("K1 IS AVAILABLE", 'f', 3.0);
            since = 0.0;
        }
    }
    // the pit page, a little off (new numbers each lap)
    uint32_t seed = gen * 131u + uint32_t(r.lap < 0 ? 0 : r.lap);
    {
        int a = 0, b = 0;
        if (std::sscanf(leaf("pw").last.c_str(), "%d-%d", &a, &b) == 2) {
            int k = 2 + int(meme_hash(seed) % 4);
            std::snprintf(t, sizeof t, "%d-%d", a + k, b + k);
            put("pw", t);
            put("fp_pwl", "L" + std::string(t));
        }
        int p = 0;
        if (std::sscanf(leaf("rejoin").last.c_str(), "P%d", &p) == 1) {
            int k = 3 + int(meme_hash(seed + 1) % 6);
            p = (meme_hash(seed + 2) & 1) ? std::min(22, p + k) : std::max(1, p - k);
            std::snprintf(t, sizeof t, "P%02d", p);
            put("rejoin", t);
        }
        const std::string &w = leaf("fp_wing").last;
        if (w == "YES" || w == "NO") {
            bool fix = w == "NO"; // the wrong way round
            put("fp_wing", fix ? "YES" : "NO");
            put_flag("fp_wingfix", (g_fps == 'p' || g_fps == 't') && fix);
        }
        static const char *names[] = {"SOFT", "MEDIUM", "HARD", "INTER", "WET"};
        static const char tags[] = {'s', 'm', 'h', 'i', 'w'};
        const std::string &tyre = leaf("tyre").last;
        int real = -1;
        for (int i = 0; i < 5; i++)
            if (tyre == names[i])
                real = i;
        if (real >= 0) {
            int fake = (real + 1 + int(meme_hash(seed + 3) % 4)) % 5;
            put("tyre", names[fake]);
            for (int i = 0; i < 5; i++) {
                char k[8];
                std::snprintf(k, sizeof k, "ty_%c", tags[i]);
                put_flag(k, on_page(2, i == fake));
            }
        }
        float pst = 0.f;
        if (std::sscanf(leaf("pst").last.c_str(), "%f", &pst) == 1 && pst > 0.f) {
            std::snprintf(t, sizeof t, "%.2f", double(pst) * (1.6 + (meme_hash(seed + 4) % 15) / 10.0));
            put("pst", t);
        }
        // the wear shuffled round the corners, each a few points out
        static const char *corners[] = {"fl", "fr", "rl", "rr"};
        int wear[4];
        bool known = true;
        for (int i = 0; i < 4; i++) {
            std::snprintf(t, sizeof t, "w_%s", corners[i]);
            if (std::sscanf(leaf(t).last.c_str(), "%d", &wear[i]) != 1)
                known = false;
        }
        if (known) {
            int shift = 1 + int(meme_hash(seed + 5) % 3);
            for (int i = 0; i < 4; i++) {
                int v = wear[(i + shift) % 4] + int(meme_hash(seed + 6 + uint32_t(i)) % 15) - 4;
                v = std::max(0, std::min(100, v));
                char k[16];
                std::snprintf(k, sizeof k, "w_%s", corners[i]);
                std::snprintf(t, sizeof t, "%d%%", v);
                put(k, t);
                char band = v >= int(wear_red) ? 'r' : v >= int(wear_amber) ? 'a' : 'g';
                for (char c : {'g', 'a', 'r'}) {
                    std::snprintf(k, sizeof k, "w%c_%s", c, corners[i]);
                    put_flag(k, on_page(2, band == c));
                }
            }
        }
    }
}

void ip_messages()
{
    auto fn = g_ip_car.load();
    if (!fn)
        return;
    auto pl = swofty::live::player(); // the live state's player (the UDP index is unknown without UDP)
    int me = pl ? int(pl->vehicle) : -1;
    constexpr int kCars = 32;
    static uint32_t gen = ~0u;
    static ip_link::Car was[kCars];
    auto ses = swofty::live::session();
    uint32_t g = ses ? ses->generation : 0;
    if (g != gen) {
        gen = g;
        for (auto &w : was)
            w = ip_link::Car{};
    }
    for (int i = 0; i < kCars; i++) {
        ip_link::Car c{};
        c.size = sizeof c;
        if (!fn(uint32_t(i), &c))
            continue;
        ip_link::Car &w = was[i];
        if (i == me) {
            if (c.stuck && bool(pop_pitstop)) { // the full screen for as long as the nut is stuck, with the time in the box
                char t[32];
                std::snprintf(t, sizeof t, "IN THE BOX  %.1f s", double(c.box_secs));
                g_msg_title = "STUCK WHEEL NUT";
                g_msg_sub = t;
                g_msg_tone = 2; // amber
                g_msg_left = 0.3;
                if (!w.stuck)
                    swofty::log("[driver-display] immersive pitstops: the player's stuck wheel nut");
            }
            if (c.wheel_off && !w.wheel_off && bool(pop_pitstop)) {
                g_msg_title = "WHEEL OFF";
                g_msg_sub = "";
                g_msg_tone = 1; // red
                g_msg_left = 3.0;
                swofty::log("[driver-display] immersive pitstops: the player's loose wheel came off");
            }
            if (c.retired && !w.retired && bool(pop_dnf)) {
                g_msg_title = "RETIRED";
                g_msg_sub = ""; // no reason (1.2.17, the user's choice); Ferrari Mode: MUST BE THE (a part)
                if (g_meme) {
                    auto ses = swofty::live::session();
                    g_msg_sub = std::string("MUST BE THE ") + meme_part(uint32_t(i) * 104729u + (ses ? ses->generation : 0));
                }
                g_msg_tone = 1;
                g_msg_left = 6.0;
                swofty::log("[driver-display] immersive pitstops: the player's car retired (reason %d)", int(c.retired));
            }
            // the loose wheel across the bottom row until the pit lane (kept up each frame)
            auto car = swofty::live::car(uint32_t(i));
            if (c.loose && !c.wheel_off && !c.retired && !(car && swofty::live::in_pit(*car))) {
                // 1.5.1: in Immersive Pitstops' Ferrari Mode (Light or Full) its HUD says "Something is wrong. We are
                // checking", then "Stay out, stay out. Do not box": the dash says WE ARE CHECKING (as the Ferrari Mode
                // BOX CONFIRMED tag does), not BOX NOW. 1.5.2: in a Ferrari only (2025 or 2026, by its team badge), as
                // Immersive Pitstops swaps its own calls only there
                auto fm = g_ip_fmode.load();
                if (g_fer && fm && fm()) // 1.5.6: a real Ferrari (not My Team with the Ferrari's pages)
                    row_if(bool(pop_pitstop), "WE ARE CHECKING", 'f', 0.3);
                else
                    row_if(bool(pop_pitstop), "LOOSE WHEEL  BOX NOW", 'r', 0.3);
            }
            if (c.loose && !w.loose)
                swofty::log("[driver-display] immersive pitstops: the player's loose wheel");
        } else {
            if (c.stuck && !w.stuck) {
                row_if(bool(pop_pitstop), "STUCK NUT  " + car_code(i), 'a');
                swofty::log("[driver-display] immersive pitstops: car %d stuck wheel nut", i);
            }
            if (c.loose && !w.loose) {
                row_if(bool(pop_pitstop), "LOOSE WHEEL  " + car_code(i), 'a');
                swofty::log("[driver-display] immersive pitstops: car %d loose wheel", i);
            }
        }
        w = c;
    }
}

void race_messages(double dt)
{
    auto &G = udp_tap::g;
    static uint32_t se = G.drse_seq, sd = G.drsd_seq, sev = 0;
    const char *what = G.format >= 2026 ? "OVERTAKE" : "DRS";
    if (G.drse_seq != se) {
        se = G.drse_seq;
        if (bool(pop_overtake)) {
            g_msg_title = what;
            g_msg_sub = "ENABLED";
            g_msg_tone = 6;
            g_msg_left = 3.0;
        }
        swofty::log("[driver-display] event: %s enabled", what);
    }
    if (G.drsd_seq != sd) {
        sd = G.drsd_seq;
        static const char *why[] = {"WET TRACK", "SAFETY CAR", "RED FLAG", "TOO EARLY"}; // 2.1.4: 19 letters at most (pop_fit full)
        int rs = G.drsd_reason;
        if (bool(pop_overtake)) {
            g_msg_title = what;
            g_msg_sub = rs >= 0 && rs < 4 ? std::string("DISABLED: ") + why[rs] : std::string("DISABLED");
            g_msg_tone = 6;
            g_msg_left = 3.0;
        }
        swofty::log("[driver-display] event: %s disabled (reason %d)", what, rs);
    }
    // 1.0.21: start lights, lights out (GO), the fastest lap (the bottom row), retirements and the player's contact
    // (the ERS SOC cell's pop-up: with the AI mods there are many, so no full screens)
    static uint32_t sl = G.lights_seq, so = G.lgot_seq, sf = G.ftlp_seq, sr = G.rtmt_seq, scl = G.coll_seq;
    if (G.lights_seq != sl) {
        sl = G.lights_seq;
        g_lights = bool(start_lights) ? int(G.lights) : 0;
        g_lights_left = bool(start_lights) ? 10.0 : 0.0;
    }
    if (G.lgot_seq != so) {
        so = G.lgot_seq;
        g_lights = 0;
        g_lights_left = 0.0;
        // 2.2.4: no GO screen (F1 has no green light: the lights go out; the user)
        swofty::log("[driver-display] event: lights out");
    }
    if (g_lights_left > 0.0)
        g_lights_left -= dt;
    bool lights = g_lights > 0 && g_lights_left > 0.0;
    put_flag("lights", lights);
    for (int i = 1; i <= 5; i++) {
        char k[8];
        std::snprintf(k, sizeof k, "lt%d", i);
        put_flag(k, lights && i <= g_lights);
    }
    int me = G.player;
    if (G.ftlp_seq != sf) {
        sf = G.ftlp_seq;
        float s = G.ftlp_time;
        char t[48];
        int ms = int(std::lround(double(s) * 1000.0));
        std::snprintf(t, sizeof t, "FASTEST LAP %s %d:%02d.%03d", car_code(G.ftlp_car).c_str(), ms / 60000,
                      ms / 1000 % 60, ms % 1000);
        g_fl_text = t;
        g_fl_left = bool(pop_fastest) ? 5.0 : 0.0;
        swofty::log("[driver-display] event: %s", t);
    }
    if (g_fl_left > 0.0)
        g_fl_left -= dt;
    if (g_row_left > 0.0)
        g_row_left -= dt;
    if (G.rtmt_seq != sr) {
        sr = G.rtmt_seq;
        if (G.rtmt_car != me) {
            row_if(bool(pop_retired), retired_row(int(G.rtmt_car)), g_meme ? 'f' : 'w');
            swofty::log("[driver-display] event: car %d retired", int(G.rtmt_car));
        }
    }
    {
        std::vector<int> out;
        {
            std::lock_guard<std::mutex> l(g_rc_mu);
            out.swap(g_rc_retired);
        }
        int mine = -1;
        if (auto p = swofty::live::player())
            mine = int(p->vehicle);
        if (!udp_events())
            for (int v : out)
                if (v != mine) {
                    row_if(bool(pop_retired), retired_row(v), g_meme ? 'f' : 'w');
                    swofty::log("[driver-display] race control: car %d retired (no UDP)", v);
                }
    }
    // the engineer's important calls (1.2.3)
    {
        std::vector<std::string> stems;
        {
            std::lock_guard<std::mutex> l(g_rc_mu);
            stems.swap(g_radio_stems);
        }
        for (const std::string &stem : stems) {
            const RadioTag *t = radio_tag(stem);
            std::string tag;
            if (t) {
                tag = t->tag;
                if (t->box_if_pit) {
                    bool pit = stem.find("_pit") != std::string::npos || stem.find("repair") != std::string::npos;
                    if (pit)
                        tag += "  BOX";
                    else if (tag == "REAR WING" || tag == "FRONT WING")
                        tag.clear(); // wing damage without a call to pit: the dash's own alert has it
                }
            }
            if (g_meme && tag == "BOX CONFIRMED")
                tag = "WE ARE CHECKING"; // Ferrari Mode (1.2.25)
            if (!tag.empty() && bool(radio_tags))
                row(tag, g_meme && tag == "WE ARE CHECKING" ? 'f' : t->colour, 4.0);
            swofty::log("[driver-display] radio: %s -> %s", stem.c_str(), tag.empty() ? "(no tag)" : tag.c_str());
        }
    }
    if (G.coll_seq != scl) {
        scl = G.coll_seq;
        int a = G.coll_a, b = G.coll_b;
        if (a == me || b == me) {
            row_if(bool(pop_contact), "CONTACT  " + car_code(a == me ? b : a), 'a', 2.5);
            swofty::log("[driver-display] event: contact with car %d", a == me ? b : a);
        }
    }
    ip_messages(); // 1.2.16: only with Immersive Pitstops installed
    if (g_msg_left > 0.0)
        g_msg_left -= dt;
    if (G.event_seq != sev) {
        sev = G.event_seq;
        static std::unordered_set<uint32_t> seen;
        uint32_t c = G.event_code;
        if (seen.insert(c).second) {
            char code[5] = {char(c), char(c >> 8), char(c >> 16), char(c >> 24), 0};
            swofty::log("[driver-display] event code seen: %s", code);
        }
    }
}

// 1.0.21, in a race: the backmarker ahead (the game's own message isn't readable: worked out from the live state),
// the final lap, the pit window opening; in any session: rain in the forecast
// 2.3.6: a flashback or a restart takes the incident back, and the game then clears its yellow: the dash showed GREEN FLAG
// / SECTOR CLEAR for a yellow that never happened (a user). A rewind is the car's lap distance going back 30 m or more
// within a lap, the lap number going back, or a new session (generation); the clears are quiet for 3 s after one.
// Safe to call more than once a frame (only a change counts).
ULONGLONG g_rewind_tick = 0;
uint32_t g_rewind_gen = 0; // bumped at every rewind, so each caller can see a new one
bool rewind_quiet() { return g_rewind_tick && GetTickCount64() - g_rewind_tick < 3000; }
void see_rewind(const Reading &r)
{
    static int lap = -1;
    static float m = -1.f;
    static uint32_t gen = 0;
    auto ses = swofty::live::session();
    uint32_t g = ses ? ses->generation : 0;
    bool back = g != gen || (r.lap >= 0 && lap >= 0 && r.lap < lap) ||
                (r.lap == lap && m >= 0.f && r.lap_m >= 0.f && r.lap_m < m - 30.f);
    if (back) {
        if (!rewind_quiet()) // a flashback's rewind runs over many frames: one line
            swofty::log("[driver-display] rewind (flashback or restart): flag clears quiet for 3 s");
        g_rewind_tick = GetTickCount64();
        g_rewind_gen++;
    }
    gen = g;
    lap = r.lap;
    m = r.lap_m;
}

void race_extras(const Reading &r)
{
    see_rewind(r);
    int type = udp_tap::g.session_type;
    bool race = type >= 15 && type <= 17;
    // backmarker: the nearest car within 200 m ahead on the road that is half a lap or more behind in the race, not
    // in the pit lane, still running; the pop-up once per car as the player closes in
    static int bm_last = -1;
    int bm = -1;
    auto me = swofty::live::player();
    auto ses = swofty::live::session();
    if (race && r.sc == 0 && me && ses && swofty::live::has(*ses, SWOFTY_LIVE_SHAVE_TRACK_LENGTH) &&
        swofty::live::has(*me, SWOFTY_LIVE_HAVE_PROGRESS) && ses->track_length_m > 500.f) {
        float L = ses->track_length_m, best = 200.f;
        for (uint32_t v : swofty::live::road_order()) {
            if (v == me->vehicle)
                continue;
            auto c = swofty::live::car(v);
            if (!c || !swofty::live::has(*c, SWOFTY_LIVE_HAVE_PROGRESS) || swofty::live::in_pit(*c))
                continue;
            if (swofty::live::has(*c, SWOFTY_LIVE_HAVE_CLASS) && c->result_status != 2)
                continue;
            float ahead = c->lap_m - me->lap_m;
            if (ahead < 0.f)
                ahead += L;
            if (ahead > 0.f && ahead < best && me->total_m - c->total_m > L * 0.5f) {
                best = ahead;
                bm = int(v);
            }
        }
    }
    if (bm >= 0 && bm != bm_last) {
        row_if(bool(pop_backmarker), "BACKMARKER  " + car_code(bm), 'b');
        swofty::log("[driver-display] backmarker ahead: car %d", bm);
    }
    bm_last = bm;
    // the final lap: a blue message over the screen as it starts
    static int last_lap = -1;
    int total = udp_tap::g.total_laps;
    if (race && total > 1 && r.lap >= 0 && r.lap != last_lap && r.lap + 1 == total && bool(pop_final)) {
        g_msg_title = "FINAL LAP";
        g_msg_sub = "";
        g_msg_tone = 9; // white with black text: the white flag of the last lap (NASCAR, IndyCar) (1.1.2)
        g_msg_left = 3.0;
        swofty::log("[driver-display] final lap");
    }
    if (r.lap >= 0)
        last_lap = r.lap;
    // the pit window opening (the session packet's ideal lap)
    auto &G = udp_tap::g;
    bool sess = udp_tap::fresh(G.session_tick);
    static int pw_said = -1;
    int lap = r.lap >= 0 ? r.lap + 1 : 0, ideal = sess ? int(G.pit_ideal) : 0, latest = sess ? int(G.pit_latest) : 0;
    if (race && ideal > 0 && latest >= ideal && lap >= ideal && lap <= latest && pw_said != ideal) {
        row_if(bool(pop_pitwindow), "PIT WINDOW OPEN", 'b');
        pw_said = ideal;
        swofty::log("[driver-display] pit window open (laps %d-%d)", ideal, latest);
    }
    // rain in the forecast while it's dry: once as the chance passes 50 %, again only after it fell below 30 %
    static bool rain_said = false;
    int r10 = sess ? int(G.rain10) : -1, wnow = sess ? int(G.weather) : -1, at = G.forecast_min;
    if (r10 >= 50 && wnow >= 0 && wnow <= 2 && !rain_said) {
        row_if(bool(pop_rain), (at > 0 ? "RAIN IN " + std::to_string(at) + " MIN  " : std::string("RAIN  ")) + std::to_string(r10) + "%", 'b', 4.0);
        rain_said = true;
        swofty::log("[driver-display] rain forecast: %d%% in %d min", r10, at);
    }
    if (r10 >= 0 && r10 < 30)
        rain_said = false;

    // 1.1.4, any session, across the bottom row in amber: damage (from the game's damage packet) and tyre wear
    // front / rear wing: as it rises 10 points or more past the last alert (a repair lowers the mark)
    // 2.3.17: the damage packet's own tick (the 2.3.12 live fill cleared from_launcher, so a stale damage value
    // counted as fresh whenever the launcher's telemetry missed a tick)
    if (udp_tap::fresh(G.udp_damage_tick)) {
        static int fw_said = 0, rw_said = 0;
        int fl = G.dmg_fwl, fr = G.dmg_fwr, fw = fl > fr ? fl : fr, rw = G.dmg_rw;
        if (fw >= 10 && fw >= fw_said + 10) {
            row_if(bool(pop_damage), "FRONT WING DAMAGE", 'a', 4.0); // (1.1.7: with the L / R % it ran past the row)
            swofty::log("[driver-display] alert: front wing damage %d%% / %d%%", fl, fr);
            fw_said = fw;
        } else if (fw < fw_said) {
            fw_said = fw;
        }
        if (rw >= 10 && rw >= rw_said + 10) {
            row_if(bool(pop_damage), "REAR WING DAMAGE", 'a', 4.0);
            swofty::log("[driver-display] alert: rear wing damage %d%%", rw);
            rw_said = rw;
        } else if (rw < rw_said) {
            rw_said = rw;
        }
    }
    // tyre wear, per tyre: past 75 % TYRE WEAR (amber), the point a puncture becomes possible; again after new tyres
    {
        static bool said[4] = {};
        static const char *cn[] = {"FL", "FR", "RL", "RR"};
        for (int i = 0; i < 4; i++) {
            float w = r.wear[i];
            if (w < 0.f)
                continue;
            if (w > 75.f && !said[i]) {
                row_if(bool(pop_tyrewear), std::string("TYRE WEAR  ") + cn[i] + "  " + std::to_string(int(std::lround(w))) + "%", 'a', 4.0);
                swofty::log("[driver-display] alert: tyre wear %s %.0f%%", cn[i], double(w));
                said[i] = true;
            } else if (w < 20.f) {
                said[i] = false;
            }
        }
    }
    // punctures (1.1.8): the game's own puncture state of each wheel (launcher 1.10's tyre damage library, Steam):
    // FL SLOW PUNCTURE (amber) when the tyre is punctured, FL FULL PUNCTURE (red) when it bursts; again after a
    // tyre change clears it
    if (me) {
        namespace td = swofty::tyre_damage;
        static td::State said[4] = {};
        for (unsigned i = 0; i < td::WHEELS; i++) {
            auto w = td::Wheel(i);
            auto st = td::state(*me, w);
            if (!st)
                break;
            if (*st == said[i])
                continue;
            if (*st == td::State::punctured)
                row_if(bool(pop_puncture), std::string(td::name(w)) + " SLOW PUNCTURE", 'a', 5.0);
            else if (*st == td::State::burst)
                row_if(bool(pop_puncture), std::string(td::name(w)) + " FULL PUNCTURE", 'r', 5.0);
            swofty::log("[driver-display] alert: %s tyre %s (was %s), deflation %.2f", td::name(w), td::name(*st),
                        td::name(said[i]), double(td::deflation(*me, w).value_or(0.f)));
            said[i] = *st;
        }
    }

    // 1.2.0, any session: where the yellow is (the launcher's race control flag state): "YELLOW SECTOR 2" in amber as a
    // sector's yellow comes out, "SECTOR 2 CLEAR" in blue as it ends; quiet under a safety car or red flag, and at the
    // first read of a session
    {
        static int was = -1;
        static uint32_t gen = 0;
        static std::string clear_txt; // 2.3.6: a sector clear waiting its 0.5 s
        static ULONGLONG clear_tick = 0;
        static uint32_t clear_rw = 0;
        auto st = swofty::race_control::now();
        if (!st || !ses) {
            was = -1;
        } else {
            int now = st->yellow_sectors;
            if (ses->generation != gen) {
                gen = ses->generation;
                was = now;
            }
            if (was >= 0 && now != was && r.sc == 0 && !r.red_flag) {
                auto list = [](int bits) {
                    std::string out;
                    int n = 0;
                    for (int i = 0; i < 8; i++)
                        if (bits >> i & 1)
                            out += (n++ ? " + " : " ") + std::to_string(i + 1);
                    return std::make_pair(out, n);
                };
                int added = now & ~was, gone = was & ~now;
                if (added) {
                    auto [txt, n] = list(added);
                    row_if(bool(pop_sectors), std::string(n > 1 ? "YELLOW SECTORS" : "YELLOW SECTOR") + txt, 'a', 4.0);
                } else if (gone) {
                    // 2.3.6: held 0.5 s and dropped if a flashback / restart comes with it (see_rewind)
                    auto [txt, n] = list(gone);
                    clear_txt = std::string(n > 1 ? "SECTORS" : "SECTOR") + txt + " CLEAR";
                    clear_tick = GetTickCount64();
                    clear_rw = g_rewind_gen;
                    if (rewind_quiet())
                        clear_txt.clear();
                }
                swofty::log("[driver-display] yellow sectors 0x%x -> 0x%x", was, now);
            }
            was = now;
        }
        if (!clear_txt.empty() && GetTickCount64() - clear_tick >= 500) {
            if (clear_rw == g_rewind_gen && !rewind_quiet())
                row_if(bool(pop_sectors), clear_txt, 'g');
            else
                swofty::log("[driver-display] %s not shown: a flashback or restart took the yellow back", clear_txt.c_str());
            clear_txt.clear();
        }
    }

    // Undercut calls (1.2.6, the user's rules; 1.2.2-1.2.5 called every stop of the car ahead or behind). Races from
    // lap 2, no safety car or red flag, and only around your own pit window (the game's, from its UDP session
    // packet: from 2 laps before its ideal lap to its latest), against a car on the same stop count as you:
    //   the car ahead, within the window gap, as your window opens   UNDERCUT CHANCE  LEC   (blue: pit to undercut)
    //   the car behind, within the window gap, pits                   UNDERCUT THREAT  NOR   (amber: pit to cover)
    //   and that car leaving the pit lane                             NOR OUT  P9  2.1s BEHIND
    // A neighbour counts only after 8 s next to you within the gap (1.2.2-1.2.5 took the last frame's: a leader
    // dropping through your place in the pit lane read as the car ahead). Overcut calls are out: whether staying out
    // pays can't be told from this data, and a wrong call costs the race.
    if (bool(undercut)) {
        namespace lv = swofty::live;
        constexpr double kSettle = 8.0, kRecent = 6.0;
        static double clock = 0.0;
        clock += g_step;
        struct Near {
            double since = -1.0, last = -1e9; // next to you within the gap: since when, and last seen so
        };
        static Near near_ah[SWOFTY_LIVE_MAX_CARS], near_bh[SWOFTY_LIVE_MAX_CARS];
        static bool was_in[SWOFTY_LIVE_MAX_CARS] = {};
        static bool threat[SWOFTY_LIVE_MAX_CARS] = {}; // an UNDERCUT THREAT out, its OUT line to come
        static int chance_said[SWOFTY_LIVE_MAX_CARS];  // your stop count when its UNDERCUT CHANCE was said (-1 none)
        static uint32_t gen = ~0u;
        if (ses && ses->generation != gen) {
            gen = ses->generation;
            for (int i = 0; i < SWOFTY_LIVE_MAX_CARS; i++) {
                near_ah[i] = near_bh[i] = Near{};
                was_in[i] = threat[i] = false;
                chance_said[i] = -1;
            }
        }
        int window_ms = int(undercut_window) * 1000;
        auto &G = udp_tap::g;
        // your pit window: the game's ideal and latest laps (0 when it has none)
        int ideal = sess ? int(G.pit_ideal) : 0, latest = sess ? int(G.pit_latest) : 0;
        int lap_now = r.lap + 1;
        bool window = ideal > 0 && latest >= ideal && lap_now >= ideal - 2 && lap_now <= latest;
        {
            static bool told = false;
            if (race && !told && !(ideal > 0)) {
                swofty::log("[driver-display] undercut calls: no pit window from the game yet (they need its UDP output)");
                told = true;
            }
        }
        bool on = race && me && r.sc == 0 && !r.red_flag && r.lap >= 1;
        auto o = lv::order();
        int mk = me ? o.rank_of(me->vehicle) : -1;
        auto gap_of = [](const lv::Car &c) {
            return lv::has(c, SWOFTY_LIVE_HAVE_GAP_AHEAD) && c.gap_ahead_ms != SWOFTY_LIVE_NO_GAP ? c.gap_ahead_ms : -1;
        };
        auto stops_of = [](const lv::Car &c) { return int(lv::pit_stops(c).value_or(0)); };
        int my_stops = me ? stops_of(*me) : 0;
        // who is next to you now, within the gap
        int ah = -1, bh = -1;
        if (mk > 0) {
            int g = gap_of(*me);
            if (g >= 0 && g <= window_ms)
                ah = int(o.ids[size_t(mk) - 1]);
        }
        if (mk >= 0 && size_t(mk) + 1 < o.ids.size())
            if (auto b = lv::car(o.ids[size_t(mk) + 1]); b && gap_of(*b) >= 0 && gap_of(*b) <= window_ms)
                bh = int(o.ids[size_t(mk) + 1]);
        auto settle = [&](Near *list, int id) {
            for (int i = 0; i < SWOFTY_LIVE_MAX_CARS; i++) {
                bool now = i == id;
                if (now && (list[i].since < 0.0 || clock - list[i].last > 1.0))
                    list[i].since = clock; // newly next to you (or again after a break)
                if (now)
                    list[i].last = clock;
            }
        };
        settle(near_ah, ah);
        settle(near_bh, bh);
        auto steady = [&](const Near &n) { return n.since >= 0.0 && clock - n.last <= kRecent && n.last - n.since >= kSettle; };
        auto against_me = [&](const lv::Car &c) {
            int rk = o.rank_of(c.vehicle);
            char g[24];
            if (rk == mk + 1 && gap_of(c) > 0)
                std::snprintf(g, sizeof g, "%.1fs BEHIND", gap_of(c) / 1000.0);
            else if (rk == mk - 1 && gap_of(*me) > 0)
                std::snprintf(g, sizeof g, "%.1fs AHEAD", gap_of(*me) / 1000.0);
            else
                std::snprintf(g, sizeof g, "%s", rk > mk ? "BEHIND" : "AHEAD");
            return std::string(g);
        };
        // the car ahead: an undercut chance once your window is near, once per car and stint
        if (on && window && ah >= 0 && steady(near_ah[ah]) && chance_said[ah] != my_stops && !lv::in_pit(*me))
            if (auto c = lv::car(uint32_t(ah)); c && !lv::in_pit(*c) && stops_of(*c) == my_stops) {
                row("UNDERCUT CHANCE  " + car_code(ah), 'b', 5.0);
                chance_said[ah] = my_stops;
                swofty::log("[driver-display] undercut chance: car %d %.1f s ahead, lap %d (window %d-%d)", ah,
                            gap_of(*me) / 1000.0, lap_now, ideal, latest);
            }
        for (uint32_t v = 0; v < SWOFTY_LIVE_MAX_CARS; v++) {
            auto c = lv::car(v);
            bool in = c && lv::in_pit(*c);
            bool entered = in && !was_in[v], left = c && !in && was_in[v];
            was_in[v] = in;
            if (!on || !c || v == me->vehicle)
                continue;
            // the car behind pits: a threat while your window is near and it was on your stop count
            if (entered && window && steady(near_bh[v]) && (stops_of(*c) == my_stops || stops_of(*c) == my_stops + 1) &&
                !lv::in_pit(*me)) {
                // (its count may already include this stop)
                row("UNDERCUT THREAT  " + car_code(int(v)), 'a', 5.0);
                threat[v] = true;
                swofty::log("[driver-display] undercut threat: car %u pitted behind, lap %d (window %d-%d)", v, lap_now,
                            ideal, latest);
            }
            if (left && threat[v]) {
                threat[v] = false;
                if (c->position > 0) {
                    std::string where = against_me(*c);
                    row(car_code(int(v)) + " OUT  P" + std::to_string(c->position) + "  " + where, 'a', 5.0);
                    swofty::log("[driver-display] car %u out of the pit lane: P%d, %s", v, c->position, where.c_str());
                }
            }
        }
    }

    // CATCH / HOLD (1.2.7, the user's request): once a lap, as you cross the line, the lap time you need to catch the
    // car ahead by the flag (CATCH LEC  1:31.5, or LEC IN 5 LAPS when you're already catching it), or to stay ahead
    // of a quicker car behind to the flag (HOLD NOR  1:32.1; it goes first). Every car's laps are timed here from the
    // live state's lap counter (no UDP needed for that); its pace is the average of its last 3 clean laps (no pit
    // stop, safety car, VSC or red flag, no flashback). The laps left come from the game's total laps (UDP). It
    // assumes everyone keeps their pace: stops still to come and tyre wear can move the target from lap to lap.
    if (bool(pace_targets)) {
        namespace lv = swofty::live;
        static double clock = 0.0;
        clock += g_step;
        struct Laps {
            int lap = -1;
            double start = -1.0; // when the lap now being driven started (-1: not timed: it didn't start at the line)
            bool dirty = false;  // a stop, a caution or a flashback in it
            float lm = 0.f;      // its lap distance, to see a flashback
            double t[3] = {};    // the last clean laps, newest first
            int n = 0;
        };
        static Laps laps[SWOFTY_LIVE_MAX_CARS];
        static uint32_t gen = ~0u;
        static bool hold_first = true;
        if (ses && ses->generation != gen) {
            gen = ses->generation;
            for (Laps &l : laps)
                l = Laps{};
        }
        bool caution = r.sc != 0 || r.red_flag;
        int my_new_lap = -1;
        for (uint32_t v = 0; v < SWOFTY_LIVE_MAX_CARS; v++) {
            auto c = lv::car(v);
            Laps &l = laps[v];
            if (!c || !lv::has(*c, SWOFTY_LIVE_HAVE_PROGRESS)) {
                l = Laps{};
                continue;
            }
            if (c->lap != l.lap) {
                if (c->lap == l.lap + 1 && l.start >= 0.0 && !l.dirty) {
                    for (int k = 2; k > 0; k--)
                        l.t[k] = l.t[k - 1];
                    l.t[0] = clock - l.start;
                    l.n = l.n < 3 ? l.n + 1 : 3;
                }
                bool timed = c->lap == l.lap + 1;
                l.lap = c->lap;
                l.start = timed ? clock : -1.0; // a jump that isn't one lap (a flashback, the start): not timed
                l.dirty = false;
                l.lm = c->lap_m; // (the distance starts again at the line: no flashback)
                if (me && v == me->vehicle && timed)
                    my_new_lap = c->lap;
            }
            if (lv::in_pit(*c) || caution || c->lap_m + 50.f < l.lm)
                l.dirty = true; // (the lap distance going back within a lap: a flashback)
            l.lm = c->lap_m;
        }
        auto pace = [&](uint32_t v) {
            const Laps &l = laps[v];
            if (l.n < 2)
                return -1.0;
            double sum = 0.0;
            for (int k = 0; k < l.n; k++)
                sum += l.t[k];
            return sum / l.n;
        };
        auto fmt = [](double secs) {
            char b[16];
            int ms = int(std::lround(secs * 10.0)); // tenths
            std::snprintf(b, sizeof b, "%d:%02d.%d", ms / 600, ms / 10 % 60, ms % 10);
            return std::string(b);
        };
        auto &G = udp_tap::g;
        int total = int(G.total_laps); // 2.3.12: the live state's without UDP
        if (race && me && my_new_lap >= 2 && !caution && total > 0) {
            int left = total - my_new_lap; // laps still to drive, the one just started included
            auto o = lv::order();
            int mk = o.rank_of(me->vehicle);
            auto gap_of = [](const lv::Car &c) {
                return lv::has(c, SWOFTY_LIVE_HAVE_GAP_AHEAD) && c.gap_ahead_ms != SWOFTY_LIVE_NO_GAP ? c.gap_ahead_ms : -1;
            };
            double mine = pace(me->vehicle);
            std::string hold, catch_;
            if (left >= 1 && mk >= 0 && size_t(mk) + 1 < o.ids.size()) {
                uint32_t b = o.ids[size_t(mk) + 1];
                auto bc = lv::car(b);
                double pb = pace(b);
                int g = bc ? gap_of(*bc) : -1;
                if (bc && !lv::in_pit(*bc) && g > 0 && g <= 10000 && pb > 0.0 && mine > 0.0 && pb < mine &&
                    (g / 1000.0) / (mine - pb) < left) // quicker, and it would catch you before the flag
                    hold = "HOLD " + car_code(int(b)) + "  " + fmt(pb + g / 1000.0 / left);
            }
            if (left >= 1 && mk > 0) {
                uint32_t a = o.ids[size_t(mk) - 1];
                auto ac = lv::car(a);
                double pa = pace(a);
                int g = gap_of(*me);
                if (ac && !lv::in_pit(*ac) && g > 0 && g <= 10000 && pa > 0.0) {
                    double gs = g / 1000.0;
                    if (mine > 0.0 && mine < pa && std::ceil(gs / (pa - mine)) <= left) {
                        int n = int(std::ceil(gs / (pa - mine)));
                        catch_ = car_code(int(a)) + " IN " + std::to_string(n) + (n == 1 ? " LAP" : " LAPS");
                    } else {
                        catch_ = "CATCH " + car_code(int(a)) + "  " + fmt(pa - gs / left);
                    }
                }
            }
            // one a lap: the threat from behind first, the catch on the next lap when both apply
            std::string said;
            char colour = 'b';
            if (!hold.empty() && (catch_.empty() || hold_first)) {
                said = hold;
                colour = 'a';
                hold_first = false;
            } else if (!catch_.empty()) {
                said = catch_;
                hold_first = true;
            }
            if (!said.empty()) {
                row(said, colour, 5.0);
                swofty::log("[driver-display] pace: lap %d of %d, mine %.3f: %s", my_new_lap, total, mine, said.c_str());
            }
        }
    }
}

void popups(const Reading &r, const std::string &mode, double dt)
{
    static int last_mode = -2;
    if (r.ers_mode != last_mode) {
        // 2.3.2: the ERS mode pop-up (as up to 2.0.0) when the Popups setting has it on; off by default (2.0.1: overtake is
        // used all the time, it filled the screen)
        if (last_mode >= 0 && r.ers_mode >= 0 && bool(pop_ers))
            pop("ERS MODE", mode);
        swofty::log("[driver-display] ERS mode %d -> %d", last_mode, r.ers_mode);
        last_mode = r.ers_mode;
    }
    // the settings only the game's UDP packets carry: a change pops up, as on Wheel Dash and a real wheel
    static int last_mix = -1, last_bbal = -1, last_diff = -1;
    // 2.2.4: none in the pit lane: the game changes the diff and brake bias there itself (the full screen pit
    // limiter hid it; on a screen with its flags in a panel the pop-ups came up over the page)
    bool pit_lane = false;
    if (auto me = swofty::live::player())
        pit_lane = swofty::live::in_pit(*me);
    pit_lane = pit_lane || (udp_tap::fresh(udp_tap::g.status_tick) && !udp_tap::g.from_launcher && udp_tap::g.pit_limiter == 1);
    if (udp_tap::fresh(udp_tap::g.status_tick)) {
        int mix = udp_tap::g.mix, bbal = udp_tap::g.bbal;
        if (last_mix >= 0 && mix >= 0 && mix != last_mix && !pit_lane && bool(pop_settings)) pop("FUEL MIX", mix_name(mix));
        if (last_bbal >= 0 && bbal >= 0 && bbal != last_bbal && !pit_lane && bool(pop_settings)) pop("BRAKE BIAS", std::to_string(bbal) + ".0");
        last_mix = mix;
        last_bbal = bbal;
    }
    if (udp_tap::fresh(udp_tap::g.setup_tick)) {
        int diff = udp_tap::g.diff;
        if (last_diff >= 0 && diff != last_diff && !pit_lane && bool(pop_settings)) pop("DIFF", std::to_string(diff) + "%");
        last_diff = diff;
    }
    if (g_pop_left > 0.0)
        g_pop_left -= dt;
    race_extras(r);
    // the flag the game shows this car (its status packet), and the live state's yellow sectors for the
    // sector the car is in: a local yellow (no overtaking there) without a safety car, and the blue flag
    bool udp_status = udp_tap::fresh(udp_tap::g.status_tick);
    int fia = udp_status ? int(udp_tap::g.fia_flag) : 0;
    bool yellow = fia == 3 || r.sector_yellow, blue_flag = fia == 2;

    // Flags take the whole screen (as Wheel Dash had them): red flag, safety car / VSC / formation lap, yellow,
    // blue flag, by priority. The "flag_screen" setting: "brief" shows it for 4 s when a flag comes out (then the
    // strip along the top edge carries on), "full" for as long as it is out. Setting changes pop up in the ERS SOC
    // cell only (blue, 2 s).
    int kind = r.red_flag ? 1 : r.sc == 1 ? 2 : r.sc == 2 ? 3 : r.sc == 3 ? 4 : yellow ? 5 : blue_flag ? 6 : 0;
    static int last_kind = 0;
    static double full_left = 0.0;
    if (kind != last_kind) {
        if (kind != 0)
            full_left = 4.0;
        last_kind = kind;
    }
    if (full_left > 0.0)
        full_left -= dt;
    // 2.3.1: a flag's screen its setting may turn off (the SC pages, the strip and the rest still follow the flag)
    const bool flag_on = kind == 1 ? bool(pop_red) : (kind == 2 || kind == 3) ? bool(pop_sc) : kind == 4 ? bool(pop_formation)
                       : kind == 5 ? bool(pop_yellow) : kind == 6 ? bool(pop_blue) : true;
    bool full = kind != 0 && full_left > 0.0 && flag_on; // 2.2.9: always brief (the setting is gone)
    // the return to green: when a caution (safety car, VSC, yellow) that was out for a second or more clears, a
    // green flag flashes over the whole screen for 3 s. The game's yellows flicker (a 66 ms yellow in a 0.4.2 log)
    // and a VSC ends VSC -> yellow -> green within 0.2 s, so a gap of under 0.5 s inside a caution counts as the
    // same caution, and a caution shorter than 1 s gives no green.
    static double caution_for = 0.0, clear_for = 0.0, green_left = 0.0;
    static bool caution_fcy = false; // 2.0.1: the caution had a SC / VSC (the mode switch's GREEN)
    bool caution = kind == 2 || kind == 3 || kind == 5;
    if (caution) {
        caution_for += dt;
        if (kind == 2 || kind == 3)
            caution_fcy = true;
        clear_for = 0.0;
        green_left = 0.0;
    } else {
        clear_for += dt;
        if (kind == 1 || kind == 4) { // a red flag or a formation lap: no green after it
            caution_for = 0.0;
        } else if (clear_for >= 0.5) { // clear for 0.5 s: not a flicker
            if (caution_for >= 1.0) {
                green_left = 3.0;
                g_green_fcy = caution_fcy;
            }
            caution_for = 0.0;
            caution_fcy = false;
        }
        if (green_left > 0.0)
            green_left -= dt;
    }
    // 2.3.6: a flashback or restart takes the caution back with the incident: no green for it (it waits 0.5 s of clear
    // track, so a rewind seen just after the game clears its yellow still stops it)
    see_rewind(r);
    if (rewind_quiet()) {
        if (green_left > 0.0 || (!caution && caution_for >= 1.0))
            swofty::log("[driver-display] green flag not shown: a flashback or restart took the caution back");
        caution_for = 0.0;
        caution_fcy = false;
        green_left = 0.0;
    }
    // Under a safety car / VSC (1.0.4): the full screen for its 4 s, then the bottom row turns amber with what is out
    // (SAFETY CAR / VSC, then SC IN THIS LAP / VSC ENDING once the game's safety car event says it is returning) and
    // the delta box shows the game's SC delta (sc_delta_shown). Going under the delta (negative: too fast, the game
    // penalises it) shows SLOW DOWN in white on black for 3 s and in the bar until back above it.
    static bool sc_ending = false;
    static uint32_t scar_seen = udp_tap::g.scar_seq;
    if (udp_tap::g.scar_seq != scar_seen) {
        scar_seen = udp_tap::g.scar_seq;
        int st = udp_tap::g.scar_type, ev = udp_tap::g.scar_event;
        swofty::log("[driver-display] safety car event: type %d event %d", st, ev);
        if (st == 1 || st == 2)
            sc_ending = ev == 1;
    }
    bool sc_out = kind == 2 || kind == 3;
    if (!sc_out)
        sc_ending = false;
    if (sc_out && g_sc_slow_rise && bool(pop_slow)) {
        char d[32];
        std::snprintf(d, sizeof d, "DELTA %+.2f", double(udp_tap::g.sc_delta));
        warn(d, "SLOW DOWN");
    }
    g_sc_slow_rise = false;
    if (green_left > 0.0 && (kind == 0 || kind == 6) && bool(pop_green)) {
        kind = 8;
        full = true;
    }
    // the pit limiter takes the whole screen for as long as it is on (the driver has nothing to read on the dash in
    // the pit lane); the flag out sets its colour: blue normally, red under a red flag, amber under a safety car /
    // VSC / formation lap, yellow under a yellow. From the game's car status packet (the tap); the launcher's
    // telemetry has no limiter.
    bool limiter = udp_tap::fresh(udp_tap::g.status_tick) && !udp_tap::g.from_launcher && udp_tap::g.pit_limiter == 1;
    int flag_kind = kind;
    if (limiter && bool(pop_limiter)) {
        kind = 7;
        full = true;
    }
    // a penalty (white) and the chequered flag take the screen over the rest for their few seconds, a red flag
    // excepted
    if (flag_kind != 1 && g_pen_left > 0.0) {
        kind = 9;
        full = true;
    } else if (flag_kind != 1 && g_chq_left > 0.0) {
        kind = 10;
        full = true;
    } else if (flag_kind != 1 && g_warn_left > 0.0) {
        kind = 12;
        full = true;
    } else if (!full && g_msg_left > 0.0) { // a race message, when no other screen is up
        kind = 11;
        full = true;
    }
    static const char *titles[] = {"", "RED FLAG", "SAFETY CAR", "VSC", "FORMATION LAP", "YELLOW FLAG",
                                   "BLUE FLAG", "PIT LIMITER", "GREEN FLAG"};
    static const char *subs[] = {"", "RETURN TO THE PITS", "NO OVERTAKING", "NO OVERTAKING", "", "NO OVERTAKING",
                                 "LET THE CAR BY", "", "TRACK CLEAR"};
    if (full && kind == 9) {
        put("full_title", g_pen_title);
        put("full_sub", g_pen_sub);
    } else if (full && kind == 10) {
        put("full_title", g_chq_title);
        put("full_sub", g_chq_sub);
    } else if (full && kind == 11) {
        put("full_title", g_msg_title);
        put("full_sub", g_msg_sub);
    } else if (full && kind == 12) {
        put("full_title", g_warn_title);
        put("full_sub", g_warn_sub);
    } else if (full) {
        put("full_title", titles[kind]);
        if (kind == 7) // the speed under the limiter: the game's own speed text (rd_lim_speed, 1.1.3)
            put("full_sub", "");
        else
            put("full_sub", subs[kind]);
    }
    // the screen's colour: the flag's, or for the limiter the flag out under it (blue when none, or a blue flag)
    int tone = kind == 7 ? (flag_kind >= 1 && flag_kind <= 5 ? flag_kind : 6) : kind == 11 ? g_msg_tone : kind;
    if (tone == 9)
        tone = 12; // 1.4.12: the white screens (penalties, disqualified) black with white writing (the user: dark
                   // writing on white read as white on the wheel)
    // the green flag flashes (the blink of the strip along the top edge)
    static double green_blink = 0.0;
    green_blink = kind == 8 ? green_blink + dt : 0.0;
    const bool mode_full = full; // 2.0.1: before the flash
    if (kind == 8 && std::fmod(green_blink, 0.6) >= 0.4)
        full = false;
    // 2.2.4: the grid screens (the teams' own designs) show no full screen flags (the user): a red flag, a blue flag
    // and (with no mode switch of the team's own) the green after a SC / VSC are steady alerts in the pop-up panel;
    // a SC / VSC goes straight to the screen's SC pages; yellow and clear sectors have their alerts already. The
    // Ferrari's MODE switch (mode_full, above) still shows. The formation lap, limiter, penalties, warnings and the
    // chequered flag keep their screens.
    if (scr_grid() && (kind == 1 || kind == 2 || kind == 3 || kind == 5 || kind == 6 || kind == 8)) {
        full = false;
        if (kind == 1) {
            if (!scr_is("mercedes")) // 2.3.30: its whole screen is red, with RED FLAG at the top
                row_if(bool(pop_red), "RED FLAG", 'r', 0.3);
        }
        else if (kind == 6)
            row_if(bool(pop_blue), "BLUE FLAG", 'f', 0.3);
        else if (kind == 8 && !scr_id("ferrari"))
            row_if(bool(pop_green), "GREEN FLAG", 'g', 0.3);
    }
    // 2.2.9: the formation lap, retirement, final lap and chequered flag over the whole screen (the user) on a screen
    // with its own flag area; its flag area's copies stay off for them
    const bool whole = full && g_has_whole &&
                       (kind == 4 || kind == 10 || (kind == 11 && (g_msg_title == "FINAL LAP" || g_msg_title == "RETIRED")));
    const bool fa_full = full && !whole;
    put_flag("full_red", fa_full && tone == 1);
    put_flag("full_amber", fa_full && (tone == 2 || tone == 3 || tone == 4));
    // 2.0.1: a screen's own mode switch pop-up over the flag screen: MODE | SC / VSC (yellow), RED (red), GREEN
    // (green, the restart after a SC / VSC); steady (not the green screen's flash)
    if (scr_id("ferrari")) { // 2.1.1: the Ferrari screen's own pop-up
        const bool mode_on = mode_full && (kind == 1 || kind == 2 || kind == 3 || (kind == 8 && g_green_fcy));
        const char mc = kind == 1 ? 'r' : kind == 8 ? 'g' : 'y';
        put_flag("full_mode", mode_on);
        put_flag("full_mode_y", mode_on && mc == 'y');
        put_flag("full_mode_r", mode_on && mc == 'r');
        put_flag("full_mode_g", mode_on && mc == 'g');
        put_flag("full_mode_light", mode_on && mc == 'r');           // white on red
        put_flag("full_mode_dark_b", mode_on && mc != 'r' && kind != 8); // black on yellow: SC / VSC
        put_flag("full_mode_dark_s", mode_on && kind == 8);           // GREEN: five letters, smaller
        put_flag("full_mode_dark", mode_on && mc != 'r');             // 2.0.5: black text, one size
        if (mode_on)
            put("full_mode_val", kind == 1 ? "RED" : kind == 8 ? "GREEN" : kind == 3 ? "VSC" : "SC");
    }
    put_flag("full_yellow", fa_full && tone == 5);
    put_flag("full_blue", fa_full && tone == 6);
    put_flag("full_green", fa_full && tone == 8);
    put_flag("full_white", fa_full && tone == 9);
    put_flag("lim_light", full && kind == 7 && (tone == 1 || tone == 6));
    put_flag("lim_dark", full && kind == 7 && tone >= 2 && tone <= 5);
    put_flag("full_chq", fa_full && tone == 10);
    put_flag("full_black", fa_full && tone == 12);
    put_flag("full_dark", fa_full && ((tone >= 2 && tone <= 5) || tone == 9)); // black text on amber, yellow, white
    { // 1.6.7: NO OVERTAKING on a dark-writing screen is a black picture, the live subtitle off for it
        const bool dark = fa_full && ((tone >= 2 && tone <= 5) || tone == 9);
        const bool noot = dark && kind >= 1 && kind <= 8 && std::strcmp(subs[kind], "NO OVERTAKING") == 0;
        put_flag("full_noot", noot);
        put_flag("full_sub_dark", dark && !noot);
    }
    put_flag("full_light", fa_full && (tone == 1 || tone == 6 || tone == 8 || tone == 12)); // white on red, blue, green, black
    put_flag("full_chq_text", fa_full && tone == 10); // the chequered flag's own (lower) title and line
    if (g_has_whole) {
        put_flag("fullw_red", whole && tone == 1);
        put_flag("fullw_amber", whole && (tone == 2 || tone == 3 || tone == 4));
        put_flag("fullw_chq", whole && tone == 10);
        put_flag("fullw_black", whole && tone == 12);
        put_flag("fullw_dark", whole && ((tone >= 2 && tone <= 5) || tone == 9));
        put_flag("fullw_light", whole && (tone == 1 || tone == 6 || tone == 8 || tone == 12));
        put_flag("fullw_chq_text", whole && tone == 10);
    }
    // after the flag screen, the background takes a tone for as long as a full course caution is out: dark amber
    // under a safety car / VSC, dark red under a red flag
    if (scr_classic()) put_flag("tint_sc", !full && (kind == 2 || kind == 3));  // 2.1.0: the classic screen's
    // 1.2.0: on the race page the safety car layout takes the bar's place (PIT NOW, what is out, the SC delta; the
    // bottom row stays the race layout's); the car and pit pages keep the bar
    bool fcy = !full && (flag_kind == 2 || flag_kind == 3);
    g_fcy = fcy;
    g_sc_scr = fcy && g_page == 0 && !g_quali;
    if (scr_classic()) put_flag("sc_scr", g_sc_scr);  // 2.1.0: the classic screen's
    // the yellow safety car screen (1.2.0, the user's mock-up): SC / VSC DELTA (the game's safetyCarDelta: + is
    // above the delta), the gear and speed, the estimated pit exit position; SAFETY CAR IN THIS LAP / VSC ENDING
    // across the bottom row as the game says it is ending (SLOW DOWN stays the full screen warning)
    if (scr_classic()) put_flag("sc_lbl_v", g_sc_scr && flag_kind == 3);  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("sc_lbl_s", g_sc_scr && flag_kind == 2);  // 2.1.0: the classic screen's
    {
        static bool ending_said = false;
        if (g_sc_scr && sc_ending && !ending_said)
            row_if(bool(pop_sc), flag_kind == 2 ? "SAFETY CAR IN THIS LAP" : "VSC ENDING", 'a', 5.0);
        ending_said = fcy && sc_ending;
    }
    { // 2.2.0: the SC delta on every page under a SC / VSC (the McLaren's panel), three decimals
        auto &G = udp_tap::g;
        char d3[16] = "-";
        if (fcy && udp_tap::fresh(G.lap_tick) && G.sc_ok && !G.from_launcher)
            std::snprintf(d3, sizeof d3, "%+.3f", double(G.sc_delta));
        put("fp_scd", d3);
    }
    if (g_sc_scr) {
        auto &G = udp_tap::g;
        char d[16] = "-";
        if (udp_tap::fresh(G.lap_tick) && G.sc_ok && !G.from_launcher)
            std::snprintf(d, sizeof d, "%+.2f", double(G.sc_delta));
        put("scd", d);
        put("sc_lap", "LAP " + g_lap_text);
        char pn[8] = "-";
        if (udp_tap::fresh(G.session_tick) && G.pit_rejoin > 0)
            std::snprintf(pn, sizeof pn, "P%02d", int(G.pit_rejoin)); // as the pit page's REJOIN POSITION
        put("pitnow", pn);
        static bool logged = false;
        if (!logged) {
            swofty::log("[driver-display] safety car layout up (%s), pit now P%d", flag_kind == 2 ? "SC" : "VSC", int(G.pit_rejoin));
            logged = true;
        }
    }
    bool bar = fcy && !g_sc_scr;
    // 2.0.1: the fastest lap and race messages show under a SC too (over the bar, which comes back after them)
    bool flb = !full && g_fl_left > 0.0;
    put_flag("fl_bar", flb);
    if (flb)
        put("fl_text", g_fl_text);
        // 2.2.3: in two lines for a screen's own alert panel: FASTEST LAP over the driver and the time
        put("fl_l1", "FASTEST LAP");
        put("fl_l2", g_fl_text.size() > 12 ? g_fl_text.substr(12) : std::string(" "));
    bool rowb = !full && !flb && g_row_left > 0.0;
    put_flag("sc_bar", bar && !flb && !rowb);
    put_flag("row_blue", rowb && g_row_colour == 'f');
    put_flag("row_amber", rowb && g_row_colour == 'a');
    put_flag("row_red", rowb && g_row_colour == 'r');
    put_flag("row_white", rowb && g_row_colour == 'w');
    put_flag("row_green", rowb && g_row_colour == 'g');
    const bool row_lt = g_row_colour == 'f' || g_row_colour == 'r'; // white text on blue and red, black on the rest
    put_flag("row_light", rowb && row_lt);
    put_flag("row_dark", rowb && !row_lt);
    if (rowb) {
        put("row_text", g_row_text);
        // 2.0.1: in two lines for a screen's two-line alert (RETIRED / NOR): split at a double space, else at the
        // space nearest the middle
        std::string a = g_row_text, b;
        size_t cut = a.find("  ");
        if (cut == std::string::npos) {
            size_t best = std::string::npos;
            for (size_t i = 0; i < a.size(); i++)
                if (a[i] == ' ' && (best == std::string::npos ||
                                    std::abs(int(i) * 2 - int(a.size())) < std::abs(int(best) * 2 - int(a.size()))))
                    best = i;
            cut = best;
        }
        if (cut != std::string::npos) {
            b = a.substr(cut);
            a = a.substr(0, cut);
            while (!b.empty() && b[0] == ' ')
                b.erase(0, 1);
        }
        put("row_l1", a);
        put("row_l2", b.empty() ? std::string(" ") : b);
        g_row_big = std::max(a.size(), b.size()) <= 7; // the big size fits seven letters a line
    }
    // 2.0.1: a two-line alert's size (big: RETIRED / NOR; small for longer lines)
    for (const char *tone : {"light", "dark"}) {
        const bool tv = rowb && (tone[0] == 'l' ? row_lt : !row_lt);
        put_flag((std::string("row_") + tone + "_b").c_str(), tv && g_row_big);
        put_flag((std::string("row_") + tone + "_s").c_str(), tv && !g_row_big);
    }
    if (bar)
        put("sc_bar_text", g_sc_slow ? "SLOW DOWN" : flag_kind == 2 ? (sc_ending ? "SC IN THIS LAP" : "SAFETY CAR")
                                                               : (sc_ending ? "VSC ENDING" : "VSC"));
    if (scr_classic()) put_flag("tint_red", !full && kind == 1);  // 2.1.0: the classic screen's
    bool on = g_pop_left > 0.0;
    if (on) {
        put("pop_title", g_pop_title);
        put("pop_value", g_pop_value);
    }
    // 2.3.25: the Mercedes shows a brake bias change as its number alone (screen.json popup_bbal), not title and value
    const bool own_bb = on && g_pop_title == "BRAKE BIAS" && scr_is("mercedes");
    if (own_bb) put("pop_bbal_v", g_pop_value);
    put_flag("pop_bbal", own_bb);
    const bool gen = on && !own_bb;
    put_flag("pop_blue", gen && g_pop_colour == 'b');
    put_flag("pop_amber", gen && g_pop_colour == 'a');
    put_flag("pop_red", gen && g_pop_colour == 'r');
    put_flag("pop_dark", gen && g_pop_colour == 'a');  // black text on amber
    put_flag("pop_light", gen && g_pop_colour != 'a'); // white on blue and red
    // 2.0.1: a full-screen pop-up's sizes: the title big up to eight letters, the value up to six
    for (const char *tone : {"light", "dark"}) {
        const bool tv = gen && (tone[0] == 'l' ? g_pop_colour != 'a' : g_pop_colour == 'a');
        const bool tb = g_pop_title.size() <= 8, vb = g_pop_value.size() <= 6;
        put_flag((std::string("pop_") + tone + "_tb").c_str(), tv && tb);
        put_flag((std::string("pop_") + tone + "_ts").c_str(), tv && !tb);
        put_flag((std::string("pop_") + tone + "_vb").c_str(), tv && vb);
        put_flag((std::string("pop_") + tone + "_vs").c_str(), tv && !vb);
    }
    g_pop_on = on;

    // the flag strip across the top of the screen, blinking: yellow for a yellow (also under SC / VSC), blue for
    // a blue flag, red for a red flag
    static double blink = 0.0;
    blink += dt;
    bool lit = std::fmod(blink, 0.6) < 0.4;
    g_track_flag = r.red_flag ? 'r' : (yellow || r.sc == 1 || r.sc == 2) ? 'y' : (r.sc == 0 && blue_flag) ? 'b' : 'g';
    put_flag("strip_red", r.red_flag && lit);
    put_flag("strip_yellow", !r.red_flag && (yellow || r.sc == 1 || r.sc == 2) && lit);
    put_flag("strip_blue", !r.red_flag && !yellow && r.sc == 0 && blue_flag && lit);

    static int last_flag = -1;
    int flag = r.red_flag ? 9 : r.sc ? r.sc : yellow ? 5 : blue_flag ? 6 : 0;
    if (flag != last_flag) {
        swofty::log("[driver-display] track status: %s%s", r.red_flag ? "red flag" : r.sc == 1 ? "safety car" : r.sc == 2 ? "VSC"
                    : r.sc == 3 ? "formation" : yellow ? "yellow" : blue_flag ? "blue flag" : "green",
                    yellow && fia != 3 ? " (sector, live state)" : "");
        last_flag = flag;
    }
}

// ------------------------------------------------------------------ pages
// The dash has pages: 0 race, 1 car (damage, brakes, power unit), 2 pit (the MFD's pit information). The page button is a "UDP Action" from the
// game's own Controls menu, which any device can be bound to (wheel, controller, keyboard); the game reports
// its presses in its button events, which the tap counts.
constexpr int kPages = 3;

void page_input()
{
    int presses = 0;
    static uint32_t seen[12] = {};
    int a = int(page_action);
    for (int i = 0; i < 12; i++) {
        uint32_t n = udp_tap::g.action_presses[i];
        if (i == a - 1)
            presses += int(n - seen[i]);
        seen[i] = n;
    }
    if (presses > 0) {
        g_page = (g_page + presses) % kPages;
        swofty::log("[driver-display] page %d", g_page + 1);
    }
}

// a value shown only on one page
inline bool on_page(int p, bool v) { return v && g_page == p; }
// page 0's layout (1.0.16): the race's, or practice / qualifying / time trial's (sector times, time left)
inline bool on_race0(bool v) { return v && g_page == 0 && !g_quali; }
inline bool on_quali0(bool v) { return v && g_page == 0 && g_quali; }

// the session's name for the time left label, "" for a race (the session packet's sessionType, F1 25 spec)
const char *session_name(int type)
{
    switch (type) {
    case 1: return "P1";
    case 2: return "P2";
    case 3: return "P3";
    case 4: return "PRACTICE";
    case 5: return "Q1";
    case 6: return "Q2";
    case 7: return "Q3";
    case 8: return "QUALI";
    case 9: case 14: return "ONE-SHOT";
    case 10: return "SQ1";
    case 11: return "SQ2";
    case 12: return "SQ3";
    case 13: return "SPRINT QUALI";
    case 18: return "TIME TRIAL";
    default: return "";
    }
}

// the car page's colours: each part green under 20 % damage, amber under 50 %, red from 50 %, grey until known;
// the tyres by their wear (green, amber from the first limit, red from the second)
void car_page(const Reading &r)
{
    char k[24];
    // the launcher has no part damage: only the game's damage packet (2.3.17: its own tick; from 2.3.12 the live fill
    // cleared from_launcher, and the car page flickered between the parts' last packet colours and grey, showing old
    // damage after a flashback, for players without the game's UDP)
    bool dmg = udp_tap::fresh(udp_tap::g.udp_damage_tick);
    auto colour = [&](const char *key, bool known, int band) { // band 0 green, 1 amber, 2 red
        static const char tags[] = {'g', 'a', 'r'};
        for (int i = 0; i < 3; i++) {
            std::snprintf(k, sizeof k, "c%c_%s", tags[i], key);
            put_flag(k, on_page(1, known && band == i));
        }
        // (unknown: no copy shows, the grey base car shows through; 1.0.15)
    };
    auto band = [](int v) { return v >= 50 ? 2 : v >= 20 ? 1 : 0; };
    struct Part {
        const char *key;
        int v;
    } parts[] = {{"fwl", udp_tap::g.dmg_fwl},     {"fwr", udp_tap::g.dmg_fwr},       {"rw", udp_tap::g.dmg_rw},
                 {"floor", udp_tap::g.dmg_floor}, {"diff", udp_tap::g.dmg_diffuser}, {"side", udp_tap::g.dmg_sidepod},
                 {"gbox", udp_tap::g.dmg_gearbox}};
    for (auto &p : parts) {
        // 2.0.7: the gearbox value is its wear (it builds over a career season: amber at 20 % showed it broken with
        // nothing wrong): amber from 50 %, red from 80 %
        const bool gb = std::strcmp(p.key, "gbox") == 0;
        colour(p.key, dmg, gb ? (p.v >= 80 ? 2 : p.v >= 50 ? 1 : 0) : band(p.v));
        static int gb_logged = -100;
        if (gb && dmg && std::abs(p.v - gb_logged) >= 5) {
            swofty::log("[driver-display] gearbox wear %d%%", p.v);
            gb_logged = p.v;
        }
    }
    // the engine by its temperature (1.0.13; it was the damage packet's engineDamage, whose place in the 2026 pack's
    // packet isn't known: it showed amber with nothing wrong). Green under 130 C, amber from 130, red from 150
    // (1.0.14, the user's limits)
    {
        bool tel = udp_tap::fresh(udp_tap::g.udp_tel_tick); // 2.3.17: the game's packets only, as the damage
        int et = udp_tap::g.engine_temp;
        bool known = tel && et > 0;
        int eb = et >= 150 ? 2 : et >= 130 ? 1 : 0;
        colour("eng", known, eb);
        static int logged_band = -1, hottest = 0;
        if (known && eb != logged_band) {
            swofty::log("[driver-display] engine %d C: %s", et, eb == 2 ? "red" : eb == 1 ? "amber" : "green");
            logged_band = eb;
        }
        if (known && et > hottest + 4) { // the session's hottest so far, in 5 C steps (for setting the limits)
            hottest = et;
            swofty::log("[driver-display] engine hottest so far: %d C", et);
        }
    }
    // brake temperatures beside the car (the game's packets)
    {
        static const char *bt[] = {"bt_fl", "bt_fr", "bt_rl", "bt_rr"};
        bool tel = udp_tap::fresh(udp_tap::g.tel_tick);
        for (int i = 0; i < 4; i++) {
            int c = tel ? int(udp_tap::g.brake_temp[i]) : -1;
            put(bt[i], c > 0 ? std::to_string(c) + "\xC2\xB0" : std::string("-"));
        }
    }
    static const char *bn[] = {"bfl", "bfr", "brl", "brr"};
    for (int i = 0; i < 4; i++)
        colour(bn[i], dmg, band(udp_tap::g.dmg_brake[i]));
    static const char *cn[] = {"tfl", "tfr", "trl", "trr"};
    // 1.2.0: a punctured tyre (the game's puncture state) goes amber as it starts to deflate and red from halfway to
    // the burst (deflation 1 at the puncture, 2 at the burst) or once burst, whatever its wear
    namespace td = swofty::tyre_damage;
    static const td::Wheel wh[] = {td::Wheel::front_left, td::Wheel::front_right, td::Wheel::rear_left, td::Wheel::rear_right};
    auto me = swofty::live::player();
    for (int i = 0; i < 4; i++) {
        float w = r.wear[i];
        int wb = w >= float(int(wear_red)) ? 2 : w >= float(int(wear_amber)) ? 1 : 0;
        bool known = w >= 0.f;
        if (me)
            if (auto st = td::state(*me, wh[i]); st && *st != td::State::none) {
                float dfl = td::deflation(*me, wh[i]).value_or(1.f);
                int pb = *st == td::State::burst || dfl >= 1.5f ? 2 : 1;
                wb = pb > wb ? pb : wb;
                known = true;
            }
        colour(cn[i], known, wb);
    }
}

// The pit page, to the user's mock-up: the pit window's laps (green while the lap is in it) and the position the
// car would rejoin in (the game's session packet, as the MFD's pit panel has them), the tyre on the car and its
// age, the front wing damage (left / right), the tyre wear per corner and the last pit stop's stationary time.
// The MFD's pit plan (next tyres, downforce level, wing repair) is the MFD's own data: no packet, live state or
// shared entry carries it.
void pit_page(const Reading &r)
{
    auto &G = udp_tap::g;
    char t[48];
    bool sess = udp_tap::fresh(G.session_tick);
    {
        static int logged_ideal = -2, logged_latest = -2, logged_rejoin = -2, logged_size = -2;
        int i = G.pit_ideal, l = G.pit_latest, j = G.pit_rejoin, n = G.session_size;
        if (sess && (i != logged_ideal || l != logged_latest || j != logged_rejoin || n != logged_size)) {
            swofty::log("[driver-display] session packet %d bytes: pit window %d-%d, rejoin P%d, type %d, weather %d, "
                        "+%d min %d rain %d%%", n, i, l, j, int(G.session_type), int(G.weather),
                        int(G.forecast_min), int(G.weather10), int(G.rain10));
            logged_ideal = i;
            logged_latest = l;
            logged_rejoin = j;
            logged_size = n;
        }
    }
    // the pit window
    int lap = r.lap >= 0 ? r.lap + 1 : 0;
    int ideal = sess ? int(G.pit_ideal) : 0, latest = sess ? int(G.pit_latest) : 0;
    bool open = ideal > 0 && latest >= ideal && lap >= ideal && lap <= latest;
    if (ideal > 0 && latest >= ideal) std::snprintf(t, sizeof t, "%d-%d", ideal, latest);
    else std::snprintf(t, sizeof t, "-");
    put("pw", t);
    if (scr_classic()) put_flag("pw_n", on_page(2, !open));  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("pw_g", on_page(2, open));  // 2.1.0: the classic screen's
    put("fp_pwl", t[0] == '-' ? std::string("-") : "L" + std::string(t)); // 2.0.1: L22-25 (the Ferrari's pit window)
    // the rejoin position if the car pitted now
    if (sess && G.pit_rejoin > 0) std::snprintf(t, sizeof t, "P%02d", int(G.pit_rejoin));
    else std::snprintf(t, sizeof t, "-");
    put("rejoin", t);
    // 1.2.2: the cars you'd come out between (the order without you: the rejoin place's car ahead and behind)
    {
        std::string between = "-";
        auto me = swofty::live::player();
        int j = sess ? int(G.pit_rejoin) : 0;
        if (me && j > 0) {
            std::vector<uint32_t> others;
            for (uint32_t id : swofty::live::order().ids)
                if (id != me->vehicle)
                    others.push_back(id);
            std::string a = j >= 2 && size_t(j - 2) < others.size() ? car_code(int(others[size_t(j - 2)])) : "-";
            std::string b = size_t(j - 1) < others.size() ? car_code(int(others[size_t(j - 1)])) : "-";
            between = a + " / " + b;
        }
        put("rejoin_cars", between);
    }
    // the tyre on the car, in its compound's colour, and its age
    char ty = 'h'; // unknown or another compound: the hard's copy (white; 1.0.17 dropped the grey one)
    std::string name = "-";
    switch (r.tyre_vis) {
    case 16: name = "SOFT"; ty = 's'; break;
    case 17: name = "MEDIUM"; ty = 'm'; break;
    case 18: name = "HARD"; ty = 'h'; break;
    case 7: name = "INTER"; ty = 'i'; break;
    case 8: name = "WET"; ty = 'w'; break;
    default: if (r.tyre_vis > 0) name = "TYRE " + std::to_string(r.tyre_vis); break;
    }
    // 1.4.11: Pirelli Rainbow Tyres (Ashton's addon) puts the cars on its own visual records 0..6 (Hypersoft ..
    // Superhard: its log's "visual record 0 is hypersoft"), so those codes name the rainbow tyre with no setting.
    // Record 0 reads as "no tyre", so Hypersoft also comes from the UDP actual compound (22 = C6). Short names (the team
    // pages size the tyre for ~6 letters); colours from the copies there are (no colour slots to spare).
    {
        int rv = r.tyre_vis;
        if (rv < 0 && udp_tap::fresh(G.status_tick) && !G.from_launcher && G.tyre_visual == 0 && G.tyre_actual == 22)
            rv = 0;
        switch (rv) {
        case 0: name = "HYPER"; ty = 's'; break;  // pink
        case 1: name = "ULTRA"; ty = 's'; break;  // purple
        case 2: name = "SUPER"; ty = 's'; break;  // red
        case 3: name = "SOFT"; ty = 'm'; break;   // yellow
        case 4: name = "MEDIUM"; ty = 'h'; break; // white
        case 5: name = "HARD"; ty = 'w'; break;   // ice blue
        case 6: name = "S-HARD"; ty = 'm'; break; // orange
        default: break;
        }
    }
    put("tyre", name);
    { // 2.2.3: the game's suggested gear (the training assist: the car telemetry packet's last byte, 1-8, 0 off),
      // shown small beside the gear (2.2.5), logged as it turns on / off
        static int logged = -2;
        int sg = udp_tap::fresh(udp_tap::g.tel_tick) ? int(udp_tap::g.suggested_gear) : -1;
        if (sg < 0) // 2.3.12: the launcher's read of it without UDP
            if (auto ls = swofty::live::session(); ls && swofty::live::has(*ls, SWOFTY_LIVE_SHAVE_SUGGESTED_GEAR))
                sg = ls->suggested_gear;
        put("sgear", sg > 0 ? std::to_string(sg) : std::string(" "));
        if (sg != logged && (sg <= 0 || logged <= 0)) { // its turning on / off, not every change
            swofty::log("[driver-display] suggested gear: %s", sg > 0 ? "given (the assist is on)" : sg == 0 ? "none (the assist is off)" : "no telemetry");
            logged = sg;
        }
    }
    static const char tys[] = {'s', 'm', 'h', 'i', 'w'};
    for (char c : tys) {
        char k[8];
        std::snprintf(k, sizeof k, "ty_%c", c);
        put_flag(k, on_page(2, ty == c));
    }
    put("tyre_age", r.tyre_age >= 0 ? std::to_string(r.tyre_age) + (r.tyre_age == 1 ? " LAP" : " LAPS") : std::string("-"));
    // front wing damage: the game's damage packet (the launcher's telemetry has no part damage)
    bool dmg = udp_tap::fresh(G.udp_damage_tick); // 2.3.17: the damage packet's own tick, as the car page
    int fl = G.dmg_fwl, fr = G.dmg_fwr, worst = fl > fr ? fl : fr;
    char wing = !dmg ? 'g' : worst >= 50 ? 'r' : worst >= 20 ? 'a' : 'g'; // unknown: "-" in green (1.0.17)
    if (!dmg) std::snprintf(t, sizeof t, "-");
    else if (worst == 0) std::snprintf(t, sizeof t, "NONE");
    else std::snprintf(t, sizeof t, "%d%% / %d%%", fl, fr);
    put("wing", t);
    static const char bands[] = {'g', 'a', 'r'};
    for (char c : bands) {
        char k[10];
        std::snprintf(k, sizeof k, "wing_%c", c);
        put_flag(k, on_page(2, wing == c));
    }
    // 1.2.22: the Ferrari pit page's REPAIR WING: yes once the front wing's damage is in the red band
    put("fp_wing", wing == 'r' ? "YES" : (wing == 'g' || wing == 'a') ? "NO" : "-");
    // tyre wear per corner, by the wear limits in the settings
    static const char *corners[] = {"fl", "fr", "rl", "rr"};
    for (int i = 0; i < 4; i++) {
        float w = r.wear[i];
        char k[12];
        std::snprintf(k, sizeof k, "w_%s", corners[i]);
        if (w >= 0.f) std::snprintf(t, sizeof t, "%d%%", int(std::lround(w)));
        else std::snprintf(t, sizeof t, "--");
        put(k, t);
        char band = w < 0.f ? 'g' : w >= float(int(wear_red)) ? 'r' : w >= float(int(wear_amber)) ? 'a' : 'g'; // unknown: "--" in green
        for (char c : bands) {
            std::snprintf(k, sizeof k, "w%c_%s", c, corners[i]);
            put_flag(k, on_page(2, band == c));
        }
    }
    // the last pit stop's time stationary (held: the game clears it on the way out)
    static int stop = 0;
    if (udp_tap::fresh(G.lap_tick) && G.stop_ms > 0)
        stop = G.stop_ms;
    if (stop > 0) std::snprintf(t, sizeof t, "%.2f", stop / 1000.0);
    else std::snprintf(t, sizeof t, "-");
    put("pst", t);
    if (scr_classic()) put_flag("pst_on", on_page(2, stop > 0));  // 2.1.0: the classic screen's
}

// ------------------------------------------------------------------ DRS / straight mode, overtake
// The race page's panel: DRS (2025 rules) or straight mode (2026) | the ERS mode, blue while overtake is
// available or active (as the game turns its ERS bar blue) | brake bias.
void aero(double dt)
{
    bool panel = g_page == 0 && !g_pop_on;
    bool t2 = udp_tap::fresh(udp_tap::g.t2_tick);
    bool y2026 = udp_tap::g.format >= 2026 || (t2 && udp_tap::g.regs2026 == 1);

    // the mode badge under ERS SOC (both pages, under the pop-up): 2026 straight mode: grey with the metres to the
    // next zone, green when available, yellow when active; 2025 DRS: grey with the metres to the activation point,
    // green when allowed, yellow when open. Overtake (2026) turns the ERS SOC number blue instead (g_overtake).
    bool mid = !g_pop_on;
    bool ot = t2 && (udp_tap::g.ot_available == 1 || udp_tap::g.ot_active == 1);
    g_overtake = ot;
    bool status = udp_tap::fresh(udp_tap::g.status_tick) && !udp_tap::g.from_launcher;
    bool tel = udp_tap::fresh(udp_tap::g.tel_tick);
    char colour = 0;
    std::string badge;
    { // 2.0.15: the straight mode states as the telemetry gives them (the box never turned purple in 2.0.14)
        static int la = -9, lv = -9, lt = -9, ly = -9;
        int a = udp_tap::g.st_active, v = udp_tap::g.st_available;
        if (a != la || v != lv || int(t2) != lt || int(y2026) != ly) {
            swofty::log("[driver-display] straight mode: 2026 packet %s, 2026 rules %d, active %d available %d distance %d",
                        t2 ? "arriving" : "not arriving", int(y2026), a, v, int(udp_tap::g.st_distance));
            la = a;
            lv = v;
            lt = int(t2);
            ly = int(y2026);
        }
    }
    if (y2026 && t2) {
        int dist = udp_tap::g.st_distance;
        if (udp_tap::g.st_active == 1) {
            colour = 'p';
            badge = "STRAIGHT"; // 2.1.3: one word on every screen (the colour says active / ready)
        } else if (udp_tap::g.st_available == 1) {
            colour = 'g';
            badge = "STRAIGHT";
        } else if (dist >= 0 && dist <= 300) {
            colour = 'n';
            badge = "STRAIGHT"; // (2.1.2 and before: the metres to the zone, too long for the classic box)
        }
    } else if (!y2026) {
        bool open = tel && udp_tap::g.drs_open == 1, allowed = status && udp_tap::g.drs_allowed == 1;
        int dist = udp_tap::g.drs_distance;
        if (open) {
            colour = 'p';
            badge = "DRS OPEN";
        } else if (allowed) {
            colour = 'g';
            badge = "DRS READY";
        } else if (status && dist > 0 && dist <= 300) {
            colour = 'n';
            badge = "DRS " + std::to_string(dist) + "m";
        }
    }
    put("badge_text", badge);
    // an empty grey outline before the zone, green fill when ready, purple (the game's colour) when active
    mid = mid && !g_sc_scr; // 1.2.0: the safety car screen has the lap there
    if (scr_classic()) put_flag("badge_p", mid && colour == 'p'); // 2.1.0: g_fp is set for every car now  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("badge_g", mid && colour == 'g'); // 2.1.0: g_fp is set for every car now  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("badge_n", mid && colour == 'n');  // 2.1.0: the classic screen's
    // 1.2.22: the Ferrari pages' mode bar: the badge's text on its colour (purple active, green ready, grey near)
    bool tm = g_fp && !badge.empty() && badge != "-";
    // 1.2.35: the team pages' badge says STRAIGHT MODE whatever the game's text (STRAIGHT ACTIVE, STRAIGHT 120M
    // overflowed the boxes), purple while it's active, grey otherwise (the user's choice)
    put("tm_badge", badge.rfind("STRAIGHT", 0) == 0 ? std::string("STRAIGHT") : badge); // 1.2.41: one word (the user)
    if (scr_classic()) put_flag("badge_light", mid && (colour == 'n' || colour == 'p'));  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("badge_dark", mid && colour == 'g');  // 2.1.0: the classic screen's
    (void)tm; // 2.0.0: the screen's mode box is tp<page>_md_<p|n> (g_tp_mode)
    g_tp_mode = colour == 'p'; // 1.6.0: the team pages' straight mode box
    (void)panel;

    (void)dt;
}

// ------------------------------------------------------------------ frame
double since = 0.0;
char last_src = 1;
double g_session_s = 0.0; // time in the session (paused time excluded), from the first data on

void tap_frame(double dt, void *); // below

void on_frame(double dt, void *)
{
    tap_frame(dt, nullptr); // 1.4.4: one frame callback (the tap's retries were a second)
    dd_cfg::poll(dt); // 2.0.6: the page's config.json, every 2 s
    if (g_session_over.load()) { // 2.3.16: between session.end and the next session.start, nothing is written
        since = 0.0;
        return;
    }
    since += dt;
    if (since < 0.05) // 20 Hz
        return;
    g_step = since;
    g_refresh_left = kRefreshPerTick; // 1.2.33
    g_sets_left = kSetsPerTick;       // 1.2.36
    since = 0.0;
    {
        // the car's team, by its badge (logged, for the Ferrari Mode calls)
        char team = 0;
        if (auto me = swofty::live::player())
            if (auto key = swofty::live::team_badge(me->vehicle)) {
                static std::string seen_key;
                if (*key != seen_key) { // 1.3.1: the player's team badge, for adding teams
                    seen_key = *key;
                    swofty::log("[driver-display] player's team badge: %s", key->c_str());
                }
                // 1.3.2: the 2025 cars too. The game's badge keys (overrides.osd.timing_tower.team_badges_hud): the
                // 2025 teams plain (ferrari, red_bull, aston_martin), the 2026 ones with _26; matched without it
                std::string k = *key;
                g_car26 = k.size() > 3 && k.compare(k.size() - 3, 3, "_26") == 0; // 2.0.14: the compound file's year
                if (g_car26)
                    k.resize(k.size() - 3);
                team = k == "ferrari"    ? 'f'
                       : k == "mclaren"  ? 'm'
                       : k == "mercedes" ? 'e'
                       : (k == "red_bull" || k == "redbull") ? 'b'
                       : (k == "aston_martin" || k == "astonmartin" || k == "force_india" || k == "forceindia") ? 'a'
                       : k == "williams" ? 'w' // 1.3.4
                       // 1.3.7: the Audi (alfa_romeo_26) and the 2025 Sauber (alfa_romeo)
                       : (k == "alfa_romeo" || k == "alfaromeo" || k == "sauber" || k == "audi") ? 'u'
                       : k == "haas" ? 'h' // 1.3.9
                       : (k == "alpine" || k == "renault") ? 'l' // 1.3.10
                       : (k == "gm_cadillac" || k == "cadillac") ? 'c' // 1.4.2
                       : (k == "alphatauri" || k == "racing_bulls" || k == "tororosso") ? 'v' // 1.4.3
                       : 0;
            }
        // 1.5.6: the Ferrari Mode calls stay for a real Ferrari (Immersive Pitstops swaps its calls only there);
        // 2.0.0: the chosen screen shows on every car (g_team only says a screen is on)
        g_fer = team == 'f';
        g_team = 's';
    }
    Reading r = from_live();
    if (!r.src)
        r = from_telemetry();
    // The boot screen: the team badge on black for 3 s, as the dash switching on. Armed by each new session (the
    // live state's session generation, or the data starting), shown when the car first moves: out of the garage in
    // practice and qualifying, the start of the formation lap in a race. 0.4.15 showed it as the data started,
    // which is while the garage menu is up (the wheel off screen), and never in the race (the data source changed
    // between live and telemetry, never through none). A race's standing start without a formation lap gets none:
    // the first movement there is lights out.
    static double boot_left = 0.0;
    static int boot_slice = -1; // the player's team's slice of the logo set
    static bool boot_armed = false;
    static uint32_t boot_gen = 0;
    {
        auto ses = swofty::live::session();
        uint32_t gen = ses ? ses->generation : 0;
        // (1.0.18 armed it on a new session in the game's packets too: it still didn't show on the grid, and a
        // retirement changes the packets' session, so it played over the DNF screen; reverted in 1.0.20)
        if (r.src && (!last_src || gen != boot_gen)) {
            if (!boot_armed)
                swofty::log("[driver-display] boot screen armed (session generation %u)", gen);
            boot_armed = true;
            boot_gen = gen;
        }
        // shown when the player gets the car (the game hands it from the cutscene's control to the human: cutscenes
        // skipped or watched), else when the car first moves
        // A handover or the first movement makes it due; it shows once the car's badge is known (0.4.17's handover
        // came before the badge at load and used the boot up with none). Handovers count for the player's car only
        // (the event fires for every car).
        if (auto me = swofty::live::player())
            g_player_vehicle = int64_t(me->vehicle);
        revlights::frame();
        static bool due = false, due_handed = false, waiting_logged = false;
        bool handed = g_to_human.exchange(false);
        if (boot_armed && !swofty::view::paused() && !due && (handed || r.speed_kmh >= 5)) {
            int type = udp_tap::fresh(udp_tap::g.session_tick) ? int(udp_tap::g.session_type) : -1;
            bool race = type >= 15 && type <= 17; // F1 25 session types: race, race 2, race 3
            if (race && r.sc != 3 && !handed) {
                swofty::log("[driver-display] boot screen skipped: a race start without a formation lap");
                boot_armed = false;
            } else {
                due = true;
                due_handed = handed;
                waiting_logged = false;
            }
        }
        if (boot_armed && due) {
            auto car = swofty::live::player();
            auto key = car ? swofty::live::team_badge(car->vehicle) : std::nullopt;
            if (key && !key->empty()) {
                // the badge key names the team as the logo set does, but for spelling (red_bull_26 / redbull_26)
                auto squash = [](std::string x) {
                    x.erase(std::remove(x.begin(), x.end(), '_'), x.end());
                    for (auto &c : x) c = char(std::tolower(static_cast<unsigned char>(c)));
                    return x;
                };
                // 1.3.2: the badge keys that name a team differently from the logo set (aston_martin_26 is the logo
                // set's forceindia_26), and the 2025 cars' plain keys for the teams whose logo didn't change
                std::string want = squash(*key);
                if (want.size() > 2 && want.compare(want.size() - 2, 2, "26") == 0)
                    want.resize(want.size() - 2);
                static const std::pair<const char *, const char *> kAlias[] = {
                    {"astonmartin", "forceindia"}, {"alpine", "renault"}, {"alphatauri", "tororosso"},
                    {"alfaromeo", "sauber"},       {"gmcadillac", "gmcadillac"}};
                bool y2025 = squash(*key) == want; // no _26
                for (auto &[from, to] : kAlias)
                    if (want == from)
                        want = to;
                if (y2025 && want == "sauber")
                    want.clear(); // the 2025 Kick Sauber: the 2026 set only has Audi's logo
                boot_slice = -1;
                for (int i = 0; i < int(std::size(kTeamLogoKeys)); i++) {
                    std::string k = squash(kTeamLogoKeys[i]);
                    if (k.size() > 2 && k.compare(k.size() - 2, 2, "26") == 0)
                        k.resize(k.size() - 2);
                    if (!want.empty() && k == want)
                        boot_slice = i;
                }
                boot_left = boot_slice >= 0 ? 4.0 : 0.0; // 3 s of logo, then 1 s of black (1.2.0)
                boot_armed = due = false;
                swofty::log("[driver-display] boot screen: team %s, logo slice %d (%s)", key->c_str(), boot_slice,
                            due_handed ? "the car handed to the player" : "the car moved");
            } else if (!waiting_logged) {
                swofty::log("[driver-display] boot screen: waiting for the car's team badge");
                waiting_logged = true;
            }
        }
        if (!boot_armed)
            due = false;
    }
    if (boot_left > 0.0)
        boot_left -= g_step;
    // 1.2.0: the logo shows for the first 3 s and the black stays 1 s longer: the logo's fade-out showed over the
    // page after it (a test's screenshot: the Haas logo faint over the qualifying page right after the boot screen)
    put_flag("boot", boot_left > 0.0);
    for (int i = 0; i < int(std::size(kTeamLogoKeys)); i++) {
        char k[12];
        std::snprintf(k, sizeof k, "boot_s%d", i);
        put_flag(k, boot_left > 1.0 && i == boot_slice);
    }
    if (r.src != last_src) {
        last_src = r.src;
        swofty::log("[driver-display] data source: %s", r.src == 'L' ? "live state" : r.src == 'T' ? "telemetry" : "none");
        if (!r.src) {
            g_laps = Laps{}; // the session ended
            g_session_s = 0.0;
        }
    }
    if (!r.src)
        return;
    if (r.src == 'L')
        telemetry_extras(r);
    live_fill();
    tap_extras(r);
    launcher_fill();
    {
        swofty::telemetry::SessionState s{};
        s.version = swofty::telemetry::version;
        if (swofty::telemetry::session(&s) == swofty::telemetry::Result::ok && s.session_time > 0.f)
            r.game_t = s.session_time;
    }
    {
        // which pause reasons the game sets (to learn whether its instant replay has one of its own)
        static uint32_t last_pr = 0;
        uint32_t pr = swofty::view::pause_reasons();
        if (pr != last_pr) {
            swofty::log("[driver-display] pause reasons %#x -> %#x", last_pr, pr);
            last_pr = pr;
        }
    }
    time_laps(r, g_step);
    if (!swofty::view::paused())
        g_session_s += g_step;

    char t[32];
    // the game's own last lap time: from its UDP packets (read by the tap), else the launcher's telemetry
    float game_last = r.tel_last_s;
    if (udp_tap::fresh(udp_tap::g.lap_tick) && udp_tap::g.last_lap_ms > 0)
        game_last = udp_tap::g.last_lap_ms / 1000.f;
    float last = game_last > 0.f ? game_last : g_laps.last_s;
    {
        static int lap_seen = -99;
        static double hold = 0.0;
        if (r.lap != lap_seen) {
            if (lap_seen >= 0 && r.lap == lap_seen + 1)
                hold = 3.0; // the finished lap shows for 3 s after the line
            lap_seen = r.lap;
        }
        if (hold > 0.0)
            hold -= g_step;
        // the game's lap clock; held while its packets pause once they've come (see the delta below)
        static float cur_held = 0.f;
        static bool seen = false;
        bool fresh_laps = udp_tap::fresh(udp_tap::g.lap_tick);
        seen = seen || fresh_laps;
        float cur = fresh_laps ? udp_tap::g.cur_lap_ms / 1000.f : seen ? cur_held : float(g_laps.clock);
        // on the grid before the start (and on the formation lap): the lap hasn't started, whatever the source. The
        // game's own lap clock counts there too (0.4.27 photos: 0:35 in neutral on the grid; 0.4.26 only covered
        // the HUD's own clock before the packets came)
        if (g_laps.on_grid)
            cur = 0.f;
        cur_held = cur;
        put("cur", hold > 0.0 && last > 0.f ? laptime(last) : laptime(cur));
        put("fp_last", last > 0.f ? laptime(last) : std::string("-:--.---")); // 1.2.37: the last lap alone
    }
    {
        int rpm = r.rpm < 0 ? 0 : r.rpm;
        if (rpm >= 1000) std::snprintf(t, sizeof t, "%d,%03d", rpm / 1000, rpm % 1000); // 2.1.4: no "RPM" (the classic screen, bigger)
        else std::snprintf(t, sizeof t, "%d", rpm);
        put("rpm", t);
    }
    // the gear: R, N, 1..8
    if (r.gear == -1) put("gear", "R");
    else if (r.gear == 0) put("gear", "N");
    else if (r.gear > 0) put("gear", std::to_string(r.gear));

    // the delta: on the game's own lap clock while its lap packets arrive, else the addon's own timing. Once the
    // game's lap packets have come this session, a gap in them (a replay, a flashback: the game pauses them) holds
    // the lap time and the delta where they were (0.4.0 switched to its own clock there, which kept counting).
    game_laps();
    bool udp_laps = udp_tap::fresh(udp_tap::g.lap_tick);
    if (!udp_tap::fresh(udp_tap::g.session_tick)) // no UDP (1.1.8): the live state's session type, same numbers
        if (auto ls = swofty::live::session(); ls && swofty::live::has(*ls, SWOFTY_LIVE_SHAVE_TYPE))
            udp_tap::g.session_type = int(ls->type);
    {
        int st = udp_tap::g.session_type;
        bool q = (st >= 1 && st <= 14) || st == 18;
        if (q != g_quali)
            swofty::log("[driver-display] page layout: %s (session type %d)", q ? "practice / qualifying" : "race", st);
        g_quali = q;
    }
    static bool laps_seen = false;
    laps_seen = laps_seen || udp_laps;
    bool hold_laps = laps_seen && !udp_laps;
    bool prev_ref = std::string_view(delta_ref) != "best";
    // under a safety car / VSC the box shows the game's SC delta (lap data safetyCarDelta: positive is above it,
    // green; negative too fast, red), back to the lap delta when it clears (1.0.4)
    bool sc_delta = (r.sc == 1 || r.sc == 2) && udp_laps && !udp_tap::g.from_launcher;
    g_sc_delta = sc_delta;
    put("delta_label", sc_delta ? (r.sc == 2 ? "VSC DELTA" : "SC DELTA") : prev_ref ? "PREV LAP" : "BEST LAP"); // (the font has no delta sign: 0.4.0 drew a box)
    bool have_delta = udp_laps ? (prev_ref ? g_game.have_prev : g_game.have) : g_laps.have_delta;
    double delta = udp_laps ? (prev_ref ? g_game.delta_prev : g_game.delta) : g_laps.delta;
    if (sc_delta) {
        double d = udp_tap::g.sc_delta;
        if (!g_sc_slow && d < 0.0) { g_sc_slow = true; g_sc_slow_rise = true; }
        else if (g_sc_slow && d > 0.05) g_sc_slow = false; // a little hysteresis around 0
        static double logged = 0.0;
        logged -= g_step;
        if (logged <= 0.0) {
            swofty::log("[driver-display] SC delta %+.2f", d);
            logged = 5.0;
        }
        have_delta = true;
        delta = -d; // the box's colours: negative green, positive red
    } else {
        g_sc_slow = false;
    }
    if (sc_delta) {
        std::snprintf(t, sizeof t, "%c%.2f", delta > 0 ? '-' : '+', std::fabs(delta));
        put("delta", t);
        if (scr_classic()) put_flag("delta_pos", on_race0(delta > 0));  // 2.1.0: the classic screen's
        if (scr_classic()) put_flag("delta_neg", on_race0(delta <= 0));  // 2.1.0: the classic screen's
    } else if (hold_laps) {
        have_delta = g_held_have;
        delta = g_held_delta;
    } else {
        g_held_have = have_delta;
        g_held_delta = delta;
    }
    if (!sc_delta) {
        if (have_delta) {
            std::snprintf(t, sizeof t, "%c%.2f", delta < 0 ? '-' : '+', std::fabs(delta));
            put("delta", t);
        } else {
            put("delta", "--.--");
        }
        // no delta yet: "--.--" in the green copy (1.0.17: the grey copy took 2 of the display's 512 nodes)
        if (scr_classic()) put_flag("delta_pos", on_race0(have_delta && delta >= 0));  // 2.1.0: the classic screen's
        if (scr_classic()) put_flag("delta_neg", on_race0(!have_delta || delta < 0));  // 2.1.0: the classic screen's
    }
    // practice / qualifying: the delta to the best lap, the sector times, the session's time left
    {
        bool qh = udp_laps ? g_game.have : g_laps.have_delta;
        double qd = udp_laps ? g_game.delta : g_laps.delta;
        if (qh) {
            std::snprintf(t, sizeof t, "%c%.3f", qd < 0 ? '-' : '+', std::fabs(qd));
            put("qdelta", t);
        } else {
            put("qdelta", "--.--");
        if (scr_classic()) put_flag("qd_pos", on_quali0(qh && qd >= 0));  // 2.1.0: the classic screen's
        if (scr_classic()) put_flag("qd_neg", on_quali0(!qh || qd < 0)); // no best lap yet: "--.--" in green  // 2.1.0: the classic screen's
        }
        static const char tags[] = {'y', 'g', 'p'};
        char k[16];
        for (int i = 0; i < 3; i++) {
            int ms = udp_tap::g.sector_ms[i], col = udp_tap::g.sector_col[i];
            if (ms > 0) {
                if (ms >= 60000) std::snprintf(t, sizeof t, "%d:%06.3f", ms / 60000, (ms % 60000) / 1000.0);
                else std::snprintf(t, sizeof t, "%.3f", ms / 1000.0);
            } else {
                std::snprintf(t, sizeof t, "-");
                col = 0;
            }
            std::snprintf(k, sizeof k, "s%d", i + 1);
            put(k, t);
            for (int c = 0; c < 3; c++) {
                std::snprintf(k, sizeof k, "s%d_%c", i + 1, tags[c]);
                put_flag(k, on_quali0(col == c));
            }
        }
        static uint32_t seen = 0;
        if (udp_tap::g.sector_seq != seen) {
            seen = udp_tap::g.sector_seq;
            swofty::log("[driver-display] sectors: %d %d %d ms (colours %d %d %d: 0 yellow, 1 green, 2 purple)",
                        int(udp_tap::g.sector_ms[0]), int(udp_tap::g.sector_ms[1]), int(udp_tap::g.sector_ms[2]),
                        int(udp_tap::g.sector_col[0]), int(udp_tap::g.sector_col[1]), int(udp_tap::g.sector_col[2]));
        }
        const char *sn = session_name(udp_tap::g.session_type);
        put("sess_label", udp_tap::g.session_type == 18 ? std::string("TIME TRIAL") : std::string(sn) + " TIME LEFT");
        int left = udp_tap::fresh(udp_tap::g.session_tick) || livefill::g_left_ok ? int(udp_tap::g.session_left) : -1;
        if (left > 0 && udp_tap::g.session_type != 18) {
            if (left >= 3600) std::snprintf(t, sizeof t, "%d:%02d:%02d", left / 3600, left / 60 % 60, left % 60);
            else std::snprintf(t, sizeof t, "%02d:%02d", left / 60, left % 60);
        } else {
            std::snprintf(t, sizeof t, "--:--");
        }
        put("sess_left", t);
    }
    static int delta_src = -1;
    if (int(udp_laps) != delta_src) {
        delta_src = int(udp_laps);
        swofty::log("[driver-display] delta: %s", udp_laps ? "the game's lap clock (lap packets)" : "the addon's own lap timing");
    }

    // the lap you're on, as the game's HUD counts it (live gives laps completed)
    {
        int total = udp_tap::g.total_laps;
        if (total > 0) std::snprintf(t, sizeof t, "%d/%d", r.lap >= 0 ? r.lap + 1 : 0, total);
        else std::snprintf(t, sizeof t, "%d", r.lap >= 0 ? r.lap + 1 : 0);
        put("lap", t);
        g_lap_text = t;
    }

    int soc = r.soc < 0 ? 0 : r.soc > 100 ? 100 : r.soc;
    std::snprintf(t, sizeof t, "%d%%", soc);
    put("soc", t);

    if (r.pos > 0) std::snprintf(t, sizeof t, "P%02d", r.pos); else std::snprintf(t, sizeof t, "-");
    put("pos", t);
    if (r.gap_ms > 0 && r.pos > 1) std::snprintf(t, sizeof t, "+%.3f", r.gap_ms / 1000.0); else std::snprintf(t, sizeof t, "-");
    put("gap_a", t);
    {
        static double ba_left = 0.0, bb_left = 0.0, phase = 0.0;
        static bool was_a = false, was_b = false;
        bool live_race = !g_quali && r.sc == 0 && r.lap >= 1;
        bool in_a = live_race && r.gap_ms > 0 && r.pos > 1 && r.gap_ms < 1000;
        bool in_b = live_race && r.gap_b_ms > 0 && r.gap_b_ms < 1000;
        if (in_a && !was_a) ba_left = 3.0;
        if (in_b && !was_b) bb_left = 3.0;
        was_a = in_a;
        was_b = in_b;
        phase += g_step;
        bool off = std::fmod(phase, 0.5) >= 0.3;
        if (ba_left > 0.0) ba_left -= g_step;
        if (bb_left > 0.0) bb_left -= g_step;
        if (scr_classic()) put_flag("gap_b_on", on_race0(!(bb_left > 0.0 && off)));  // 2.1.0: the classic screen's
        if (scr_classic()) put_flag("gap_a_on", on_race0(!(ba_left > 0.0 && off)));  // 2.1.0: the classic screen's
    }
    if (r.gap_b_ms > 0) std::snprintf(t, sizeof t, "-%.3f", r.gap_b_ms / 1000.0); else std::snprintf(t, sizeof t, "-");
    put("gap_b", t);
    // the cars ahead and behind by their drivers' codes (HAM, LEC), else the words
    {
        std::string a, b;
        if (!live_neighbour_codes(a, b)) // an older launcher: the telemetry's participants
            neighbour_codes(a, b);
        put("code_a", a.empty() ? std::string("AHEAD") : a);
        put("code_b", b.empty() ? std::string("BEHIND") : b);
        static std::string logged_a, logged_b;
        if (a != logged_a || b != logged_b) {
            swofty::log("[driver-display] around: ahead %s, behind %s", a.empty() ? "-" : a.c_str(), b.empty() ? "-" : b.c_str());
            logged_a = a;
            logged_b = b;
        }
    }

    // ERS deploy mode by name. The 2026 game reports 1 normally and 2 while boosting (0.1.5 log, the user's
    // report); 0 and 3 keep the UDP spec's names. Another value shows as its number and is logged.
    // ERS deploy mode from the game's packets only (as Wheel Dash had it): 0 none, 1 medium, 2 hotlap, 3 overtake,
    // which the 2026 season (packet format 2026) calls BOOST. The launcher's live value numbers the modes its own
    // way (a 2026 career's log had it flip between 0 and 1 all session, 0.3.1): without packets the mode shows "-".
    r.ers_mode = udp_tap::fresh(udp_tap::g.status_tick) ? int(udp_tap::g.ers_mode) : -1;
    bool y2026 = udp_tap::g.format >= 2026;
    static const char *modes[] = {"NONE", "MEDIUM", "HOTLAP", "OVERTAKE"};
    std::string mode = r.ers_mode == 3 && y2026                 ? std::string("BOOST")
                       : r.ers_mode >= 0 && r.ers_mode < 4 ? modes[r.ers_mode]
                       : r.ers_mode >= 0                   ? "MODE " + std::to_string(r.ers_mode)
                                                           : std::string("-");
    // brake bias and fuel mix (UDP only)
    bool status = udp_tap::fresh(udp_tap::g.status_tick);
    put("bbal", status && udp_tap::g.bbal >= 0 ? std::to_string(int(udp_tap::g.bbal)) + "%" : std::string("-"));
    put("diff", udp_tap::fresh(udp_tap::g.setup_tick) && udp_tap::g.diff >= 0 ? std::to_string(int(udp_tap::g.diff)) + "%"
                                                                                : std::string("-"));
    put("mix", status && udp_tap::g.mix >= 0 ? mix_name(udp_tap::g.mix) : "-");
    { // 2.0.1: the ERS deploy mode for the Dash Editor's screens (the car status packet's ersDeployMode)
        static const char *em[] = {"NONE", "MED", "HOT", "OT"};
        const int m = status ? int(udp_tap::g.ers_mode) : -1;
        put("ers_mode", m >= 0 && m < 4 ? em[m] : "-");
    }
    if (udp_tap::fresh(udp_tap::g.wear_tick))
        for (int i = 0; i < 4; i++)
            r.wear[i] = udp_tap::g.wear[i];
    page_input();
    // 1.2.22: the Ferrari's layout (its own pages: every page)
    // 1.2.40: g_fcy, not g_sc_scr: g_sc_scr is set later in the tick from the page, so switching back to page 0
    // under a SC drew the race layout for one tick before the SC one (the user's flicker)
    // 2.0.1: the car and pit pages have their own safety car / VSC layouts too ('e', 't')
    g_fps = !g_team ? 0 : g_page == 1 ? (g_fcy ? 'e' : 'd') : g_page == 2 ? (g_fcy ? 't' : 'p') : g_quali ? 'q' : g_fcy ? 's' : 'r';
    if (g_fps && r.red_out && scr_is("mercedes")) // 2.3.30: its red pages while the red flag is out
        g_fps = g_page == 1 ? 'u' : g_page == 2 ? 'v' : g_quali ? 'y' : 'x';
    g_fp = g_fps != 0;
    if (scr_classic()) put_flag("p0q", g_page == 0 && g_quali);  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("p0r", g_page == 0 && !g_quali);  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("p0", g_page == 0);  // 2.1.0: the classic screen's
    put_flag("p1", g_page == 1);
    if (scr_classic()) put_flag("p2", g_page == 2);  // 2.1.0: the classic screen's
    penalties(r, g_step);
    chequered(r, g_step);
    race_messages(g_step);
    popups(r, mode, g_step);
    car_page(r);
    pit_page(r);
    aero(g_step);
    // the bottom middle cell (both pages): ERS SOC, under the pop-up box when one is up
    if (scr_classic()) put_flag("soc_b", !g_pop_on && g_overtake && r.soc >= 0);  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("soc_ok", !g_pop_on && !g_overtake && r.soc >= 0 && soc >= 15);  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("soc_low", !g_pop_on && !g_overtake && r.soc >= 0 && soc < 15);  // 2.1.0: the classic screen's
    if (scr_classic()) put_flag("mid_show", !g_pop_on);  // 2.1.0: the classic screen's
    // the MGU-K: deploying (blue) or harvesting (red) from the live state's ERS power, nothing when idle (2.2.3: every
    // screen, the classic's ERS bar too; was the grid screens' fp_page)
    {
        bool dep = false, har = false;
        if (auto me = swofty::live::player(); me && swofty::live::has(*me, SWOFTY_LIVE_HAVE_ERS_POWER)) {
            dep = me->ers_deploy > 1000.f;              // W
            har = !dep && me->ers_harvest_k > 1000.f;   // the MGU-K's own harvest
        }
        put_flag("k_dep", dep); // a screen may show the MGU-K deploying / harvesting
        put_flag("k_har", har);
    }
    if (scr_grid()) // 2.1.1: only a grid screen (the Ferrari's) reads these
        fp_page(r, soc); // 1.2.18: the Ferrari's own page 0
    meme_frame(r, soc); // 1.2.25: Ferrari Mode (with Immersive Pitstops)
    // tyre temperatures (the game's packets), white: the launcher exposes no optimum windows (1.10)
    static const char *cn[] = {"fl", "fr", "rl", "rr"};
    bool temps = udp_tap::fresh(udp_tap::g.tel_tick);
    char k[24];
    for (int i = 0; i < 4; i++) {
        int c = temps ? int(udp_tap::g.tyre_inner[i]) : -1;
        bool known = c > 0;
        // with the degree sign: the game's own tyre values draw it in OSD_19_bold (Wheel OSD screenshot), the style
        // these use since 0.4.18 (0.4.11's OSD_24_bold drew a box for it)
        std::snprintf(t, sizeof t, known ? "%d" : "--", c); // 1.2.28: no degree sign (the user: more room)
        std::snprintf(k, sizeof k, "t_%s", cn[i]);
        put(k, t);
    }

    // 2.1.2: the classic screen's tyre cells in the MFD's colours (its race / practice page), the band as the grid
    // screens have it
    if (scr_classic()) {
        char bands[4];
        tyre_bands(bands);
        static Leaf *tc[4][9] = {};
        static const char tbc[] = {'b', 'g', 'l', 'y', 'a', 'o', 'r', 'n', 'k'};
        if (!tc[0][0])
            for (int i = 0; i < 4; i++)
                for (int c = 0; c < 9; c++) {
                    std::snprintf(k, sizeof k, "tc_%s_%c", cn[i], tbc[c]);
                    tc[i][c] = &leaf(k);
                }
        const bool p0 = g_page == 0;
        for (int i = 0; i < 4; i++) {
            for (int c = 0; c < 8; c++)
                put_flag_one(*tc[i][c], p0 && bands[i] == tbc[c]);
            put_flag_one(*tc[i][8], p0 && bands[i] != 'n');
        }
    }
    // 2.1.2: the switch of what always shows (the classic screen's shared lines; the 2.0.0 clean-up stopped writing it)
    put_flag("all", true);

    // fuel margin from the game's packets, white (1.0); without them the game's own value
    bool fuel_known = udp_tap::fresh(udp_tap::g.status_tick) && udp_tap::g.fuel_laps > -900.f;
    float fl = udp_tap::g.fuel_laps;
    std::snprintf(t, sizeof t, "%+.2f", double(fl));
    put("fuel", fuel_known ? std::string(t) : std::string("-"));
    put_flag("fuel_game", on_race0(!fuel_known));
    if (scr_classic()) put_flag("fuel_ok", on_race0(fuel_known)); // white (1.0)  // 2.1.0: the classic screen's
    {
        int total = udp_tap::g.total_laps;
        int left = total > 0 && r.lap >= 0 ? total - r.lap : 0;
        bool on = fuel_known && left > 0;
        if (on) {
            std::snprintf(t, sizeof t, "%+.2f / LAP", double(fl) / left);
            put("fuel_pl", t);
        if (scr_classic()) put_flag("fuel_pl_on", on_race0(on));  // 2.1.0: the classic screen's
        }
    }

    static double logt = 0.0;
    logt += g_step;
    if (verbose && logt > 10.0) {
        logt = 0.0;
        swofty::log("[driver-display] %c lap %d %.1f m clock %.2f last %.3f (game %.3f) best %.3f delta %s%.3f soc %d pos %d gap %d",
                    r.src, r.lap, double(r.lap_m), g_laps.clock, double(last), double(game_last), double(g_laps.best_s),
                    g_laps.have_delta ? "" : "(none) ", g_laps.delta, r.soc, r.pos, r.gap_ms);
        swofty::telemetry::SessionState s{};
        s.version = swofty::telemetry::version;
        swofty::telemetry::CarState c{};
        bool sess = swofty::telemetry::session(&s) == swofty::telemetry::Result::ok;
        bool car = sess && telemetry_car(c);
        swofty::log("[driver-display] telemetry: session %d (udp format %u, packets %u, player %u, time %.2f left %.0f, laps %u), "
                    "car %d: flags %#x lap %u last %.3f fuel %.2f laps %.2f tyres [%.0f %.0f %.0f %.0f] wear [%.0f %.0f %.0f %.0f]",
                    int(sess), s.udp_format, s.packets_seen, s.player_index, double(s.session_time),
                    double(s.session_time_left), s.total_laps, int(car), c.flags, c.lap,
                    double(c.last_lap_time), double(c.fuel), double(c.fuel_laps), double(c.tyre_temp[0]),
                    double(c.tyre_temp[1]), double(c.tyre_temp[2]), double(c.tyre_temp[3]), double(c.tyre_wear[0]),
                    double(c.tyre_wear[1]), double(c.tyre_wear[2]), double(c.tyre_wear[3]));
        swofty::log("[driver-display] udp tap calls: sendto [%u %u %u %u] WSASendTo [%u %u]",
                    unsigned(udp_tap::g_calls[0][0]), unsigned(udp_tap::g_calls[0][1]), unsigned(udp_tap::g_calls[0][2]),
                    unsigned(udp_tap::g_calls[0][3]), unsigned(udp_tap::g_calls[1][0]), unsigned(udp_tap::g_calls[1][1]));
        swofty::log("[driver-display] udp tap: %u packet(s), format %d, player %d; status %d (mix %d bbal %d fuel %.2f ers %d) "
                    "setup %d (diff %d) damage %d (wear %.1f %.1f %.1f %.1f) lap %d (last %u ms) engine %d C",
                    unsigned(udp_tap::g.packets), int(udp_tap::g.format), int(udp_tap::g.player),
                    int(udp_tap::fresh(udp_tap::g.status_tick)), int(udp_tap::g.mix), int(udp_tap::g.bbal),
                    double(udp_tap::g.fuel_laps), int(udp_tap::g.ers_mode), int(udp_tap::fresh(udp_tap::g.setup_tick)),
                    int(udp_tap::g.diff), int(udp_tap::fresh(udp_tap::g.damage_tick)), double(udp_tap::g.wear[0]),
                    double(udp_tap::g.wear[1]), double(udp_tap::g.wear[2]), double(udp_tap::g.wear[3]),
                    int(udp_tap::fresh(udp_tap::g.lap_tick)), unsigned(udp_tap::g.last_lap_ms),
                    int(udp_tap::g.engine_temp));
    }
}

// The tap goes in at load; if the game has no sendto slot yet (it may load its network code later), it is
// tried again every 5 s for 2 minutes.
bool g_tapped = false;
int g_tap_tries = 0;
double g_tap_wait = 0.0;
void try_tap()
{
    g_tap_tries++;
    auto res = udp_tap::install();
    g_tapped = res.sendto_slots || res.wsa_slots;
    if (g_tapped || g_tap_tries == 1 || g_tap_tries == 24)
        swofty::log("[driver-display] udp tap (try %d): %s; sendto slot(s) %d, WSASendTo slot(s) %d, %d MB scanned%s%s", g_tap_tries,
                    res.how, res.sendto_slots, res.wsa_slots, res.scanned_mb, res.where[0] ? ": " : "", res.where);
}

void tap_frame(double dt, void *)
{
    if (g_tapped || g_tap_tries >= 24)
        return;
    g_tap_wait += dt;
    if (g_tap_wait < 5.0)
        return;
    g_tap_wait = 0.0;
    try_tap();
}


} // namespace

SWOFTY_ON_LOAD
{
    swofty::log("[driver-display] loaded " VER_STR ": hud %s, live %s, telemetry %s", swofty::hud::available() ? "available" : "not available",
                swofty::live::available() ? "available" : "not available (yet)",
                swofty::telemetry::available() ? "available" : "not available (yet)");
    swofty::events::on_frame(on_frame);
    { // 2.3.16: the wheel screen is left alone from session.end until the next session.start (see g_session_over)
        auto e1 = swofty::events::subscribe(SWOFTY_EVENT_SESSION_END, [](const SwoftyEvent *, void *) {
            if (!g_session_over.exchange(true))
                swofty::log("[driver-display] session ended: no wheel screen writes until the next session starts");
        });
        auto e2 = swofty::events::subscribe(SWOFTY_EVENT_SESSION_START, [](const SwoftyEvent *, void *) {
            if (g_session_over.exchange(false))
                swofty::log("[driver-display] session started: wheel screen writes back on");
        });
        swofty::log("[driver-display] session end / start events: %s / %s", e1 == swofty::events::Result::ok ? "on" : "not available",
                    e2 == swofty::events::Result::ok ? "on" : "not available");
    }
    // who drives the player's car: logged (to learn when the game hands it over), and a switch to the human marks
    // the end of the race intro for the boot screen. A notify-only handler: it never changes the switch.
    auto r = swofty::events::on<swofty::sessions::events::PlayerControl>().after(
        [](const swofty::sessions::events::PlayerControl &e, const swofty::events::Context &) {
            if (int64_t(e.car.index()) == g_player_vehicle.load()) // the player's car only (it fires for all)
                swofty::log("[driver-display] player control: %s -> %s (reason %d)",
                            e.from == swofty::sessions::Control::human ? "human" : "ai",
                            e.to == swofty::sessions::Control::human ? "human" : "ai", int(e.reason));
            if (e.to == swofty::sessions::Control::human && int64_t(e.car.index()) == g_player_vehicle.load())
                g_to_human = true;
        });
    swofty::log("[driver-display] player control events: %s", r == swofty::events::Result::ok ? "on" : "not available");
    // 1.2.16: Immersive Pitstops' stuck nuts, loose wheels and retirements, when it's installed (its service)
    auto ipr = swofty::services::when<ip_link::State>([](const ip_link::State &t) {
        if (t.size >= offsetof(ip_link::State, ferrari_mode) && t.car) {
            g_ip_car = t.car;
            swofty::log("[driver-display] immersive pitstops: linked (stuck nuts, loose wheels, retirements)");
        }
        if (t.size >= sizeof(ip_link::State) && t.ferrari_mode) { // 1.2.25: Immersive Pitstops 1.0.23+
            g_ip_fmode = t.ferrari_mode;
            swofty::log("[driver-display] immersive pitstops: Ferrari Mode linked");
        }
    });
    if (ipr != swofty::services::Result::ok && ipr != swofty::services::Result::late)
        swofty::log("[driver-display] immersive pitstops: no services on this core (nothing linked)");
    // race control (launcher 1.10): retirements while the game's UDP output is off
    namespace rc = swofty::race_control;
    auto rr = swofty::events::on<rc::events::CarStatus>().after([](const rc::events::CarStatus &e, const swofty::events::Context &) {
        if (e.previous == rc::Status::running &&
            (e.status == rc::Status::retired || e.status == rc::Status::did_not_finish)) {
            std::lock_guard<std::mutex> l(g_rc_mu);
            if (g_rc_retired.size() < 32)
                g_rc_retired.push_back(int(e.car));
        }
    });
    // the engineer's radio lines (launcher 1.10.20): their names, for the tags
    if (swofty::speech::live()) {
        auto sr = swofty::events::on<swofty::speech::events::Line>().after(
            [](const swofty::speech::events::Line &l, const swofty::events::Context &) {
                if (!swofty::speech::radio(l) || !swofty::speech::engineer(l))
                    return;
                std::string_view stem = swofty::speech::stem(l);
                if (stem.empty())
                    return;
                std::lock_guard<std::mutex> lk(g_rc_mu);
                if (g_radio_stems.size() < 16)
                    g_radio_stems.emplace_back(stem);
            });
        swofty::log("[driver-display] radio tags: %s", sr == swofty::events::Result::ok ? "on" : "not available");
    } else {
        swofty::log("[driver-display] radio tags: no voice line events on this core or game build");
    }
    swofty::log("[driver-display] race control events: %s, tyre damage: %s", rr == swofty::events::Result::ok ? "on" : "not available",
                swofty::hooks::live<swofty::tyre_damage::events::Damage>() ? "live" : "not live");
    {
        uintptr_t at = swofty::api && swofty::api->resolve ? swofty::api->resolve("Car_SteeringWheelLeds_Update") : 0;
        swofty::log("[driver-display] rev lights: %s", !bool(real_rev_lights) ? "off in the settings"
                    : at ? "the LED update is wrapped; a created career driver gets the most common real-driver LED settings"
                         : "the LED update isn't found on this build: the game's own lights");
    }
    try_tap();
}

SWOFTY_ADDON()
