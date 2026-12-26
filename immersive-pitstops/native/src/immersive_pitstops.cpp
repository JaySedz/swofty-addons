// SPDX-License-Identifier: MIT
// Immersive Pitstops, the native part.
//
// 1. Pit box hold (0.2.0). The pit lane has a failsafe: Game_PitLane_UpdateMovement(mgr, dt) (a launcher binding)
//    counts each car's time in its box (status 4, InPitBox) in rec+0xe4 and, when that passes the stop's limit
//    rec+0xe8 (15.77 s for a player stop in the 2026-11-22 test; +5 s while serving a penalty), marks the crew as done
//    and releases the car, whatever the crew are doing. The crew's own "done" message (4 -> 5) is the normal end of a
//    stop; a stuck wheel nut (the longer rear right sequence in erp/) runs past the limit. The timer of a car in its
//    box is kept just under its limit, for at most max_hold seconds, so the crew finishing ends the stop. Tested
//    2026-11-22: held 68 s, then dropped and released normally.
//
// 2. Retirement (0.2.1). A stop that runs past the pit lane's own limit (its failsafe timer reaches rec+0xe8) is a
//    stuck wheel nut: no stock stop gets there, a penalty stop is allowed 5 s more (0.2.3; 0.2.2 used a flat 8 s,
//    which the AI's front wing adjust mistakes, ~10 s, also reached). It rolls retire_chance once; on a hit the stuck
//    wheel nut plays out in
//    full and, when the crew finish (4 -> 5), the team retires the car instead of releasing it (0.2.2; 0.2.1 had a
//    "give up after" time, dropped at the user's request): the car is retired with
//    the game's own MessageVehicleStatusRequest (status 7 retired, as the pause menu's Retire posts it), and kept in
//    its box (its release timer rec+0xf0 held at 0). An AI car is then put in its garage with
//    Game_Pitlane_SetVehicleStatus(..., 9), as the game removes retired AI cars; your own car stays in the box and the
//    game's retirement takes over. The message's type and the bus it goes on are found with the byte pattern Terminal
//    Damage uses (uses work from Terminal Damage by nyannoying, https://github.com/nyannoying1337/f1-25-terminal-damage).
//
// 3. Loose wheel (0.2.8; tear-off 0.2.11). After a normal stop (not a stuck wheel nut) loose_chance rolls once for
//    your car when the crew finish: once released you get "LOOSE WHEEL - BOX THIS LAP". Entering the pit lane gives
//    a normal stop that fixes it. Crossing the line on track without pitting tears the wheel off (Terminal Damage's
//    method, below), and the game's own wheel loss ends your race; kFallback seconds later a car still running is
//    retired. AI cars: ai_loose_chance (very rare) after a normal stop, and the wheel comes off 5-25 s into the
//    out-lap. (0.2.8-0.2.10 lowered the live suspension damage fields instead: no wheel came off, as kerbs never
//    count as hits and the car's suspension damage scales are 0.)
//
// 4. Terminal Damage (0.2.15, optional; off since 0.2.16, tried again in 1.1.15-1.1.16, off again in 1.1.17). When
//    your own car's stuck-nut retirement roll landed and Terminal Damage is
//    running, the stuck wheel (from the crew sequence's name) is torn off instead of the retirement message being
//    sent; Terminal Damage rates the car broken (its public API, read only, reports it), and the car is put back in its
//    box state, where Terminal Damage's crew push a broken car into the garage. If Terminal Damage isn't there or
//    doesn't react within a few seconds, the game's own retirement is used as before.
//
// Offsets and the pattern are our own (from the launcher's notes and Terminal Damage), so this may stop working after
// a game update: every read is guarded, the plugin checks the pit lane record's garage (+0xe0) against the garage the
// launcher's live state reports before it writes anything, and a mismatch turns it off for the session (logged).
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "ip_link.hpp"
// 1.1.7: alerts as our own HUD card while Nexus Hub or the F1 Broadcast Overlay hides the game's notifications
// (the same file as in Immersive Starts)
#define NEXUS_CARD_NAME "Immersive Pitstops Alerts"
#define NEXUS_CARD_SAMPLE_TITLE "STUCK WHEEL NUT"
#define NEXUS_CARD_SAMPLE_TEXT "A wheel nut stuck on your stop"
#define NEXUS_CARD_FONT "sedz_ip_card"
#define NEXUS_CARD_LOG "[immersive-pitstops]"
#include "nexus_card.hpp"
#include "ver.h" // VER_STR, from swofty.json at each build (tools/version_h.ps1)

#include <swofty/events.hpp>
#include <swofty/services.hpp>
#include <swofty/telemetry.hpp>
#include <swofty/storage.hpp>
#include <swofty/json.hpp>
#include <swofty/hud.hpp>
#include <swofty/live.hpp>
#include <swofty/mem.hpp>
#include <swofty/mixin.hpp>
#include <swofty/systems/cars.hpp>
#include <swofty/systems/pitlane.hpp>
#include <swofty/systems/race_control.hpp>
#include <swofty/systems/sessions.hpp>
#include <swofty/systems/speech.hpp>

// Fixed in 1.0 (settings until 0.2.28): the box hold is always on with a 120 s safety cap, a stop you didn't call keeps
// the crew in the garage for 1 s after you stop in the box, and each stop's crew speed varies by up to 30 %.
constexpr bool hold_box = true;    // keep the failsafe off while a car's crew work
constexpr int max_hold = 120;      // seconds in the box after which the game's failsafe is let back in
constexpr int uncalled_delay = 0;  // extra seconds in the box before the crew of an uncalled stop run out (1.0.1: 0;
                                   // their run-out from the garage is the penalty)
// 1.0.43: the chances, crew readiness and stop times are on the Pit Stops page only (config.json "all" and per team,
// see cfg); the addon settings keep the testing switches and the log.
SWOFTY_SETTING(bool, loose_test, false);            // every normal race stop of yours leaves a loose wheel (1.0.17)
SWOFTY_SETTING(bool, ai_loose_test, false);         // every AI normal race stop leaves a loose wheel (1.0.24)
SWOFTY_SETTING(bool, wrong_tyres_test, false);      // every race stop of yours gets the wrong tyres (1.0.37)
SWOFTY_SETTING(bool, ai_wrong_tyres_test, false);   // every AI race stop gets the wrong tyres (1.0.40)
SWOFTY_SETTING(bool, pit_log, false);      // log each stop's timer and limit (for testing)

namespace {

constexpr uint32_t kCars = 32;
constexpr uintptr_t kVehicles = 0x938, kStride = 0x10; // PittingVehicle pointers in the movement manager
constexpr uintptr_t kGarage = 0xe0, kTimer = 0xe4, kLimit = 0xe8, kReleaseTimer = 0xf0;
constexpr uint32_t kInPitBox = 4, kCrewDone = 5, kInGarage = 9;
constexpr float kMargin = 0.5f;  // how far under its limit the timer is kept
constexpr float kToGarage = 5.0f; // seconds after an AI car's retirement before it is put in its garage

// Game::setLocalPlayersStatuses (the pause menu's Retire) posts MessageVehicleStatusRequest to the game's message
// bus: `mov rcx, [rip+holder]` at +0, `lea rdx, [rip+vtable]` at +0x13; the bus is [[holder] + 8]. The message:
// {vtable, 0, u32 vehicle | status << 8 | reason << 16 | 1 << 24}. Status 7 retired; reason 2 as the pause menu
// sends it. (Terminal Damage's signature and layout.)
constexpr const char *kStatusRequestSite =
    "48 8B 0D ?? ?? ?? ?? 48 C7 84 24 90 00 00 00 00 00 00 00 48 8D 15 ?? ?? ?? ?? 48 89 94 24 88 00 00 00 89 84 24 "
    "98 00 00 00 48 8B 49 08 4C 89 F2 E8 ?? ?? ?? ??";
constexpr uint32_t kStatusRetired = 7, kReasonRetired = 2;
const void *g_status_vtable = nullptr;
uintptr_t g_bus_holder = 0;
uint64_t (*g_post)(void *, void *) = nullptr; // Ne_Post_BusMessage

std::atomic<uint32_t> g_status[kCars];   // pit status per car, from session.pit
std::atomic<uint32_t> g_stop[kCars];     // counts entries into the box, to reset the per-stop state
std::atomic<bool> g_wants_retire[kCars]; // the roll landed for the car's current stop
std::atomic<bool> g_retire_now[kCars];   // the crew finished first: retire at once
std::atomic<bool> g_off{false};          // a check failed: hands off until the session changes
std::atomic<void *> g_pit_system{nullptr}; // the PitLaneSystem (self of Game_Pitlane_SetVehicleStatus)

// 1.0.21: what the plugin did to each car, for Driver Display (ip_link.hpp). Read-only for the other addon: nothing
// here changes what this addon does. Written where the events happen, reset per session and car rebuild.
namespace iplink {
std::atomic<uint8_t> g_loose[kCars];     // released with a loose wheel, not yet fixed / off / retired
std::atomic<uint8_t> g_wheel_off[kCars]; // the loose wheel came off (until the car's next stop)
std::atomic<uint8_t> g_retired[kCars];   // ip_link::retire_*
void reset(uint32_t car)
{
    if (car >= kCars)
        return;
    g_loose[car].store(0);
    g_wheel_off[car].store(0);
    g_retired[car].store(ip_link::retire_none);
}
// set the reason before the retirement is posted; put it back if the post fails
void retiring(uint32_t car, uint8_t why)
{
    if (car < kCars) {
        g_retired[car].store(why);
        g_loose[car].store(0);
    }
}
void not_retired(uint32_t car)
{
    if (car < kCars)
        g_retired[car].store(ip_link::retire_none);
}
} // namespace iplink

struct Stop {
    uint32_t seen = 0;      // g_stop value this state belongs to
    float in_box = 0;       // seconds in the box, from the pit lane's own dt
    float next_log = 0;
    float since_retire = 0;
    bool checked = false;   // the record passed the garage check
    bool held = false;      // we have kept its timer down at least once
    bool released = false;  // max_hold passed: the game's failsafe is back
    bool rolled = false;    // stuck: the retirement roll is done
    bool retired = false;   // the retirement message went out
    bool to_garage = false; // the AI car was put in its garage
    bool player = false;
};
Stop g_stops[kCars]; // only touched on the game thread, inside the wrap

// random numbers for the rolls, from the game thread and the flow thread
uint32_t rnd()
{
    static std::mt19937 r{std::random_device{}()};
    static std::mutex mu;
    std::lock_guard<std::mutex> lk(mu);
    return r();
}

// 1.0.42: the Pit Stops page (the launcher helper, bin/immersive-pitstops-helper.exe) writes config.json into this
// addon's storage (swofty/addons/sedz.immersive-pitstops/): team-by-team values and Ferrari Mode. A team without a
// value uses the addon setting (your car: Loose wheel chance etc.; an AI car: the AI ones). The page also writes it
// into the running game's folder, so it is read again every 2 s (cfg::poll from frame()).
//
// 1.0.43: "all" holds every team's values (the addon settings up to 1.0.42); a team in "teams" (or "myteam") has its
// own, each value it leaves out taken from "all".
// {"version":1,
//  "all": {"stuck": 1, "loose": 0.3, "wrong": 0.3, "retire": 25, "crew": "called", "times": "default"},
//  "teams": {"mclaren": {same keys}, ...},
//  "myteam": {same keys},
//  "ferrari": {"mode": "off"|"light"|"full", "crew": bool, "misinfo": bool, "wrong": bool, "stuck_loose": bool,
//              "dd": bool, "wrong_chance": 50, "stuck_loose_chance": 50}}
// A Ferrari feature left out follows the mode: Light = crew, misinfo, wrong, dd; Full = those and stuck_loose.
namespace cfg {
struct Team {
    float stuck = 1, loose = 0.3f, wrong = 0.3f, retire = 25; // the page's defaults
    int crew = 1;                                             // 1 ready when called, 2 always, 3 never
    std::string times = "default";                            // default / fast / slow
};
enum Feature { kCrew, kMisinfo, kWrong, kStuckLoose, kDd, kFeatures };
struct Config {
    Team all;
    std::map<std::string, Team> teams;
    Team myteam;
    bool myteam_own = false;
    int mode = 0;                                   // 0 off, 1 light, 2 full
    int feature[kFeatures] = {-1, -1, -1, -1, -1}; // -1 the mode's, 0 off, 1 on
    float wrong_chance = 50, stuck_loose_chance = 50;
    bool identical = false; // 1.0.44: McLaren's identical stops ("mclaren": {"identical": true})
    bool serve_penalties = true; // 1.1.12: time penalties served at the next stop ("penalties": {"serve": true})
};
std::mutex g_mu;
Config g_cfg;
std::string g_text;
double g_poll = 1e9; // seconds since the last read (read at once)

Team team_of(const swofty::json::Value &v, const Team &base)
{
    Team t = base;
    if (!v.is_object())
        return t;
    auto num = [&](const char *k, float &out, float lo, float hi) {
        if (v[k].is_number())
            out = std::clamp(float(v[k].as_double()), lo, hi);
    };
    num("stuck", t.stuck, 0, 100);
    num("loose", t.loose, 0, 100);
    num("wrong", t.wrong, 0, 100);
    num("retire", t.retire, 0, 100);
    std::string_view c = v["crew"].as_string("");
    if (c == "called" || c == "always" || c == "never")
        t.crew = c == "called" ? 1 : c == "always" ? 2 : 3;
    else if (v["ready"].is_number()) // 1.1.15's ready chance (dropped in 1.1.16): 0 never, 100 always, else called
        t.crew = v["ready"].as_double() <= 0 ? 3 : v["ready"].as_double() >= 100 ? 2 : 1;
    std::string_view tm = v["times"].as_string("");
    if (tm == "default" || tm == "fast" || tm == "slow")
        t.times = std::string(tm);
    return t;
}

void parse(const std::string &text)
{
    swofty::json::Error err;
    swofty::json::Value v = swofty::json::parse(text, &err);
    if (!err.ok() || !v.is_object()) {
        swofty::log("[immersive-pitstops] config.json is not valid JSON (%s); keeping the previous page settings",
                    err.message.c_str());
        return;
    }
    Config c;
    c.all = team_of(v["all"], Team{});
    // 1.1.2: "seasons": {"2026": {row: {...}}, "2025": {...}, "2010": {"force_india": {...}}}, keyed "season/row".
    // Up to 1.1.1 one "teams" map served the 2025 and 2026 cars alike: read it for both when there is no "seasons".
    if (auto *s = v["seasons"].if_object()) {
        for (auto &[season, rows] : *s)
            if (auto *o = rows.if_object())
                for (auto &[k, t] : *o)
                    c.teams[std::string(season) + "/" + std::string(k)] = team_of(t, c.all);
    } else if (auto *o = v["teams"].if_object()) {
        for (auto &[k, t] : *o) {
            c.teams["2026/" + std::string(k)] = team_of(t, c.all);
            c.teams["2025/" + std::string(k)] = team_of(t, c.all);
        }
    }
    c.myteam_own = v["myteam"].is_object() && v["myteam"].size() > 0;
    c.myteam = team_of(v["myteam"], c.all);
    const swofty::json::Value &f = v["ferrari"];
    std::string_view m = f["mode"].as_string("off");
    c.mode = m == "full" ? 2 : m == "light" ? 1 : 0;
    const char *names[kFeatures] = {"crew", "misinfo", "wrong", "stuck_loose", "dd"};
    for (int i = 0; i < kFeatures; ++i)
        if (f[names[i]].is_bool())
            c.feature[i] = f[names[i]].as_bool() ? 1 : 0;
    if (f["wrong_chance"].is_number())
        c.wrong_chance = std::clamp(float(f["wrong_chance"].as_double()), 0.0f, 100.0f);
    if (f["stuck_loose_chance"].is_number())
        c.stuck_loose_chance = std::clamp(float(f["stuck_loose_chance"].as_double()), 0.0f, 100.0f);
    c.identical = v["mclaren"]["identical"].as_bool(false);
    c.serve_penalties = v["penalties"]["serve"].as_bool(true);
    size_t n = c.teams.size();
    int mode = c.mode;
    Team c_all_copy = c.all;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_cfg = std::move(c);
    }
    Team a = c_all_copy;
    swofty::log("[immersive-pitstops] page settings read: all teams stuck nut %.0f %%, retirement %.0f %%, loose wheel "
                "%.1f %%, wrong tyres %.1f %%, crew %s, stop times %s; %zu team(s) with their own; Ferrari Mode %s",
                a.stuck, a.retire, a.loose, a.wrong, a.crew == 3 ? "never ready" : a.crew == 2 ? "always ready"
                                                                                              : "ready when called",
                a.times.c_str(), n, mode == 2 ? "Full" : mode == 1 ? "Light" : "off");
}

// flow thread, every frame: read config.json again every 2 s
void poll(double dt)
{
    if ((g_poll += dt) < 2.0)
        return;
    g_poll = 0;
    std::string text;
    if (swofty::storage::read("config.json", text) != swofty::storage::Result::ok)
        text.clear();
    if (text == g_text)
        return;
    g_text = text;
    if (text.empty()) {
        std::lock_guard<std::mutex> lk(g_mu);
        g_cfg = Config{};
        return;
    }
    parse(text);
}

// A car's team key, as the page names them, "season/row" (1.1.2); "myteam" for a MyTeam car.
//   - a Swofty Seasons car (Progressive Career): badge "sw10_force_india" -> "2010/force_india", the season addon's
//     own team ids (its registry's team.identity keys, which the page lists)
//   - a game car: the badge ("williams_26", "red_bull", "alfa_romeo_26" ...) without "_26" and underscores, mapped as
//     Driver Display maps it; season 2026 for a "_26" badge, else 2025
std::string team_key(uint32_t car)
{
    SwoftyParticipant p{};
    p.version = 2;
    if (swofty::telemetry::participant(car, &p) == swofty::telemetry::Result::ok && p.my_team)
        return "myteam";
    auto b = swofty::live::team_badge(car);
    if (!b)
        return "";
    std::string raw;
    for (char c : *b)
        raw += char(std::tolower(static_cast<unsigned char>(c)));
    if (raw.size() > 5 && raw[0] == 's' && raw[1] == 'w' && std::isdigit(static_cast<unsigned char>(raw[2])) &&
        std::isdigit(static_cast<unsigned char>(raw[3])) && raw[4] == '_')
        return "20" + raw.substr(2, 2) + "/" + raw.substr(5);
    std::string k;
    for (char c : raw)
        if (c != '_')
            k += c;
    std::string season = "2025/";
    if (k.size() > 2 && k.compare(k.size() - 2, 2, "26") == 0) {
        k.resize(k.size() - 2);
        season = "2026/";
    }
    if (k == "mclaren" || k == "mercedes" || k == "ferrari" || k == "williams" || k == "haas" || k == "alpine" ||
        k == "cadillac")
        return season + k;
    if (k == "redbull")
        return season + "redbull";
    if (k == "astonmartin" || k == "forceindia")
        return season + "astonmartin";
    if (k == "alfaromeo" || k == "sauber" || k == "audi" || k == "kicksauber")
        return season + "audi";
    if (k == "renault")
        return season + "alpine";
    if (k == "gmcadillac")
        return season + "cadillac";
    if (k == "racingbulls" || k == "alphatauri" || k == "tororosso" || k == "rb" || k == "vcarb")
        return season + "racingbulls";
    return season + k;
}
// the row part of the key: "mclaren" for "2026/mclaren" or "2012/mclaren"
std::string team_row(uint32_t car)
{
    std::string k = team_key(car);
    size_t s = k.find('/');
    return s == std::string::npos ? k : k.substr(s + 1);
}

// 1.0.50: once per session, each car's team badge and the page row it uses, to check the 2025 cars' badges map to the
// right rows. Flow thread (frame); written once the cars have their badges, or after 30 s with whatever is known.
std::atomic<bool> g_teams_logged{false};
double g_teams_wait = 0;
void log_teams(double dt)
{
    if (g_teams_logged.load() || (g_teams_wait += dt) < 3.0)
        return;
    static const char *kRows[] = {"mclaren", "mercedes", "redbull",   "ferrari", "williams", "racingbulls",
                                  "astonmartin", "haas", "audi", "alpine", "cadillac", "myteam"};
    std::string line;
    int cars = 0, missing = 0;
    for (uint32_t c = 0; c < kCars; ++c) {
        auto lc = swofty::live::car(c);
        if (!lc)
            continue;
        if (swofty::pitlane::safety_car(*lc))
            continue;
        auto b = swofty::live::team_badge(c);
        if (!b || b->empty()) {
            ++missing;
            continue;
        }
        std::string k = team_key(c);
        // 1.1.2: a Swofty Seasons car's row is its season addon's team (the page lists them); a game car needs one of
        // the page's rows
        std::string r0 = team_row(c);
        bool row = k.size() > 5 && k.compare(0, 2, "20") == 0 && k.compare(0, 4, "2025") != 0 &&
                   k.compare(0, 4, "2026") != 0;
        for (auto *r : kRows)
            row = row || r0 == r;
        char buf[128];
        std::snprintf(buf, sizeof buf, "%s %u %s (%s)%s", cars ? "," : "", c, k.c_str(), b->c_str(),
                      row ? "" : " NO ROW: All teams");
        line += buf;
        ++cars;
    }
    if (!cars || (missing && g_teams_wait < 30.0))
        return;
    g_teams_logged.store(true);
    swofty::log("[immersive-pitstops] teams (car, page row, team badge):%s%s", line.c_str(),
                missing ? " (some cars had no badge yet)" : "");
}
void new_session()
{
    g_teams_logged.store(false);
    g_teams_wait = 0;
}

Team team(uint32_t car)
{
    std::string k = team_key(car);
    std::lock_guard<std::mutex> lk(g_mu);
    if (k == "myteam")
        return g_cfg.myteam_own ? g_cfg.myteam : g_cfg.all;
    auto it = g_cfg.teams.find(k);
    return it == g_cfg.teams.end() ? g_cfg.all : it->second;
}

int mode()
{
    std::lock_guard<std::mutex> lk(g_mu);
    return g_cfg.mode;
}

// A Ferrari Mode feature, on for this car: Ferrari Mode on, the feature on (its own switch, else the mode's), and the
// car a Ferrari.
bool identical()
{
    std::lock_guard<std::mutex> lk(g_mu);
    return g_cfg.identical;
}
bool serve_penalties()
{
    std::lock_guard<std::mutex> lk(g_mu);
    return g_cfg.serve_penalties;
}

bool feature_on(Feature f)
{
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_cfg.mode)
        return false;
    // 1.0.45: the mode only (1.0.42-1.0.44's per-feature switches and chances are ignored)
    return f == kStuckLoose ? g_cfg.mode == 2 : true;
}
float ferrari_chance(Feature) { return 50.0f; } // 1.0.45: always half the stops
} // namespace cfg

// 1.0.44: McLaren's identical stops (the page's McLaren panel). Both McLarens' stops are numbered (1 for each car's
// first stop, ...), and whatever one car's stop decides is kept under its number: the crew's speed, a stuck wheel nut
// (which wheel, how long) and its retirement roll, a loose wheel (which wheel), wrong tyres (which compound). The
// team-mate's stop with the same number gets the same instead of its own rolls, whichever car stops first. The stop
// time can still differ a little: the game sets the crew's base time and where the car stops in its box.
namespace twin {
enum Kind { kRate, kStuck, kRetire, kLoose, kWrong, kKinds };
struct Rec {
    int by[kKinds] = {-1, -1, -1, -1, -1}; // the car that decided each, -1 not yet
    float rate = 1, len = 0;
    int stuck = 0;    // 0 none, 1 rear left, 2 rear right
    bool retire = false;
    int loose = -1;   // the corner, -1 none
    int wrong = -1;   // the compound group fitted instead, -1 none
};
std::mutex g_mu;
std::map<int, Rec> g_recs;
std::atomic<int> g_done[kCars];    // stops finished this session
std::atomic<bool> g_boxed[kCars];  // in its box this pit lane visit

bool on(uint32_t car) { return car < kCars && cfg::identical() && cfg::team_row(car) == "mclaren"; } // any season
int number(uint32_t car) { return g_done[car].load() + 1; }

// the team-mate's decision for this stop number, if it made one
bool get(uint32_t car, Kind k, Rec &out)
{
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_recs.find(number(car));
    if (it == g_recs.end() || it->second.by[k] < 0 || it->second.by[k] == int(car))
        return false;
    out = it->second;
    return true;
}
// this car's own decision, kept for the team-mate (the first car to decide sets it)
template <class F> void put(uint32_t car, Kind k, F fill)
{
    std::lock_guard<std::mutex> lk(g_mu);
    Rec &r = g_recs[number(car)];
    if (r.by[k] >= 0)
        return;
    r.by[k] = int(car);
    fill(r);
}
// session.pit: a stop is finished when the car leaves its box
void on_status(uint32_t car, uint32_t status)
{
    if (car >= kCars)
        return;
    if (status == 4) {
        g_boxed[car].store(true);
    } else if ((status == 0 || status == 1 || status == 6 || status == 7 || status == 14) && g_boxed[car].exchange(false)) {
        g_done[car].fetch_add(1);
    } else if (status == 0 || status == 1) {
        // back on track without stopping (a drive-through): its pit lane entry's wrong tyres decision doesn't count
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_recs.find(number(car));
        if (it != g_recs.end() && it->second.by[kWrong] == int(car))
            it->second.by[kWrong] = -1;
    }
}
void reset()
{
    std::lock_guard<std::mutex> lk(g_mu);
    g_recs.clear();
    for (uint32_t i = 0; i < kCars; ++i) {
        g_done[i].store(0);
        g_boxed[i].store(false);
    }
}
} // namespace twin

// A car is a Ferrari when its team badge (the launcher's live data, e.g. "ferrari_26") says so (1.0.14).
bool is_ferrari_car(uint32_t car)
{
    auto b = swofty::live::team_badge(car);
    if (!b)
        return false;
    std::string k = *b;
    for (char &c : k)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return k.find("ferrari") != std::string::npos;
}
// A Ferrari Mode feature for this car (1.0.42: each feature on the page's Ferrari Mode tab).
bool fer(uint32_t car, cfg::Feature f) { return cfg::feature_on(f) && is_ferrari_car(car); }

// The per-car values: Ferrari Mode, then the car's team on the page (its own values, else All teams'). 1.0.43: one
// value for your car and the AI's (the crew does the stop).
float stuck_pc(uint32_t car)
{
    return fer(car, cfg::kStuckLoose) ? cfg::ferrari_chance(cfg::kStuckLoose) : cfg::team(car).stuck;
}
float loose_pc(uint32_t car, bool)
{
    return fer(car, cfg::kStuckLoose) ? cfg::ferrari_chance(cfg::kStuckLoose) : cfg::team(car).loose;
}
float wrong_pc(uint32_t car, bool)
{
    return fer(car, cfg::kWrong) ? cfg::ferrari_chance(cfg::kWrong) : cfg::team(car).wrong;
}
int retire_pc(uint32_t car) { return int(cfg::team(car).retire + 0.5f); }
// crew readiness: 1 ready when called, 2 always ready, 3 never ready. Your car: an uncalled stop (1) or every stop (3)
// finds the crew in the garage. Ferrari Mode's crew are never ready for you (your car only).
int crew_mode(uint32_t car) { return fer(car, cfg::kCrew) ? 3 : cfg::team(car).crew; }

// 1.1.16: the AI's crew readiness (the AI always calls its stops), rolled once per stop: ready when called = 20 %
// not ready, always ready = never late, never ready = late at every stop. A crew not ready play the game's 5 s stop-go
// wait at the car first (the 5SP version of the stop, as for a 5 s penalty; nothing is taken off any total).
constexpr float kAiNotReadyPc = 20.0f;
// 0 not rolled this stop, 1 ready, 2 not ready
std::atomic<uint8_t> g_ready_roll[kCars];
bool ai_crew_late(uint32_t car)
{
    if (car >= kCars)
        return false;
    uint8_t r = g_ready_roll[car].load();
    if (r == 0) {
        int mode = cfg::team(car).crew;
        float late_pc = mode == 3 ? 100.0f : mode == 2 ? 0.0f : kAiNotReadyPc;
        uint8_t v = late_pc >= 100.0f ? 2 : late_pc <= 0.0f ? 1 : float(rnd() % 10000) / 100.0f < late_pc ? 2 : 1;
        uint8_t exp = 0;
        r = g_ready_roll[car].compare_exchange_strong(exp, v) ? v : exp;
    }
    return r == 2;
}

std::string stop_times_of(uint32_t car) { return cfg::team(car).times; }

// Alerts for your own stop (1.0.10): the HUD alert box isn't seen while your car is in the pit lane (2026-11-24: CREW
// NOT READY and STUCK WHEEL NUT were shown at the pit entry and as the crew started, and not seen), so they wait until
// you're released, the moment the loose wheel's alert uses.
struct Pending {
    std::string title, text;
    float secs = 0;
};
std::mutex g_pending_mu;
std::vector<Pending> g_pending;

void alert_after_release(const char *title, std::string text, float secs)
{
    std::lock_guard<std::mutex> lk(g_pending_mu);
    if (g_pending.size() < 4)
        g_pending.push_back(Pending{title, std::move(text), secs});
}

void off(const char *why, uint32_t car)
{
    if (!g_off.exchange(true))
        swofty::log("[immersive-pitstops] off for this session (car %u: %s); stops end the game's way", car, why);
}

bool write_float(uintptr_t at, float v)
{
    if (!swofty::mem::readable(at, sizeof v))
        return false;
    __try {
        *reinterpret_cast<volatile float *>(at) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The record's garage against the live state's: the offsets are ours, so nothing is written unless this holds.
// No live garage (the live state off, or this build doesn't read it): the values must at least look like a timer.
bool check(uint32_t car, uintptr_t rec, float timer, float limit)
{
    uint32_t garage = 0;
    if (!swofty::mem::read(rec + kGarage, garage))
        return false;
    if (!(timer >= 0.0f && timer < 600.0f && limit > 0.0f && limit < 600.0f))
        return false;
    if (auto c = swofty::live::car(car)) {
        if (auto g = swofty::pitlane::garage(*c)) {
            bool same = (garage & 0xff) == *g;
            if (bool(pit_log))
                swofty::log("[immersive-pitstops] car %u: record garage %u, live garage %u (%s)", car, garage & 0xff,
                            unsigned(*g), same ? "match" : "MISMATCH");
            return same;
        }
    }
    // 1.0.8: no live garage to check against (the launcher's pit lane data is off on this build, as on the EA app):
    // nothing is written, the box hold stays off and the game's own pit lane timing applies
    return false;
}

// Inside the game's own image: a message type (vtable) and its first function must be, before a message goes out.
bool in_game_image(uintptr_t a)
{
    static uintptr_t base = 0, end = 0;
    if (!base) {
        auto m = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        uint32_t pe = 0, size = 0;
        if (!m || !swofty::mem::read(m + 0x3c, pe) || !swofty::mem::read(m + pe + 0x50, size) || !size)
            return false;
        base = m, end = m + size;
    }
    return a >= base && a < end;
}

bool good_vtable(const void *vt)
{
    uintptr_t v = reinterpret_cast<uintptr_t>(vt), fn = 0;
    return v && in_game_image(v) && swofty::mem::read(v, fn) && in_game_image(fn);
}

// The pit lane hold can run: the launcher reports your car's garage, which the record check needs (1.0.8).
bool hold_verifiable()
{
    auto me = swofty::live::player();
    auto c = me ? swofty::live::car(me->vehicle) : std::nullopt;
    return c && swofty::pitlane::garage(*c).has_value();
}

bool hold_ok() { return bool(hold_box) && !g_off.load() && hold_verifiable(); }

int32_t rel32(uintptr_t at)
{
    int32_t r = 0;
    swofty::mem::read(at, r);
    return r;
}

// 1.0.22 (EA app): the EA copy's code is protected, and a function's address can be a jump stub into its body
// (`jmp rel32` or `jmp [rip+x]`). Step through up to 4 of them; on Steam a function starts with its own code and this
// returns the address unchanged. `hops` counts the stubs passed.
uintptr_t through_jumps(uintptr_t a, int *hops = nullptr)
{
    int n = 0;
    for (; a && n < 4; ++n) {
        uint8_t b[2] = {};
        if (!swofty::mem::read(a, b))
            break;
        if (b[0] == 0xE9) {
            a = a + 5 + int64_t(rel32(a + 1));
        } else if (b[0] == 0xFF && b[1] == 0x25) {
            uintptr_t t = 0;
            if (!swofty::mem::read(a + 6 + int64_t(rel32(a + 2)), t) || !t)
                break;
            a = t;
        } else {
            break;
        }
    }
    if (hops)
        *hops = n;
    return a;
}

// From the launcher's bindings (0.2.17): Game_Game_RetireLocalPlayer (the pause menu's Retire) calls
// Game::setLocalPlayersStatuses, which loads the message bus holder (`mov rcx, [rip+g_Game_MessageBus]`) and then the
// message's type (`lea rdx, [rip+vtable]`) a few instructions later. Both anchors are the launcher's, kept up to date
// with the game; only the shape of those two instructions is assumed. Checked on the 2026-11-16 build: the same bus
// and vtable as Terminal Damage's pattern.
// follow: step through jump stubs (1.0.22, for protected copies). Tried without first (1.0.25): on Steam, following
// the binding's leading jump skipped the call the search needs.
bool find_by_bindings(bool follow)
{
    uintptr_t retire = uintptr_t(swofty::api->resolve("Game_Game_RetireLocalPlayer"));
    uintptr_t holder = uintptr_t(swofty::api->resolve("g_Game_MessageBus"));
    if (!retire || !holder) {
        if (follow)
            return false;
        swofty::log("[immersive-pitstops] retirement: launcher bindings %s%s missing (an older launcher)",
                    retire ? "" : "Game_Game_RetireLocalPlayer ", holder ? "" : "g_Game_MessageBus");
        return false;
    }
    int hops = 0, call_hops = 0;
    if (follow)
        retire = through_jumps(retire, &hops);
    uint8_t op = 0;
    for (uintptr_t c = retire; c < retire + 0x100; ++c) {
        if (!swofty::mem::read(c, op) || op != 0xE8)
            continue;
        uintptr_t fn = c + 5 + int64_t(rel32(c + 1));
        if (follow)
            fn = through_jumps(fn, &call_hops);
        uint8_t b[3];
        for (uintptr_t i = fn; i < fn + 0x600; ++i) {
            if (!swofty::mem::read(i, b) || b[0] != 0x48 || b[1] != 0x8B || b[2] != 0x0D || // mov rcx, [rip+x]
                i + 7 + int64_t(rel32(i + 3)) != holder)
                continue;
            for (uintptr_t j = i + 7; j < i + 0x30; ++j) {
                if (!swofty::mem::read(j, b) || b[0] != 0x48 || b[1] != 0x8D || b[2] != 0x15) // lea rdx, [rip+x]
                    continue;
                uintptr_t vt = j + 7 + int64_t(rel32(j + 3)), first = 0;
                if (!swofty::mem::read(vt, first) || !first)
                    break;
                g_bus_holder = holder;
                if (!good_vtable(reinterpret_cast<const void *>(vt)))
                    break; // not a message type in the game's image: leave retirements to the pattern / off
                g_status_vtable = reinterpret_cast<const void *>(vt);
                if (hops || call_hops)
                    swofty::log("[immersive-pitstops] retirement: reached through %d jump stub(s) (a protected game copy, "
                                "such as the EA app's)", hops + call_hops);
                return true;
            }
        }
    }
    if (follow)
        swofty::log("[immersive-pitstops] retirement: the status request isn't where the launcher's bindings lead on this "
                    "build (also tried through %d jump stub(s)); trying the byte pattern", hops);
    return false;
}

void find_status_request()
{
    if (!swofty::api || !swofty::api->scan || !swofty::api->resolve)
        return;
    g_post = reinterpret_cast<uint64_t (*)(void *, void *)>(swofty::api->resolve("Ne_Post_BusMessage"));
    if (find_by_bindings(false) || find_by_bindings(true)) {
        swofty::log("[immersive-pitstops] retirement: status request found from the launcher's bindings (bus post %s)",
                    g_post ? "bound" : "NOT BOUND");
        return;
    }
    // fallback: Terminal Damage's byte pattern. ".xtls" is the Steam section name; the launcher maps it to the running
    // build's own section (the EA app copy's are named differently).
    uintptr_t site = 0;
    int n = swofty::api->scan(".xtls", kStatusRequestSite, &site);
    if (n != 1 || !site) {
        swofty::log("[immersive-pitstops] retirement off: the status request pattern has %d hits on this build: the addon can't retire cars "
                    "(stuck wheel nuts never end a race)",
                    n);
        return;
    }
    int32_t rel = 0;
    std::memcpy(&rel, reinterpret_cast<const void *>(site + 3), 4);
    g_bus_holder = site + 7 + int64_t(rel);
    std::memcpy(&rel, reinterpret_cast<const void *>(site + 0x16), 4);
    g_status_vtable = reinterpret_cast<const void *>(site + 0x1a + int64_t(rel));
    if (!good_vtable(g_status_vtable)) {
        g_status_vtable = nullptr;
        g_bus_holder = 0;
        swofty::log("[immersive-pitstops] retirement off: the status request the pattern finds isn't in the game's image");
        return;
    }
    swofty::log("[immersive-pitstops] retirement: status request found by the byte pattern (bus post %s)",
                g_post ? "bound" : "NOT BOUND");
}

// --- 7. Crew stay in the garage (0.2.23) ----------------------------------------------------------------------------
// The pit lane calls the crew out of the garage with MessageCarEnteredPitLane {vtable, 0, u8 vehicle @+0x10}, sent
// from Game_PitLane_EnterLimitZone (a launcher binding; "prep garage crew to perform a box stop") through
// Ne_Post_BusMessage on g_Game_MessageBus, right as the car enters the pit lane. On a race stop you didn't call, the
// plugin keeps that message back (its wrap of the launcher binding Ne_Post_BusMessage drops it), so the crew stay in
// the garage, and sends the same message itself once you have stood in the pit lane for uncalled_delay seconds (or
// the car is in its box, or 45 s have passed): the crew run out then. Terminal Damage drops the same message for a
// broken car; a car Terminal Damage has broken never counts as uncalled. The message type is read from the code of
// Game_PitLane_EnterLimitZone, as the retirement message's is: `mov rax, [rip+g_Game_MessageBus]` then
// `lea rcx, [rip+vtable]` a few instructions later.
namespace hold {
const void *g_vt = nullptr;
std::atomic<bool> g_held{false};
std::atomic<int> g_car{-1};
std::atomic<bool> g_reposting{false};
std::atomic<bool> g_release{false}; // the crew's frozen start is over: call them out now (0.2.24)
float g_t = 0, g_stand = 0, g_box = 0; // game thread
std::atomic<uintptr_t> g_garage_inst{0}; // your crew, held in the garage
std::atomic<bool> g_garage_used{false};   // this stop's crew were held in the garage (no second freeze at the car)

void find()
{
    if (!swofty::api || !swofty::api->resolve)
        return;
    uintptr_t fn = uintptr_t(swofty::api->resolve("Game_PitLane_EnterLimitZone"));
    uintptr_t holder = uintptr_t(swofty::api->resolve("g_Game_MessageBus"));
    if (!fn || !holder) {
        swofty::log("[immersive-pitstops] crew hold: launcher bindings %s%s missing; the crew wait in the box instead",
                    fn ? "" : "Game_PitLane_EnterLimitZone ", holder ? "" : "g_Game_MessageBus");
        return;
    }
    int hops = 0;
    fn = through_jumps(fn, &hops);
    uint8_t b[3];
    for (uintptr_t i = fn; i < fn + 0x800; ++i) {
        if (!swofty::mem::read(i, b) || b[0] != 0x48 || b[1] != 0x8B || b[2] != 0x05 || // mov rax, [rip+x]
            i + 7 + int64_t(rel32(i + 3)) != holder)
            continue;
        for (uintptr_t j = i + 7; j < i + 0x30; ++j) {
            if (!swofty::mem::read(j, b) || b[0] != 0x48 || b[1] != 0x8D || b[2] != 0x0D) // lea rcx, [rip+x]
                continue;
            uintptr_t vt = j + 7 + int64_t(rel32(j + 3)), first = 0;
            if (swofty::mem::read(vt, first) && first && good_vtable(reinterpret_cast<const void *>(vt))) {
                g_vt = reinterpret_cast<const void *>(vt);
                swofty::log("[immersive-pitstops] crew hold: the crew's call-out message found from the launcher's bindings%s",
                            hops ? " (through a jump stub)" : "");
                return;
            }
            break;
        }
    }
    swofty::log("[immersive-pitstops] crew hold: the call-out message isn't where the launcher's bindings lead; the crew "
                "wait in the box instead");
}
} // namespace hold

// MessageVehicleStatusRequest for one car, on the game thread.
bool post_retired(uint32_t car)
{
    uintptr_t holder = 0, bus = 0;
    if (!g_post || !g_status_vtable || !g_bus_holder || !swofty::mem::read(g_bus_holder, holder) || !holder ||
        !swofty::mem::read(holder + 8, bus) || !bus)
        return false;
    struct {
        const void *vtable;
        uint64_t zero;
        uint32_t packed;
        uint8_t pad[0x2c];
    } msg{};
    msg.vtable = g_status_vtable;
    msg.packed = car | kStatusRetired << 8 | kReasonRetired << 16 | 1u << 24;
    g_post(reinterpret_cast<void *>(bus), &msg);
    return true;
}

// Terminal Damage's public API (its terminal_damage_api.h, version 1; Terminal Damage by nyannoying). Only read: it
// reports your car's state. Optional: without Terminal Damage the game's own retirement is used.
struct TdPlayerState {
    uint32_t size, state;
    int32_t vehicle_id;
    uint32_t damage_mask, player_out, reserved;
};
struct TdApi {
    uint32_t version, size;
    int (*get_state)(TdPlayerState *out, uint32_t out_size);
    uint64_t (*subscribe)(void (*)(const TdPlayerState *, void *), void *);
    void (*unsubscribe)(uint64_t);
};
static_assert(sizeof(TdPlayerState) == 24 && sizeof(TdApi) == 32, "Terminal Damage API v1 layout");
enum { TD_UNAVAILABLE, TD_RUNNING, TD_LIMPING, TD_RETIRING, TD_IN_GARAGE, TD_RETIRED };

const TdApi *td_api()
{
    HMODULE m = GetModuleHandleW(L"terminal_damage_probe.dll");
    if (!m)
        return nullptr;
    auto get = reinterpret_cast<const TdApi *(*)(uint32_t)>(GetProcAddress(m, "TerminalDamageGetApi"));
    const TdApi *api = get ? get(1) : nullptr;
    return api && api->version == 1 && api->size >= sizeof(TdApi) && api->get_state ? api : nullptr;
}

// Terminal Damage's player state, or TD_UNAVAILABLE.
uint32_t td_state()
{
    const TdApi *api = td_api();
    TdPlayerState s{};
    s.size = sizeof s;
    if (!api || !api->get_state(&s, sizeof s))
        return TD_UNAVAILABLE;
    return s.state;
}

// Which wheel a stop's crew sequence is about: the "wheel on" mistakes are ...stopflon/fron/rlon/rron (and the fwa
// versions). Corner as the tear-off counts them: 0 RL, 1 RR, 2 FL, 3 FR; -1 none.
int seq_corner(const std::string &name)
{
    std::string s = name;
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    if (s.find("rlon") != std::string::npos) return 0;
    if (s.find("rron") != std::string::npos) return 1;
    if (s.find("flon") != std::string::npos) return 2;
    if (s.find("fron") != std::string::npos) return 3;
    return -1;
}
// the last "wheel on" crew sequences: when they started and which wheel
struct SeqSeen {
    std::atomic<uint64_t> at{0};
    std::atomic<int> corner{-1};
};
SeqSeen g_seq[8];
std::atomic<uint32_t> g_seq_next{0};
std::atomic<uint64_t> g_box_at[kCars]; // when each car last reached its box

// The stuck wheel of a car's stop: a "wheel on" sequence started within 3 s of the car reaching its box.
// The rear right (the fixed-length stuck nut's wheel) if none is found.
int stuck_corner(uint32_t car)
{
    uint64_t box = g_box_at[car].load(), best = ~0ull;
    int corner = 1;
    for (auto &s : g_seq) {
        uint64_t at = s.at.load();
        if (!at || at + 1000 < box || at > box + 3000)
            continue;
        uint64_t d = at > box ? at - box : box - at;
        if (d < best)
            best = d, corner = s.corner.load();
    }
    return corner;
}

// Your stuck-nut retirement with Terminal Damage (0.2.15): the stuck wheel is torn off (Terminal Damage's method,
// below), Terminal Damage rates the car broken, then the car is put back in its box state (4), which is where
// Terminal Damage's crew push into the garage starts. Phases per car, game thread.
enum { td_none, td_waiting, td_handed, td_fallback };
std::atomic<int> g_td[kCars];
double g_td_t[kCars];
std::atomic<uint32_t> g_td_seen[kCars];
// 1.1.15: kTdPush 5 -> 18 s: Terminal Damage 0.77 waits up to 15 s for its crew to push a car in its box before it
// retires the car there itself, so its own retirement comes before ours
constexpr double kTdBroken = 6.0, kTdPush = 18.0;

void (*orig_set_status)(void *, uint8_t, uint32_t) = nullptr;

void set_status(void *self, uint8_t car, uint32_t status)
{
    g_pit_system.store(self);
    orig_set_status(self, car, status);
}

const swofty::detail::mixin reg_status{"Game_Pitlane_SetVehicleStatus", SWOFTY_MIXIN_WRAP, 0, (void *)&set_status,
                                       (void **)&orig_set_status};

namespace loose { void game_tick(); bool tear_off(uint32_t car, int corner); }

constexpr bool kTdHandOff = false; // the Terminal Damage garage push hand-off (0.2.15), see retire(); off again in 1.1.17

void retire(uint32_t car, Stop &st, const char *when)
{
    // your car with Terminal Damage running: its crew push the car into the garage. Off since 0.2.16: on the
    // 2026-11-16 game build Terminal Damage 0.76.4's pit state and setController hooks find nothing, so the push never
    // starts (0.2.15 test: the torn-off wheel flailed on its tethers, then the game's retirement teleported the car).
    // 1.1.15: back on. Terminal Damage 0.77.1 (2026-12-18) finds its pit state, setController and garage crew hooks on
    // this build again (loader.log 2026-12-19) and loads the garage crew scenes in races. Your car only: Terminal
    // Damage's API and push are the player's. 1.1.17: off again. The 1.1.16 test (loader.log 2026-12-19) had no push:
    // Terminal Damage retired the car in its box, and the torn-off wheel gave odd physics. The game's own retirement
    // (below) worked fine, so it is used for your car again.
    if (kTdHandOff && st.player && td_state() == TD_RUNNING && g_pit_system.load() && orig_set_status) {
        int corner = stuck_corner(car);
        iplink::retiring(car, ip_link::retire_stuck_nut);
        if (loose::tear_off(car, corner)) {
            st.retired = true; // held in the box as before while Terminal Damage takes over
            st.since_retire = 0;
            g_td_t[car] = 0;
            g_td[car].store(td_waiting);
            swofty::log("[immersive-pitstops] car %u: the team gives up on the stuck wheel nut (%s, %.1f s in the box); "
                        "the wheel is taken off for Terminal Damage's push into the garage", car, when, st.in_box);
            nexus_card::toast("RETIRED", "Stuck wheel nut: the team retires the car", 6.0f);
            return;
        }
        swofty::log("[immersive-pitstops] car %u: Terminal Damage is running but the wheel couldn't be taken off; the "
                    "game's own retirement instead", car);
    }
    iplink::retiring(car, ip_link::retire_stuck_nut);
    if (!post_retired(car)) {
        iplink::not_retired(car);
        swofty::log("[immersive-pitstops] car %u: retirement message could not be sent; the stop ends normally", car);
        st.retired = false;
        g_wants_retire[car].store(false);
        return;
    }
    st.retired = true;
    st.since_retire = 0;
    swofty::log("[immersive-pitstops] car %u: the team gives up on the stuck wheel nut (%s, %.1f s in the box): retired",
                car, when, st.in_box);
    if (st.player)
        nexus_card::toast("RETIRED", "Stuck wheel nut: the team retires the car", 6.0f);
}

void (*orig_update)(void *, float) = nullptr;

// --- 5. Call your stop (0.2.18; crew freeze 0.2.20) ----------------------------------------------------------------
// Picking Box This Lap in the MFD radio menu makes the engineer confirm (an eng_pit_conf_* line, caught with the
// launcher's speech.line event). A race stop you didn't call finds the crew not ready: when the crew's StartJob
// sequence begins, their animation is held still for uncalled_delay seconds (6, below), then the stop runs. A loose
// wheel you were told to box for counts as called. (0.2.18-0.2.19 held the pit lane's crew-ready byte +0x104
// instead; the 2026-11-23 test showed the car goes into its box whatever that byte says.)
namespace call {
std::atomic<bool> g_called{false};
// 1.0.16: a called stop that's done keeps its call until you've been back on track kKeepCall seconds, so a flashback
// to before the stop finds the crew still ready (1.0.15 dropped the call as the crew finished: the 2026-11-23 log's
// repeated flashbacks gave CREW NOT READY on stops the player had called)
std::atomic<bool> g_called_done{false};
constexpr double kKeepCall = 30.0;
double g_on_track = 0; // flow thread
std::atomic<bool> g_uncalled_stop{false}; // your current stop wasn't called
struct Approach {
    bool active = false;
};
Approach g_a; // game thread

bool race_session()
{
    auto s = swofty::live::session();
    return s && s->type >= 15 && s->type <= 17; // the telemetry session types of a race
}

bool tick(uintptr_t m, uint32_t car, float dt);
bool uncalled_now(uint32_t car, bool *told);
bool engineer_box_call(std::string_view stem);
} // namespace call

// --- 6. Crew speed per stop (0.2.20) -------------------------------------------------------------------------------
// The game rolls each driver's stop time once per session (2026-11-23 test: 2.65 s, 2.65 s, 2.66 s), so a session's
// stops all look the same. The launcher binding Sess_PitStopUpdateJob_Update(job) advances a crew's animation by the
// frame time at job+0x10 (job+0x08 the crew's PitStopInstance), scaled by the crew rate; scaling that frame time per
// stop spreads the stops (stop_times), and setting it to 0 holds the crew still (the uncalled stop). A crew is
// matched to a car when its StartJob sequence starts: the car entering its box at that moment.
namespace crew {
struct Job {
    uintptr_t inst = 0;
    int car = -1;
    float rate = 1, freeze = 0;
    bool garage = false; // the crew's run-out from the garage, held until you have waited in the box (0.2.25)
    bool runout = false; // that run-out, let go: played at the crew's normal pace (1.0.1)
    // a stuck wheel nut (1.0.4): its 60 s struggle runs from s0 for whole repeats of d seconds to end (sequence time);
    // at s0 + len the crew's sequence clock jumps ahead by whole repeats, to the same pose near the end
    bool stuck = false, cut = false, ours = false;
    float s0 = 0, d = 0, end = 0, len = 0;
    int tries = 0; // frames the sequence clock didn't read sanely
    // 1.1.12: a time penalty longer than the stock 10 s wait: the crew are held still for pen_hold more seconds once
    // their sequence clock reaches pen_at (mid-wait in the 10 s penalty sequence)
    float pen_hold = 0, pen_at = 0;
    int pen_tries = 0;
    bool pen_logged = false;
};
// Each stuck nut sequence's struggle window, from tools/make_stuck_nut.py (frames at 30 fps): the pause starts where
// the struggle ends (b) and runs `extra` frames, whole repeats of b - a.
struct Window {
    const char *wheel;
    bool fwa;
    int a, b, extra;
};
// 1.0.6: stuck nuts are on the rear wheels only; the front wheels' "on" files hold the rear stuck nut of the same side
// (the game kept naming the front left mistake), so a "...FLON" sequence has the rear left's window.
constexpr Window kWindows[] = {
    {"flon", false, 65, 125, 1800}, {"fron", false, 75, 124, 1813}, {"rlon", false, 78, 129, 1785},
    {"rron", false, 79, 122, 1806}, {"flon", true, 65, 125, 1800},  {"fron", true, 76, 124, 1824},
    {"rlon", true, 79, 133, 1782},  {"rron", true, 79, 124, 1800},
};
// How long a stuck nut lasts (1.0.17, tilted short): 5 s 60 %, 10 s 25 %, 20 s 10 %, 30 s 4 %, a full minute 1 %. At
// the default 1 % of stops a full minute comes up about once in 10,000 stops, roughly once a decade across the grid.
float stuck_length()
{
    struct { float s; int w; } t[] = {{5, 60}, {10, 25}, {20, 10}, {30, 4}, {60, 1}};
    int r = int(rnd() % 100);
    for (auto &e : t) {
        if (r < e.w)
            return e.s;
        r -= e.w;
    }
    return 5;
}
std::atomic<uintptr_t> g_inst_of[kCars]; // each car's crew instance, from its last StartJob (team-mates share one)
// Every team's crew plays F1InGarageDoIdle when the session loads, and the crews are laid out in garage order: in the
// 2026-11-23 log the crews sorted by address matched the garage slot (live garage / 2) of cars 0, 16 and 21. So your
// crew is the one at your garage slot in that sorted list, even before anyone has stopped (0.2.26). A stop seen with
// another order (a track whose garages run the other way) flips the list.
uintptr_t g_seen[24];
int g_seen_n = 0; // under g_mu

// under g_mu
uintptr_t crew_of_slot(int slot)
{
    if (slot < 0 || g_seen_n == 0)
        return 0;
    uintptr_t sorted[24];
    int n = g_seen_n;
    for (int i = 0; i < n; ++i)
        sorted[i] = g_seen[i];
    std::sort(sorted, sorted + n);
    bool reversed = false;
    for (uint32_t c = 0; c < kCars; ++c) { // check the order against the stops seen
        uintptr_t ci = g_inst_of[c].load();
        auto lc = ci ? swofty::live::car(c) : std::nullopt;
        auto g = lc ? swofty::pitlane::garage(*lc) : std::nullopt;
        if (!ci || !g)
            continue;
        int cs = int(*g) / 2;
        if (cs < n && sorted[cs] != ci && sorted[n - 1 - cs] == ci)
            reversed = true;
    }
    int k = reversed ? n - 1 - slot : slot;
    return k < n ? sorted[k] : 0;
}

// A car's crew: its own last stop's, its team-mate's, or the garage order's. under g_mu
uintptr_t crew_of_car(uint32_t car)
{
    if (uintptr_t i = g_inst_of[car].load())
        return i;
    auto lc = swofty::live::car(car);
    auto g = lc ? swofty::pitlane::garage(*lc) : std::nullopt;
    if (!g)
        return 0;
    int slot = int(*g) / 2;
    for (uint32_t c = 0; c < kCars; ++c) {
        if (c == car)
            continue;
        auto lo = swofty::live::car(c);
        auto go = lo ? swofty::pitlane::garage(*lo) : std::nullopt;
        if (go && int(*go) / 2 == slot)
            if (uintptr_t i = g_inst_of[c].load())
                return i;
    }
    return crew_of_slot(slot);
}
Job g_jobs[16];
std::mutex g_mu;
std::atomic<uint64_t> g_box3_at[kCars]; // when each car began entering its box (status 3)
std::atomic<float> g_extra[kCars];
std::atomic<bool> g_stuck_seq[kCars]; // a rear stuck nut sequence started on this stop (1.0.11: only then a retirement roll)      // seconds the stop was made longer (the stuck nut test allows for it)

float spread_rate(uint32_t car)
{
    // 1.0.15: a choice instead of a % slider. Each stop takes k times the crew's normal time (the game's stock band:
    // ~2.4 s in Driver Career): most in the normal range, some quick, some slow; each part even, so nothing piles up
    // at a limit. The slow side never passes x1.22 (about 3 s): a slower stop is a crew mistake (1.0.13: no
    // "fumbles", 0.2.21-1.0.12 made 4 s stops with no mistake).
    //   default: 70 % normal x0.92-1.08 (2.2-2.6 s), 15 % quick down to x0.75 (1.8 s), 15 % slow up to x1.22
    //   fast:    55 % normal x0.90-1.05, 35 % quick down to x0.70 (1.7 s), 10 % slow up to x1.15
    //   slow:    55 % normal x0.95-1.10, 10 % quick down to x0.80, 35 % slow up to x1.22
    std::string mode_s = stop_times_of(car); // 1.0.42: the car's team on the page, else the setting
    std::string_view mode = mode_s;
    struct Shape { int normal, quick; float nlo, nhi, qlo, shi; };
    Shape sh = mode == "fast" ? Shape{55, 35, 0.90f, 1.05f, 0.70f, 1.15f}
             : mode == "slow" ? Shape{55, 10, 0.95f, 1.10f, 0.80f, 1.22f}
                              : Shape{70, 15, 0.92f, 1.08f, 0.75f, 1.22f};
    auto even = [](float lo, float hi) { return lo + (hi - lo) * float(rnd() % 10001) / 10000.0f; };
    int part = int(rnd() % 100);
    float k = part < sh.normal              ? even(sh.nlo, sh.nhi)
            : part < sh.normal + sh.quick   ? even(sh.qlo, sh.nlo)
                                            : even(sh.nhi, sh.shi);
    return 1.0f / k;
}
} // namespace crew

// A car handed to Terminal Damage: hold it in its box until Terminal Damage's push takes it, or retire it the game's
// way if Terminal Damage doesn't react. Game thread.
void td_tick(uintptr_t m, uint32_t car, float dt)
{
    int ph = g_td[car].load();
    uint32_t status = g_status[car].load();
    uintptr_t rec = 0;
    float timer = 0, limit = 0;
    if (swofty::mem::read(m + kVehicles + car * kStride, rec) && rec && swofty::mem::read(rec + kTimer, timer) &&
        swofty::mem::read(rec + kLimit, limit)) {
        if ((status == kInPitBox || status == kCrewDone) && timer > limit - kMargin)
            write_float(rec + kTimer, std::fmax(0.0f, limit - kMargin));
        if (status == kCrewDone)
            write_float(rec + kReleaseTimer, 0.0f);
    }
    if (ph == td_fallback)
        return;
    g_td_t[car] += dt;
    uint32_t td = td_state();
    if (ph == td_waiting) {
        if (td == TD_LIMPING || td == TD_RETIRING) {
            g_td[car].store(td_handed);
            g_td_t[car] = 0;
            void *sys = g_pit_system.load();
            swofty::log("[immersive-pitstops] car %u: Terminal Damage rates the car broken (state %u); back to its box "
                        "state for the push into the garage", car, td);
            if (td == TD_LIMPING && sys && orig_set_status)
                orig_set_status(sys, uint8_t(car), kInPitBox);
            return;
        }
        if (g_td_t[car] < kTdBroken)
            return;
        swofty::log("[immersive-pitstops] car %u: Terminal Damage didn't rate the car broken in %.0f s (state %u); the "
                    "game's own retirement", car, kTdBroken, td);
    } else { // td_handed
        if (td == TD_RETIRING || td == TD_IN_GARAGE || td == TD_RETIRED) {
            if (td != g_td_seen[car].exchange(td))
                swofty::log("[immersive-pitstops] car %u: Terminal Damage state %u", car, td);
            return;
        }
        if (g_td_t[car] < kTdPush)
            return;
        swofty::log("[immersive-pitstops] car %u: Terminal Damage didn't start its push in %.0f s (state %u); the game's "
                    "own retirement", car, kTdPush, td);
    }
    g_td[car].store(td_fallback);
    iplink::retiring(car, ip_link::retire_stuck_nut);
    if (!post_retired(car)) {
        iplink::not_retired(car);
        swofty::log("[immersive-pitstops] car %u: retirement message could not be sent", car);
    }
}

void hold_tick(float dt);

namespace tyres { void game_tick(); }

void update(void *mgr, float dt)
{
    uintptr_t m = reinterpret_cast<uintptr_t>(mgr);
    loose::game_tick(); // wheel tear-offs asked for on the flow thread
    tyres::game_tick(); // wrong tyres, at the pit lane entry (1.0.38)
    hold_tick(dt);
    if (m && !g_off.load())
        if (auto me = swofty::live::player())
            call::tick(m, uint32_t(me->vehicle), dt);
    if (m && !g_off.load()) {
        int64_t player = -1;
        if (auto me = swofty::live::player())
            player = int64_t(me->vehicle);
        for (uint32_t car = 0; car < kCars; ++car) {
            if (g_td[car].load() != td_none) {
                td_tick(m, car, dt);
                continue;
            }
            Stop &st = g_stops[car];
            uint32_t stop = g_stop[car].load();
            if (st.seen != stop)
                st = Stop{stop};
            uint32_t status = g_status[car].load();
            bool in_box = status == kInPitBox || (st.retired && status == kCrewDone);
            if (!in_box && !(g_retire_now[car].load() && status == kCrewDone))
                continue;
            uintptr_t rec = 0;
            float timer = 0, limit = 0;
            if (!swofty::mem::read(m + kVehicles + car * kStride, rec) || !rec ||
                !swofty::mem::read(rec + kTimer, timer) || !swofty::mem::read(rec + kLimit, limit))
                continue;
            if (st.in_box == 0) {
                st.player = int64_t(car) == player;
                if (bool(pit_log))
                    swofty::log("[immersive-pitstops] car %u in its box%s: failsafe timer %.2f s, limit %.2f s", car,
                                st.player ? " (you)" : "", timer, limit);
            }
            st.in_box += dt;
            // 1.0.9: the safety car parks in "garage 99" and has no live garage: leave it alone (1.0.8 would have turned
            // the hold off for the session when it pulled in)
            {
                uint32_t g = 0;
                if (swofty::mem::read(rec + kGarage, g) && (g & 0xff) == 99)
                    continue;
                if (auto c = swofty::live::car(car); c && swofty::pitlane::safety_car(*c))
                    continue;
            }
            if (!st.checked) {
                if (!check(car, rec, timer, limit)) {
                    off(hold_verifiable() ? "the pit lane record doesn't look like this build's"
                                              : "the launcher can't confirm the pit lane record on this build",
                            car);
                    break;
                }
                st.checked = true;
            }
            if (bool(pit_log) && st.in_box >= st.next_log) {
                swofty::log("[immersive-pitstops] car %u: %.1f s in the box, status %u, failsafe timer %.2f / %.2f%s%s", car,
                            st.in_box, status, timer, limit, st.held ? " (held)" : "", st.retired ? " (retired)" : "");
                st.next_log = st.in_box + 2.0f;
            }
            // the retirement roll, once per stuck stop: when the stop runs past the pit lane's own limit
            // 1.0.11: only a stop whose crew played a rear stuck nut sequence (2026-11-23: an AI front wing change at
            // x0.51 crew speed ran 17.7 s, past the limit, and was retired as a stuck nut)
            if (!st.rolled && timer > limit - kMargin && st.in_box - crew::g_extra[car].load() > limit - kMargin &&
                crew::g_stuck_seq[car].load()) {
                st.rolled = true;
                int chance = retire_pc(car), roll = int(rnd() % 100);
                bool hit = g_status_vtable && roll < chance;
                if (twin::on(car)) { // 1.0.44: McLaren's identical stops: the same retirement
                    twin::Rec tr{};
                    if (twin::get(car, twin::kRetire, tr)) {
                        hit = g_status_vtable && tr.retire;
                        swofty::log("[immersive-pitstops] car %u (McLaren identical stops): retirement %s, as car %d's",
                                    car, tr.retire ? "yes" : "no", tr.by[twin::kRetire]);
                    } else {
                        twin::put(car, twin::kRetire, [&](twin::Rec &r) { r.retire = hit; });
                    }
                }
                g_wants_retire[car].store(hit);
                swofty::log("[immersive-pitstops] car %u: stuck wheel nut (%.1f s in the box); retirement roll %d against "
                            "%d %%: %s", car, st.in_box, roll, chance, hit ? "the car retires when the crew finish" : "it gets fixed");
            }
            if (g_wants_retire[car].load() && !st.retired) {
                if (g_retire_now[car].exchange(false))
                    retire(car, st, "the crew finished");
            }
            // keep a retired car in its box: no failsafe and no release
            if (st.retired) {
                if (timer > limit - kMargin)
                    write_float(rec + kTimer, std::fmax(0.0f, limit - kMargin));
                if (status == kCrewDone)
                    write_float(rec + kReleaseTimer, 0.0f);
                st.since_retire += dt;
                void *sys = g_pit_system.load();
                if (!st.player && !st.to_garage && st.since_retire >= kToGarage && sys && orig_set_status) {
                    st.to_garage = true;
                    swofty::log("[immersive-pitstops] car %u: retired car put in its garage", car);
                    orig_set_status(sys, uint8_t(car), kInGarage);
                }
                continue;
            }
            if (!bool(hold_box) || st.released)
                continue;
            if (st.in_box > float(int(max_hold))) {
                st.released = true;
                swofty::log("[immersive-pitstops] car %u: %d s in the box, the game's failsafe may release it now", car,
                            int(max_hold));
                continue;
            }
            // the pit lane adds dt and compares after this wrap hands over, so keep the timer a margin under the limit
            if (timer > limit - kMargin) {
                if (!write_float(rec + kTimer, std::fmax(0.0f, limit - kMargin))) {
                    off("the failsafe timer can't be written", car);
                    break;
                }
                if (!st.held) {
                    st.held = true;
                    swofty::log("[immersive-pitstops] car %u: holding the failsafe at %.1f s in the box (limit %.2f s); the "
                                "crew finishing ends the stop", car, st.in_box, limit);
                }
            }
        }
    }
    orig_update(mgr, dt);
}

const swofty::detail::mixin reg_update{"Game_PitLane_UpdateMovement", SWOFTY_MIXIN_WRAP, 0, (void *)&update,
                                       (void **)&orig_update};

// Wrong tyres (1.0.37): now and then the crew fit a different compound from the one you picked. Ferrari Mode (Light
// and Full) in a Ferrari: half your stops.
//
// Mapped from the 1.0.34-1.0.36 diagnostics (20261126-083515: stops for Medium, Hard, Inter on Steam 1.0.145). A race
// stop's tyre change is Car_Tyre_ChangeToNextCompound(tyre_component, 0) (a launcher binding, L2), called by the pit
// box about 0.7 s after the car stops (Game_PitLane_ApplyPitstopTyres never ran). The component:
//   +0x9c70 int  the next set's group (the compound: 0 soft, 1 medium, 2 hard, 3 inter, 4 wet), the one you picked
//   +0x9c74 int  the next set's index in that group
//   +0x9c48      the class list's count (5); +0x9c68 the allocation: +0xd8 group count, groups at +0x10 (0x28 each,
//                sets [+0x10, +0x18) of 0x6c bytes: +0 tag, +4 group, +8 index, +9 flags; flags & 9 = damaged or
//                handed back, which the game refuses)
//   +0x9950/+0x9954 the fitted set's group / index, written by the change
//   [+0x20]+0x58 -> +0xe8 byte: the component's car
// 1.0.37 wrote the wrong set there just before the change, and the crew had already brought out the tyres you
// picked (20261126-085248: they swapped as they went on). The crew's tyres are the component's pending models (+0x9920),
// built from +0x9c70 by Game_TyreSystem_ApplyCompoundModels(component) (a launcher binding; the MFD's tyre choice
// writes +0x9c70 and calls it, Game_TyreSystem_HandleTyreSelectionNetMessage). 1.0.38: each car's component is
// remembered from that call and from the changes; when your car enters the pit lane the roll is made, the wrong set
// written and ApplyCompoundModels run, so the crew bring out the wrong tyres. The car's tyres are put back if it leaves
// the pit lane without stopping (a drive-through, a flashback). Unknown component (no call seen yet): the 1.0.37 way.
// The change fits the set named at +0x9c70/+0x9c74. Only a
// group for the current weather is used (clear to overcast: soft, medium, hard; rain: inter, wet), never the one
// you picked, and only an unused-or-usable set of it. Everything is checked first; anything unexpected and the stop
// keeps your tyres.
namespace tyres {
using change_t = uint64_t (*)(void *, uint8_t);
using models_t = void (*)(void *);
change_t orig_change = nullptr;
models_t orig_models = nullptr;
std::atomic<bool> g_rolled[kCars];  // this pit lane visit's roll is done (cleared back on track)
std::atomic<uintptr_t> g_tc[kCars]; // each car's tyre component, once seen
// 1.0.40: every car (AI too). Each car's swap: early 1 asked for at the pit lane entry (the game thread does it),
// 2 written, 3 put back asked for. The sets and the alert are the game thread's.
struct Swap {
    std::atomic<int> early{0};
    int32_t orig_next = -1, orig_index = -1, wrong_next = -1, wrong_index = -1;
    bool boxed = false;
    std::string title, text; // your car's alert, queued at the stop
};
Swap g_swap[kCars];

void queue_alert(Swap &w)
{
    if (!w.title.empty())
        alert_after_release(w.title.c_str(), w.text, 6.0f);
    w.title.clear();
}
const char *const kName[5] = {"Softs", "Mediums", "Hards", "Inters", "Wets"};

std::string hex(uintptr_t a, size_t n)
{
    std::string out;
    char b[4];
    for (size_t i = 0; i < n; ++i) {
        uint8_t v = 0;
        if (!swofty::mem::read(a + i, v))
            return out + "??";
        std::snprintf(b, sizeof b, "%02x", v);
        out += b;
        if (i % 4 == 3 && i + 1 < n)
            out += ' ';
    }
    return out;
}

bool write_int(uintptr_t at, int32_t v)
{
    if (!swofty::mem::readable(at, sizeof v))
        return false;
    __try {
        *reinterpret_cast<volatile int32_t *>(at) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int component_car(uintptr_t tc)
{
    uintptr_t a = 0, b = 0;
    uint8_t v = 0xff;
    if (!swofty::mem::read(tc + 0x20, a) || !a || !swofty::mem::read(a + 0x58, b) || !b || !swofty::mem::read(b + 0xe8, v))
        return -1;
    return v < kCars ? int(v) : -1;
}

int player_car()
{
    auto me = swofty::live::player();
    return me && me->vehicle < kCars ? int(me->vehicle) : -1;
}

// The weather from the telemetry session (0 clear, 1 light cloud, 2 overcast, 3 light rain, 4 heavy rain, 5 storm);
// -1 unknown.
int weather()
{
    SwoftySessionState ss{};
    ss.version = 2;
    if (swofty::telemetry::session(&ss) != swofty::telemetry::Result::ok || ss.weather > 5)
        return -1;
    return int(ss.weather);
}

struct Group {
    uintptr_t sets = 0;
    size_t count = 0;
};

bool group(uintptr_t alloc, int g, Group &out)
{
    uintptr_t grp = alloc + 0x10 + uintptr_t(g) * 0x28, b = 0, e = 0;
    if (!swofty::mem::read(grp + 0x10, b) || !swofty::mem::read(grp + 0x18, e) || !b || e < b || (e - b) % 0x6c ||
        (e - b) / 0x6c > 32)
        return false;
    out.sets = b;
    out.count = size_t((e - b) / 0x6c);
    return true;
}

// 1.1.20: the game's own "may this set be used in this session" (Car_Tyre_IsCompoundAllowed, a launcher binding that
// only reads the set's record). The race strategy lists only the sets that pass it, and a car on a compound with none
// (a practice or qualifying set was fitted) left it an empty list, the likely cause of a crash 5-17 s later
// (F1_25.exe+0x36a1b40, 1.1.19, AI wrong tyres every stop). Not found on this build: only a set tagged for the race or
// with no session tag (0x0f, 0), which the check accepts in every race session.
using allowed_t = bool (*)(const void *);
bool set_allowed(uintptr_t set, int32_t tag)
{
    static allowed_t check = nullptr; // game thread only
    if (!check && swofty::api && swofty::api->resolve)
        check = reinterpret_cast<allowed_t>(swofty::api->resolve("Car_Tyre_IsCompoundAllowed"));
    if (!check) {
        static bool told = false;
        if (!told)
            swofty::log("[immersive-pitstops] wrong tyres: the game's tyre set check isn't found on this build; only "
                        "race sets are used");
        told = true;
        return tag == 0x0f || tag == 0;
    }
    __try {
        return check(reinterpret_cast<const void *>(set));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// A usable set of group g: its record says group g and its own index, it isn't damaged or handed back, and the game
// allows it in this session. A set still new for the race (tag 0x0f or 0) is preferred. -1 none.
int usable_set(const Group &gr, int g, int fitted_group, int fitted_index)
{
    int pick = -1;
    for (size_t k = 0; k < gr.count; ++k) {
        uintptr_t r = gr.sets + k * 0x6c;
        int32_t tag = 0, grp = -1;
        uint8_t idx = 0xff, flags = 0xff;
        if (!swofty::mem::read(r, tag) || !swofty::mem::read(r + 4, grp) || !swofty::mem::read(r + 8, idx) ||
            !swofty::mem::read(r + 9, flags) || grp != g || idx != k || (flags & 9))
            continue;
        if (g == fitted_group && int(k) == fitted_index) // 1.0.39: the set already on the car (20261126-094413)
            continue;
        if (!set_allowed(r, tag))
            continue;
        if (tag == 0x0f || tag == 0)
            return int(k);
        if (pick < 0)
            pick = int(k);
    }
    return pick;
}

bool roll(uintptr_t tc, int car, const char *when)
{
    bool mine = car == player_car();
    bool fer = ::fer(uint32_t(car), cfg::kWrong);      // Ferrari Mode's wrong tyres and a Ferrari, yours or an AI's
    bool misinfo = ::fer(uint32_t(car), cfg::kMisinfo); // Ferrari Mode's "All as planned"
    float chance = mine ? (bool(wrong_tyres_test) ? 100.0f : wrong_pc(uint32_t(car), false))
                        : (bool(ai_wrong_tyres_test) ? 100.0f : wrong_pc(uint32_t(car), true));
    // 1.0.44: McLaren's identical stops: the team-mate's wrong tyres (or none) for this stop number
    bool twin_on = twin::on(uint32_t(car));
    twin::Rec tr{};
    bool copy = twin_on && twin::get(uint32_t(car), twin::kWrong, tr);
    if (copy) {
        swofty::log("[immersive-pitstops] wrong tyres: car %d (McLaren identical stops): %s, as car %d's", car,
                    tr.wrong >= 0 ? "wrong tyres" : "none", tr.by[twin::kWrong]);
        if (tr.wrong < 0)
            return false;
        chance = 100.0f;
    } else if (!(chance > 0.0f)) {
        if (twin_on)
            twin::put(uint32_t(car), twin::kWrong, [](twin::Rec &r) { r.wrong = -1; });
        return false;
    }
    float r = float(rnd() % 10000) / 100.0f;
    if (bool(pit_log))
        swofty::log("[immersive-pitstops] wrong tyres: %s car %d roll %.2f against %.1f %%%s (%s)", mine ? "your" : "AI",
                    car, r, chance, fer ? " (Ferrari Mode)" : "", when);
    if (!(r < chance)) {
        if (twin_on)
            twin::put(uint32_t(car), twin::kWrong, [](twin::Rec &r) { r.wrong = -1; });
        return false;
    }
    int32_t next = -1, index = -1;
    uint64_t classes = 0;
    uintptr_t alloc = 0;
    uint64_t groups = 0;
    if (!swofty::mem::read(tc + 0x9c70, next) || !swofty::mem::read(tc + 0x9c74, index) ||
        !swofty::mem::read(tc + 0x9c48, classes) || !swofty::mem::read(tc + 0x9c68, alloc) || !alloc ||
        !swofty::mem::read(alloc + 0xd8, groups) || classes != 5 || groups != 5 || next < 0 || next > 4) {
        swofty::log("[immersive-pitstops] wrong tyres: car %d's tyre data isn't as expected (next %d/%d, %llu classes, "
                    "allocation %p, %llu groups); the crew fit the right ones",
                    car, next, index, (unsigned long long)classes, reinterpret_cast<void *>(alloc),
                    (unsigned long long)groups);
        return false;
    }
    int32_t fitted_group = -1;
    uint8_t fitted_index = 0xff;
    swofty::mem::read(tc + 0x9950, fitted_group);
    swofty::mem::read(tc + 0x9954, fitted_index);
    int w = weather();
    bool wet = w >= 3 || (w < 0 && next >= 3); // weather unknown: the family you picked
    int lo = wet ? 3 : 0, hi = wet ? 4 : 2;
    int cand[3], n = 0, sets[3];
    if (copy) { // the team-mate's compound, if it's not the one picked already
        lo = hi = tr.wrong;
        if (tr.wrong == next) {
            swofty::log("[immersive-pitstops] wrong tyres: car %d already picked %s, the compound car %d got", car,
                        kName[next], tr.by[twin::kWrong]);
            return false;
        }
    }
    for (int g = lo; g <= hi; ++g) {
        Group gr;
        if (g == next || !group(alloc, g, gr))
            continue;
        int k = usable_set(gr, g, fitted_group, fitted_index);
        if (k >= 0)
            cand[n] = g, sets[n] = k, ++n;
    }
    if (!n) {
        swofty::log("[immersive-pitstops] wrong tyres: car %d, no other usable %s set (weather %d, you picked %s); the "
                    "crew fit the right ones", car, wet ? "wet weather" : "dry", w, kName[next]);
        return false;
    }
    int c = int(rnd() % uint32_t(n));
    if (!write_int(tc + 0x9c74, sets[c]) || !write_int(tc + 0x9c70, cand[c])) {
        write_int(tc + 0x9c70, next);
        write_int(tc + 0x9c74, index);
        swofty::log("[immersive-pitstops] wrong tyres: car %d's next set can't be written; the crew fit the right ones",
                    car);
        return false;
    }
    if (twin_on && !copy)
        twin::put(uint32_t(car), twin::kWrong, [&](twin::Rec &r) { r.wrong = cand[c]; });
    Swap &sw = g_swap[car];
    sw.orig_next = next, sw.orig_index = index, sw.wrong_next = cand[c], sw.wrong_index = sets[c];
    swofty::log("[immersive-pitstops] wrong tyres: %s car %d picked %s (set %d), the crew fit %s (set %d); weather %d%s "
                "(%s)", mine ? "your" : "AI", car, kName[next], index, kName[cand[c]], sets[c], w,
                fer ? ", Ferrari Mode" : "", when);
    if (!mine)
        return true; // no alert for an AI car
    char text[96];
    if (misinfo)
        std::snprintf(text, sizeof text, "%s fitted. All as planned", kName[cand[c]]);
    else
        std::snprintf(text, sizeof text, "The crew fitted %s, not %s", kName[cand[c]], kName[next]);
    sw.title = misinfo ? "TYRES" : "WRONG TYRES"; // shown once the car has stopped (see change())
    sw.text = text;
    return true;
}

// Game_TyreSystem_ApplyCompoundModels isn't a binding on this launcher, so it's found from the one that is: in
// Car_Tyre_ChangeToNextCompound the call at +0x1b2 is TyreComponent::activateTyreCompounds (the launcher's RE notes:
// 0x142e941f2 in 0x142e94040, the same code on Steam 1.0.145), and that calls ApplyCompoundModels 0x690 bytes past its
// own start (0x142e96390 -> 0x142e96a20). Both are checked; anything else and the crew keep the 1.0.37 way.
models_t find_models()
{
    uintptr_t change = swofty::api && swofty::api->resolve
                           ? uintptr_t(swofty::api->resolve("Car_Tyre_ChangeToNextCompound"))
                           : 0;
    uint8_t op = 0;
    if (!change || !swofty::mem::read(change + 0x1b2, op) || op != 0xE8) {
        swofty::log("[immersive-pitstops] wrong tyres: the crew's tyre models call isn't where expected (change %p, op "
                    "%02x); wrong tyres are fitted in the box", reinterpret_cast<void *>(change), op);
        return nullptr;
    }
    uintptr_t act = change + 0x1b2 + 5 + int64_t(rel32(change + 0x1b3));
    for (uintptr_t c = act; c < act + 0x400; ++c) {
        if (!swofty::mem::read(c, op) || op != 0xE8)
            continue;
        uintptr_t t = c + 5 + int64_t(rel32(c + 1));
        if (t == act + 0x690) {
            swofty::log("[immersive-pitstops] wrong tyres: the crew's tyre models call found (%p, from %p)",
                        reinterpret_cast<void *>(t), reinterpret_cast<void *>(act));
            return reinterpret_cast<models_t>(t);
        }
    }
    swofty::log("[immersive-pitstops] wrong tyres: the crew's tyre models call not found from %p; wrong tyres are "
                "fitted in the box", reinterpret_cast<void *>(act));
    return nullptr;
}

// (1.0.38's diagnostic, 20261126-094413: [[component+0x20]+0x58] is the car's handle, and neither holds the component.)

// 1.0.39: Car_Tyre_SetWearFactor(component, apply_set, force) (a launcher binding) applies a car's fitted set; it's
// wrapped to learn each car's component before its first stop, for the pit lane entry swap.
using wear_t = void (*)(void *, bool, uint16_t);
wear_t orig_wear = nullptr;
void wear(void *p, bool apply_set, uint16_t force)
{
    if (p) {
        uintptr_t tc = reinterpret_cast<uintptr_t>(p);
        int car = component_car(tc);
        if (car >= 0 && g_tc[car].exchange(tc) != tc && bool(pit_log))
            swofty::log("[immersive-pitstops] wrong tyres: car %d's tyre data seen (%p, the fitted set applied)", car, p);
    }
    orig_wear(p, apply_set, force);
}

// Game thread, from the pit lane update: each car's pit lane entry swap, or putting its tyres back.
void game_tick()
{
    for (int car = 0; car < int(kCars); ++car) {
        Swap &w = g_swap[car];
        int e = w.early.load();
        if (e != 1 && e != 3)
            continue;
        uintptr_t tc = g_tc[car].load();
        if (!tc || component_car(tc) != car || !orig_models) {
            w.early.store(0);
            continue;
        }
        if (e == 1) {
            if (roll(tc, car, "pit lane entry")) {
                w.early.store(2);
                // the crew's tyres, from the wrong set: the call shows the models of the refs it has, then
                // re-resolves them from +0x9c70 (the RE notes), so it runs twice
                orig_models(reinterpret_cast<void *>(tc));
                orig_models(reinterpret_cast<void *>(tc));
            } else {
                w.early.store(0);
            }
            continue;
        }
        // put back: only if the wrong set is still the next one
        int32_t next = -1, index = -1;
        if (swofty::mem::read(tc + 0x9c70, next) && swofty::mem::read(tc + 0x9c74, index) && next == w.wrong_next &&
            index == w.wrong_index && write_int(tc + 0x9c74, w.orig_index) && write_int(tc + 0x9c70, w.orig_next)) {
            orig_models(reinterpret_cast<void *>(tc));
            orig_models(reinterpret_cast<void *>(tc));
            swofty::log("[immersive-pitstops] wrong tyres: car %d left the pit lane without stopping; %s (set %d) put "
                        "back", car, kName[w.orig_next], w.orig_index);
        }
        w.title.clear();
        w.early.store(0);
    }
}

uint64_t change(void *p, uint8_t pit)
{
    uintptr_t tc = reinterpret_cast<uintptr_t>(p);
    int car = component_car(tc);
    if (car >= 0)
        g_tc[car].store(tc);
    // a race stop, in the box
    if (car >= 0 && call::race_session() && g_status[car].load() == kInPitBox) {
        Swap &w = g_swap[car];
        if (bool(pit_log) && car == player_car())
            swofty::log("[immersive-pitstops] wrong tyres: car %d's tyre change (pit flag %u): +9c70 %s, +9950 %s", car,
                        pit, hex(tc + 0x9c70, 8).c_str(), hex(tc + 0x9950, 8).c_str());
        w.boxed = true;
        if (w.early.load() == 2) {
            // the pit lane entry's swap: still the next set? (an AI's strategy may pick its tyres again)
            int32_t next = -1, index = -1;
            if (swofty::mem::read(tc + 0x9c70, next) && swofty::mem::read(tc + 0x9c74, index) &&
                (next != w.wrong_next || index != w.wrong_index)) {
                write_int(tc + 0x9c74, w.wrong_index);
                write_int(tc + 0x9c70, w.wrong_next);
                swofty::log("[immersive-pitstops] wrong tyres: car %d's next set was changed to %d/%d in the pit lane; "
                            "%s (set %d) written again", car, next, index, kName[w.wrong_next], w.wrong_index);
            }
            w.early.store(0);
            queue_alert(w);
        } else if (!g_rolled[car].exchange(true)) {
            if (roll(tc, car, "in the box"))
                queue_alert(g_swap[car]);
        }
    }
    return orig_change(p, pit);
}

// session.pit (game thread): a car entering the pit lane asks for its roll; back on track without a stop puts its
// tyres back; back on track ends the visit
void on_status(uint32_t car, uint32_t status)
{
    if (car >= kCars)
        return;
    Swap &w = g_swap[car];
    if ((status == 2 || status == 3) && !g_rolled[car].exchange(true) && call::race_session()) {
        w.boxed = false;
        if (g_tc[car].load()) {
            w.early.store(1);
        } else {
            g_rolled[car].store(false); // no component yet: roll in the box
            if (bool(pit_log))
                swofty::log("[immersive-pitstops] wrong tyres: car %u's tyre data not seen yet; rolling in the box", car);
        }
    } else if (status == 0 || status == 1) {
        if (w.early.load() == 2)
            w.early.store(w.boxed ? 0 : 3);
        g_rolled[car].store(false);
    }
}
} // namespace tyres

const swofty::detail::mixin reg_tyre_change{"Car_Tyre_ChangeToNextCompound", SWOFTY_MIXIN_WRAP, 0,
                                            (void *)&tyres::change, (void **)&tyres::orig_change};
const swofty::detail::mixin reg_tyre_wear{"Car_Tyre_SetWearFactor", SWOFTY_MIXIN_WRAP, 0, (void *)&tyres::wear,
                                          (void **)&tyres::orig_wear};


// 1.1.12: time penalties served at the next pit stop, as in real F1, for every car in races.
// The game only serves its stop-go in the pits; time penalties go into the car's total and are added to its race time.
// Each car's total is a double kept as two qwords XORed together at +0x38 / +0x40 of its SessionVehicleEntry (the
// SessionSystem's entry list at +0x148 / +0x150, entry byte +0 = vehicle; the launcher's live_layout.hpp). The
// SessionSystem is the rule manager's +0x1c68 (the launcher's notes on k_Live_SessionSystemKey), and the rule manager
// is the first argument of Sess_Issue_TimePenalty, which every time penalty goes through (wrapped below).
// At a car's stop, when its total is above zero, the crew's StartJob sequence is swapped for the game's own penalty
// version of the same stop ("...5SP" / "...10SP": the crew wait, then do the stop). Longer than 10 s: the 10 s version,
// and the crew are held still mid-wait for the rest (job_update). When the crew finish, the served seconds are taken
// off the total, so they aren't added again at the end. Our own offsets: every read is checked, and the total read
// must match the launcher's live value before anything is written.
namespace penalty {
std::atomic<uintptr_t> g_rules{0};       // the rule manager, from the last Sess_Issue_TimePenalty
std::atomic<float> g_served[kCars];      // seconds this stop serves, taken off when the crew finish
std::atomic<float> g_extra[kCars];       // seconds held past the 10 s wait, picked up by the crew's job
std::string g_name[kCars];               // the swapped sequence name (kept alive for the game's lookup)

uintptr_t entry_of(uint32_t car)
{
    uintptr_t rules = g_rules.load(), sess = 0, v[2] = {};
    if (!rules || !swofty::mem::read(rules + 0x1c68, sess) || !sess || (sess & 7) ||
        !swofty::mem::read(sess + 0x148, v[0]) || !swofty::mem::read(sess + 0x150, v[1]) || !v[0] || v[1] <= v[0] ||
        (v[1] - v[0]) % 8 || (v[1] - v[0]) / 8 > 64)
        return 0;
    for (uintptr_t at = v[0]; at < v[1]; at += 8) {
        uintptr_t p = 0;
        uint8_t veh = 0xff;
        if (swofty::mem::read(at, p) && p && !(p & 7) && swofty::mem::read(p, veh) && veh == car)
            return p;
    }
    return 0;
}

// The car's total in seconds, or -1 when it can't be read or doesn't match the launcher's live value. 1.1.15: the
// launcher's sessions::time_penalty first (launcher 1.12.10+, the same entry field, kept up to date by Swofty); our
// own read of the entry is the fallback for an older launcher.
double total(uint32_t car, uintptr_t *entry = nullptr, bool check = true)
{
    if (auto t = swofty::sessions::time_penalty(swofty::cars::live::Car(car)); t && std::isfinite(*t) && *t >= 0.0) {
        if (entry)
            *entry = 1; // the launcher's: set_total writes through it too
        return *t;
    }
    uintptr_t p = entry_of(car);
    uint64_t a = 0, b = 0;
    if (!p || !swofty::mem::read(p + 0x38, a) || !swofty::mem::read(p + 0x40, b))
        return -1;
    uint64_t bits = a ^ b;
    double d;
    std::memcpy(&d, &bits, sizeof d);
    if (!std::isfinite(d) || d < 0.0 || d > 3600.0)
        return -1;
    if (auto c = swofty::live::car(car); check && c && swofty::live::has(*c, SWOFTY_LIVE_HAVE_PENALTIES) &&
                                         std::fabs(double(c->time_penalty_s) - d) > 0.6)
        return -1;
    if (entry)
        *entry = p;
    return d;
}

// 1.1.15: through the launcher's sessions::set_time_penalty when total() read it there (p == 1), else our own write.
// Either way only the total: the penalty log records the results add up are cut by take_log below.
bool set_total(uint32_t car, uintptr_t p, double d)
{
    if (p == 1)
        return swofty::sessions::set_time_penalty(swofty::cars::live::Car(car), d) == swofty::sessions::Result::ok;
    uint64_t a = 0, bits;
    std::memcpy(&bits, &d, sizeof bits);
    if (!swofty::mem::read(p + 0x38, a) || !swofty::mem::readable(p + 0x40, 8))
        return false;
    __try {
        *reinterpret_cast<volatile uint64_t *>(p + 0x40) = a ^ bits;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// 1.1.13: the game's penalty log ([rules+0x1c50]; records +0x48..+0x50, 0x30 apart: +8 car, +9 kind (4 = time
// penalty), +0xc seconds) keeps every penalty's seconds; the game takes a record's seconds off the total when it
// rescinds one (0x143567700). 1.1.12 test: the served time was off the total (tower) but still added at the end, so
// the served seconds come off the car's time penalty records too, oldest first (confirmed in game: the results sum these records).
bool log_vec(uintptr_t v[2])
{
    uintptr_t rules = g_rules.load(), lg = 0;
    return rules && swofty::mem::read(rules + 0x1c50, lg) && lg && !(lg & 7) && swofty::mem::read(lg + 0x48, v[0]) &&
           swofty::mem::read(lg + 0x50, v[1]) && v[0] && v[1] >= v[0] && (v[1] - v[0]) % 0x30 == 0 &&
           (v[1] - v[0]) / 0x30 <= 2048;
}

// The seconds in the car's time penalty records (kind 4), -1 when the log can't be read.
double log_seconds(uint32_t car, int *count = nullptr)
{
    uintptr_t v[2] = {};
    if (!log_vec(v))
        return -1;
    double sum = 0;
    int n = 0;
    for (uintptr_t r = v[0]; r < v[1]; r += 0x30) {
        uint8_t veh = 0xff, kind = 0;
        int32_t s = 0;
        if (swofty::mem::read(r + 8, veh) && veh == car && swofty::mem::read(r + 9, kind) && kind == 4 &&
            swofty::mem::read(r + 0xc, s) && s > 0 && s < 3600) {
            sum += s;
            ++n;
        }
    }
    if (count)
        *count = n;
    return sum;
}

// Takes s seconds off the car's time penalty records, oldest first; returns the seconds taken.
double take_log(uint32_t car, double s)
{
    uintptr_t v[2] = {};
    if (!log_vec(v))
        return 0;
    double taken = 0;
    for (uintptr_t r = v[0]; r < v[1] && s - taken >= 0.5; r += 0x30) {
        uint8_t veh = 0xff, kind = 0;
        int32_t sec = 0;
        if (!swofty::mem::read(r + 8, veh) || veh != car || !swofty::mem::read(r + 9, kind) || kind != 4 ||
            !swofty::mem::read(r + 0xc, sec) || sec <= 0 || sec >= 3600)
            continue;
        int32_t cut = std::min(sec, int32_t(s - taken + 0.5));
        __try {
            *reinterpret_cast<volatile int32_t *>(r + 0xc) = sec - cut;
            taken += cut;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            break;
        }
    }
    return taken;
}

void (*orig_issue)(void *, uint8_t *, uint32_t, uint32_t) = nullptr;
void issue(void *rules, uint8_t *incident, uint32_t reason, uint32_t seconds)
{
    if (rules)
        g_rules.store(reinterpret_cast<uintptr_t>(rules));
    uint8_t car = 0xff;
    if (incident)
        swofty::mem::read(reinterpret_cast<uintptr_t>(incident), car);
    orig_issue(rules, incident, reason, seconds);
    if (car < kCars)
        swofty::log("[immersive-pitstops] car %u: %u s time penalty (reason %u); total now %.1f s, %.0f s in the penalty "
                    "log", car, seconds, reason & 0xff, total(car, nullptr, false), log_seconds(car));
}

// At a crew sequence's start: swaps the name for the penalty version when the car has time to serve. Returns true
// when it did (no stuck wheel nut on this stop then).
bool begin(int car, std::string &n, void *&a2, bool hold_can)
{
    if (car < 0 || uint32_t(car) >= kCars || !cfg::serve_penalties() || !call::race_session())
        return false;
    std::string lower = n;
    for (char &c : lower)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    bool start = lower.rfind("f1startjob", 0) == 0, complete = lower.rfind("f1jobcomplete", 0) == 0;
    if (!start && !complete)
        return false;
    if (lower.size() > 2 && lower.compare(lower.size() - 2, 2, "sp") == 0) {
        // the game's own penalty stop (its stop-go): 1.1.13: the car's time penalties are served on top of it, the crew
        // held mid-wait for them (1.1.12 test: the stop-go's 10 s only, the time penalty still added at the end)
        double p = start ? total(uint32_t(car)) : -1;
        if (p < 0.5)
            return false;
        if (!hold_can) {
            swofty::log("[immersive-pitstops] car %d: %.0f s time penalty not served with its stop-go (the box hold can't "
                        "run on this build)", car, p);
            return false;
        }
        g_served[car].store(float(p));
        g_extra[car].store(float(p));
        swofty::log("[immersive-pitstops] car %d: stop-go (%s), serving its %.0f s time penalty on top, held mid-wait", car,
                    n.c_str(), p);
        return true;
    }
    std::string raw;
    if (!swofty::mem::c_string(reinterpret_cast<uintptr_t>(a2), raw, 160) || raw != n)
        return false; // only a name passed directly can be swapped
    double p = total(uint32_t(car));
    if (p < 0.5)
        return false;
    int base = p <= 7.5 ? 5 : 10;
    if (base == 10 && !hold_can) { // the pit lane's own limit would release the car mid-wait
        swofty::log("[immersive-pitstops] car %d: %.0f s penalty not served (the box hold can't run on this build); "
                    "it is added to the race time", car, p);
        return false;
    }
    float extra = start && base == 10 && p > 10.5 ? float(p - 10.0) : 0.0f;
    float served = base == 5 || start ? float(p) : 10.0f;
    g_name[car] = n + (base == 5 ? "5SP" : "10SP");
    a2 = const_cast<char *>(g_name[car].c_str());
    g_served[car].store(served);
    g_extra[car].store(extra);
    swofty::log("[immersive-pitstops] car %d: serving %.0f s of its %.0f s time penalty at this stop (%s%s)", car,
                served, p, g_name[car].c_str(), extra > 0 ? ", held longer mid-wait" : "");
    n = g_name[car];
    return true;
}

// 1.1.16: an AI car whose crew aren't ready (ai_crew_late): its StartJob is swapped for the 5SP version, the game's
// 5 s stop-go wait, as for a 5 s penalty. Nothing is served or taken off. Races only, never your car.
bool ai_wait(int car, std::string &n, void *&a2)
{
    if (car < 0 || uint32_t(car) >= kCars || !call::race_session())
        return false;
    auto me = swofty::live::player();
    if (!me || me->vehicle == uint32_t(car))
        return false;
    std::string lower = n;
    for (char &c : lower)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    if (lower.rfind("f1startjob", 0) != 0 || (lower.size() > 2 && lower.compare(lower.size() - 2, 2, "sp") == 0))
        return false;
    std::string raw;
    if (!swofty::mem::c_string(reinterpret_cast<uintptr_t>(a2), raw, 160) || raw != n)
        return false; // only a name passed directly can be swapped
    if (!ai_crew_late(uint32_t(car)))
        return false;
    g_name[car] = n + "5SP";
    a2 = const_cast<char *>(g_name[car].c_str());
    swofty::log("[immersive-pitstops] car %d: the crew weren't ready (%s): a 5 s wait at the car first (%s)", car,
                cfg::team(uint32_t(car)).crew == 3 ? "never ready" : "ready when called, 20 % not ready",
                g_name[car].c_str());
    n = g_name[car];
    return true;
}

// The crew finished: take the served seconds off the car's total.
void finish(uint32_t car)
{
    float s = car < kCars ? g_served[car].exchange(0.0f) : 0.0f;
    if (s <= 0)
        return;
    uintptr_t p = 0;
    double d = total(car, &p);
    if (d < 0 || !p) {
        swofty::log("[immersive-pitstops] car %u: served %.0f s, but its penalty total can't be read; left as it is", car,
                    s);
        return;
    }
    double left = std::max(0.0, d - double(s));
    bool ok = set_total(car, p, left);
    double before = log_seconds(car), taken = ok ? take_log(car, s) : 0;
    swofty::log("[immersive-pitstops] car %u: %.0f s penalty served; total %.1f -> %.1f s%s; penalty log %.0f -> %.0f s",
                car, s, d, left, ok ? "" : " (write failed)", before, before - taken);
    auto me = swofty::live::player();
    if (ok && me && me->vehicle == car)
        alert_after_release("PENALTY SERVED", std::to_string(int(s + 0.5f)) + " second penalty served at your stop", 6.0f);
}

void clear(uint32_t car)
{
    if (car < kCars) {
        g_served[car].store(0.0f);
        g_extra[car].store(0.0f);
    }
}
} // namespace penalty

const swofty::detail::mixin reg_issue_time{"Sess_Issue_TimePenalty", SWOFTY_MIXIN_WRAP, 0, (void *)&penalty::issue,
                                           (void **)&penalty::orig_issue};

// Diagnostic (0.2.4, with pit_log): the name of every crew sequence a pit stop plays, to find which versions the
// AI's ~10 s mistake stops use (0.2.3 test). PitStopInstance::playSequence (launcher binding
// Game_PitStopInstance_PlaySequence, address only, 2 arguments per the RE notes; the game itself logs "playSequence
// %d %s") is passed straight through; its second argument is read, guarded, as a name or a pointer to one.
uint64_t (*orig_play)(void *, void *, void *, void *) = nullptr;
std::atomic<int> g_play_logged{0};

std::string seq_name(uintptr_t p)
{
    std::string s;
    if (p && swofty::mem::c_string(p, s, 160) && s.size() >= 4 && swofty::mem::printable_utf8(s))
        return s;
    uintptr_t q = 0;
    for (uintptr_t off : {uintptr_t(0), uintptr_t(8), uintptr_t(0x10)})
        if (p && swofty::mem::read(p + off, q) && q && swofty::mem::c_string(q, s, 160) && s.size() >= 4 &&
            swofty::mem::printable_utf8(s))
            return s + (off ? " (at +" + std::to_string(off) + ")" : " (via pointer)");
    return {};
}

uint64_t play_seq(void *inst, void *a2, void *a3, void *a4)
{
    std::string n = seq_name(reinterpret_cast<uintptr_t>(a2));
    if (n.empty())
        n = seq_name(reinterpret_cast<uintptr_t>(a3));
    // 0.2.24 test: with the call-out held back, the crew still played F1InGarageToReady (the run-out) ~8 s before the
    // car reached its box; something else calls them too. While your hold is on, your crew's run-out is held at its
    // first frame, in the garage. Your crew: the instance of your last StartJob, or, before your first stop, the one
    // starting its run-out while yours is the only car in the pit lane.
    static std::atomic<uint64_t> s_init_at{0};
    if (n.size() >= 13 && _strnicmp(n.c_str(), "pitinitialise", 13) == 0) { // the crews are set up: a new list
        uint64_t now = GetTickCount64();
        if (now - s_init_at.exchange(now) > 3000) {
            std::lock_guard<std::mutex> lk(crew::g_mu);
            crew::g_seen_n = 0;
        }
    }
    if (n.size() >= 16 && _strnicmp(n.c_str(), "f1ingaragedoidle", 16) == 0) {
        std::lock_guard<std::mutex> lk(crew::g_mu);
        bool have = false;
        for (int i = 0; i < crew::g_seen_n; ++i)
            have = have || crew::g_seen[i] == uintptr_t(inst);
        if (!have && crew::g_seen_n < 24)
            crew::g_seen[crew::g_seen_n++] = uintptr_t(inst);
    }
    if (hold::g_held.load() && n.size() >= 17 && _strnicmp(n.c_str(), "f1ingaragetoready", 17) == 0) {
        auto me = swofty::live::player();
        if (me && me->vehicle < kCars) {
            uint32_t p = me->vehicle;
            uintptr_t known = crew::g_inst_of[p].load();
            int slot = -1;
            if (auto lc = swofty::live::car(p))
                if (auto g = swofty::pitlane::garage(*lc))
                    slot = int(*g) / 2;
            for (uint32_t c = 0; !known && c < kCars && slot >= 0; ++c) { // your team-mate's last stop
                auto lc = swofty::live::car(c);
                auto g = lc ? swofty::pitlane::garage(*lc) : std::nullopt;
                if (c != p && g && int(*g) / 2 == slot)
                    known = crew::g_inst_of[c].load();
            }
            if (!known) {
                std::lock_guard<std::mutex> lk(crew::g_mu);
                known = crew::crew_of_slot(slot);
            }
            bool alone = true;
            for (uint32_t c = 0; c < kCars; ++c)
                if (c != p && (g_status[c].load() == 2 || g_status[c].load() == 3))
                    alone = false;
            bool mine = known ? known == uintptr_t(inst) : alone;
            if (mine) {
                std::lock_guard<std::mutex> lk(crew::g_mu);
                crew::Job *slot = nullptr;
                for (auto &j : crew::g_jobs)
                    if (j.inst == uintptr_t(inst))
                        slot = &j;
                for (auto &j : crew::g_jobs)
                    if (!slot && (j.inst == 0 || j.car < 0))
                        slot = &j;
                if (slot) {
                    *slot = crew::Job{uintptr_t(inst), int(p), 1.0f, 1e9f, true};
                    hold::g_garage_inst.store(uintptr_t(inst));
                    hold::g_garage_used.store(true);
                    // the wait in the box and the run-out: not a stuck wheel nut
                    crew::g_extra[p].store(float(int(uncalled_delay)) + 5.0f);
                }
            }
            swofty::log("[immersive-pitstops] car %u's crew start their run-out (%s)%s", p, n.c_str(),
                        mine ? ": held in the garage" : known ? ": another team's crew" : ": not sure it's yours (other cars in the lane), not held");
        }
    }
    if (n.size() >= 10 && _strnicmp(n.c_str(), "f1startjob", 10) == 0) { // a stop begins: which car, how fast
        int car = -1;
        uint64_t best = 0, now = GetTickCount64();
        {
            // 0.2.27: by the crew first (2026-11-23: your held crew's start came 0.6 s after car 16 began entering its
            // box, and was matched to car 16), then the car that most recently began entering its box
            std::lock_guard<std::mutex> lk(crew::g_mu);
            for (uint32_t c = 0; c < kCars && car < 0; ++c) {
                uint32_t st = g_status[c].load();
                if ((st == 3 || st == 4) && crew::crew_of_car(c) == uintptr_t(inst))
                    car = int(c);
            }
        }
        for (uint32_t c = 0; c < kCars && car < 0; ++c) {
            uint32_t st = g_status[c].load();
            uint64_t at = crew::g_box3_at[c].load();
            if ((st == 3 || st == 4) && at && at + 15000 > now && at > best)
                best = at;
        }
        for (uint32_t c = 0; c < kCars && car < 0 && best; ++c)
            if (crew::g_box3_at[c].load() == best)
                car = int(c);
        // 1.0.13: the plugin's own stuck wheel nut. The game's crew mistake chance never gave the addon control (no
        // mistakes in ~160 stops below 100 %), so at a normal stop's start the plugin rolls stuck_chance itself and, on
        // a hit, hands the game a rear wheel's "wheel on" sequence (the 60 s stuck nut in erp/) instead: the name
        // passed to PitStopInstance::playSequence is what it looks up (0x1403b3777 calls the lookup with it).
        bool ours = false;
        bool is_ferrari = car >= 0 && fer(uint32_t(car), cfg::kStuckLoose);
        int stuck_pc = car >= 0 ? int(::stuck_pc(uint32_t(car)) + 0.5f) : 0; // 1.0.42: per team
        // 1.0.8: only while the box hold can run (a long stuck nut needs it; without it the pit lane would release the
        // car mid-animation at ~20 s): off for the session when the pit lane record can't be confirmed (EA app)
        bool hold_can = car >= 0 && hold_ok();
        // 1.1.12: a time penalty to serve: the penalty version of this stop, and no stuck wheel nut on it
        bool pen = penalty::begin(car, n, a2, hold_can);
        // 1.1.16: an AI crew not ready: the 5 s stop-go wait at the car first (no stuck wheel nut on this stop)
        bool late = !pen && penalty::ai_wait(car, n, a2);
        if (pen || late)
            stuck_pc = 0;
        if (car >= 0 && stuck_pc > 0 && !hold_can) {
            static std::atomic<bool> s_told{false};
            if (!s_told.exchange(true))
                swofty::log("[immersive-pitstops] stuck wheel nuts off: the box hold can't run on this build");
            stuck_pc = 0;
        }
        // 1.0.44: McLaren's identical stops: the team-mate's stuck wheel nut (or none) for this stop number
        bool twin_on = car >= 0 && twin::on(uint32_t(car));
        twin::Rec tr{};
        bool copy = twin_on && hold_can && twin::get(uint32_t(car), twin::kStuck, tr);
        static const char kRL[] = "F1StartJobDoStandardStopRLON";
        static const char kRR[] = "F1StartJobDoStandardStopRRON";
        int twin_stuck = 0;
        float stuck_len = 0;
        if (pen && copy)
            swofty::log("[immersive-pitstops] car %d (McLaren identical stops): serving a penalty, so no stuck wheel nut "
                        "to copy", car);
        if (car >= 0 && !pen && (stuck_pc > 0 || copy)) {
            std::string lower = n, raw;
            for (char &c : lower)
                c = char(std::tolower(static_cast<unsigned char>(c)));
            const std::string stem = "f1startjobdostandardstop";
            bool normal = lower.compare(0, stem.size(), stem) == 0 &&
                          (lower.size() == stem.size() || lower.substr(stem.size()) == "258" ||
                           lower.substr(stem.size()) == "21");
            bool direct = swofty::mem::c_string(reinterpret_cast<uintptr_t>(a2), raw, 160) && raw == n;
            int roll = int(rnd() % 10000);
            if (is_ferrari)
                swofty::log("[immersive-pitstops] car %d (Ferrari Mode): %s, stuck nut roll %.2f against %d %%", car,
                            n.c_str(), roll / 100.0, stuck_pc);
            bool hit = copy ? tr.stuck > 0 : roll < stuck_pc * 100;
            const char *pick = copy ? (tr.stuck == 2 ? kRR : kRL) : rnd() % 2 ? kRR : kRL;
            if (copy)
                swofty::log("[immersive-pitstops] car %d (McLaren identical stops, stop %d): %s, as car %d's", car,
                            twin::number(uint32_t(car)), tr.stuck ? "a stuck wheel nut" : "no stuck wheel nut",
                            tr.by[twin::kStuck]);
            if (hit && !(normal && direct)) {
                if (copy)
                    swofty::log("[immersive-pitstops] car %d: not a normal stop (%s), so no stuck wheel nut to copy", car,
                                n.c_str());
                hit = false;
            }
            if (hit) {
                stuck_len = copy && tr.len > 0 ? tr.len : crew::stuck_length();
                twin_stuck = pick == kRR ? 2 : 1;
                a2 = const_cast<char *>(pick);
                n = pick;
                ours = true;
                auto me = swofty::live::player();
                if (me && int(me->vehicle) == car)
                    alert_after_release("STUCK WHEEL NUT", "A wheel nut stuck on your stop", 6.0f);
            }
        }
        if (twin_on && !copy)
            twin::put(uint32_t(car), twin::kStuck, [&](twin::Rec &r) {
                r.stuck = twin_stuck;
                r.len = stuck_len;
            });
        if (car >= 0) {
            auto me = swofty::live::player();
            bool mine = me && int(me->vehicle) == car;
            // uncalled: the crew's start is held at its first frame for the delay. With the garage hold (0.2.24) the crew
            // are still in the garage then (the pit lane brings the car into its box and starts the crew's sequence
            // without waiting for them: 0.2.23 test), so they stay there until the call-out goes with the unfreeze.
            // 0.2.28: no freeze when the crew were already held in the garage for this stop (0.2.27 froze them again at
            // the car: they ran out and stood still for the delay a second time)
            bool uncalled = mine && call::g_uncalled_stop.exchange(false);
            bool in_garage = mine && hold::g_garage_used.exchange(false);
            float freeze = uncalled && !in_garage ? float(int(uncalled_delay)) : 0.0f;
            float rate = crew::spread_rate(uint32_t(car));
            if (twin_on) { // 1.0.44: McLaren's identical stops: the same crew speed
                twin::Rec rr{};
                if (twin::get(uint32_t(car), twin::kRate, rr)) {
                    rate = rr.rate;
                    swofty::log("[immersive-pitstops] car %d (McLaren identical stops, stop %d): crew speed x%.2f, as car "
                                "%d's", car, twin::number(uint32_t(car)), 1.0f / rate, rr.by[twin::kRate]);
                } else {
                    twin::put(uint32_t(car), twin::kRate, [&](twin::Rec &r) { r.rate = rate; });
                }
            }
            {
                std::lock_guard<std::mutex> lk(crew::g_mu);
                crew::Job *slot = nullptr;
                for (auto &j : crew::g_jobs)
                    if (j.inst == uintptr_t(inst))
                        slot = &j;
                for (auto &j : crew::g_jobs)
                    if (!slot && (j.inst == 0 || j.car < 0))
                        slot = &j;
                if (slot) {
                    *slot = crew::Job{uintptr_t(inst), car, rate, freeze};
                    if (pen) { // 1.1.12: the rest of a penalty past the 10 s wait, held mid-wait (frame 170 of ~340)
                        slot->pen_hold = penalty::g_extra[car].exchange(0.0f);
                        slot->pen_at = 170.0f / 30.0f;
                    }
                    // a stuck nut sequence ("...ON"): roll its length
                    std::string lower = n;
                    for (char &c : lower)
                        c = char(std::tolower(static_cast<unsigned char>(c)));
                    for (auto &w : crew::kWindows) {
                        // rear wheels only: the front wheels' files are the game's stock short ones (1.0.10+)
                        if (std::string(w.wheel) != "rlon" && std::string(w.wheel) != "rron")
                            continue;
                        if (lower.size() < 4 || lower.compare(lower.size() - 4, 4, w.wheel) != 0 ||
                            (lower.find("fwa") != std::string::npos) != w.fwa)
                            continue;
                        slot->stuck = true;
                        if (std::string(w.wheel) == "rlon" || std::string(w.wheel) == "rron")
                            crew::g_stuck_seq[car].store(true);
                        slot->s0 = float(w.b) / 30.0f;
                        slot->d = float(w.b - w.a) / 30.0f;
                        slot->end = float(w.b + w.extra) / 30.0f;
                        // ours: a rolled length; the game's own "rear wheel on" mistake: no pause at all, so it plays
                        // at its stock length (the rear files are always the 60 s ones)
                        slot->ours = ours;
                        slot->len = ours ? (stuck_len > 0 ? stuck_len : crew::stuck_length()) : 0.0f;
                        if (ours)
                            swofty::log("[immersive-pitstops] car %d: stuck wheel nut (%s), %.0f s this time", car, n.c_str(),
                                        slot->len);
                        else
                            swofty::log("[immersive-pitstops] car %d: the game's own wheel-on mistake (%s): stock length",
                                        car, n.c_str());
                        break;
                    }
                }
                crew::g_inst_of[car].store(uintptr_t(inst));
            }
            crew::g_extra[car].store(std::fmax(crew::g_extra[car].load(), freeze + 2.6f * (1.0f / rate - 1.0f) +
                                                                              (pen ? penalty::g_served[car].load() : 0.0f) +
                                                                              (late ? 5.0f : 0.0f)));
            if (bool(pit_log) || freeze > 0)
                swofty::log("[immersive-pitstops] car %d's crew start (%s): speed x%.2f%s", car, n.c_str(), rate,
                            freeze > 0 ? ", held still first (not called)" : "");
        }
    }
    if (int corner = seq_corner(n); corner >= 0) { // a "wheel on" mistake: remember its wheel (0.2.15)
        SeqSeen &s = g_seq[g_seq_next.fetch_add(1) % 8];
        s.corner.store(corner);
        s.at.store(GetTickCount64());
    }
    if (bool(pit_log) && g_play_logged.load() < 400) {
        g_play_logged.fetch_add(1);
        swofty::log("[immersive-pitstops] crew sequence: %s (instance %p, args %p %p)", n.empty() ? "?" : n.c_str(), inst,
                    a2, a3);
    }
    return orig_play(inst, a2, a3, a4);
}

const swofty::detail::mixin reg_play{"Game_PitStopInstance_PlaySequence", SWOFTY_MIXIN_WRAP, 0, (void *)&play_seq,
                                     (void **)&orig_play};

void (*orig_job)(void *) = nullptr;

void job_update(void *job)
{
    uintptr_t j = reinterpret_cast<uintptr_t>(job), inst = 0;
    float dt = 0;
    if (j && swofty::mem::read(j + 8, inst) && inst && swofty::mem::read(j + 0x10, dt) && dt > 0.0f && dt < 0.5f) {
        int car = -1;
        float ndt = dt;
        bool ready_now = false;
        {
            std::lock_guard<std::mutex> lk(crew::g_mu);
            for (auto &jb : crew::g_jobs) {
                if (jb.inst != inst || jb.car < 0)
                    continue;
                uint32_t st = g_status[jb.car].load();
                if (st < (jb.garage ? 2u : 3u) || st > 5) { // the stop is over
                    jb.car = -1;
                    break;
                }
                car = jb.car;
                ndt = dt * jb.rate;
                if (jb.runout) {
                    // 1.0.1: started with the car already in its box, the game plays the run-out at a catch-up rate
                    // (PitStopInstance +0x3bc, the crew rate the update job scales the frame time by, per the
                    // launcher's research notes), and it looked sped up; dividing it out plays it at the normal pace
                    float r = 0;
                    if (swofty::mem::read(inst + 0x3bc, r) && r > 1.05f && r < 20.0f) {
                        ndt = dt / r;
                        static uint64_t s_logged = 0;
                        if (s_logged != inst) {
                            s_logged = inst;
                            swofty::log("[immersive-pitstops] car %d: the crew's run-out was at x%.2f; played at normal pace",
                                        jb.car, r);
                        }
                    }
                }
                if (jb.freeze > 0) {
                    jb.freeze -= dt;
                    ndt = 0.0f;
                    ready_now = jb.freeze <= 0;
                }
                if (jb.pen_hold > 0) {
                    // 1.1.12: a penalty past 10 s: hold the crew still mid-wait (the sequence clock, as for stuck nuts)
                    uintptr_t seq = 0;
                    float t = 0;
                    if (!swofty::mem::read(inst + 0x3b0, seq) || !seq || !swofty::mem::read(seq + 0x5c, t) ||
                        !(t >= 0.0f && t < 60.0f)) {
                        if (++jb.pen_tries > 300) {
                            penalty::g_served[jb.car].store(std::fmax(0.0f, penalty::g_served[jb.car].load() - jb.pen_hold));
                            swofty::log("[immersive-pitstops] car %d: the crew's sequence clock doesn't read sanely; %.0f s "
                                        "of the penalty not held (left in the race time)", jb.car, jb.pen_hold);
                            jb.pen_hold = 0;
                        }
                    } else if (t >= jb.pen_at) {
                        if (!jb.pen_logged) {
                            jb.pen_logged = true;
                            swofty::log("[immersive-pitstops] car %d: penalty wait held %.1f s longer (sequence %.2f)",
                                        jb.car, jb.pen_hold, t);
                        }
                        jb.pen_hold -= dt;
                        ndt = 0.0f;
                    }
                }
                if (jb.stuck && !jb.cut) {
                    // the crew's sequence clock: PitStopInstance +0x3b0 is the crew sequence instance, its time in
                    // seconds at +0x5c (the launcher's research notes on Sess_PitStopUpdateJob_Update). Checked sane
                    // before any write; otherwise the stuck nut plays its full minute.
                    uintptr_t seq = 0;
                    float t = 0;
                    if (!swofty::mem::read(inst + 0x3b0, seq) || !seq || !swofty::mem::read(seq + 0x5c, t) ||
                        !(t >= 0.0f && t < jb.end + 30.0f)) {
                        // the sequence is made fresh on each play (+0x3b0 is replaced): keep trying for a few seconds
                        if (++jb.tries > 300) {
                            jb.cut = true;
                            swofty::log("[immersive-pitstops] car %d: the crew's sequence clock doesn't read sanely; the "
                                        "stuck nut plays in full", jb.car);
                        }
                    } else if (t >= jb.s0 + jb.len) {
                        jb.cut = true;
                        if (t < jb.end - jb.d) {
                            float jump = std::floor((jb.end - t) / jb.d) * jb.d;
                            write_float(seq + 0x5c, t + jump);
                            swofty::log("[immersive-pitstops] car %d: the stuck nut comes free after %.1f s (sequence %.2f -> "
                                        "%.2f)", jb.car, t - jb.s0, t, t + jump);
                        }
                    }
                }
                break;
            }
        }
        if (car >= 0 && ndt != dt)
            write_float(j + 0x10, ndt);
        if (ready_now) {
            swofty::log("[immersive-pitstops] car %d: the crew are ready, the stop starts", car);
            if (hold::g_held.load())
                hold::g_release.store(true);
        }
    }
    orig_job(job);
}

const swofty::detail::mixin reg_job{"Sess_PitStopUpdateJob_Update", SWOFTY_MIXIN_WRAP, 0, (void *)&job_update,
                                    (void **)&orig_job};


uint64_t (*orig_post)(void *, void *) = nullptr;

uint64_t post(void *bus, void *msg)
{
    if (hold::g_vt && msg && !hold::g_reposting.load() && !g_off.load()) {
        const void *vt = nullptr;
        uint8_t car = 0xff;
        if (swofty::mem::read(reinterpret_cast<uintptr_t>(msg), vt) && vt == hold::g_vt &&
            swofty::mem::read(reinterpret_cast<uintptr_t>(msg) + 0x10, car) && car < kCars) {
            auto me = swofty::live::player();
            bool told = false;
            if (me && me->vehicle == car && !hold::g_held.load() && call::uncalled_now(car, &told)) {
                hold::g_t = 0;
                hold::g_stand = 0;
                hold::g_box = 0;
                hold::g_garage_inst.store(0);
                hold::g_garage_used.store(false);
                hold::g_car.store(int(car));
                hold::g_held.store(true);
                swofty::log("[immersive-pitstops] car %u entered the pit lane without calling: the crew stay in the garage",
                            car);
                return 0;
            }
        }
    }
    return orig_post(bus, msg);
}

const swofty::detail::mixin reg_post{"Ne_Post_BusMessage", SWOFTY_MIXIN_WRAP, 0, (void *)&post, (void **)&orig_post};

// Game thread: send the held call-out once you've waited.
void hold_tick(float dt)
{
    if (!hold::g_held.load())
        return;
    int car = hold::g_car.load();
    if (car < 0 || car >= int(kCars)) {
        hold::g_held.store(false);
        return;
    }
    uint32_t status = g_status[car].load();
    hold::g_t += dt;
    if (auto c = swofty::live::car(uint32_t(car)); c && swofty::live::has(*c, SWOFTY_LIVE_HAVE_SPEED) &&
                                                   std::fabs(c->speed) < 1.5f && (status == 2 || status == 3))
        hold::g_stand += dt;
    const char *why = nullptr;
    if (status == kInPitBox || status == kCrewDone)
        hold::g_box += dt;
    if (uintptr_t gi = hold::g_garage_inst.load(); gi && status == kInPitBox && hold::g_box >= float(int(uncalled_delay))) {
        // you have waited in the box: let the crew's run-out go, with the call-out below
        std::lock_guard<std::mutex> lk(crew::g_mu);
        for (auto &j : crew::g_jobs)
            if (j.inst == gi && j.garage)
                j.freeze = 0, j.garage = false, j.runout = true;
        hold::g_garage_inst.store(0);
        hold::g_release.store(true);
    }
    if (hold::g_release.exchange(false))
        why = "the crew's wait in the box is over";
    else if (uncalled_delay > 0 && status < kInPitBox && hold::g_stand >= float(int(uncalled_delay)))
        why = "you waited in the pit lane";
    else if (hold::g_t > 45.0f + float(int(uncalled_delay)))
        why = "time limit";
    else if (status < 2 && hold::g_t > 2.0f)
        why = "the car left the pit lane";
    if (!why)
        return;
    hold::g_held.store(false);
    hold::g_release.store(false);
    if (uintptr_t gi = hold::g_garage_inst.exchange(0)) { // the hold ends another way: let the run-out go
        std::lock_guard<std::mutex> lk(crew::g_mu);
        for (auto &j : crew::g_jobs)
            if (j.inst == gi && j.garage)
                j.freeze = 0, j.garage = false, j.runout = true;
    }
    uintptr_t holder = 0, bus = 0;
    struct {
        const void *vtable;
        uint64_t zero;
        uint8_t vehicle;
        uint8_t pad[0x2f];
    } msg{};
    msg.vtable = hold::g_vt;
    msg.vehicle = uint8_t(car);
    if (!g_post || !g_bus_holder || !swofty::mem::read(g_bus_holder, holder) || !holder ||
        !swofty::mem::read(holder + 8, bus) || !bus) {
        swofty::log("[immersive-pitstops] car %d: the crew's call-out could not be sent", car);
        return;
    }
    hold::g_reposting.store(true);
    g_post(reinterpret_cast<void *>(bus), &msg);
    hold::g_reposting.store(false);
    swofty::log("[immersive-pitstops] car %d: the crew are called out (%s; %.1f s in the pit lane, %.1f s standing)", car,
                why, hold::g_t, hold::g_stand);
}

// --- 3. Loose wheel ---------------------------------------------------------------------------------------------
// The wheel comes off the way Terminal Damage tears one off (its susp::tear_off, 0.76): the car's suspension damage
// component is [car + 0x5d0] (it points back at the car at +8); the game's damage of corner i (RL, RR, FL, FR) is the
// float at +0x130 + 4i and its wheel detach limit the XOR pair +0x58 ^ +0x60. Writing the damage just past the limit
// makes the game's own check tear the wheel off on its next update, and the game rates the car terminal about 1 s
// later. Game thread. The car object is the launcher's live car handle (cars::live::cars()).
namespace loose {
enum State { none, pending, loose, pitting, fixed, missed, done };
std::atomic<int> g_state{none};
std::atomic<int> g_car{-1};          // your car with the loose wheel
std::atomic<int> g_corner{0};        // which wheel (0 RL, 1 RR, 2 FL, 3 FR)
std::atomic<bool> g_crossed{false};  // the car crossed the line on track while loose
std::atomic<int> g_tear[kCars];      // tear-off requests for the game thread: corner + 1
constexpr float kFallback = 20.0f;   // seconds after the tear-off before the car is retired if still running
constexpr const char *kCorner[] = {"rear left", "rear right", "front left", "front right"};
double g_missed_for = 0;
double g_crossed_for = 0;           // a crossing counts only if no red flag follows within kCrossWait
// 1.0.30 Ferrari Mode (Light and Full): your loose wheel isn't named. The alert says something is wrong and the team
// are checking, then the team tell you to stay out; Driver Display (1.5.2+) shows WE ARE CHECKING.
double g_stay_out_in = -1;          // seconds until the STAY OUT alert (-1 none)
constexpr double kStayOutAfter = 6;

// the loose wheel's release alert (and again after a flashback before the line)
void loose_alert(int car, bool again)
{
    if (fer(uint32_t(car), cfg::kMisinfo)) {
        nexus_card::toast("SOMETHING IS WRONG", "Something is wrong. We are checking", 6.0f);
        g_stay_out_in = kStayOutAfter;
        swofty::log("[immersive-pitstops] loose wheel: Ferrari Mode, car %d is told something is wrong; stay out in "
                    "%.0f s", car, kStayOutAfter);
    } else if (again) {
        nexus_card::toast("LOOSE WHEEL", "The wheel still isn't on properly. Box this lap!", 6.0f);
    } else {
        nexus_card::toast("LOOSE WHEEL", "The wheel isn't on properly. Box this lap!", 8.0f);
    }
}
constexpr double kCrossWait = 1.5;  // a red flag moves cars into the pit lane, which reads as a line crossing
std::atomic<bool> g_rebuilt[kCars]; // the car was built again (a restart): forget its loose wheel
// flashbacks after the wheel came off: your car's progress (lap, metres) going backwards means one
int g_tear_lap = 0;                 // the lap your car was on when its wheel came off (past the line)
int g_prev_lap = -1;
float g_prev_m = 0;
double g_fb_quiet = -1;             // >= 0: a flashback was seen; seconds since the last backward step

// AI cars: a wheel left loose comes off on the out-lap
struct Ai {
    int state = 0;   // 0 none, 1 rolled (waiting to be on track), 2 on track (counting down), 3 torn off, 4 done
    int corner = 0;
    double t = 0, delay = 0;
};
// (1.0.24-1.0.25 broke an AI car's front wing to call it in for a stop; it didn't box. Back to the wheel coming off
// until the launcher can call an AI car in.)
Ai g_ai[kCars];                       // flow thread only
std::atomic<bool> g_ai_reset{false};  // a new session: clear g_ai on the flow thread
std::atomic<int> g_ai_rolled[kCars]; // set by the pit event (game thread): corner + 1

int random_corner() { return int(rnd() % 4); }

// Game thread: tear the wheel off.
bool tear_off(uint32_t car, int corner)
{
    uintptr_t h = 0;
    for (auto &c : swofty::cars::live::cars())
        if (c.index() == car)
            h = reinterpret_cast<uintptr_t>(c.handle());
    uintptr_t comp = 0, back = 0;
    uint32_t a = 0, b = 0;
    if (!h || !swofty::mem::read(h + 0x5d0, comp) || !comp || !swofty::mem::read(comp + 8, back) || back != h ||
        !swofty::mem::read(comp + 0x58, a) || !swofty::mem::read(comp + 0x60, b)) {
        swofty::log("[immersive-pitstops] loose wheel: car %u's suspension damage isn't where expected (car %p); no wheel "
                    "off", car, reinterpret_cast<void *>(h));
        return false;
    }
    uint32_t bits = a ^ b;
    float w = 0, d = 0;
    std::memcpy(&w, &bits, 4);
    if (!(w >= 0.2f && w <= 20.0f) || !swofty::mem::read(comp + 0x130 + 4 * corner, d)) {
        swofty::log("[immersive-pitstops] loose wheel: car %u's wheel detach limit reads %.3f; no wheel off", car, w);
        return false;
    }
    if (!write_float(comp + 0x130 + 4 * corner, std::fmax(d, 1.02f * w)))
        return false;
    swofty::log("[immersive-pitstops] loose wheel: car %u's %s wheel comes off (damage %.2f -> %.2f, detach limit %.2f)",
                car, kCorner[corner], d, std::fmax(d, 1.02f * w), w);
    return true;
}

// Game thread, from the pit lane update: carry out the tear-off requests.
void game_tick()
{
    for (uint32_t car = 0; car < kCars; ++car)
        if (int r = g_tear[car].exchange(0))
            tear_off(car, r - 1);
}

// Flow thread, every frame: your car, then the AI cars.
void frame(double dt, void *)
{
    cfg::poll(dt); // 1.0.42: the Pit Stops page's config.json
    if (call::race_session())
        cfg::log_teams(dt); // 1.0.50
    {
        // your stop's alerts, once you're released (or out of the pit lane)
        std::vector<Pending> show;
        bool me_ok = false;
        uint32_t me_car = 0;
        if (auto me = swofty::live::player(); me && me->vehicle < kCars) {
            me_ok = true;
            me_car = me->vehicle;
            uint32_t pit = g_status[me->vehicle].load();
            if (pit == 6 || pit == 7 || pit == 14 || pit == 1 || pit == 0) {
                std::lock_guard<std::mutex> lk(g_pending_mu);
                show.swap(g_pending);
            }
        }
        for (auto &p : show)
            nexus_card::toast(p.title.c_str(), p.text.c_str(), p.secs);
        // a done called stop: drop its call once you've been back on track a while (kept through flashbacks)
        if (call::g_called_done.load()) {
            uint32_t pit = me_ok ? g_status[me_car].load() : 2;
            call::g_on_track = pit == 0 || pit == 1 ? call::g_on_track + dt : 0.0;
            if (call::g_on_track >= call::kKeepCall && call::g_called_done.exchange(false)) {
                call::g_called.store(false);
                call::g_on_track = 0;
                swofty::log("[immersive-pitstops] %.0f s back on track: the call is used up", call::kKeepCall);
            }
        } else {
            call::g_on_track = 0;
        }
    }
    // a red flag: tyres may be changed, so every loose wheel still on its car is fixed
    auto rc = swofty::race_control::now();
    bool red = rc && (rc->red_flag == swofty::race_control::RedFlag::deployed ||
                      rc->red_flag == swofty::race_control::RedFlag::suspended);
    if (red) {
        int ps = g_state.load();
        if (ps == pending || ps == loose || ps == pitting) {
            g_state.store(none);
            if (int c = g_car.load(); c >= 0)
                iplink::g_loose[c].store(0);
            nexus_card::toast("RED FLAG", "The crew fix the loose wheel", 5.0f);
            swofty::log("[immersive-pitstops] loose wheel: red flag; car %d's wheel is fixed", g_car.load());
        }
        for (uint32_t i = 0; i < kCars; ++i)
            if (g_ai[i].state == 1 || g_ai[i].state == 2) {
                g_ai[i] = Ai{};
                iplink::g_loose[i].store(0);
                swofty::log("[immersive-pitstops] loose wheel: red flag; AI car %u's wheel is fixed", i);
            }
    }
    // a restart builds the cars again
    for (uint32_t i = 0; i < kCars; ++i)
        if (g_rebuilt[i].exchange(false)) {
            g_ai[i] = Ai{};
            iplink::reset(i);
            if (int(i) == g_car.load() && g_state.load() != none) {
                g_state.store(none);
                swofty::log("[immersive-pitstops] loose wheel: car %u was rebuilt (a restart); forgotten", i);
            }
        }
    int st = g_state.load(), car = g_car.load();
    if (st != none && car >= 0) {
        uint32_t pit = g_status[car].load();
        if (g_stay_out_in >= 0) { // Ferrari Mode: the team's call after "we are checking"
            if (st != loose) {
                g_stay_out_in = -1;
            } else if ((g_stay_out_in -= dt) <= 0) {
                g_stay_out_in = -1;
                nexus_card::toast("STAY OUT", "Stay out, stay out. Do not box", 6.0f);
                swofty::log("[immersive-pitstops] loose wheel: Ferrari Mode, car %d is told to stay out", car);
            }
        }
        if (st == fixed) {
            g_state.store(none);
            iplink::g_loose[car].store(0);
            swofty::log("[immersive-pitstops] loose wheel: car %u pitted; the wheel is on properly now", car);
        } else if (st == pending && (pit == 6 || pit == 7 || pit == 14 || pit == 1)) {
            g_state.store(loose);
            g_crossed.store(false);
            g_crossed_for = 0;
            iplink::g_loose[car].store(1);
            loose_alert(car, false);
            swofty::log("[immersive-pitstops] loose wheel: car %u released with a loose %s wheel; box this lap", car,
                        kCorner[g_corner.load()]);
        } else if (st == loose && (pit == 2 || pit == 3 || pit == 4)) {
            g_state.store(pitting);
            swofty::log("[immersive-pitstops] loose wheel: car %u is in the pit lane", car);
        } else if (st == loose && g_crossed.load() && (g_crossed_for += dt) < kCrossWait) {
            // wait: a red flag right after the crossing means the crossing was the red flag moving the car
        } else if (st == loose && g_crossed.load()) {
            g_state.store(missed);
            g_missed_for = 0;
            g_tear[car].store(g_corner.load() + 1);
            iplink::g_loose[car].store(0);
            iplink::g_wheel_off[car].store(1);
            g_tear_lap = -1;
            g_prev_lap = -1;
            g_fb_quiet = -1;
            if (auto pc = swofty::live::car(uint32_t(car)); pc && swofty::live::has(*pc, SWOFTY_LIVE_HAVE_PROGRESS))
                g_tear_lap = pc->lap;
            g_stay_out_in = -1;
            nexus_card::toast("LOOSE WHEEL",
                               fer(uint32_t(car), cfg::kMisinfo) ? "The wheel has come off"
                                                                 : "You didn't box: the wheel has come off",
                               6.0f);
            swofty::log("[immersive-pitstops] loose wheel: car %u stayed out; its wheel comes off", car);
        } else if (st == missed) {
            g_missed_for += dt;
            auto c = swofty::live::car(uint32_t(car));
            // a flashback brings the wheel back: watch the car's progress for a backward jump, wait until the
            // rewind settles, then make it loose again (back before the line) or take it off again (still past it)
            if (c && swofty::live::has(*c, SWOFTY_LIVE_HAVE_PROGRESS)) {
                int lap = c->lap;
                float m = c->lap_m;
                bool back = g_prev_lap >= 0 && (lap < g_prev_lap || (lap == g_prev_lap && m < g_prev_m - 20.0f));
                g_prev_lap = lap, g_prev_m = m;
                if (back) {
                    g_fb_quiet = 0;
                    g_missed_for = 0; // the fallback starts again after a flashback
                }
                else if (g_fb_quiet >= 0 && (g_fb_quiet += dt) >= 1.0) {
                    g_fb_quiet = -1;
                    if (g_tear_lap >= 0 && lap < g_tear_lap) {
                        g_state.store(loose);
                        g_crossed.store(false);
                        g_crossed_for = 0;
                        iplink::g_loose[car].store(1);
                        iplink::g_wheel_off[car].store(0);
                        loose_alert(car, true);
                        swofty::log("[immersive-pitstops] loose wheel: car %d flashed back before the line (lap %d, the "
                                    "wheel came off on %d): loose again", car, lap, g_tear_lap);
                        return;
                    }
                    g_missed_for = 0;
                    g_tear[car].store(g_corner.load() + 1);
                    swofty::log("[immersive-pitstops] loose wheel: car %d flashed back past the line (lap %d): the "
                                "wheel comes off again", car, lap);
                }
            }
            auto status = c ? swofty::race_control::status(*c) : std::nullopt;
            if (status && *status != swofty::race_control::Status::running) {
                g_state.store(done);
                swofty::log("[immersive-pitstops] loose wheel: car %u is out of the race (status %s)", car,
                            swofty::race_control::name(*status));
            } else if (g_missed_for > kFallback && g_fb_quiet < 0) {
                g_state.store(done);
                swofty::log("[immersive-pitstops] loose wheel: car %u still running %.0f s after its wheel came off; "
                            "retiring it", car, g_missed_for);
                iplink::retiring(uint32_t(car), ip_link::retire_loose_wheel);
                if (post_retired(uint32_t(car)))
                    nexus_card::toast("RETIRED", "Loose wheel: the team retires the car", 6.0f);
                else
                    iplink::not_retired(uint32_t(car));
            }
        }
    }
    if (g_ai_reset.exchange(false))
        for (auto &a : g_ai)
            a = Ai{};
    for (uint32_t i = 0; i < kCars; ++i) {
        Ai &a = g_ai[i];
        if (int r = g_ai_rolled[i].exchange(0)) {
            a = Ai{1, r - 1, 0, 5.0 + double(rnd() % 21)};  // off 5-25 s into the out-lap
            continue;
        }
        if (a.state == 1 && g_status[i].load() == 1) {
            a.state = 2;
            a.t = 0;
            iplink::g_loose[i].store(1);
        } else if (a.state == 2 && (a.t += dt) >= a.delay) {
            a.state = 3;
            a.t = 0;
            g_tear[i].store(a.corner + 1);
            iplink::g_loose[i].store(0);
            iplink::g_wheel_off[i].store(1);
        } else if (a.state == 3 && (a.t += dt) >= 30.0) {
            a.state = 4;
            auto c = swofty::live::car(i);
            auto status = c ? swofty::race_control::status(*c) : std::nullopt;
            if (!status || *status == swofty::race_control::Status::running) {
                swofty::log("[immersive-pitstops] loose wheel: AI car %u still running 30 s after its wheel came off; "
                            "retiring it", i);
                iplink::retiring(i, ip_link::retire_loose_wheel);
                if (!post_retired(i))
                    iplink::not_retired(i);
            }
        }
    }
}
} // namespace loose

// The engineer calling you into the pits (1.0.7): every line of the game's English subtitles (language_eng.lng,
// lng_subtitle_eng_*) that tells the player to box, read one by one. Left out on purpose: the pit window countdowns
// (eng_pit_open_10..30, "opens in N laps"), eng_vc_fl_box ("do not box" on the formation lap), eng_dt_sc ("stay
// out"), eng_sc_pitstrat_03/04 (stay out under the safety car), practice programme lines and lines about other cars.
bool call::engineer_box_call(std::string_view stem)
{
    auto num = [&](std::string_view prefix) -> int { // the number after prefix + "_", or -1
        if (!stem.starts_with(prefix) || stem.size() <= prefix.size() + 1 || stem[prefix.size()] != '_')
            return -1;
        int n = 0;
        size_t k = prefix.size() + 1;
        if (k >= stem.size() || stem[k] < '0' || stem[k] > '9')
            return -1;
        while (k < stem.size() && stem[k] >= '0' && stem[k] <= '9')
            n = n * 10 + (stem[k++] - '0');
        return n;
    };
    auto in = [&](std::string_view prefix, std::initializer_list<int> ns) {
        int n = num(prefix);
        for (int x : ns)
            if (n == x)
                return true;
        return false;
    };
    // damage: "box now", "box for repairs" (every *_dam_NN_pit line, and the front wing's own)
    for (std::string_view part : {"eng_plbw_dam_", "eng_pldf_dam_", "eng_plrw_dam_", "eng_plub_dam_"})
        if (stem.starts_with(part) && stem.find("_pit") != std::string_view::npos)
            return true;
    int pit = num("eng_pit_open");
    return (pit >= 1 && pit <= 9) ||                           // box this lap / the pit window is open
           in("eng_plfw_dam", {5, 6, 7, 9, 10, 13, 14, 15, 16}) || // front wing damage: box for a new one
           in("eng_drs_fault", {4, 5, 6}) ||                    // DRS stuck open: pit for repairs
           in("eng_rd_add", {38}) ||                             // lap times falling off: pit for repairs
           stem.starts_with("eng_stratchange_box") ||            // box, we're adjusting the strategy
           in("eng_sc_pitstrat", {1, 2}) ||                     // pit under the safety car (03, 04: stay out)
           in("eng_pit_speed_warning", {1, 2}) ||               // box this lap, mind the speed limit
           stem.starts_with("eng_shrdpunc") || stem.starts_with("eng_slwpunc") || stem.starts_with("eng_fullpunc") ||
           stem.starts_with("eng_pl_lofuel") ||                  // box within 2 laps for fuel
           in("eng_tyre_weather_strat", {2, 3}) ||               // the weather's turning, time to box
           in("eng_wther_st", {11, 12, 13, 14}) ||               // pit for wets / drys
           in("eng_int_t_gen", {3, 5, 6}) ||                     // box for inters
           in("eng_wet_t_gen", {1, 4, 6}) ||                     // time to change to wets
           in("eng_wetness_gen", {6, 7}) || in("eng_wetness_wetint", {6}) || in("eng_wetness_dryint", {5}) ||
           stem.starts_with("eng_tywet_zen") || stem.starts_with("eng_tydry_zen") || // team-mate faster: we need to pit
           in("eng_slw_traff", {5, 6, 7, 8});                    // pit early to avoid traffic
}

bool call::uncalled_now(uint32_t car, bool *told_out)
{
    // Ferrari Mode (1.0.2): Ferrari's crew are never ready, called or not. 1.0.42: a team's crew readiness on the
    // page: never ready (the same), always ready, or ready only when called (the Call your stop setting's way)
    int cm = crew_mode(car);
    if (cm == 3)
        return race_session() && td_state() != TD_LIMPING && td_state() != TD_RETIRING;
    int ls = loose::g_state.load();
    bool told = loose::g_car.load() == int(car) && (ls == loose::loose || ls == loose::pitting);
    if (told_out)
        *told_out = told;
    bool called = g_called.load() || told;
    return !called && cm == 1 && swofty::speech::live() && race_session() && td_state() != TD_LIMPING &&
           td_state() != TD_RETIRING;
}

bool call::tick(uintptr_t, uint32_t car, float)
{
    if (car >= kCars)
        return false;
    uint32_t status = g_status[car].load();
    Approach &a = g_a;
    if (status != 2 && status != 3) { // 2 in the pit lane, 3 entering the box
        a = Approach{};
        return false;
    }
    if (!a.active) {
        a.active = true;
        { // 1.0.16: alerts still queued from an earlier stop (one undone by a flashback) are dropped
            std::lock_guard<std::mutex> lk(g_pending_mu);
            g_pending.clear();
        }
        bool told = false;
        bool uncalled = uncalled_now(car, &told);
        bool called = g_called.load() || told;
        g_uncalled_stop.store(uncalled);
        bool fm = fer(car, cfg::kCrew), never = crew_mode(car) == 3;
        swofty::log("[immersive-pitstops] car %u in the pit lane: stop %s", car,
                    fm && uncalled      ? "held (Ferrari Mode: the crew are never ready)"
                    : never && uncalled ? "held (the team's crew are never ready)"
                    : called        ? (told ? "called (loose wheel)" : "called (Box This Lap or the engineer)")
                    : (uncalled ? "NOT called: the crew aren't ready" : "not called (no delay here)"));
        if (uncalled)
            alert_after_release("CREW NOT READY", fm      ? "Ferrari Mode: the crew are never ready"
                                                  : never ? "The crew weren't ready"
                                                          : "You didn't call your stop",
                                5.0f);
    }
    return true;
}

// Driver Display reads this (any thread): atomics only, at most out->size bytes written.
bool link_car(uint32_t car, ip_link::Car *out)
{
    if (!out || car >= kCars || g_off.load())
        return false;
    ip_link::Car c{};
    c.size = sizeof(ip_link::Car);
    bool in_box = g_status[car].load() == kInPitBox;
    c.stuck = in_box && crew::g_stuck_seq[car].load() ? 1 : 0;
    if (in_box) {
        uint64_t at = g_box_at[car].load(), now = GetTickCount64();
        c.box_secs = at && now >= at ? float(double(now - at) / 1000.0) : 0.0f;
    }
    c.loose = iplink::g_loose[car].load();
    // (1.0.30 hid your loose wheel from Driver Display in Ferrari Mode; 1.0.31 reports it again, and Driver Display
    // 1.5.2+ shows WE ARE CHECKING for it in Ferrari Mode instead of LOOSE WHEEL BOX NOW)
    c.wheel_off = iplink::g_wheel_off[car].load();
    c.retired = iplink::g_retired[car].load();
    uint32_t n = out->size < sizeof(c) ? out->size : uint32_t(sizeof(c));
    std::memcpy(out, &c, n);
    if (n >= sizeof(uint32_t))
        out->size = n;
    return true;
}
// 1.0.23: the Ferrari Mode setting, for Driver Display's Ferrari pages (read only; any thread)
// Driver Display's Ferrari jokes go with Light and Full (1.0.28)
bool link_ferrari_mode() { return cfg::feature_on(cfg::kDd); } // 1.0.42: the Ferrari Mode tab's Driver Display switch
const ip_link::State g_link_state{sizeof(ip_link::State), &link_car, &link_ferrari_mode};

} // namespace

SWOFTY_ON_LOAD
{
    nexus_card::init(); // the alert card's paint and fonts (nexus_card.hpp)
    swofty::log("[immersive-pitstops] loaded " VER_STR ": pit box hold %s, at most %d s; the chances are on the Immersive Pitstops "
                "page; log %s", bool(hold_box) ? "on" : "off", int(max_hold), bool(pit_log) ? "on" : "off");
    find_status_request();
    hold::find();
    tyres::orig_models = tyres::find_models(); // 1.0.38: the crew's tyre models, for wrong tyres
    { // 1.0.21: share the pit events with Driver Display (only it reads them; nothing changes here)
        auto pr = swofty::services::publish(g_link_state);
        swofty::log("[immersive-pitstops] Driver Display link: %s",
                    pr == swofty::services::Result::ok            ? "published"
                    : pr == swofty::services::Result::late        ? "published (late)"
                    : pr == swofty::services::Result::unavailable ? "services not available on this launcher (no link)"
                                                                  : "refused (no link)");
    }
    auto r = swofty::events::on<swofty::sessions::events::Pit>().after(
        [](const swofty::sessions::events::Pit &e, const swofty::events::Context &) {
            if (e.car >= kCars)
                return;
            tyres::on_status(e.car, e.status);
            twin::on_status(e.car, e.status);
            if (g_td[e.car].load() != td_none) { // handed to Terminal Damage: only follow its status
                g_status[e.car].store(e.status);
                if (bool(pit_log))
                    swofty::log("[immersive-pitstops] car %u pit status %u -> %u (Terminal Damage's retirement)", e.car,
                                e.previous, e.status);
                return;
            }
            if (e.status == 3)
                crew::g_box3_at[e.car].store(GetTickCount64());
            if (e.status < 2)
                g_ready_roll[e.car].store(0); // 1.1.15: the next stop rolls its crew readiness again
            if (e.status == 2) {
                penalty::clear(e.car); // 1.1.12: a new stop
                crew::g_extra[e.car].store(0.0f);
                crew::g_stuck_seq[e.car].store(false);
            }
            if (e.status == kInPitBox && e.previous != kInPitBox) {
                g_box_at[e.car].store(GetTickCount64());
                iplink::g_loose[e.car].store(0); // fixed at this stop
                iplink::g_wheel_off[e.car].store(0);
                g_stop[e.car].fetch_add(1);
                g_wants_retire[e.car].store(false);
                g_retire_now[e.car].store(false);
            }
            // the crew finished a stuck wheel nut whose roll landed: retire now, before the release
            if (e.previous == kInPitBox && e.status == kCrewDone && g_wants_retire[e.car].load())
                g_retire_now[e.car].store(true);
            if (e.previous == kInPitBox && e.status == kCrewDone) // 1.1.12: a served time penalty comes off the total
                penalty::finish(e.car);
            // the loose wheel (your car, races): the stop that fixes it, or the roll after a normal stop
            // (only races have box stops: in practice and qualifying the car is wheeled into its garage)
            if (e.previous == kInPitBox && e.status == kCrewDone) {
                if (auto me = swofty::live::player(); me && me->vehicle == e.car && call::g_called.load() &&
                                                         !call::g_called_done.exchange(true))
                    swofty::log("[immersive-pitstops] car %u: the called stop is done (the call is kept until %.0f s back "
                                "on track, for flashbacks)", e.car, call::kKeepCall);
                auto me = swofty::live::player();
                if (me && me->vehicle == e.car) {
                    int ls = loose::g_state.load();
                    if (ls == loose::pitting) {
                        loose::g_state.store(loose::fixed);
                    } else if (ls == loose::none && !g_stops[e.car].rolled && !g_wants_retire[e.car].load() &&
                               !crew::g_stuck_seq[e.car].load()) { // 1.0.17: not after any stuck nut
                        // 1.0.17: a decimal chance (0.1 steps), rolled in hundredths of a percent
                        float chance = bool(loose_test) ? 100.0f : loose_pc(e.car, false); // 1.0.42: per team
                        int roll = int(rnd() % 10000);
                        if (fer(e.car, cfg::kStuckLoose) && !bool(loose_test))
                            swofty::log("[immersive-pitstops] car %u (Ferrari Mode): loose wheel at %.0f %%", e.car, chance);
                        bool hit = roll < int(chance * 100.0f + 0.5f);
                        int corner = loose::random_corner();
                        if (twin::on(e.car)) { // 1.0.44: McLaren's identical stops
                            twin::Rec tr{};
                            if (twin::get(e.car, twin::kLoose, tr)) {
                                hit = tr.loose >= 0;
                                corner = hit ? tr.loose : corner;
                                swofty::log("[immersive-pitstops] car %u (McLaren identical stops): loose wheel %s, as car "
                                            "%d's", e.car, hit ? "yes" : "no", tr.by[twin::kLoose]);
                            } else {
                                twin::put(e.car, twin::kLoose, [&](twin::Rec &r) { r.loose = hit ? corner : -1; });
                            }
                        }
                        swofty::log("[immersive-pitstops] car %u: loose wheel roll %.2f against %.1f %%%s", e.car, roll / 100.0,
                                    chance, hit ? ": the wheel isn't on properly" : "");
                        if (hit) {
                            loose::g_car.store(int(e.car));
                            loose::g_corner.store(corner);
                            loose::g_state.store(loose::pending);
                        }
                    }
                } else if (!g_stops[e.car].rolled && !g_wants_retire[e.car].load() && !crew::g_stuck_seq[e.car].load() &&
                           ![&] { auto c = swofty::live::car(e.car); return c && swofty::pitlane::safety_car(*c); }() &&
                           [&] { // 1.0.25: a real stop came in through the pit lane (status 3) in the last minute; the
                                 // safety car parks straight into its box (1 -> 4) as the session loads
                               uint64_t at = crew::g_box3_at[e.car].load(), now = GetTickCount64();
                               return at && now >= at && now - at < 60000;
                           }()) {
                    // an AI car: a very rare wheel left loose comes off on its out-lap
                    float chance = bool(ai_loose_test) ? 100.0f : loose_pc(e.car, true); // 1.0.42: per team
                    float roll = float(rnd() % 10000) / 100.0f;
                    bool hit = roll < chance;
                    int corner = loose::random_corner();
                    if (twin::on(e.car)) { // 1.0.44: McLaren's identical stops
                        twin::Rec tr{};
                        if (twin::get(e.car, twin::kLoose, tr)) {
                            hit = tr.loose >= 0;
                            corner = hit ? tr.loose : corner;
                            swofty::log("[immersive-pitstops] AI car %u (McLaren identical stops): loose wheel %s, as car "
                                        "%d's", e.car, hit ? "yes" : "no", tr.by[twin::kLoose]);
                        } else {
                            twin::put(e.car, twin::kLoose, [&](twin::Rec &r) { r.loose = hit ? corner : -1; });
                        }
                    }
                    if (hit) {
                        loose::g_ai_rolled[e.car].store(corner + 1);
                        swofty::log("[immersive-pitstops] AI car %u: loose wheel roll %.2f against %.2f %%: its %s wheel "
                                    "will come off on the out-lap", e.car, roll, chance, loose::kCorner[corner]);
                    }
                }
            }
            g_status[e.car].store(e.status);
            if (bool(pit_log) && (e.status == kInPitBox || e.previous == kInPitBox || e.previous == kCrewDone))
                swofty::log("[immersive-pitstops] car %u pit status %u -> %u", e.car, e.previous, e.status);
        });
    auto s = swofty::events::subscribe(SWOFTY_EVENT_SESSION_START, [](const SwoftyEvent *, void *) {
        for (uint32_t i = 0; i < kCars; ++i) {
            g_status[i].store(0);
            tyres::g_rolled[i].store(false);
            tyres::g_tc[i].store(0);
            tyres::g_swap[i].early.store(0);
            if (i == 0) {
                twin::reset();
                cfg::new_session();
            }
            g_wants_retire[i].store(false);
            g_retire_now[i].store(false);
            penalty::clear(i); // 1.1.12
            g_ready_roll[i].store(0); // 1.1.15
            g_td[i].store(td_none);
            g_td_seen[i].store(0);
            iplink::reset(i);
        }
        g_off.store(false);
        penalty::g_rules.store(0); // 1.1.12: found again at the session's first time penalty
        // a new session builds the cars again, so the loose wheel's settings are gone with it
        loose::g_state.store(loose::none);
        loose::g_car.store(-1);
        for (uint32_t i = 0; i < kCars; ++i) {
            loose::g_tear[i].store(0);
            loose::g_ai_rolled[i].store(0);
        }
        loose::g_ai_reset.store(true);
        call::g_called.store(false);
        call::g_called_done.store(false);
        call::g_uncalled_stop.store(false);
        hold::g_held.store(false);
        {
            std::lock_guard<std::mutex> lk(g_pending_mu);
            g_pending.clear();
        }
        {
            std::lock_guard<std::mutex> lk(crew::g_mu);
            for (auto &j : crew::g_jobs)
                j = crew::Job{};
        }
        for (uint32_t i = 0; i < kCars; ++i)
            crew::g_inst_of[i].store(0);
        hold::g_release.store(false);
    });
    // crossing the line on track with the wheel still loose: the stop was missed
    // Box This Lap: the engineer's confirmation
    auto sp = swofty::events::on<swofty::speech::events::Line>().after(
        [](const swofty::speech::events::Line &l, const swofty::events::Context &) {
            if (!swofty::speech::engineer(l))
                return;
            // your Box This Lap confirmed, or the engineer calling you in himself
            auto stem = swofty::speech::stem(l);
            // 1.0.5: a strategy the engineer proposes (eng_query_strat_NN: after damage, a puncture, the weather...)
            // and you accept (his eng_vc_cnfrm_NN within 30 s) calls the stop too (2026-11-23: front wing damage and
            // a slow puncture, both accepted, crew held)
            // 1.1.4: the tyre wear offer (eng_tyre_veryhighwear_NN / eng_tyre_highwear_NN) asks the same way
            // (2026-12-04: very high wear offered, accepted, crew not ready)
            static std::atomic<uint64_t> s_query_at{0};
            if (stem.starts_with("eng_query_strat") || stem.starts_with("eng_tyre_veryhighwear") ||
                stem.starts_with("eng_tyre_highwear")) {
                s_query_at.store(GetTickCount64());
                return;
            }
            bool accepted = stem.starts_with("eng_vc_cnfrm") && s_query_at.load() &&
                            GetTickCount64() - s_query_at.load() < 30000;
            if (accepted)
                s_query_at.store(0);
            bool confirm = stem.starts_with("eng_pit_conf") || accepted;
            bool team = call::engineer_box_call(stem); // the engineer calling you in (the full list: see there)
            if (!confirm && !team)
                return;
            call::g_called_done.store(false); // a new call: kept for the next stop
            if (!call::g_called.exchange(true)) {
                swofty::log("[immersive-pitstops] %s (%.*s): the crew get ready",
                            accepted ? "the new strategy accepted" : confirm ? "Box This Lap confirmed"
                                                                            : "the engineer calls you in",
                            int(stem.size()), stem.data());
                // (1.0.6: no popup when the crew get ready; only CREW NOT READY shows)
            }
        });
    swofty::log("[immersive-pitstops] crew update job %s",
                swofty::api && swofty::api->resolve && swofty::api->resolve("Sess_PitStopUpdateJob_Update") ? "found"
                                                                                                          : "NOT FOUND");
    swofty::log("[immersive-pitstops] speech events %s",
                sp == swofty::events::Result::ok && swofty::speech::live() ? "on" : "NOT AVAILABLE (every stop counts as called)");
    auto lp = swofty::events::on<swofty::sessions::events::Lap>().after(
        [](const swofty::sessions::events::Lap &e, const swofty::events::Context &) {
            int car = loose::g_car.load();
            if (loose::g_state.load() == loose::loose && car >= 0 && int(e.car.index()) == car &&
                g_status[car].load() == 1)
                loose::g_crossed.store(true);
        });
    // a restart builds the cars again (no session.start): forget their loose wheels
    swofty::events::on<swofty::cars::events::Built>().after(
        [](const swofty::cars::events::Built &e, const swofty::events::Context &) {
            if (e.car.index() < kCars) {
                loose::g_rebuilt[e.car.index()].store(true);
                iplink::reset(e.car.index());
                g_td[e.car.index()].store(td_none); // a restart: the car is racing again
                g_td_seen[e.car.index()].store(0);
            }
        });
    swofty::events::on_frame(loose::frame);
    swofty::log("[immersive-pitstops] loose wheel testing %s; lap events %s", bool(loose_test) ? "on" : "off",
                lp == swofty::events::Result::ok ? "on" : "NOT AVAILABLE");
    swofty::log("[immersive-pitstops] session.pit %s, session start %s, pit lane update %s, pit status %s",
                r == swofty::events::Result::ok ? "on" : "NOT AVAILABLE", s == swofty::events::Result::ok ? "on" : "not available",
                swofty::api && swofty::api->resolve && swofty::api->resolve("Game_PitLane_UpdateMovement") ? "found" : "NOT FOUND",
                swofty::api && swofty::api->resolve && swofty::api->resolve("Game_Pitlane_SetVehicleStatus") ? "found"
                                                                                                           : "NOT FOUND");
}

// 1.1.18: SWOFTY_ADDON()'s init, except that the two wrong tyres hooks are left out when their function isn't found on
// this build (the EA app copy: Car_Tyre_ChangeToNextCompound has no confirmed address there), so only wrong tyres stay
// off. Without the tyre change find_models() finds nothing either, and no wrong set is ever rolled. Every other hook is
// registered as before: the launcher waits for the ones whose code still reads encrypted, and drops the addon when one
// is missing.
extern "C" __declspec(dllexport) const uint32_t SwoftyAddonApi = SWOFTY_API_VERSION;
extern "C" __declspec(dllexport) int SwoftyAddonInit(const SwoftyApi *a)
{
    namespace sd = ::swofty::detail;
    if (!a || a->version < 2 || !a->resolve || !a->register_mixins) {
        if (a && a->log)
            a->log("mixin addon: needs the swofty_core mixin API (v2), loader offers v%u", a->version);
        return 0;
    }
    ::swofty::api = a;
    bool ok = true;
    for (sd::want *w = sd::wants; w; w = w->next)
        ok &= (*w->slot = a->resolve(w->id)) != 0;
    if (!ok)
        return 0;
    std::vector<SwoftyMixin> list;
    for (sd::node *n = sd::mixins; n; n = n->next) {
        const std::string_view target = n->m.target ? n->m.target : "";
        if ((target == "Car_Tyre_ChangeToNextCompound" || target == "Car_Tyre_SetWearFactor") &&
            !a->resolve(n->m.target)) {
            a->log("[immersive-pitstops] %s isn't found on this build: left out; wrong tyres stay off or are only "
                   "fitted in the box, everything else works", n->m.target);
            continue;
        }
        list.push_back(n->m);
    }
    if (!a->register_mixins(list.data(), list.size()))
        return 0;
    sd::init_settings(a);
    return 1;
}
