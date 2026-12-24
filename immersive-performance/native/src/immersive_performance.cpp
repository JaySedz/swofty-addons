// Sedz Addon License 1.0, all rights reserved (see LICENSE).
// Immersive Performance, the native part.
//
// Season development. At the start of each career season every team rolls a development curve:
//   start  how competitive the car is at round 1 (0 slowest .. 1 fastest)
//   dev    how much it gains (or loses) over the season, -0.30 .. +0.45
//   turn   where in the season most of that development lands (0.2 .. 0.8 of the way through)
//   dept   small per-department offsets: engine, aero, chassis ("great engine, weak aero")
// The rolls lean on each team's resources, the way Immersive Pitstops tilts its stuck nut lengths: a factory team
// rolls a high start far more often than an independent one, but anyone can. The rolls are saved with the career
// (career saves data), so a loaded career keeps its season.
//
// 0.2.0: the curves drive each team's real R&D (the launcher's career R&D library, swofty/systems/rnd.hpp), so the
// game's own screens and the cars agree. At each Team HQ visit every team's upgrades in each department are moved
// towards its curve: share of the department's tree = kMaxShare x curve value. Missing upgrades are researched (and in
// My Team developed and fitted) at once; extra ones are cancelled or reset. At a season's first visit every team is
// set exactly to its starting value. Your own team: (0.2.6) never steered; before, in Driver Career set
// at the season's start only, then left to the R&D points you spend. Engine rows shared with an engine supplier's
// other teams are left alone.
// The live layer kept: ai.grip_scale on AI cars from the curve, so the AI corners like the car it has.
// 0.1.0 changed power, downforce, drag and weight with live layers instead; the menus didn't show it.
// Not used: car.upgrades.fit is declared by the launcher but its core never fires it (checked 2026-12-05).
// 0.2.2: (1) a new season's starting pace carries half of last season's final pace (Wild a third), so a top car
// fades over a season or two instead of overnight; (2) a soft ceiling and floor: values level off towards 1 and 0
// instead of piling up there; (3) the R&D share runs 5 % .. 70 % of each tree (was 0 .. 40 %), and a learned per-team
// stock-car correction: after each weekend the AI cars' best laps are compared with each team's R&D level, and a team
// faster than its level says (a strong stock car, as Mercedes) gets fewer upgrades, a slower one more. The
// corrections are learned once for every career (calibration.json in the addon's storage folder).
// 0.2.3: the regulation changes are confirmed (and parts can be adapted) only at the season's last race: a database
// op file (db/regulations.json, option late_regs / regs_round) sets 3_confirmation_weekend of every schedule. Logging
// to learn how a regulation change shows in the R&D: the loaded schedule values, and every team's upgrades counted by
// department and state at each Team HQ visit (the wipe of adapted parts waits for that).
// 0.2.4 (trace build): wraps the launcher's bindings of the game's adapting code and only logs, to see when the game
// opens adapting and how it marks parts adapted: Career_UpgradesRegChanges_ApplyPercentForTeam (a team's upgrades, a
// percentage of them marked adapted), Career_Update_RnDAdaptPartPanel (the adapt confirmation screen) and the save
// writers of the adapt percentages. Nothing is changed.
// 0.2.5: the ApplyPercentForTeam wrap removed: the launcher has no Steam binding for it, so the core dropped the whole
// addon in 0.2.4 (no R&D steering, no logging). Only bindings the core binds on this build are wrapped.
// 0.2.6: the player's team is never steered (Driver Career and My Team): its R&D is the player's, only regulation
// changes take parts away. Regulation changes are the addon's own: rolled for the next season at the season's first
// Team HQ visit (option regs: about every other season, every season or off), announced with a popup from the
// season's halfway visit, and applied at the next season's first visit: every team's upgrades in the affected
// departments (shared engine rows too) are reset to zero, the player's included. The AI teams then rebuild those
// departments from zero along their curves. The game's own regulation changes are switched off by db/regulations.json
// (rumour and confirmation at round 99, no department affected), so there is nothing to adapt. The trace wraps are gone.
// 0.2.9: popups only (the 0.2.7 email hook found the game's vtable still encrypted at Team HQ). Realistic keeps the
// stock cars' differences (no stock-car correction) with stronger resource tilts, a smaller development range and an
// R&D share of 15 .. 55 %, so the top teams stay near the top. Wild is 0.2.8's Realistic: the old tilts, 5 .. 70 %
// shares and the learned stock-car correction, so anyone can be fastest. The stock_comp option is gone.
// 0.2.10: from the announcement until the reset the AI teams add nothing to the affected departments: each team's
// count there is held (seasons.<N>.regs.held), and the game's own AI R&D above it is taken back.
// R&D marker: from the announcement until the reset, the affected departments' names (lng_rnd_dept_<frame>) end in
// " - NEW REGS" and their overview descriptions say they reset next season (swofty::lang runtime text overrides).
// Only launcher APIs: no offsets or byte patterns of our own.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

#include <swofty/career.hpp>
#include <swofty/events.hpp>
#include <swofty/json.hpp>
#include <swofty/live.hpp>
#include <swofty/mixin.hpp>
#include <swofty/telemetry.hpp>
#include <swofty/systems/career.hpp>
#include <swofty/systems/cars.hpp>
#include <swofty/systems/pitlane.hpp>
#include <swofty/systems/rnd.hpp>
#include <swofty/db.hpp>
#include <swofty/popup.hpp>
#include <swofty/lang.hpp>
#include <swofty/storage.hpp>
#include <swofty/mem.hpp>
#include <swofty/my_team.hpp>
#include <swofty/standings.hpp>

#include "faults_table.hpp"
#include "form.hpp"
#include "pit_plan.hpp"
#include "wear.hpp"

SWOFTY_SETTING(std::string_view, development, "realistic"); // off, realistic, wild
// regs (sometimes / every / off) is a db option since 0.2.12: Off keeps the game's own changes. The plugin reads it
// back from the built database: rumour weekend 99 = sometimes, 98 = every season, anything else = the game's own.
constexpr bool reroll_test = false;           // 1.0.1: testing switch removed from the settings;                    // a new roll at every session (testing)
SWOFTY_SETTING(bool, real_regs, true);                       // 1.1.0: the real 2027-2030 car rules on the 2026 cars (1.0.5: + projected 2033, 2035)
SWOFTY_SETTING(std::string_view, faulty, "realistic");     // 1.0.8: faulty upgrades: off, rare, realistic, often
SWOFTY_SETTING(std::string_view, fault_cost, "medium");    // 1.0.9: how much a faulty part costs: low, medium, high, hardcore
SWOFTY_SETTING(std::string_view, durability, "medium");    // 1.0.39: part wear by durability upgrades: off, low, medium, high
SWOFTY_SETTING(bool, auto_rnd, false);                       // 1.0.12: your team's R&D follows a development curve too
SWOFTY_SETTING(bool, perf_log, true);                        // the season table and each team's R&D
constexpr bool test_mercedes_worst = false;   // 1.0.1: testing switch removed from the settings;            // testing: Mercedes gets the worst car on the grid

namespace {

constexpr const char *kAddon = "sedz.immersive-performance";
constexpr const char *kVersion = "1.0.41";
// a team at 0 on its curve has this share of each department's tree, at 1 the max: Realistic 15 .. 67 %
// (form::share_realistic; the stock cars' own differences stay), Wild 5 .. 70 %
constexpr double kMinShareW = 0.05, kMaxShareW = 0.70;
constexpr uint32_t kCars = 32;
constexpr uint32_t kDataVersion = 1;

enum Dept { engine = 0, aero = 1, chassis = 2, kDepts = 3 };
const char *kDeptName[kDepts] = {"engine", "aero", "chassis"};

// ---- teams and their resources ------------------------------------------------------------------------------------

enum class Tier { factory, works, independent };
const char *tier_name(Tier t)
{
    return t == Tier::factory ? "factory" : t == Tier::works ? "works" : "independent";
}

// A team's resources. Factory: the big budget teams. Works: manufacturer-backed, still building up. Independent:
// customer teams and your own My Team team.
// 1.0.14: your My Team team's resources follow its facilities: the average Team HQ Phase of Engineering, Personnel and
// Corporate (1 independent, 2 works, 3 factory), read at each Team HQ visit; a new season's curve rolls with it.
double g_mt_phase = 1;

Tier tier_of(const std::string &team)
{
    if (team == "myteam")
        return g_mt_phase >= 2.5 ? Tier::factory : g_mt_phase >= 1.5 ? Tier::works : Tier::independent;
    if (team == "mercedes" || team == "ferrari" || team == "redbull" || team == "mclaren")
        return Tier::factory;
    if (team == "williams" || team == "haas" || team == "racingbulls" || team == "konnersport")
        return Tier::independent;
    return Tier::works;
}

// A car's team: "myteam" for a My Team car, else its badge without "_26", underscores and season (as Immersive Pitstops
// reads it: "red_bull_26" -> "redbull"). A Swofty Seasons badge "sw10_force_india" -> "force_india".
std::string norm_team(std::string raw); // the R&D section: one naming for car badges and team rows

std::string team_of(uint32_t car)
{
    SwoftyParticipant p{};
    p.version = 2;
    if (swofty::telemetry::participant(car, &p) == swofty::telemetry::Result::ok && p.my_team)
        return "myteam";
    auto b = swofty::live::team_badge(car);
    if (!b || b->empty())
        return "";
    return norm_team(*b); // 0.2.11: also strips a 25 suffix, like the team rows (0.2.10 only stripped 26 here)
}

// ---- the curves ---------------------------------------------------------------------------------------------------

struct Curve {
    double start = 0.5, dev = 0, turn = 0.5;
    double dept[kDepts] = {0, 0, 0};
    std::string tier;
    double prev = -1, rolled = -1; // carried over: last season's final pace and this season's own roll (-1: none)
    // 1.0.29: mid-season swings: (where in the season 0..1, size): a good or bad run of upgrades for a few rounds
    std::vector<std::pair<double, double>> bumps;
};

std::string dev_str()
{
    std::string_view s = development;
    return std::string(s);
}

enum class Swing { off, realistic, wild };
Swing swing()
{
    std::string_view s = development;
    if (s == "off")
        return Swing::off;
    if (s == "wild")
        return Swing::wild;
    return Swing::realistic;
}

double smooth(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// The team's competitiveness at x (0 the first round, 1 the last) in one department, 0 .. 1. Most of the
// development lands in a window 0.7 of a season wide around `turn`.
// The soft ceiling and floor: straight through 0.15 .. 0.85, then levelling off towards 1 and 0 (0.2.1 clamped,
// and three teams sat at 1.00 with nothing between them by the end of the season).
double soft(double r)
{
    constexpr double knee = 0.15;
    if (r > 1 - knee)
        return 1 - knee + knee * (1 - std::exp(-(r - (1 - knee)) / knee));
    if (r < knee)
        return knee - knee * (1 - std::exp(-(knee - r) / knee));
    return r;
}

// 1.0.29: the swings, each a bell about a sixth of a season wide
double bump_at(const Curve &c, double x)
{
    double b = 0;
    for (const auto &[at, size] : c.bumps) {
        double u = (x - at) / 0.12;
        b += size * std::exp(-u * u);
    }
    return b;
}

double value_at(const Curve &c, double x, int d)
{
    double grown = c.start + c.dev * smooth((x - c.turn) / 0.7 + 0.5);
    return soft(grown + c.dept[d] + bump_at(c, x));
}

double value_avg(const Curve &c, double x)
{
    double s = 0;
    for (int d = 0; d < kDepts; ++d)
        s += value_at(c, x, d);
    return s / double(kDepts);
}

Swing swing();
Tier tier_of(const std::string &team);

// 1.0.29: Realistic keeps the real top four (Mercedes, Red Bull, Ferrari, McLaren; and your My Team team once its
// facilities make it a factory team) above the rest: their curves map to 0.64 .. 1, everyone else's to 0 .. 0.60. The
// top four swap places among themselves and the midfield fights for the rest, but no midfield team passes a top team.
bool top_band(const std::string &team)
{
    return tier_of(team) == Tier::factory;
}
double banded(const std::string &team, double v)
{
    if (swing() != Swing::realistic)
        return v;
    return top_band(team) ? 0.64 + 0.36 * v : 0.60 * v;
}

// The value used for a team: its curve, or, with the Mercedes test on, Mercedes at 0 and every other team lifted to
// 0.25 .. 1 so Mercedes is clearly last.
// 1.0.38: breakthroughs (form.hpp). This season's phases for each group of teams: Realistic the top four and the
// midfield, Wild everyone together. A team in g_form goes by its phase levels instead of its curve's development and
// swings; the curve still gives the starting order, the department strengths and what carries over to next season.
std::vector<form::Group> g_form; // g_mu held

// The team's phase level at x, or -1 when it has none (a season not rolled yet, a team seen late).
double form_level(const std::string &team, double x)
{
    for (const auto &g : g_form) {
        auto it = g.level.find(team);
        if (it != g.level.end())
            return form::level_at(g.at, it->second, x);
    }
    return -1;
}

double team_value(const std::string &team, const Curve &c, double x, int d)
{
    if (bool(test_mercedes_worst)) {
        if (team == "mercedes")
            return 0;
        return 0.25 + 0.75 * value_at(c, x, d);
    }
    double lv = form_level(team, x);
    if (lv >= 0)
        return banded(team, std::clamp(lv + 0.4 * c.dept[d], 0.0, 1.0));
    return banded(team, value_at(c, x, d));
}
double team_avg(const std::string &team, const Curve &c, double x)
{
    double s = 0;
    for (int d = 0; d < kDepts; ++d)
        s += team_value(team, c, x, d);
    return s / double(kDepts);
}

std::mt19937_64 &rng()
{
    static std::mt19937_64 r{std::random_device{}() ^ (uint64_t(GetTickCount64()) << 20)};
    return r;
}
double uniform()
{
    return std::uniform_real_distribution<double>(0.0, 1.0)(rng());
}

// 1.0.29: three swings a season, one in each third, each a good or bad run of 0.10 .. 0.22 (Wild 0.12 .. 0.28) for a
// few rounds, so a team that rolled well still has weekends where it falls back and the order changes mid-season.
void roll_bumps(Curve &c, Swing s)
{
    c.bumps.clear();
    bool wild = s == Swing::wild;
    for (int k = 0; k < 3; ++k) {
        double at = (k + 0.15 + 0.7 * uniform()) / 3.0;
        double size = wild ? 0.12 + 0.16 * uniform() : 0.10 + 0.12 * uniform();
        c.bumps.push_back({at, uniform() < 0.5 ? -size : size});
    }
}

// The resource tilt (like the stuck nut lengths: the higher the start, the rarer it is for a team without the money).
// start = U^p. Chance of a start in the top fifth (above 0.8): factory 33 %, works 22 %, independent 11 %.
// Wild halves each tilt's distance from an even roll, so upsets come more often.
Curve roll(const std::string &team, Swing s)
{
    Tier t = tier_of(team);
    // Wild (0.2.8's Realistic): top-fifth start 33 / 22 / 11 %. Realistic: 43 / 18 / 9 %, and development -0.20 .. +0.30.
    bool wild = s == Swing::wild;
    double p = wild ? (t == Tier::factory ? 0.55 : t == Tier::works ? 0.9 : 1.9)
                    : (t == Tier::factory ? 0.4 : t == Tier::works ? 1.1 : 2.4);   // start tilt
    double q = wild ? (t == Tier::factory ? 0.85 : t == Tier::works ? 1.0 : 1.15)
                    : (t == Tier::factory ? 0.8 : t == Tier::works ? 1.0 : 1.25);  // development tilt
    Curve c;
    c.tier = tier_name(t);
    c.start = std::pow(uniform(), p);
    // 1.0.29: Realistic top teams start closer together (0.45 .. 1), so none starts a season far clear of the others
    if (!wild && t == Tier::factory)
        c.start = 0.45 + 0.55 * std::pow(uniform(), 0.8);
    c.dev = wild ? -0.30 + 0.75 * std::pow(uniform(), q) : -0.20 + 0.50 * std::pow(uniform(), q);
    c.turn = 0.2 + 0.6 * uniform();
    double spread = wild ? 0.24 : 0.20;
    for (int d = 0; d < kDepts; ++d)
        c.dept[d] = (uniform() - 0.5) * spread;
    roll_bumps(c, s);
    return c;
}

// ---- the career's state -------------------------------------------------------------------------------------------

std::mutex g_mu;
std::string g_career;                   // the loaded career's id ("" none)
bool g_my_team = false;                 // the loaded career is My Team
swofty::json::Value g_data;             // the stored data: {"seasons": {"<index>": {"rolled_with": .., "teams": {..}}}}
bool g_dirty = false;                   // g_data changed: save from the frame
int g_season = -1;                      // the season index the curves are for
int g_round = 0, g_rounds = 0;          // the current round (1-based) and the season's rounds; 0 unknown
std::map<std::string, Curve> g_curves;  // this season's curves by team
bool g_table_logged = false;
std::string g_you;                      // the player's team ("myteam" in My Team; "" not seen yet)

swofty::json::Value curve_json(const Curve &c)
{
    auto v = swofty::json::Value::object();
    v["start"] = c.start;
    v["dev"] = c.dev;
    v["turn"] = c.turn;
    v["tier"] = c.tier;
    auto a = swofty::json::Value::array();
    for (int d = 0; d < kDepts; ++d)
        a.push_back(c.dept[d]);
    v["dept"] = a;
    if (c.prev >= 0) {
        v["prev"] = c.prev;
        v["rolled"] = c.rolled;
    }
    auto b = swofty::json::Value::array();
    for (const auto &[at, size] : c.bumps) {
        auto e = swofty::json::Value::array();
        e.push_back(at);
        e.push_back(size);
        b.push_back(e);
    }
    v["bumps"] = b;
    return v;
}

Curve curve_from(const swofty::json::Value &v)
{
    Curve c;
    c.start = v["start"].as_double(0.5);
    c.dev = v["dev"].as_double(0);
    c.turn = v["turn"].as_double(0.5);
    c.tier = std::string(v["tier"].as_string());
    for (int d = 0; d < kDepts; ++d)
        c.dept[d] = v["dept"][d].as_double(0);
    c.prev = v["prev"].as_double(-1);
    c.rolled = v["rolled"].as_double(-1);
    if (const auto *b = v["bumps"].if_array())
        for (const auto &e : *b)
            c.bumps.push_back({e[0].as_double(0.5), e[1].as_double(0)});
    return c;
}

// g_mu held. A team's curve this season: the stored one, else a new roll (saved later).
const Curve &curve_for(const std::string &team)
{
    auto it = g_curves.find(team);
    if (it != g_curves.end())
        return it->second;
    Curve c = roll(team, swing());
    // carry-over: the new start is part last season's final pace, part the new roll
    if (g_season > 0) {
        const auto &pv = std::as_const(g_data)["seasons"][std::to_string(g_season - 1)]["teams"][team];
        if (pv.is_object()) {
            Curve last = curve_from(pv);
            double w = swing() == Swing::wild ? 0.5 : 0.6;
            c.prev = value_avg(last, 1.0);
            // 1.0.38: with breakthroughs, the level the team really ended last season on
            if (const auto *gs = std::as_const(g_data)["seasons"][std::to_string(g_season - 1)]["form"]["groups"].if_array())
                for (const auto &g : *gs)
                    if (const auto *lv = g["levels"][team].if_array(); lv && !lv->empty())
                        c.prev = std::clamp(lv->back().as_double(c.prev), 0.0, 1.0);
            c.rolled = c.start;
            c.start = w * c.prev + (1 - w) * c.rolled;
        }
    }
    auto &season = g_data["seasons"][std::to_string(g_season < 0 ? 0 : g_season)];
    season["teams"][team] = curve_json(c);
    if (!season["rolled_with"].is_string())
        season["rolled_with"] = dev_str();
    g_dirty = true;
    return g_curves.emplace(team, c).first->second;
}

// g_mu held. The season's stored breakthroughs, if they were rolled with the current setting.
void form_read()
{
    g_form.clear();
    const auto &f = std::as_const(g_data)["seasons"][std::to_string(g_season < 0 ? 0 : g_season)]["form"];
    if (swing() == Swing::off || f["with"].as_string() != dev_str())
        return;
    if (const auto *gs = f["groups"].if_array())
        for (const auto &v : *gs) {
            form::Group g;
            if (const auto *at = v["at"].if_array())
                for (const auto &a : *at)
                    g.at.push_back(a.as_double(0));
            if (const auto *lv = v["levels"].if_object())
                for (const auto &[team, l] : *lv)
                    if (const auto *arr = l.if_array(); arr && arr->size() == g.at.size() + 1)
                        for (const auto &x : *arr)
                            g.level[team].push_back(std::clamp(x.as_double(0.5), 0.0, 1.0));
            g_form.push_back(std::move(g));
        }
}

// g_mu held. Roll this season's breakthroughs once, when Team HQ has shown which teams race (their curves are rolled).
void form_ensure(const std::vector<std::string> &teams)
{
    if (swing() == Swing::off || g_career.empty())
        return;
    form_read();
    if (!g_form.empty())
        return;
    bool wild = swing() == Swing::wild;
    std::vector<form::Entry> top, rest;
    for (const auto &t : teams) {
        const Curve &c = curve_for(t);
        (!wild && top_band(t) ? top : rest).push_back({t, c.start});
    }
    if (top.empty() && rest.empty())
        return;
    if (!top.empty())
        g_form.push_back(form::roll(top, form::Kind::top, g_rounds, uniform));
    if (!rest.empty())
        g_form.push_back(form::roll(rest, wild ? form::Kind::wild : form::Kind::midfield, g_rounds, uniform));
    auto gs = swofty::json::Value::array();
    for (const auto &g : g_form) {
        auto v = swofty::json::Value::object();
        auto at = swofty::json::Value::array();
        for (double a : g.at)
            at.push_back(a);
        v["at"] = at;
        auto lv = swofty::json::Value::object();
        for (const auto &[team, l] : g.level) {
            auto arr = swofty::json::Value::array();
            for (double x : l)
                arr.push_back(x);
            lv[team] = arr;
        }
        v["levels"] = lv;
        gs.push_back(v);
    }
    auto &f = g_data["seasons"][std::to_string(g_season < 0 ? 0 : g_season)]["form"];
    f = swofty::json::Value::object();
    f["with"] = dev_str();
    f["groups"] = gs;
    g_dirty = true;
    g_table_logged = false;
    // the plan: who leads each group from which round
    for (const auto &g : g_form) {
        std::string line;
        for (size_t k = 0; k <= g.at.size(); ++k) {
            std::string who;
            double best = -1;
            for (const auto &[team, l] : g.level)
                if (l[k] > best) {
                    best = l[k];
                    who = team;
                }
            int from = k == 0 ? 1 : 1 + int(std::lround(g.at[k - 1] * double(std::max(1, (g_rounds > 1 ? g_rounds : 24) - 1))));
            line += (line.empty() ? "" : ", ") + who + " from round " + std::to_string(from);
        }
        if (perf_log)
            swofty::log("[immersive-performance] breakthroughs (%s): %s",
                        wild ? "all teams" : &g == &g_form.front() && !top.empty() ? "top four" : "midfield", line.c_str());
    }
}

// g_mu held. Make `season` the current one: read its stored curves (none: they roll as the teams are seen).
void use_season(int season)
{
    if (season == g_season && !g_curves.empty())
        return;
    g_season = season;
    g_curves.clear();
    form_read();
    g_table_logged = false;
    const auto &s = std::as_const(g_data)["seasons"][std::to_string(season)];
    int added = 0;
    if (const auto *teams = s["teams"].if_object())
        for (const auto &[team, v] : *teams) {
            Curve c = curve_from(v);
            if (!v["bumps"].is_array() && swing() != Swing::off) { // 1.0.29: a season from before the swings gets them now
                roll_bumps(c, swing());
                ++added;
            }
            g_curves.emplace(team, c);
        }
    if (added) {
        for (const auto &[team, c] : g_curves)
            g_data["seasons"][std::to_string(season)]["teams"][team] = curve_json(c);
        g_dirty = true;
        swofty::log("[immersive-performance] season %d: mid-season swings added to %d team(s)", season + 1, added);
    }
    swofty::log("[immersive-performance] season %d: %s", season + 1,
                g_curves.empty() ? "no curves yet, the teams roll as they are seen" : "curves read from the career");
}

// g_mu held. x for the current round: 0 at the first round, 1 at the last.
double season_x()
{
    if (g_round <= 0 || g_rounds <= 1)
        return 0;
    return std::clamp(double(g_round - 1) / double(g_rounds - 1), 0.0, 1.0);
}

void save_now()
{
    std::string id;
    swofty::json::Value copy;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_dirty || g_career.empty())
            return;
        g_dirty = false;
        id = g_career;
        copy = g_data;
    }
    auto r = swofty::career::saves::data(kAddon).set(id, copy, kDataVersion);
    if (r != swofty::career::Result::ok)
        swofty::log("[immersive-performance] could not save the curves with career %s (%s); they stay for this game",
                    id.c_str(), swofty::career::name(r));
}

// 1.0.36, flow thread. Team HQ entered since this career was loaded: before that a new career has no player yet, and the
// game's own R&D code faults on the season's setup.
bool g_hub_seen = false;
std::chrono::steady_clock::time_point g_hub_early{}; // Team HQ was entered before the career showed as loaded
bool g_late_retry = false;                           // an R&D write was answered "late": steer again

// 1.0.37: a new career runs under a temporary id (<mode>:new<n>) until its first save, and n starts again at 1 with every
// game start: what is stored under one the first time it shows in this game is an older career's that was never saved.
// (At the first save the launcher moves the data to the career's own id.)
void dur_load();
void dur_clear();
bool temporary_id(const std::string &id) { return id.find(":new") != std::string::npos; }

void load_career(const std::string &id, bool my_team)
{
    static std::vector<std::string> begun; // flow thread: the temporary ids this game has already started afresh
    bool afresh = temporary_id(id) && std::find(begun.begin(), begun.end(), id) == begun.end();
    if (afresh)
        begun.push_back(id);
    auto now = std::chrono::steady_clock::now();
    g_hub_seen = g_hub_early.time_since_epoch().count() && now - g_hub_early < std::chrono::seconds(30);
    g_hub_early = {};
    g_late_retry = false;
    swofty::json::Value data = swofty::json::Value::object();
    auto got = swofty::career::saves::data(kAddon).get(id);
    bool found = got && got->value.is_object();
    if (found && !afresh)
        data = got->value;
    std::lock_guard<std::mutex> lk(g_mu);
    g_career = id;
    g_my_team = my_team;
    g_data = data;
    if (!g_data["seasons"].is_object())
        g_data["seasons"] = swofty::json::Value::object();
    g_dirty = found && afresh; // write over the old career's data
    g_season = -1;
    g_curves.clear();
    g_form.clear();
    g_you = std::string(g_data["you"].as_string());
    g_mt_phase = g_data["mt_phase"].as_double(1);
    g_round = int(g_data["last_round"].as_int(0));
    g_rounds = int(g_data["last_rounds"].as_int(0));
    int season = int(g_data["last_season"].as_int(0));
    swofty::log("[immersive-performance] career %s (%s) loaded: %s", id.c_str(), my_team ? "My Team" : "Driver Career",
                found && afresh ? "a new career, no stored curves yet (an older unsaved career's data ignored)"
                : found         ? "stored curves found"
                                : "no stored curves yet");
    use_season(season);
    dur_load();
}

void unload_career()
{
    dur_clear();
    g_hub_seen = g_late_retry = false;
    std::lock_guard<std::mutex> lk(g_mu);
    g_career.clear();
    g_form.clear();
    g_curves.clear();
    g_season = -1;
    g_round = g_rounds = 0;
}

// ---- the layers ---------------------------------------------------------------------------------------------------

struct CarLayers {
    std::vector<swofty::cars::live::Layer> layers;
    std::string team;
    float store_j = 0; // 1.0.21: the battery size this car's era wants (0 = stock)
    float lap_j = 0;   // 1.0.25: the per-lap deploy and harvest limit
    std::vector<swofty::cars::live::Layer> ovt; // 1.0.24: the Overtake Mode lap limits while the car has it
    bool ovt_on = false;
};

// 1.0.24: the game builds IP's own ERS offsets are known on, by the exe's PE timestamp and image size (the
// launcher's build_proof table). On any other build (a game update) the battery size and Overtake Mode energy are
// left alone: nothing is read or written there, and the launcher's own ERS layers (power, harvest, lap limits) still
// apply. Nothing of this is saved: the game rebuilds every car from its handling file each session.
// ovt_flag: ERS +0x1a62 (Overtake Mode active: override deploy spline + harvest bonus) on the old builds, +0x1a66 on
// both 1.0.145 builds (the ERS flag and mode block moved 4 bytes); ers_mode sits 6 bytes after it.
struct ErsBuild {
    const char *name;
    uint32_t ovt_flag; // 0: unknown build, own ERS offsets off
};
ErsBuild ers_build()
{
    static ErsBuild b = [] {
        ErsBuild r{"an unknown game build", 0};
        auto base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
        auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
        if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE)
            return r;
        auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + dos->e_lfanew);
        uint32_t ts = nt->FileHeader.TimeDateStamp, size = nt->OptionalHeader.SizeOfImage;
        if (ts == 1794312636u && size == 0x18434000u)
            r = {"Steam 1.0.145", 0x1a66};
        else if (ts == 1794315435u && size == 0x1615e000u)
            r = {"EA app 1.0.145", 0x1a66};
        else if (ts == 1789118616u && size >= 0x6000000u)
            r = {"Steam 1.0.141", 0x1a62};
        else if (ts == 1789128892u && size == 0x155dc000u)
            r = {"EA app 1.0.141", 0x1a62};
        else {
            static char buf[96];
            snprintf(buf, sizeof buf, "an unknown game build (PE timestamp %u, image size 0x%x)", ts, size);
            r.name = buf;
        }
        return r;
    }();
    return b;
}

// 1.0.21: the battery size (own offsets, by the user's choice: no launcher field for it yet). The car's ERS system
// is CarLive +0x5a8 (its +8 points back at the car), EnergyStoreCapacity is ERS +0x60 (plain float, J, stock 4 MJ)
// and the charge ERS +0x19f0; the same on Steam 1.0.141, Steam 1.0.145 and EA 1.0.145 (the launcher's ERS rows use
// this block on all three). The game reads the capacity live (harvest gate, the per-step cap, red flag top-ups,
// the reset refill). A value that isn't a battery size (0.1-100 MJ) is never written. 0 ok, 1 no ERS, 2 not a
// battery size, 3 fault.
// 1.0.24: also reads the Overtake Mode flag (*ovt: 0/1, -1 when the bytes around it don't look like the flag block,
// so a layout change turns the feature off instead of misreading it).
int ers_store_write(uintptr_t car, float target, float *was, float *charge = nullptr, float *lap_used = nullptr,
                    uint32_t ovt_flag = 0, int *ovt = nullptr)
{
    __try {
        uintptr_t ers = *reinterpret_cast<uintptr_t *>(car + 0x5a8);
        if (!ers || *reinterpret_cast<uintptr_t *>(ers + 0x8) != car)
            return 1;
        float *cap = reinterpret_cast<float *>(ers + 0x60);
        float c = *cap;
        *was = c;
        if (!(c >= 1e5f && c <= 1e8f))
            return 2;
        if (c != target)
            *cap = target;
        float *energy = reinterpret_cast<float *>(ers + 0x19f0);
        float en = *energy;
        if (en > target && en <= 1e8f)
            *energy = en = target;
        if (charge)
            *charge = en;
        if (lap_used)
            *lap_used = *reinterpret_cast<float *>(ers + 0x19d0); // deploy_lap: J deployed this lap
        if (ovt) {
            *ovt = -1;
            if (ovt_flag) {
                uint8_t f = *reinterpret_cast<uint8_t *>(ers + ovt_flag);
                int32_t mode = *reinterpret_cast<int32_t *>(ers + ovt_flag + 6);
                if (f <= 1 && mode >= 0 && mode <= 3)
                    *ovt = f;
            }
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 3;
    }
}
bool g_store_logged = false; // flow thread: the battery line once per session
constexpr float kOvtBonusJ = 0.5e6f; // 1.0.24: Overtake Mode's extra energy (the real 2026 rule)
int g_ovt_logs = 0;          // AI Overtake Mode lines logged this session (10 at most)
double g_batt_clock = 0;      // 1.0.22: the player's battery logged every 20 s
CarLayers g_layers[kCars];               // flow thread only
std::atomic<bool> g_need[kCars];         // built or rebuilt: (re)apply its layers
std::atomic<bool> g_need_all{false};     // the round or the setting changed: reapply every car
std::atomic<bool> g_session_new{false};  // a new session: forget the earlier session's layers

struct Amp {
    double power, lift, drag, mass, grip;
};
Amp amp(Swing s)
{
    // at 0 or 1 on the curve: engine power +-2.5 %, downforce +-4 %, drag -+2 %, ballast -+8 kg, AI grip +-2.5 %
    Amp a{0.025, 0.04, 0.02, 8.0, 0.025};
    return a;
}

// ---- real-world regulations 2027-2030 (1.1.0) ---------------------------------------------------------------------
// g_mu held. A stock career: its key starts f1_career_<year> with nothing else in the name.
bool stock_career()
{
    if (g_career.compare(0, 10, "f1_career_") != 0 || g_career.size() < 14)
        return false;
    for (size_t i = 10; i < 14; ++i)
        if (!std::isdigit(static_cast<unsigned char>(g_career[i])))
            return false;
    return g_career.size() == 14 || g_career[14] == '.' || g_career[14] == ':';
}

int counted_year(int idx);

// g_mu held. The calendar year of a career season. 1.0.34: a stock career whose own season dates are ahead of the
// count (an addon skipped 2026: season index 0 already runs in 2027) goes by those dates; the launcher dates a stock
// career by its index alone. Never earlier than the count. A career an addon owns keeps the year its owner reports.
int season_year(int idx)
{
    int y = counted_year(idx);
    if (idx < 0 || g_career.empty())
        return y;
    int base = int(std::as_const(g_data)["date_base"].as_int(0)); // the year season index 0 stands for, by the dates
    if (base && (y == 0 || stock_career()))
        y = std::max(y, base + idx);
    return y;
}

// g_mu held. The year career.season.start reported for a season, else the career's first year (from its key,
// f1_career_<year>, or season 0's reported year) plus the index. 0 when unknown.
int counted_year(int idx)
{
    if (idx < 0 || g_career.empty())
        return 0;
    const auto &s = std::as_const(g_data)["seasons"];
    if (int64_t y = s[std::to_string(idx)]["year"].as_int(0))
        return int(y);
    int base = 0;
    if (int64_t y0 = s["0"]["year"].as_int(0))
        base = int(y0);
    else if (auto k = g_career.find("f1_career_"); k != std::string::npos && k + 14 <= g_career.size())
        base = std::atoi(g_career.substr(k + 10, 4).c_str());
    return base >= 1950 && base < 2200 ? base + idx : 0;
}

// The car rules of a year, as factors on the stock 2026 car (ICE 400 kW, MGU-K 350 kW, harvest 350 kW).
struct Era {
    int from;                 // first year
    float ice, deploy, overtake, harvest, lift, drag;
    const char *name, *popup;
    float lap_mj = 0; // 1.0.20: per-lap deploy and harvest limit in MJ (0 = the stock limits), the KERS-style boost
    float store_mj = 0; // 1.0.25: the battery size in MJ (smaller than the lap limit: several Boost bursts a lap)
};
const Era kEras[] = {
    {2027, 420.f / 400.f, 300.f / 350.f, 350.f / 300.f, 375.f / 350.f, 0.97f, 0.99f, "2027",
     "The 2027 car regulations are in force on every car:\n\n"
     "- Combustion engine power up from 400 to 420 kW (5 % more fuel flow)\n"
     "- Electrical deployment down from 350 to 300 kW; overtake mode keeps 350 kW\n"
     "- Energy harvesting up from 350 to 375 kW\n"
     "- Less downforce: shorter plank, fewer floor edge devices, a shallower rear wing"},
    {2028, 450.f / 400.f, 300.f / 350.f, 350.f / 300.f, 400.f / 350.f, 0.97f, 0.99f, "2028",
     "The 2028 car regulations are in force on every car:\n\n"
     "- Combustion engine power up again, to 450 kW (13 % more fuel flow than 2026)\n"
     "- Electrical deployment stays at 300 kW, 350 kW in overtake mode\n"
     "- Energy harvesting up to 400 kW"},
    // 1.0.4: the FIA's confirmed 2030 figures (about 100 kW electrical, +100 kW in overtake mode); the V8's own power
    // isn't published yet, so 550 kW stays an estimate. 1.0.20: harvesting cut by the same factor as deploy (it was
    // 200 kW against 100 kW out, so the battery never drained) and a lap limit (1.0.25: 3 MJ, about 15 s of Boost a lap, from a 1.5 MJ battery; 1.0.20-1.0.24 had 1.2 MJ, too little against the AI), 6 s
    // in overtake mode, refilled under braking, like the old KERS rather than an energy budget to manage
    {2030, 550.f / 400.f, 100.f / 350.f, 2.0f, 100.f / 350.f, 0.97f, 0.99f, "2030",
     "The 2030 power unit regulations are in force: a 2.1-litre turbocharged V8 on advanced sustainable fuel.\n\n"
     "- Much more combustion engine power\n"
     "- The engine does the work: no electrical deployment in normal driving\n"
     "- The battery is a KERS-style Boost: about 200 kW when you press Boost, up to about 3 MJ a lap (roughly 15 "
     "seconds, 100 kW in a qualifying lap), in bursts from a smaller battery (about 1.5 MJ, down from 4 MJ, about 7 "
     "seconds of Boost) that recharges under braking; Overtake Mode, "
     "within a second of the car ahead, keeps that power going to a higher speed and adds 0.5 MJ for that lap\n"
     "- Energy harvesting cut to about 100 kW, recharging the battery under braking",
     3.0f, 1.5f},
    // 1.0.5: the addon's own projection after 2030 (no real rules yet): the engine keeps taking over from the battery,
    // with the overtake boost kept, in two small steps like 2027 and 2028
    {2033, 570.f / 400.f, 100.f / 350.f, 2.0f, 100.f / 350.f, 0.97f, 0.98f, "2033",
     "Projected 2033 car regulations (not real rules: Immersive Performance's projection of where F1 goes next):\n\n"
     "- Combustion engine power up to about 570 kW as the V8s develop on sustainable fuel\n"
     "- The battery stays a Boost only: about 200 kW, 3 MJ a lap from a 1.5 MJ battery, harvesting about 100 kW\n"
     "- A little less drag",
     3.0f, 1.5f},
    {2035, 590.f / 400.f, 80.f / 350.f, 180.f / 80.f, 80.f / 350.f, 1.0f, 0.98f, "2035",
     "Projected 2035 car regulations (not real rules: Immersive Performance's projection of a mid-cycle update):\n\n"
     "- Combustion engine power up to about 590 kW\n"
     "- Boost cut to about 180 kW and 2.5 MJ a lap from a 1.2 MJ battery, harvesting about 80 kW\n"
     "- Some downforce given back for closer racing",
     2.5f, 1.2f},
};

const Era *era_for(int year)
{
    const Era *e = nullptr;
    for (const auto &x : kEras)
        if (year >= x.from)
            e = &x;
    return e;
}

// ---- 1.0.8: faulty upgrades ----------------------------------------------------------------------------------------
// When a part is built (My Team: its development finishes; Driver Career: its research completes), it can turn out
// faulty: the team's car (My Team: the car it's fitted to) gets a live penalty layer from the next session, while the
// part still looks normal. After a session has run with it, the next Team HQ visit discloses it: the part is taken back
// and marked "- FAULTY" in the R&D menu (the player's) and has to be built again; the penalty comes off when the new
// version is built. The AI teams' faulty parts work the same; their steering builds them again. Data per career:
// faults.<team>|<hash>|<car> = {team, key, hash, car (-1 every car of the team), name, kind, size, state ("hidden",
// "fixing", "auto"), driven}; fdone.<team> = the built rows last seen ("hash|car").

const faults_table::Part *part_of(std::string_view name)
{
    for (const auto &p : faults_table::kParts)
        if (name == p.name)
            return &p;
    return nullptr;
}

double faulty_chance()
{
    std::string_view f = faulty;
    return f == "rare" ? 0.05 : f == "often" ? 0.20 : f == "off" ? 0.0 : 0.10;
}

// 1.0.28: g_mu held. A team's fault chance factor from its resources and its pace: a factory team or a strong car
// builds parts that fail less often, an independent team or a slow car more often. Resources: factory x0.75, works x1,
// independent x1.3; your My Team team by its facilities (average Team HQ Phase 1 x1.3 .. Phase 3 x0.75). Pace: this
// season's curve value now, 0 x1.3 .. 1 x0.7. Together 0.5 .. 1.8.
double fault_mult(const std::string &team)
{
    double res;
    if (team == "myteam")
        res = 1.3 - 0.275 * (std::clamp(g_mt_phase, 1.0, 3.0) - 1.0);
    else {
        Tier t = tier_of(team);
        res = t == Tier::factory ? 0.75 : t == Tier::works ? 1.0 : 1.3;
    }
    double pace = g_career.empty() ? 0.5 : team_avg(team, curve_for(team), season_x());
    return std::clamp(res * (1.3 - 0.6 * std::clamp(pace, 0.0, 1.0)), 0.5, 1.8);
}

struct FaultFx {
    const char *path;
    bool add;    // add (kg) instead of scale
    float value; // the factor, or kg
};

FaultFx fault_fx(int kind, int size)
{
    static const float pct[3] = {0.006f, 0.010f, 0.015f}, kg0[3] = {3, 5, 8};
    size = std::clamp(size, 0, 2);
    std::string_view c = fault_cost; // 1.0.18: a step up from 1.0.10: Low x2.5, Medium x4, High x10, Hardcore x20
    float m = c == "low" ? 2.5f : c == "high" ? 10.0f : c == "hardcore" ? 20.0f : 4.0f;
    float p = pct[size] * m;
    float kg[3] = {kg0[0] * m, kg0[1] * m, kg0[2] * m};
    switch (kind) {
    case faults_table::front_df:
    case faults_table::rear_df:
        return {"aero.lift_scale", false, 1 - p};
    case faults_table::drag:
        return {"aero.drag_scale", false, 1 + p};
    case faults_table::drs:
        return {"aero.drag_scale", false, 1 + p / 2};
    case faults_table::power:
        return {"engine.power_scale", false, 1 - p};
    case faults_table::fuel:
        return {"engine.power_scale", false, 1 - p / 2};
    case faults_table::ers:
        return {"ers.max_deploy_power", false, 1 - 2 * p};
    default:
        return {"chassis.ballast_kg", true, kg[size]};
    }
}

// "about 1.0 % of rear downforce"
std::string fault_effect(int kind, int size)
{
    FaultFx f = fault_fx(kind, size);
    char b[96];
    if (f.add) {
        std::snprintf(b, sizeof b, "about %.0f kg of extra weight%s", f.value,
                      kind == faults_table::balance ? " and a worse weight distribution" : "");
        return b;
    }
    const char *what = kind == faults_table::front_df  ? "of front downforce"
                       : kind == faults_table::rear_df ? "of rear downforce"
                       : kind == faults_table::drag    ? "more drag"
                       : kind == faults_table::drs     ? "more drag (a weaker DRS)"
                       : kind == faults_table::power   ? "of engine power"
                       : kind == faults_table::fuel    ? "of engine power (it runs leaner to save fuel)"
                                                       : "of electrical deployment";
    std::snprintf(b, sizeof b, "about %.1f %% %s", std::fabs(f.value - 1) * 100, what);
    return b;
}

// Flow thread. The penalty layers of this car's faulty parts (all states: hidden, fixing, auto); marks them driven.
void fault_layers(const swofty::cars::live::Car &car, uint32_t i, const std::string &team,
                  std::vector<swofty::cars::live::Layer> &L)
{
    using swofty::cars::live::Cars;
    using swofty::cars::live::Layer;
    std::vector<std::pair<FaultFx, std::string>> fx;
    // 1.0.16: My Team: you can drive either car, so a car's R&D tree is its seat, not who drives it: the team's car
    // with the lower grid index is tree car 0 (the left car in R&D), the other tree car 1 (logged with the names)
    int seat = 0;
    if (team == "myteam")
        for (uint32_t j = 0; j < kCars; ++j)
            if (j != i && team_of(j) == "myteam") {
                seat = i < j ? 0 : 1;
                break;
            }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty())
            return;
        bool mine = g_my_team ? team == "myteam" : !g_you.empty() && team == g_you;
        auto *o = g_data["faults"].if_object();
        if (!o)
            return;
        for (auto &[k, f] : *o) {
            if (f["team"].as_string() != team || f["state"].as_string() != "hidden")
                continue; // 1.0.11: a disclosed fault costs nothing (the old version is back on)
            int c = int(f["car"].as_int(-1));
            if (c >= 0 && mine && g_my_team && c != seat)
                continue;
            fx.push_back({fault_fx(int(f["kind"].as_int(0)), int(f["size"].as_int(0))), std::string(f["name"].as_string())});
            if (!f["driven"].as_bool(false)) {
                f["driven"] = true;
                g_dirty = true;
            }
        }
    }
    for (const auto &[e, name] : fx) {
        L.push_back(e.add ? Layer::add(Cars::car(car), e.path, e.value, 21) : Layer::scale(Cars::car(car), e.path, e.value, 21));
        if (perf_log)
            swofty::log("[immersive-performance] car %u (%s): faulty %s, %s %s %.3f%s", i, team.c_str(), name.c_str(), e.path,
                        e.add ? "+" : "x", e.value, L.back().ok() ? "" : " (NOT APPLIED)");
    }
}

// ---- part wear by durability upgrades (1.0.39) --------------------------------------------------------------------
// A team with few durability upgrades wears its power unit and gearbox faster than the game's own rate (wear.hpp).
// Driven sessions: the launcher's engine.pu_wear_scale layer on each car. Simulated sessions and laps: the game adds
// each driver's wear in Game_EngineMgmt_ApplySessionWear (a launcher binding), called again here for the extra. The two
// never cover the same laps. 1.0.40: the game calls that function for the rest of one lap when your car goes back to the
// garage, so a simulated race passed almost unnoticed and the AI cars were never worn. The laps each car was simulated
// are counted from the launcher's live lap counts. Own lock, never held during a game call: that function can run on any
// game thread. 1.0.41: the game makes that call for your car just BEFORE the lap counts jump, so 1.0.40 never added
// anything: the extra is now added from the frame callback once they have, for every driver in the standings.

struct Durability {
    int64_t stat = -1;
    int built[2] = {}, unlocked[2] = {}, total[2] = {}; // by car tree; only My Team's own team uses the second
    bool per_car = false;
};

std::mutex g_dur_mu;
std::map<std::string, Durability> g_dur;     // by team
std::map<uint32_t, uint32_t> g_dur_driver;   // driver stat -> team stat, the last seen in the standings
bool g_dur_on = false;                       // a career is loaded

wear::LapWatch g_laps[kCars];     // flow thread
void *g_em = nullptr;             // the career's engine management, as the game last passed it; gone with the career
uint32_t g_you_key = 0;           // your driver's key there
double g_wear_age = 1e9;          // seconds since the game's own wear call for your car
struct Seen {                     // the standings' drivers with their team, by stat id
    std::string team;
    bool you = false;
};
std::map<uint32_t, Seen> g_seen;
pit::Plan g_pit;                  // this season's starts from the back, see pit_plan.hpp
int g_pit_season = -1, g_pit_round = 0, g_pit_rounds = 0;
bool g_pit_dirty = false;
// (all of the above but g_laps: g_dur_mu held)

// seat: the car tree, -1 the average of both
double dur_rate(const Durability &d, int seat)
{
    double w = wear::worst(std::string_view(durability));
    auto one = [&](int c) { return wear::factor(wear::share(d.built[c], d.unlocked[c], d.total[c]), w); };
    if (!d.per_car)
        return one(0);
    return seat >= 0 ? one(seat ? 1 : 0) : (one(0) + one(1)) / 2;
}

double dur_team(const std::string &team, int seat)
{
    std::lock_guard<std::mutex> lk(g_dur_mu);
    auto it = g_dur.find(team);
    return g_dur_on && it != g_dur.end() ? dur_rate(it->second, seat) : 1.0;
}

// g_mu held. The counts of the last Team HQ visit, for a save that is loaded straight into a weekend.
void dur_load()
{
    std::lock_guard<std::mutex> lk(g_dur_mu);
    g_dur.clear();
    g_dur_driver.clear();
    g_em = nullptr; // 1.0.41: another career's
    g_you_key = 0;
    g_wear_age = 1e9;
    g_seen.clear();
    g_pit.clear();
    g_pit_season = -1;
    g_dur_on = true;
    if (const auto *o = std::as_const(g_data)["dur"].if_object())
        for (const auto &[team, v] : *o) {
            Durability d;
            d.stat = v["stat"].as_int(-1);
            d.per_car = v["per_car"].as_bool(false);
            const auto *a = v["n"].if_array();
            if (!a || a->size() != 6)
                continue;
            for (int c = 0; c < 2; ++c) {
                d.built[c] = int((*a)[c * 3].as_int(0));
                d.unlocked[c] = int((*a)[c * 3 + 1].as_int(0));
                d.total[c] = int((*a)[c * 3 + 2].as_int(0));
            }
            g_dur[team] = d;
        }
}

void dur_clear()
{
    std::lock_guard<std::mutex> lk(g_dur_mu);
    g_dur_on = false;
    g_dur.clear();
    g_dur_driver.clear();
    g_em = nullptr;
    g_you_key = 0;
    g_wear_age = 1e9;
    g_seen.clear();
    g_pit.clear();
    g_pit_season = -1;
}

void (*wear_orig)(void *, uint32_t, float, uint8_t) = nullptr;

// Reads the drivers and their teams. g_dur_mu held; rows is a copy, from any thread.
void see_drivers(const std::vector<swofty::standings::Row> &rows)
{
    for (const auto &r : rows) {
        if (!swofty::standings::has_team(r) || r.driver > 0xffff)
            continue;
        g_dur_driver[r.driver] = r.team;
        for (const auto &[n, d] : g_dur)
            if (d.stat == int64_t(r.team))
                g_seen[r.driver] = {n, (r.flags & SWOFTY_STANDINGS_PLAYER) != 0};
    }
}

// The key the engine management knows a driver by: the stat id in the upper half, 0 in the low byte for the AI.
uint32_t em_key(uint32_t stat) { return g_you_key && stat == g_you_key >> 16 ? g_you_key : stat << 16; }

// Flow thread, every frame. After a simulated race, or the rest of one: the laps above the game's rate for every
// driver, and the cars due new parts next weekend (pit_plan.hpp) finished off.
void sim_look(double dt)
{
    static double wait = -1, over = 0;
    static uint32_t race = 0;     // the session whose finish is done
    bool on;
    double age;
    {
        std::lock_guard<std::mutex> lk(g_dur_mu);
        on = g_dur_on;
        age = g_wear_age += dt;
    }
    auto ses = on ? swofty::live::session() : std::nullopt;
    if (!ses || ses->type < 15 || ses->type > 17) {
        if (wait < 0) { // a race that ended within the wait is still worn
            for (auto &w : g_laps)
                w = {};
            return;
        }
    } else {
        int most = 0;
        for (uint32_t i = 0; i < kCars; ++i)
            if (auto lc = swofty::live::car(i); lc && swofty::live::has(*lc, SWOFTY_LIVE_HAVE_PROGRESS)) {
                g_laps[i].see(lc->lap);
                most = std::max(most, g_laps[i].owed);
            }
        // laps that jump without the game's wear call are a restored save or a flashback, not a simulation
        if (most && age > 5) {
            for (auto &w : g_laps)
                w.take();
            most = 0;
        }
        over = ses->chequered && ses->generation != race ? over + dt : 0; // a race driven to the flag
        if (wait < 0 && (most || over > 8)) {
            wait = 0;
            race = ses->generation;
        }
    }
    if (wait < 0)
        return;
    wait += dt;
    if (wait < 0.25) // every car's count is in, and the standings of a season's first race
        return;
    auto rows = swofty::standings::drivers();
    if (rows.empty() && wait < 5)
        return;
    wait = -1;
    over = 0;
    int laps = 0;
    for (auto &w : g_laps)
        laps = std::max(laps, w.take());
    struct Job {
        uint32_t key;
        int laps;
        double rate;
        bool finish;
    };
    std::vector<Job> jobs;
    std::string line, finished;
    void *em;
    {
        std::lock_guard<std::mutex> lk(g_dur_mu);
        em = g_em;
        see_drivers(rows);
        for (const auto &r : rows) {
            auto who = g_seen.find(r.driver);
            if (who == g_seen.end())
                continue;
            const auto &[team, you] = who->second;
            auto t = g_dur.find(team);
            double rate = t == g_dur.end() ? 1.0 : dur_rate(t->second, -1);
            auto c = g_pit.find(r.driver);
            bool finish = !you && c != g_pit.end() && pit::finish_parts(c->second, g_pit_round);
            if (laps || finish)
                jobs.push_back({you && g_you_key ? g_you_key : em_key(r.driver), laps, rate, finish});
            char b[80];
            std::snprintf(b, sizeof b, " %s #%u x%.2f", team.c_str(), r.driver, rate);
            line += b;
            if (finish)
                finished += " " + team + " #" + std::to_string(r.driver);
        }
    }
    if (!em || !wear_orig || jobs.empty()) {
        if (perf_log && (laps || !finished.empty()))
            swofty::log("[immersive-performance] simulated laps NOT worn: %s", !em ? "the game's engine management not seen yet"
                                                                               : "no driver in the standings");
        return;
    }
    for (const auto &j : jobs) {
        wear::extra_laps(j.laps, j.rate, [&](float a) { wear_orig(em, j.key, a, 0); });
        for (int n = 0; j.finish && n < pit::kWear; ++n)
            wear_orig(em, j.key, 1.f, 0);
    }
    if (perf_log && laps)
        swofty::log("[immersive-performance] simulated laps worn: %d lap(s), %zu driver(s) (team #driver rate):%s", laps,
                    jobs.size(), line.c_str());
    if (perf_log && !finished.empty())
        swofty::log("[immersive-performance] round %d: parts worn out, new ones next weekend:%s", g_pit_round, finished.c_str());
}

void wear_wrap(void *em, uint32_t driver, float amount, uint8_t flag)
{
    wear_orig(em, driver, amount, flag);
    double rate = 1;
    uint32_t stat = driver >> 16, team = swofty::standings::none; // the upper half of the game's key is the stat id
    std::string name;
    {
        std::lock_guard<std::mutex> lk(g_dur_mu);
        if (!g_dur_on)
            return;
        g_em = em;
        if (driver & 0xff) // a human's key
            g_you_key = driver;
        g_wear_age = 0;
    }
    auto rows = swofty::standings::drivers(); // the launcher's own snapshot, from any thread
    {
        std::lock_guard<std::mutex> lk(g_dur_mu);
        see_drivers(rows);
        if (auto it = g_dur_driver.find(stat); it != g_dur_driver.end())
            team = it->second;
        for (const auto &[n, d] : g_dur)
            if (team != swofty::standings::none && d.stat == int64_t(team)) {
                rate = dur_rate(d, -1);
                name = n;
            }
    }
    int calls = wear::extra(amount, rate, [&](float a) { wear_orig(em, driver, a, flag); });
    static std::atomic<int> logged{0};
    if (perf_log && logged.fetch_add(1) < 150)
        swofty::log("[immersive-performance] simulated wear: driver %u (key %08x, %s), amount %.3f, rate x%.2f, %d extra step(s)", stat,
                    driver, name.empty() ? "team not known, the game's own rate" : name.c_str(), amount, rate, calls);
}

const swofty::detail::mixin wear_mixin{"Game_EngineMgmt_ApplySessionWear", SWOFTY_MIXIN_WRAP, 0, (void *)&wear_wrap,
                                       (void **)&wear_orig};

// ---- starts from the back for new parts (1.0.41) ------------------------------------------------------------------
// Every AI car goes over its parts allowance at least once a season, the weaker teams more often (pit_plan.hpp). The
// parts are finished off after the race before; the game then fits new ones and fines the car. That fine, 10 places,
// becomes the 22 the game gives for a power unit changed under parc ferme: the car starts last. If the game hasn't fined
// a car that is due by qualifying, its own penalty function is called for it. Your car is never touched.
// With RM Designs' Pit Lane Starts those cars start from the pit lane: it takes them from the same game function (a new
// power unit under parc ferme), which it wraps. It is told at the start of the race, and the call ends in our wrap,
// below its own, so the game hears nothing of it.
void (*fine_orig)(void *, const uint32_t *, uint32_t, uint32_t) = nullptr;
thread_local bool g_telling = false; // our call to Pit Lane Starts: not for the game
thread_local bool g_filing = false;  // our call to the game

void fine_wrap(void *em, const uint32_t *driver, uint32_t places, uint32_t reason)
{
    if (g_telling)
        return;
    uint32_t key = 0;
    if (!g_filing && driver && swofty::mem::read(reinterpret_cast<uintptr_t>(driver), key)) {
        std::string team;
        {
            std::lock_guard<std::mutex> lk(g_dur_mu);
            if (g_dur_on) {
                g_em = em;
                auto c = g_pit.find(key >> 16);
                // reason 0: engine parts. A low byte is a human's key
                if (!(key & 0xff) && reason == 0 && places && places < uint32_t(pit::kPlaces) && c != g_pit.end() &&
                    c->second.team.size() && pit::take(c->second, g_pit_round)) {
                    team = c->second.team;
                    g_pit_dirty = true;
                }
            }
        }
        if (!team.empty()) {
            if (perf_log)
                swofty::log("[immersive-performance] round %d: %s #%u has new engine parts over its allowance: starts last (%u -> %d places)",
                            g_pit_round, team.c_str(), key >> 16, places, pit::kPlaces);
            places = uint32_t(pit::kPlaces);
        }
    }
    fine_orig(em, driver, places, reason);
}

const swofty::detail::mixin fine_mixin{"Game_EngineMgmt_AddGridPenalty", SWOFTY_MIXIN_WRAP, -100, (void *)&fine_wrap,
                                       (void **)&fine_orig};

using FineFn = void (*)(void *, const uint32_t *, uint32_t, uint32_t);
FineFn fine_entry() // the game's function with every addon's wrap on it
{
    static auto f = swofty::api ? reinterpret_cast<FineFn>(swofty::api->resolve("Game_EngineMgmt_AddGridPenalty")) : nullptr;
    return f;
}

// The game's record of a driver's parts, which its penalty function wants. The layout is the launcher's own
// (core/career/ops/power_units_logic.hpp); it must look exactly right or nothing is filed.
uintptr_t parts_record(void *em, uint32_t key)
{
    constexpr uintptr_t begin = 0x2a0, end = 0x2a8, size = 0xa60;
    uintptr_t at = reinterpret_cast<uintptr_t>(em), b = 0, e = 0, found = 0;
    if (!at || !swofty::mem::read(at + begin, b) || !swofty::mem::read(at + end, e) || !b || e <= b || (e - b) % size)
        return 0;
    size_t n = (e - b) / size;
    if (n < 18 || n > 64)
        return 0;
    std::set<uint32_t> keys;
    for (uintptr_t r = b; r < e; r += size) {
        uint32_t k = 0;
        if (!swofty::mem::read(r, k) || !keys.insert(k).second) // every driver once
            return 0;
        if (k == key)
            found = r;
    }
    return found;
}

// g_mu and g_dur_mu held. This season's plan out of the career's data.
void pit_load()
{
    g_pit.clear();
    g_pit_season = g_season;
    if (const auto *o = std::as_const(g_data)["seasons"][std::to_string(g_season)]["parts"].if_object())
        for (const auto &[stat, v] : *o) {
            pit::Car c;
            c.team = std::string(v["team"].as_string());
            c.done = int(v["done"].as_int(0));
            c.last = int(v["last"].as_int(0));
            if (const auto *a = v["at"].if_array())
                for (const auto &x : *a)
                    c.at.push_back(int(x.as_int(0)));
            g_pit[uint32_t(std::strtoul(std::string(stat).c_str(), nullptr, 10))] = c;
        }
}

// Flow thread, every second: the plan follows the season, takes in new drivers and is stored.
void pit_tick()
{
    auto rows = swofty::standings::drivers();
    std::string line;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        std::lock_guard<std::mutex> lk2(g_dur_mu);
        if (g_career.empty() || g_season < 0 || !g_dur_on)
            return;
        if (g_pit_season != g_season)
            pit_load();
        g_pit_round = g_round;
        g_pit_rounds = g_rounds;
        if (std::string_view(durability) == "off") {
            g_pit.clear(); // the stored plan stays
            g_pit_season = -1;
            return;
        }
        see_drivers(rows);
        if (g_rounds > 1 && g_round > 0 && !g_dur.empty() && rows.size() >= 10) {
            std::vector<double> rates;
            for (const auto &[n, d] : g_dur)
                rates.push_back(dur_rate(d, -1));
            for (const auto &r : rows) {
                auto who = g_seen.find(r.driver);
                if (who == g_seen.end() || who->second.you || (g_you_key && r.driver == g_you_key >> 16) || g_pit.count(r.driver))
                    continue;
                auto t = g_dur.find(who->second.team);
                if (t == g_dur.end())
                    continue;
                double mine = dur_rate(t->second, -1), below = 0;
                for (double x : rates)
                    below += x < mine - 1e-6;
                pit::add(g_pit, r.driver, who->second.team, below / std::max<size_t>(1, rates.size() - 1), g_round, g_rounds,
                         [] { return uniform(); });
                g_pit_dirty = true;
                line += " " + who->second.team + " #" + std::to_string(r.driver);
                for (int x : g_pit[r.driver].at)
                    line += " R" + std::to_string(x);
            }
        }
        if (g_pit_dirty) {
            g_pit_dirty = false;
            auto o = swofty::json::Value::object();
            for (const auto &[stat, c] : g_pit) {
                auto v = swofty::json::Value::object();
                swofty::json::Array at;
                for (int x : c.at)
                    at.push_back(swofty::json::Value(x));
                v["team"] = c.team;
                v["at"] = swofty::json::Value(at);
                v["done"] = c.done;
                v["last"] = c.last;
                o[std::to_string(stat)] = v;
            }
            g_data["seasons"][std::to_string(g_season)]["parts"] = o;
            g_dirty = true;
        }
    }
    if (perf_log && !line.empty())
        swofty::log("[immersive-performance] starts from the back for new parts planned (team #driver rounds):%s", line.c_str());
}

// Flow thread, every frame. In qualifying: a car that is due and not fined yet gets its penalty.
void pit_file(double dt)
{
    static double in = 0;
    auto ses = swofty::live::session();
    if (!ses || ses->type < 5 || ses->type > 9) {
        in = 0;
        return;
    }
    if (in < 0 || (in += dt) < 2)
        return;
    in = -1; // once a qualifying session; the car's own round keeps it to once a weekend
    void *em;
    std::vector<std::pair<uint32_t, std::string>> due;
    {
        std::lock_guard<std::mutex> lk(g_dur_mu);
        em = g_em;
        if (g_dur_on && em && fine_entry())
            for (auto &[stat, c] : g_pit)
                if (pit::overdue(c, g_pit_round) && parts_record(em, stat << 16)) {
                    pit::take(c, g_pit_round);
                    g_pit_dirty = true;
                    due.emplace_back(stat, c.team);
                }
    }
    for (const auto &[stat, team] : due) {
        uintptr_t rec = parts_record(em, stat << 16);
        if (!rec)
            continue;
        g_filing = true;
        fine_entry()(em, reinterpret_cast<const uint32_t *>(rec), uint32_t(pit::kPlaces), 0);
        g_filing = false;
        if (perf_log)
            swofty::log("[immersive-performance] round %d: %s #%u changed its power unit: starts last (penalty filed)", g_pit_round,
                        team.c_str(), stat);
    }
}

// RM Designs' Pit Lane Starts, a version whose rules for finding a car are known.
bool pit_lane_starts()
{
    static int ok = -1;
    if (ok >= 0)
        return ok != 0;
    HMODULE m = GetModuleHandleW(L"pit_lane_start.dll");
    if (!m)
        return false;
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(m, path, DWORD(std::size(path) - 1));
    std::error_code ec;
    auto file = std::filesystem::path(path).parent_path().parent_path() / L"swofty.json";
    std::ifstream in(file, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), {});
    auto v = swofty::json::parse(text);
    std::string version(v["version"].as_string());
    ok = version.rfind("1.1.", 0) == 0;
    swofty::log("[immersive-performance] Pit Lane Starts %s: %s", version.empty() ? "(version not read)" : version.c_str(),
                ok ? "cars over their parts allowance start from the pit lane"
                   : "not a version this addon knows, cars over their parts allowance start from the back of the grid");
    return ok != 0;
}

// Flow thread, every frame, once a race. Pit Lane Starts looks for the driver it is given among the cars' driver ids,
// then for a car with that NUMBER at the back of the grid, and else takes your car. The ids only arrive about 15 s into
// a race, so the car number is given, before then, and only for cars that pass its own test for "at the back".
void pit_tell()
{
    static uint32_t race = 0;
    static double since = 0;
    auto ses = swofty::live::session();
    if (!ses || ses->type < 15 || ses->type > 17 || ses->player < 0 || ses->player >= int(kCars)) {
        since = 0;
        return;
    }
    if (ses->generation == race)
        return;
    double now = double(GetTickCount64()) / 1000;
    if (since == 0)
        since = now;
    std::vector<uint32_t> last;
    void *em;
    std::map<uint32_t, std::string> due;
    {
        std::lock_guard<std::mutex> lk(g_dur_mu);
        em = g_em;
        for (const auto &[stat, c] : g_pit)
            if (c.done && c.last == g_pit_round)
                due[stat] = c.team;
    }
    if (due.empty() || now - since > 8 || !pit_lane_starts() || !fine_entry()) {
        race = ses->generation;
        return;
    }
    uint32_t cars = 0;
    std::map<uint32_t, int> grid;
    std::map<uint32_t, std::string> shown, team;
    for (uint32_t i = 0; i < kCars; ++i) {
        auto lc = swofty::live::car(i);
        if (!lc || swofty::pitlane::safety_car(*lc))
            continue;
        ++cars;
        auto d = swofty::live::car_detail(i);
        if (d && swofty::live::has(*d, SWOFTY_LIVE_HAVE_IDENTITY)) { // too late: a car number would be read as a driver id
            race = ses->generation;
            swofty::log("[immersive-performance] Pit Lane Starts not told: the race is too far along");
            return;
        }
        auto g = d ? swofty::live::grid_position(*d) : std::nullopt;
        auto lights = swofty::live::start_lights(*ses);
        if ((lights && *lights) || (swofty::live::has(*lc, SWOFTY_LIVE_HAVE_PROGRESS) && lc->lap > 1)) {
            race = ses->generation;
            return;
        }
        if (!g || !*g)
            return; // the grid isn't known yet
        if (int(i) == ses->player || swofty::live::is_player(*lc))
            continue;
        grid[i] = *g;
        team[i] = team_of(i);
        shown[i] = swofty::live::driver_name(i).value_or("");
    }
    if (cars < 10 || cars > kCars)
        return;
    race = ses->generation;
    std::string line, missed;
    for (const auto &[stat, name] : due) {
        std::vector<uint32_t> mine;
        for (const auto &[i, t] : team)
            if (t == name)
                mine.push_back(i);
        if (mine.size() > 1) { // which of the two: by the driver's name
            auto who = swofty::live::driver_identity(stat);
            std::erase_if(mine, [&](uint32_t i) { return !who || !pit::same_name(who->last_name, shown[i]); });
        }
        if (mine.size() == 1 && std::find(last.begin(), last.end(), mine[0]) == last.end())
            last.push_back(mine[0]);
        else
            missed += " " + name + " #" + std::to_string(stat);
    }
    for (bool again = true; again;) { // its test: grid position + cars told > cars in the race
        again = false;
        for (size_t k = 0; k < last.size(); ++k)
            if (uint32_t(grid[last[k]]) + last.size() <= cars) {
                missed += " car " + std::to_string(last[k]) + " (grid " + std::to_string(grid[last[k]]) + ")";
                last.erase(last.begin() + k);
                again = true;
                break;
            }
    }
    for (uint32_t i : last) {
        alignas(16) uint32_t who[64] = {i}; // only its first number is read
        g_telling = true;
        fine_entry()(em, who, uint32_t(pit::kPlaces), 2);
        g_telling = false;
        line += " " + team[i] + " car " + std::to_string(i) + " (grid " + std::to_string(grid[i]) + ")";
    }
    if (perf_log)
        swofty::log("[immersive-performance] round %d: from the pit lane (Pit Lane Starts told):%s%s%s", g_pit_round,
                    line.empty() ? " nobody" : line.c_str(), missed.empty() ? "" : " | from the grid:", missed.c_str());
}

// Flow thread. This car's layer on the power unit's six wear rates, yours and the AI's.
void wear_layer(const swofty::cars::live::Car &car, uint32_t i, const std::string &team,
                std::vector<swofty::cars::live::Layer> &L)
{
    using swofty::cars::live::Cars;
    using swofty::cars::live::Layer;
    int seat = 0; // as fault_layers: My Team's car with the lower grid index is tree car 0
    if (team == "myteam")
        for (uint32_t j = 0; j < kCars; ++j)
            if (j != i && team_of(j) == "myteam") {
                seat = i < j ? 0 : 1;
                break;
            }
    double rate = dur_team(team, seat);
    if (rate <= 1.005)
        return;
    auto ice = car.get("engine.wear_ice_rate");
    auto lc = swofty::live::car(i);
    L.push_back(Layer::scale(Cars::car(car), "engine.pu_wear_scale", float(rate), 20));
    if (perf_log)
        swofty::log("[immersive-performance] car %u (%s%s): part wear x%.2f (engine rate %.4f before)%s", i, team.c_str(),
                    lc && swofty::live::is_player(*lc) ? ", you" : "", rate, ice ? *ice : -1.f, L.back().ok() ? "" : " (NOT APPLIED)");
}

void clear_car(uint32_t i)
{
    g_layers[i].layers.clear(); // each Layer removes itself
    g_layers[i].team.clear();
    g_layers[i].store_j = 0;
    g_layers[i].lap_j = 0;
    g_layers[i].ovt.clear();
    g_layers[i].ovt_on = false;
}

// Flow thread. Put the car's layers on, from its team's curve at the current round. False: not ready (no badge yet).
bool apply_car(const swofty::cars::live::Car &car)
{
    using swofty::cars::live::Cars;
    using swofty::cars::live::Layer;
    uint32_t i = car.index();
    if (i >= kCars)
        return true;
    auto lc = swofty::live::car(i);
    if (lc && swofty::pitlane::safety_car(*lc)) {
        clear_car(i);
        return true;
    }
    std::string team = team_of(i);
    if (team.empty())
        return false;
    clear_car(i);
    g_layers[i].team = team;
    {
        // 1.1.0: the real-world car rules of this season's year, on every 2026-spec car (the player's too)
        int year;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            year = g_career.empty() ? 0 : season_year(g_season);
        }
        const Era *e = real_regs ? era_for(year) : nullptr;
        auto base = car.get("ers.max_deploy_power");
        if (base && *base >= 250000.f && year) {
            std::lock_guard<std::mutex> lk(g_mu);
            if (!std::as_const(g_data)["car_spec_2026"].as_bool(false)) {
                g_data["car_spec_2026"] = true;
                g_dirty = true;
            }
        }
        if (e && base && *base >= 250000.f) {
            auto &L = g_layers[i].layers;
            auto c = Cars::car(car);
            L.push_back(Layer::scale(c, "engine.power_scale", e->ice, 20));
            // 1.0.27: engine.power_scale scales the fuel flow too (Car_FuelTank_StepBurn: flow = rad/s x torque x
            // bsfc x burn scale), so x1.375 burnt ~37 % more fuel a lap: races ran dry with 4 laps spare and lift and
            // coast couldn't win it back. The AI never runs short (the game floors AI fuel at 0.1 kg), so only the
            // player paid. Every mix's fuel_burn_scale x 1/ice keeps the fuel a lap stock.
            // Engine heat (Car_Engine_UpdateTemperature) = fuel flow x LHV - shaft power x CoefHeatAbsorbed (0.93).
            // Stock fuel energy is about 2.02 x shaft power (bsfc 4.75e-5 x LHV 42.5 MJ/kg), so stock heat ~ 1.09 P.
            // With the fuel back to stock and the shaft power x ice: heat ~ (2.02 - 0.93 ice) P. The temperature
            // scale puts it back to stock (1.0.26 used 1/ice, which was right only while the fuel flow was scaled).
            if (e->ice > 1.f) {
                const float heat = 2.02f - 0.93f * e->ice;
                const float temp = heat > 0.2f ? std::min(4.f, 1.09f / heat) : 4.f;
                for (const char *mix : {"lean", "standard", "rich", "max"}) {
                    L.push_back(Layer::scale(c, std::string("fuel_ecu.fuel_burn_scale.") + mix, 1.f / e->ice, 20));
                    L.push_back(Layer::scale(c, std::string("fuel_ecu.temperature_scale.") + mix, temp, 20));
                }
            }
            if (e->lap_mj > 0) {
                // 1.0.22: KERS-style. The stock mode cells are about None 0, Medium 0.75, Overtake 0.8, Hotlap 1, each
                // clamped to 1, so x2 on Overtake was cut back to 1 (no real boost) while Medium deployed on its own
                // all lap and spent the lap limit. Now: max power = the boost power, Overtake ERS mode (the game's name for Boost) at full cell (the
                // boost button, and the AI's push mode), Medium deploys nothing (engine only), Hotlap the base power.
                L.push_back(Layer::scale(c, "ers.max_deploy_power", e->deploy * e->overtake, 20));
                L.push_back(Layer::scale(c, "ers.deploy_scale.overtake", 1.25f, 20));
                L.push_back(Layer::scale(c, "ers.deploy_scale.medium", 0.f, 20));
                L.push_back(Layer::scale(c, "ers.deploy_scale.hotlap", 1.f / e->overtake, 20));
            } else {
                L.push_back(Layer::scale(c, "ers.max_deploy_power", e->deploy, 20));
                if (e->overtake != 1.f)
                    L.push_back(Layer::scale(c, "ers.deploy_scale.overtake", e->overtake, 20));
            }
            L.push_back(Layer::scale(c, "ers.max_brake_torque_mguk", e->harvest, 20));
            if (e->lap_mj > 0) { // 1.0.20: KERS-style lap limit, harvest capped to what may be deployed
                L.push_back(Layer::set(c, "ers.deploy_limit", e->lap_mj * 1e6f, 20));
                L.push_back(Layer::set(c, "ers.harvest_limit", e->lap_mj * 1e6f, 20));
                g_layers[i].store_j = e->store_mj * 1e6f; // 1.0.25: a smaller battery than the lap's energy
                g_layers[i].lap_j = e->lap_mj * 1e6f;
            }
            L.push_back(Layer::scale(c, "aero.lift_scale", e->lift, 20));
            L.push_back(Layer::scale(c, "aero.drag_scale", e->drag, 20));
            int bad = 0;
            for (const auto &l : L)
                bad += !l.ok();
            if (perf_log && (i == 0 || bad))
                swofty::log("[immersive-performance] car %u (%s): %s car regulations (%d): ICE x%.3f, deploy %.0f kW "
                            "(overtake %.0f kW)%s, harvest x%.3f, lap limit %s, fuel burn x%.3f, downforce x%.2f%s",
                            i, team.c_str(), e->name, year, e->ice, *base * e->deploy / 1000.f,
                            *base * e->deploy * e->overtake / 1000.f,
                            e->lap_mj > 0 ? " (normal mode: none, boost only)" : "", e->harvest,
                            e->lap_mj > 0 ? (std::to_string(e->lap_mj).substr(0, 3) + " MJ").c_str() : "stock",
                            e->ice > 1.f ? 1.f / e->ice : 1.f, e->lift,
                            bad ? (" (" + std::to_string(bad) + " NOT APPLIED)").c_str() : "");
        } else if (e && perf_log && i == 0 && base)
            swofty::log("[immersive-performance] car 0: not a 2026-spec car (deploy %.0f kW), the %d car rules are left off",
                        *base / 1000.f, year);
    }
    fault_layers(car, i, team, g_layers[i].layers); // 1.0.8
    wear_layer(car, i, team, g_layers[i].layers);   // 1.0.39
    Swing s = swing();
    if (s == Swing::off)
        return true;
    double v[kDepts], avg, x;
    std::string why;
    int round, rounds;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty())
            return true;
        if (!auto_rnd && ((g_my_team && team == "myteam") || (!g_my_team && !g_you.empty() && team == g_you)))
            why = "your team: its R&D is yours, so its AI car keeps the stock grip";
        const Curve &c = curve_for(team);
        x = season_x();
        for (int d = 0; d < kDepts; ++d)
            v[d] = team_value(team, c, x, d);
        avg = team_avg(team, c, x);
        round = g_round;
        rounds = g_rounds;
    }
    if (!why.empty()) {
        if (perf_log)
            swofty::log("[immersive-performance] car %u (%s): %s", i, team.c_str(), why.c_str());
        return true;
    }
    Amp a = amp(s);
    // 0.5 is the stock grip; the car itself comes from its R&D
    float grip = float(1 + (avg - 0.5) * 2.0 * a.grip);
    bool ai = car.is_ai();
    if (!ai)
        return true;
    auto &L = g_layers[i].layers;
    L.push_back(Layer::scale(Cars::car(car), "ai.grip_scale", grip, 20));
    if (perf_log)
        swofty::log("[immersive-performance] car %u (%s, round %d/%d): engine %.2f aero %.2f chassis %.2f -> AI grip x%.3f%s",
                    i, team.c_str(), round, rounds, v[engine], v[aero], v[chassis], grip,
                    L.back().ok() ? "" : " (NOT APPLIED)");
    return true;
}

// g_mu held. The season table, once per season and session.
void log_table()
{
    if (g_table_logged || g_curves.empty() || !perf_log)
        return;
    g_table_logged = true;
    std::vector<std::pair<double, std::string>> order;
    double x = season_x();
    for (const auto &[team, c] : g_curves)
        order.emplace_back(team_avg(team, c, x), team);
    std::sort(order.rbegin(), order.rend());
    swofty::log("[immersive-performance] season %d, round %d of %d (%s%s): pace order now (0..1)", g_season + 1, g_round,
                g_rounds, dev_str().c_str(), bool(test_mercedes_worst) ? ", MERCEDES WORST TEST" : "");
    for (const auto &[val, team] : order) {
        const Curve &c = g_curves[team];
        char carried[64] = "";
        if (c.prev >= 0)
            std::snprintf(carried, sizeof carried, " (last year %.2f, roll %.2f)", c.prev, c.rolled);
        std::string sw;
        for (const auto &[at, size] : c.bumps) {
            char b[32];
            std::snprintf(b, sizeof b, "%s%+.2f at %.0f %%", sw.empty() ? "" : ", ", size, at * 100);
            sw += b;
        }
        std::string ph;
        for (const auto &g : g_form)
            if (auto it = g.level.find(team); it != g.level.end())
                for (double l : it->second) {
                    char b[16];
                    std::snprintf(b, sizeof b, " %.2f", l);
                    ph += b;
                }
        if (!ph.empty()) {
            swofty::log("[immersive-performance]   %-12s %.2f now | start %.2f%s, phases%s | engine %+.2f aero %+.2f "
                        "chassis %+.2f (%s%s)",
                        team.c_str(), val, c.start, carried, ph.c_str(), c.dept[engine], c.dept[aero], c.dept[chassis],
                        c.tier.c_str(), swing() == Swing::realistic ? (top_band(team) ? ", top four" : ", midfield") : "");
            continue;
        }
        swofty::log("[immersive-performance]   %-12s %.2f now | start %.2f%s, development %+.2f around %.0f %% of the "
                    "season, ends %.2f | engine %+.2f aero %+.2f chassis %+.2f (%s%s) | swings %s",
                    team.c_str(), val, c.start, carried, c.dev, c.turn * 100, team_avg(team, c, 1.0), c.dept[engine],
                    c.dept[aero], c.dept[chassis], c.tier.c_str(),
                    swing() == Swing::realistic ? (top_band(team) ? ", top four" : ", midfield") : "",
                    sw.empty() ? "none" : sw.c_str());
    }
}

// ---- the R&D ------------------------------------------------------------------------------------------------------

namespace rnd = swofty::career::rnd;
namespace json = swofty::json;

// The game's team rows: stat id -> our team name ("mercedes", "redbull" ...), from entrants.teams.
std::map<int64_t, std::string> g_team_names;

std::string norm_team(std::string raw)
{
    for (char &c : raw)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    if (raw.size() > 5 && raw[0] == 's' && raw[1] == 'w' && std::isdigit(static_cast<unsigned char>(raw[2])) &&
        std::isdigit(static_cast<unsigned char>(raw[3])) && raw[4] == '_')
        raw = raw.substr(5);
    std::string k;
    for (char c : raw)
        if (c != '_' && c != '-' && c != ' ')
            k += c;
    if (k.size() > 2 && k.compare(k.size() - 2, 2, "26") == 0)
        k.resize(k.size() - 2);
    if (k.size() > 2 && k.compare(k.size() - 2, 2, "25") == 0)
        k.resize(k.size() - 2);
    if (k == "astonmartin" || k == "forceindia" || k == "racingpoint")
        return "astonmartin";
    if (k == "alfaromeo" || k == "sauber" || k == "audi" || k == "kicksauber")
        return "audi";
    if (k == "renault" || k == "lotus")
        return "alpine";
    if (k == "gmcadillac")
        return "cadillac";
    if (k == "racingbulls" || k == "alphatauri" || k == "tororosso" || k == "rb" || k == "vcarb")
        return "racingbulls";
    return k;
}

void read_team_names()
{
    if (!g_team_names.empty() || !swofty::db::available())
        return;
    swofty::db::Cursor cur{};
    if (swofty::db::open("entrants.teams", &cur) != swofty::db::Result::ok)
        return;
    do {
        swofty::db::Value v{};
        const char *label = swofty::db::row_name(&cur);
        if (label && swofty::db::cell(&cur, "stat_id", &v) == swofty::db::Result::ok)
            g_team_names[v.i] = norm_team(label);
    } while (swofty::db::step(&cur) == swofty::db::Result::ok);
    swofty::log("[immersive-performance] %zu team rows read from the game database", g_team_names.size());
}

// The game's department name -> our curve department (durability follows the team's average).
int dept_of(std::string_view d)
{
    if (d == "powertrain")
        return engine;
    if (d == "aerodynamics")
        return aero;
    if (d == "chassis")
        return chassis;
    if (d == "durability")
        return kDepts; // the average
    return -1;
}

bool committed(std::string_view st)
{
    return st == "in_progress" || st == "pending_development" || st == "in_development" || st == "pending_fitting" ||
           st == "completed";
}

std::string up_request(int64_t team, int64_t upgrade, int car = -1)
{
    std::string r = "{\"team\":" + std::to_string(team) + ",\"upgrade\":" + std::to_string(upgrade);
    if (car >= 0)
        r += ",\"car\":" + std::to_string(car);
    return r + "}";
}

// 1.0.36, flow thread. Every R&D write goes through here. The launcher answers SWOFTY_ASSET_LATE while the career isn't
// ready (no player in it yet): from the first late answer the rest of the visit's writes are not sent, nothing is marked
// as done, and the visit runs again (season_start_check).
bool g_rnd_late = false;

int rnd_write(std::string_view op, const std::string &q)
{
    if (g_rnd_late)
        return SWOFTY_ASSET_LATE;
    int r = op == "research"  ? rnd::research(q)
            : op == "develop" ? rnd::develop(q)
            : op == "fit"     ? rnd::fit(q)
            : op == "cancel"  ? rnd::cancel(q)
            : op == "reset"   ? rnd::reset(q)
                              : int(SWOFTY_ASSET_INVALID);
    g_rnd_late = r == SWOFTY_ASSET_LATE;
    return r;
}

// g_mu NOT held. The second half of a change whose first half went through (develop and fit after research, reset after
// cancel): a late one is kept with the career and sent first at the next try, since the part's state no longer shows it.
int rnd_follow(std::string_view op, const std::string &q)
{
    int r = rnd_write(op, q);
    if (r == SWOFTY_ASSET_LATE) {
        std::lock_guard<std::mutex> lk(g_mu);
        auto w = json::Value::object();
        w["op"] = std::string(op);
        w["request"] = q;
        auto &l = g_data["late"];
        if (!l.is_array())
            l = json::Value::array();
        l.push_back(w);
        g_dirty = true;
    }
    return r;
}

// g_mu NOT held. Sends the kept writes, in order; those still late are kept again.
void rnd_replay()
{
    std::vector<std::pair<std::string, std::string>> l;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty())
            return;
        if (const auto *a = std::as_const(g_data)["late"].if_array())
            for (const auto &w : *a)
                l.push_back({std::string(w["op"].as_string()), std::string(w["request"].as_string())});
        if (l.empty())
            return;
        g_data["late"] = json::Value::array();
        g_dirty = true;
    }
    int ok = 0, late = 0;
    for (const auto &[op, q] : l) {
        int r = rnd_follow(op, q);
        ok += r == SWOFTY_ASSET_OK;
        late += r == SWOFTY_ASSET_LATE;
    }
    swofty::log("[immersive-performance] R&D writes kept from a late answer: %d done, %d refused, %d still late", ok,
                int(l.size()) - ok - late, late);
}

// True when this visit got a late answer: the caller stops there with nothing marked, and it is tried again.
bool rnd_stopped(const char *where)
{
    if (!g_rnd_late)
        return false;
    g_late_retry = true;
    swofty::log("[immersive-performance] R&D: the career isn't ready yet (late answer, %s): trying again in 10 s", where);
    return true;
}

struct Row {
    int64_t hash;
    std::string state;
    bool locked; // needs a higher facility level (My Team: the AI teams' factories cap their trees)
};

// One team's rows for one car tree (car 0), by our department; shared engine rows left out.
bool read_rows(int64_t team, std::vector<Row> rows[kDepts + 1], bool &develop_lifecycle, int car = -1)
{
    auto text = rnd::upgrades(team);
    if (!text)
        return false;
    json::Value j = json::parse(*text);
    develop_lifecycle = j["lifecycle"].as_string() == "research_develop_fit";
    for (int d = 0; d <= kDepts; ++d)
        rows[d].clear();
    if (const auto *arr = j["upgrades"].if_array())
        for (const auto &u : *arr) {
            if (u["car"].as_int(0) != (car < 0 ? 0 : car) || u["shared"].as_bool(false))
                continue;
            int d = dept_of(u["department"].as_string());
            if (d < 0)
                continue;
            bool locked = u["facility_locked"].as_bool(false) || u["reason"].as_string() == "facility_locked";
            rows[d].push_back({u["upgrade"].as_int(0), std::string(u["state"].as_string()), locked});
        }
    return true;
}

struct Moved {
    int added = 0, removed = 0, refused = 0;
};

// Move one team's tree towards its targets. exact: also remove extra upgrades with no slack (a season's start).
// cap[d]: -1 free; -2 record the team's count now into cap[d] and hold it; >= 0 hold the department at that count (no
// new upgrades; the game's own AI R&D taken back above it), from a regulation change's announcement to its reset.
// car >= 0 (1.0.12, your My Team cars with Automatic R&D): that car's own tree; a part already researched for the other
// car (pending development) only needs its build.
// add_only (1.0.33): only add up to the targets, never take back (your team's start share).
Moved steer_team(int64_t team, const double target[kDepts + 1], bool exact, std::string &line, int *cap, int car = -1,
                 bool add_only = false)
{
    Moved m;
    std::vector<Row> rows[kDepts + 1];
    bool dev = false;
    for (int pass = 0; pass < 8; ++pass) {
        if (!read_rows(team, rows, dev, car))
            return m;
        bool any = false;
        for (int d = 0; d <= kDepts; ++d) {
            // 0.2.13: the share is of the part of the tree the team's facilities unlock, so in My Team (where the AI
            // factories stop the trees at about a third) the top teams stay apart instead of all hitting the lock.
            int total = int(rows[d].size()), have = 0, reach = 0;
            for (const auto &r : rows[d]) {
                bool c = committed(r.state) && !(car >= 0 && r.state == "pending_development");
                have += c;
                // 1.0.38: only My Team has facilities. In Driver Career the game marks the next rows facility-locked as
                // soon as one upgrade is added, which shrank the target mid-visit and took three upgrades back again.
                reach += c || !r.locked || !dev;
            }
            int want = int(std::lround(target[d] * reach));
            bool held = cap && cap[d] != -1;
            if (held) {
                if (cap[d] == -2)
                    cap[d] = have;
                want = std::min(have, cap[d]);
            }
            if (pass == 0) {
                char b[64];
                if (reach < total)
                    std::snprintf(b, sizeof b, " %s %d->%d/%d(of %d)", d == kDepts ? "durability" : kDeptName[d], have,
                                  want, reach, total);
                else
                    std::snprintf(b, sizeof b, " %s %d->%d/%d", d == kDepts ? "durability" : kDeptName[d], have, want,
                                  total);
                line += b;
            }
            if (have < want) {
                for (const auto &r : rows[d]) {
                    if (have >= want)
                        break;
                    bool researched = car >= 0 && r.state == "pending_development";
                    if ((r.state != "available" && !researched) || (r.locked && dev))
                        continue;
                    std::string q = up_request(team, r.hash, car);
                    int rr = researched ? int(SWOFTY_ASSET_OK) : rnd_write("research", q);
                    if (rr == SWOFTY_ASSET_LATE)
                        return m;
                    if (rr != SWOFTY_ASSET_OK) {
                        ++m.refused;
                        continue;
                    }
                    if (dev) {
                        rnd_follow("develop", q);
                        if (car >= 0)
                            rnd_follow("fit", q);
                        else {
                            rnd_follow("fit", up_request(team, r.hash, 0));
                            rnd_follow("fit", up_request(team, r.hash, 1));
                        }
                    }
                    ++have;
                    ++m.added;
                    any = true;
                }
            } else if (!add_only && have > want + (exact || held ? 0 : 1)) { // 1.0.38: one over, was two
                // newest last: cancel or reset from the end of the tree
                for (auto it = rows[d].rbegin(); it != rows[d].rend() && have > want; ++it) {
                    if (!committed(it->state))
                        continue;
                    if (car >= 0 && it->state == "pending_development")
                        continue; // not on this car
                    auto take_back = [&](int c) {
                        std::string q = up_request(team, it->hash, c);
                        int r = rnd_write(it->state == "completed" ? "reset" : "cancel", q);
                        if (r == SWOFTY_ASSET_OK && it->state != "completed")
                            rnd_follow("reset", q);
                        return r;
                    };
                    int r = take_back(car);
                    if (r == SWOFTY_ASSET_LATE)
                        return m;
                    if (r != SWOFTY_ASSET_OK && car < 0) {
                        // 1.0.14: My Team AI teams: a part on both cars is taken back one car at a time
                        int r0 = take_back(0), r1 = take_back(1);
                        if (r0 == SWOFTY_ASSET_OK || r1 == SWOFTY_ASSET_OK)
                            r = SWOFTY_ASSET_OK;
                    }
                    if (r != SWOFTY_ASSET_OK) {
                        ++m.refused;
                        continue;
                    }
                    --have;
                    ++m.removed;
                    any = true;
                }
            }
        }
        if (!any)
            break; // nothing moved: done, or only locked upgrades left (newly unlocked ones show on the next pass)
    }
    return m;
}

// ---- the stock-car correction ------------------------------------------------------------------------------------
// Each team's stock car is different (Mercedes' is the strongest), so the same R&D share isn't the same pace. After a
// weekend, each team's fastest AI best lap per session is compared with the R&D level it had: a least-squares line
// through (level, gap to the field's median) gives the pace a level should mean, and a team off that line has its
// correction moved towards it. Effective level = curve value + correction. Kept in calibration.json for every career.

std::mutex g_cal_mu;
std::map<std::string, double> g_comp;                      // team -> correction (value units, -0.4 .. +0.4)
std::map<std::string, int> g_comp_n;                       // team -> sessions learned from
std::map<std::string, uint32_t> g_sess_best;               // this session: team -> fastest AI best lap (ms)
std::vector<std::map<std::string, uint32_t>> g_samples;    // finished sessions since the last Team HQ visit
std::map<std::string, double> g_last_eff;                  // team -> the level its R&D was last steered to
std::string g_player_team;                                 // Driver Career: your team (its R&D is yours)
bool g_cal_loaded = false;

void cal_load()
{
    std::lock_guard<std::mutex> lk(g_cal_mu);
    if (g_cal_loaded || !swofty::storage::available())
        return;
    g_cal_loaded = true;
    // seed: Mercedes' stock car was midfield with no upgrades at all against 10-40 % for the rest (0.2.0 test)
    g_comp["mercedes"] = -0.25;
    std::string text;
    if (swofty::storage::read("calibration.json", text) == swofty::storage::Result::ok) {
        json::Value j = json::parse(text);
        if (const auto *teams = j["teams"].if_object())
            for (const auto &[team, v] : *teams) {
                g_comp[team] = std::clamp(v["comp"].as_double(0), -0.4, 0.4);
                g_comp_n[team] = int(v["sessions"].as_int(0));
            }
    }
    std::string line;
    for (const auto &[team, c] : g_comp) {
        char b[48];
        std::snprintf(b, sizeof b, " %s %+.2f", team.c_str(), c);
        line += b;
    }
    swofty::log("[immersive-performance] stock-car corrections%s:%s", text.empty() ? " (first run, seed)" : "", line.c_str());
}

void cal_save()
{
    json::Value j = json::Value::object();
    j["version"] = int64_t(1);
    auto teams = json::Value::object();
    {
        std::lock_guard<std::mutex> lk(g_cal_mu);
        for (const auto &[team, c] : g_comp) {
            auto v = json::Value::object();
            v["comp"] = c;
            v["sessions"] = int64_t(g_comp_n[team]);
            teams[team] = v;
        }
    }
    j["teams"] = teams;
    auto r = swofty::storage::write("calibration.json", json::dump(j, 1));
    if (r != swofty::storage::Result::ok)
        swofty::log("[immersive-performance] could not save calibration.json (%s)", swofty::storage::name(r));
}

double comp_of(const std::string &team)
{
    if (swing() != Swing::wild)
        return 0; // Realistic: the stock cars keep their differences
    std::lock_guard<std::mutex> lk(g_cal_mu);
    auto it = g_comp.find(team);
    return it == g_comp.end() ? 0 : it->second;
}

// Frame. One AI car's best lap this session.
void cal_note(const std::string &team, uint32_t ms)
{
    if (team.empty() || team == "myteam" || ms < 20000)
        return;
    std::lock_guard<std::mutex> lk(g_cal_mu);
    auto &b = g_sess_best[team];
    if (!b || ms < b)
        b = ms;
}

// The session ended (a new one starts, or Team HQ): keep it if enough teams set a lap.
void cal_fold()
{
    std::lock_guard<std::mutex> lk(g_cal_mu);
    if (g_sess_best.size() >= 8)
        g_samples.push_back(g_sess_best);
    g_sess_best.clear();
}

// Team HQ, before steering: learn from the weekend's sessions.
void cal_learn()
{
    cal_fold();
    std::vector<std::map<std::string, uint32_t>> samples;
    std::map<std::string, double> eff;
    std::string player;
    {
        std::lock_guard<std::mutex> lk(g_cal_mu);
        samples.swap(g_samples);
        eff = g_last_eff;
        player = g_player_team;
    }
    if (swing() != Swing::wild || samples.empty() || eff.size() < 8)
        return;
    std::map<std::string, double> sum_dv;
    std::map<std::string, int> count;
    int used = 0;
    for (const auto &smp : samples) {
        std::vector<uint32_t> times;
        for (const auto &[t, ms] : smp)
            times.push_back(ms);
        std::sort(times.begin(), times.end());
        double med = times[times.size() / 2];
        std::vector<std::pair<double, double>> pts; // (level, gap %)
        std::vector<std::string> names;
        for (const auto &[t, ms] : smp) {
            auto e = eff.find(t);
            if (e == eff.end() || t == player)
                continue;
            double gap = (ms / med - 1) * 100;
            if (std::abs(gap) > 6)
                continue; // a car that had trouble
            pts.emplace_back(e->second, gap);
            names.push_back(t);
        }
        if (pts.size() < 8)
            continue;
        double n = double(pts.size()), sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (auto [x, y] : pts) {
            sx += x;
            sy += y;
            sxx += x * x;
            sxy += x * y;
        }
        double den = n * sxx - sx * sx;
        double b = den > 1e-6 ? (n * sxy - sx * sy) / den : -1.5;
        b = std::clamp(b, -4.0, -0.5); // gap % across the whole level range; flatter than 0.5 % is noise
        double a = (sy - b * sx) / n;
        for (size_t i = 0; i < pts.size(); ++i) {
            double r = pts[i].second - (a + b * pts[i].first); // > 0: slower than its level says
            sum_dv[names[i]] += r / -b;                        // the level it's missing
            ++count[names[i]];
        }
        ++used;
    }
    if (!used)
        return;
    std::string line;
    {
        std::lock_guard<std::mutex> lk(g_cal_mu);
        for (const auto &[t, s] : sum_dv) {
            double dv = s / count[t];
            int &k = g_comp_n[t];
            double rate = std::max(0.15, 0.5 / (1 + k / 6.0)); // quick at first, steadier later
            double before = g_comp[t];
            g_comp[t] = std::clamp(before + rate * dv, -0.4, 0.4);
            k += count[t];
        }
        // only the differences between teams matter
        double mean = 0;
        for (const auto &[t, c] : g_comp)
            mean += c;
        mean /= double(g_comp.size());
        for (auto &[t, c] : g_comp) {
            c -= mean;
            char b[48];
            std::snprintf(b, sizeof b, " %s %+.2f", t.c_str(), c);
            line += b;
        }
    }
    swofty::log("[immersive-performance] stock-car corrections from %d session(s):%s", used, line.c_str());
    cal_save();
}

// ---- regulation change logging ---------------------------------------------------------------------------------

uint64_t fnv_more(uint64_t h, std::string_view s)
{
    for (unsigned char c : s)
        h = (h ^ c) * 0x100000001b3ull;
    return h;
}

// Once: the confirmation rounds the game loaded, to check the database edit applied.
void log_reg_schedule()
{
    static bool done = false;
    if (done || !swofty::db::available())
        return;
    done = true;
    const uint64_t tables[] = {0x13c5d2048aa484f5ull, 0x9ae6dfffe0087d19ull, 0xb1348dfb272414caull, 0xe8c5a1a91a517539ull};
    std::string line;
    for (uint64_t t : tables) {
        char b[96];
        int vals[2] = {-1, -1};
        const char *paths[2] = {".regulation_changes_schedule_0.regulation_change_season_0.2_rumour_weekend",
                                ".regulation_changes_schedule_0.regulation_change_season_0.3_confirmation_weekend"};
        for (int k = 0; k < 2; ++k) {
            swofty::db::Value v{};
            if (swofty::db::get(fnv_more(t, paths[k]), &v) == swofty::db::Result::ok)
                vals[k] = int(v.s && !v.i ? std::atoi(v.s) : v.i);
        }
        std::snprintf(b, sizeof b, " %016llx: rumour %d, confirmed %d;", (unsigned long long)t, vals[0], vals[1]);
        line += b;
    }
    swofty::log("[immersive-performance] regulation schedules loaded (first season of the first schedule):%s",
                line.c_str());
}

// Every Team HQ visit: each team's upgrades by department and state (car 0, shared rows too), and once the fields an
// upgrade row has, to see what a regulation change and adapting do to the trees.
void log_rnd_states(const json::Value &teams_json, const std::map<int64_t, std::string> &names, bool my_team)
{
    if (!perf_log)
        return;
    static bool fields_logged = false;
    if (const auto *teams = teams_json["teams"].if_array())
        for (const auto &t : *teams) {
            int64_t key = t["team"].as_int(0), stat = t["team_stat"].as_int(-1);
            bool player = t["player"].as_bool(false);
            auto n = names.find(stat);
            std::string team = player && my_team ? "myteam" : n != names.end() ? n->second : std::to_string(stat);
            auto text = rnd::upgrades(key);
            if (!text)
                continue;
            json::Value j = json::parse(*text);
            std::map<std::string, std::map<std::string, int>> by;
            if (const auto *arr = j["upgrades"].if_array())
                for (const auto &u : *arr) {
                    if (u["car"].as_int(0) != 0)
                        continue;
                    std::string st(u["state"].as_string());
                    if (u["shared"].as_bool(false))
                        st += "(shared)";
                    ++by[std::string(u["department"].as_string())][st];
                    if (!fields_logged) {
                        fields_logged = true;
                        std::string f;
                        if (const auto *o = u.if_object())
                            for (const auto &[k, v] : *o)
                                f += " " + k;
                        swofty::log("[immersive-performance] R&D upgrade fields:%s", f.c_str());
                    }
                }
            std::string line;
            for (const auto &[d, states] : by) {
                line += " | " + d + ":";
                for (const auto &[st, c] : states)
                    line += " " + st + " " + std::to_string(c);
            }
            swofty::log("[immersive-performance] R&D states %s%s%s", team.c_str(), player ? " (yours)" : "", line.c_str());
        }
}

// Flow thread, at Team HQ. Every team's R&D towards its curve at the current round.
// ---- regulation changes (0.2.6) ----------------------------------------------------------------------------------
// seasons.<N>.regs = {"depts": [..], "announced": bool, "applied": bool}: the change that applies at season N's start.
// Department indices as the targets: 0 power unit, 1 aerodynamics, 2 chassis, 3 durability.

const char *kRegName[kDepts + 1] = {"power unit", "aerodynamics", "chassis", "durability"};

std::string_view regs_mode()
{
    static int mode = -1; // -1 unread, 0 off (game's own), 1 sometimes, 2 every
    if (mode < 0 && swofty::db::available()) {
        swofty::db::Value v{};
        uint64_t key = fnv_more(0x13c5d2048aa484f5ull,
                                ".regulation_changes_schedule_0.regulation_change_season_0.2_rumour_weekend");
        if (swofty::db::get(key, &v) == swofty::db::Result::ok) {
            int w = int(v.s && !v.i ? std::atoi(v.s) : v.i);
            mode = w == 99 ? 1 : w == 98 ? 2 : 0;
            swofty::log("[immersive-performance] regulation changes: %s (rumour weekend %d in the built database)",
                        mode == 1 ? "the addon's, sometimes" : mode == 2 ? "the addon's, every season"
                                                                : "the game's own (setting Off)", w);
        }
    }
    return mode == 1 ? "sometimes" : mode == 2 ? "every" : "off";
}

int reg_mask(const json::Value &r)
{
    int m = 0;
    if (const auto *a = r["depts"].if_array())
        for (const auto &e : *a) {
            int d = int(e.as_int(-1));
            if (d >= 0 && d <= kDepts)
                m |= 1 << d;
        }
    return m;
}

// 1.0.6: partial regulation resets. seasons.<N>.regs.partial lists the departments where only half of each team's
// upgrades (the newest, from the top of the tree) are taken back; the others in depts are full resets (back to zero).
// Records from before 1.0.6 have no "partial": all full.
constexpr double kPartialShare = 0.5;

int reg_partial(const json::Value &r)
{
    int m = 0;
    if (const auto *a = r["partial"].if_array())
        for (const auto &e : *a) {
            int d = int(e.as_int(-1));
            if (d >= 0 && d <= kDepts)
                m |= 1 << d;
        }
    return m & reg_mask(r);
}

std::string reg_list(int mask);

// "the power unit (full reset) and the chassis (partial reset)"
std::string reg_kinds(int mask, int partial)
{
    std::string full = reg_list(mask & ~partial), part = reg_list(mask & partial);
    if (part.empty())
        return full + " (full reset)";
    if (full.empty())
        return part + " (partial reset)";
    return full + " (full reset) and " + part + " (partial reset)";
}

std::string reg_list(int mask)
{
    std::vector<std::string> n;
    for (int d = 0; d <= kDepts; ++d)
        if (mask & (1 << d))
            n.push_back(kRegName[d]);
    std::string s;
    for (size_t i = 0; i < n.size(); ++i)
        s += (i == 0 ? "" : i + 1 == n.size() ? " and " : ", ") + n[i];
    return s;
}

// g_mu held. Roll the next season's change once (none while the option is off).
void reg_roll_next()
{
    if (g_season < 0 || regs_mode() == "off")
        return;
    auto &r = g_data["seasons"][std::to_string(g_season + 1)]["regs"];
    if (r.is_object())
        return;
    auto v = json::Value::object();
    auto a = json::Value::array();
    int mask = 0, partial = 0;
    int ny = real_regs ? season_year(g_season + 1) : 0;
    const char *why = "";
    if (ny == 2030) {
        mask = 1 << 0; // the real 2030 power unit change, alone: a full reset (milestone)
        why = " (the real-world 2030 power unit regulations)";
    } else if ((ny >= 2026 && ny < 2030) || (ny > 2030 && ny < 2040)) {
        // real-world years: 2027 always brings an aero change (floor, plank, wing); 1.0.5: the projected 2033 and 2035
        // steps bring aero changes too. 1.0.6: full resets only at the milestones (2030 power unit, 2035 aero, the
        // mid-cycle update); every other change is partial, and the power unit can have partial resets too.
        bool force = ny == 2027 || ny == 2033 || ny == 2035;
        if (force || regs_mode() == "every" || uniform() < 0.5) {
            double u = uniform();
            int n = u < 0.55 ? 1 : u < 0.9 ? 2 : 3;
            int order[kDepts + 1] = {0, 1, 2, 3};
            std::shuffle(order, order + kDepts + 1, rng());
            for (int i = 0; i < n; ++i)
                mask |= 1 << order[i];
            if (force)
                mask |= 1 << 1;
            partial = mask;
            if (ny == 2035)
                partial &= ~(1 << 1); // the 2035 aero change is a full reset
            why = ny > 2030 ? (ny == 2035 ? " (projected 2035 mid-cycle update: full aero reset)"
                               : force   ? " (projected aero changes)"
                                         : " (projected years)")
                  : force ? " (real-world 2027 aero changes)"
                          : " (real-world years: partial resets until 2030)";
        }
    } else if (regs_mode() == "every" || uniform() < 0.5) {
        double u = uniform();
        int n = u < 0.45 ? 1 : u < 0.85 ? 2 : 3;
        int order[kDepts + 1] = {0, 1, 2, 3};
        std::shuffle(order, order + kDepts + 1, rng());
        for (int i = 0; i < n; ++i) {
            mask |= 1 << order[i];
            if (uniform() >= 0.3)
                partial |= 1 << order[i]; // 1.0.6: about 30 % full resets, the rest partial
        }
    }
    auto pa = json::Value::array();
    for (int d = 0; d <= kDepts; ++d) {
        if (mask & (1 << d))
            a.push_back(int64_t(d));
        if (partial & mask & (1 << d))
            pa.push_back(int64_t(d));
    }
    v["depts"] = a;
    v["partial"] = pa;
    v["announced"] = false;
    v["applied"] = false;
    r = v;
    g_dirty = true;
    swofty::log("[immersive-performance] regulations for season %d%s: %s%s", g_season + 2,
                ny ? (" (" + std::to_string(ny) + ")").c_str() : "",
                mask ? ("a change to the " + reg_kinds(mask, partial)).c_str() : "no change", why);
}

// The share of a new-regulation department the AI teams have rebuilt by x: zero at the first round, the curve's full
// value from three quarters of the season on.
double reg_ramp(double x, bool partial = false)
{
    double r = std::clamp(x / 0.75, 0.0, 1.0);
    return partial ? kPartialShare + (1 - kPartialShare) * r : r; // 1.0.6: a partial reset rebuilds from half
}

// Reset a team's upgrades in the masked departments (shared engine rows too; car 0's tree): all of them, or in the
// partial departments (1.0.6) the newest half, from the top of the tree down so no kept upgrade loses its prerequisite.
Moved reg_reset_team(int64_t team, int mask, int partial = 0)
{
    Moved m;
    auto text = rnd::upgrades(team);
    if (!text)
        return m;
    json::Value j = json::parse(*text);
    std::vector<std::pair<int64_t, std::string>> rows[kDepts + 1]; // committed rows by department, tree order
    if (const auto *arr = j["upgrades"].if_array())
        for (const auto &u : *arr) {
            if (u["car"].as_int(0) != 0)
                continue;
            int d = dept_of(u["department"].as_string());
            if (d < 0 || !(mask & (1 << d)))
                continue;
            std::string st(u["state"].as_string());
            if (committed(st))
                rows[d].push_back({u["upgrade"].as_int(0), st});
        }
    for (int d = 0; d <= kDepts; ++d) {
        size_t n = rows[d].size();
        size_t take = (partial & (1 << d)) ? size_t(std::lround(n * kPartialShare)) : n;
        for (size_t i = 0; i < take; ++i) {
            const auto &[up, st] = rows[d][n - 1 - i];
            std::string q = up_request(team, up);
            int r = rnd_write(st == "completed" ? "reset" : "cancel", q);
            if (r == SWOFTY_ASSET_LATE)
                return m;
            if (r == SWOFTY_ASSET_OK && st != "completed")
                rnd_follow("reset", q);
            if (r == SWOFTY_ASSET_OK)
                ++m.removed;
            else
                ++m.refused;
        }
    }
    return m;
}

// 1.0.1: the game's own regulation system, switched off in the career itself (OUR OWN OFFSETS: may need fixing after a
// game update; Steam build 26566308 mapped). The career's UpgradesRegulationChangesComponent (0xd88 bytes, vtable at
// +0x000 and +0x208) keeps the regulation schedule the game copied in when the career was created (records at
// +0x2f8..+0x300, 0x40 bytes each: season, rumour weekend, confirmation weekend, departments) and a byte at +0x290, its
// saved "system_status" (1 from the constructor; read back from the save by vtable slot 3). Every regulation check the
// game makes (is the change confirmed, is this department affected, how much may be adapted) returns "no" while the
// byte is 0, so the game's changes and adapting stop in every career, however old. The constructor is found by its
// byte pattern, which gives both vtables; the component itself by a scan of the game's heap for them. The byte is
// saved with the career: with the setting on Off (base game), the addon sets it back to 1 in careers it switched off.
// Where the pattern or the component isn't found (the EA app build is unmapped), the undo below is the fallback.
constexpr const char *kRegCtorSite = "48 8D 05 ?? ?? ?? ?? 48 89 06 48 8D 05 ?? ?? ?? ?? 48 89 86 08 02 00 00 "
                                     "C6 86 90 02 00 00 01 48 8B 84 24 ?? ?? 00 00 48 8D 8E B0 02 00 00";
// The pattern's bytes (0x100 = any), checked by hand at the Steam 26566308 address when the scan finds the code twice
// (the running game holds a second copy of it; the first hit is the real one).
constexpr uint16_t kRegCtorBytes[] = {0x48, 0x8D, 0x05, 0x100, 0x100, 0x100, 0x100, 0x48, 0x89, 0x06, 0x48, 0x8D, 0x05,
                                      0x100, 0x100, 0x100, 0x100, 0x48, 0x89, 0x86, 0x08, 0x02, 0x00, 0x00,
                                      0xC6, 0x86, 0x90, 0x02, 0x00, 0x00, 0x01};
constexpr uintptr_t kRegCtorSteamRva = 0xd08355;
constexpr size_t kRegVt2 = 0x208, kRegStatus = 0x290;
uintptr_t g_reg_vt1 = 0, g_reg_vt2 = 0;
bool g_reg_looked = false, g_reg_none_logged = false;
std::atomic<uintptr_t> g_reg_comp{0};
std::atomic<bool> g_reg_scanning{false};
std::atomic<int> g_reg_want{-1}; // the byte to keep: 0 off, 1 on, -1 leave alone
unsigned long long g_reg_last_scan = 0;

// Off (base game): the career's byte is back on, so the addon no longer owes it a restore.
void reg_restored()
{
    std::lock_guard<std::mutex> lk(g_mu);
    if (std::as_const(g_data)["game_regs_off"].as_bool(false)) {
        g_data["game_regs_off"] = false;
        g_dirty = true;
    }
}

bool in_image(uintptr_t v)
{
    uintptr_t base = swofty::api && swofty::api->module_base ? swofty::api->module_base() : 0;
    return base && v >= base && v < base + 0x10000000;
}

// SEH only (no C++ objects): the heap can change under the scan.
int reg_scan_region(const uint8_t *p, size_t n, uintptr_t vt1, uintptr_t vt2, uintptr_t *out, int max)
{
    int found = 0;
    __try {
        for (size_t o = 0; o + kRegStatus + 8 <= n; o += 16) {
            if (*reinterpret_cast<const uintptr_t *>(p + o) != vt1 ||
                *reinterpret_cast<const uintptr_t *>(p + o + kRegVt2) != vt2 || p[o + kRegStatus] > 1)
                continue;
            if (found < max)
                out[found] = uintptr_t(p + o);
            ++found;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return found;
}

// The byte now (0/1), after writing set (0/1, or -1 to only read); -1 when obj is no longer the component.
int reg_status(uintptr_t obj, uintptr_t vt1, uintptr_t vt2, int set)
{
    __try {
        if (!obj || *reinterpret_cast<const uintptr_t *>(obj) != vt1 ||
            *reinterpret_cast<const uintptr_t *>(obj + kRegVt2) != vt2)
            return -1;
        volatile uint8_t *f = reinterpret_cast<volatile uint8_t *>(obj + kRegStatus);
        if (*f > 1)
            return -1;
        if (set == 0 || set == 1)
            *f = uint8_t(set);
        return *f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool reg_find_vtables()
{
    if (g_reg_looked)
        return g_reg_vt1 != 0;
    g_reg_looked = true;
    if (!swofty::api || !swofty::api->scan)
        return false;
    uintptr_t site = 0;
    int n = 0;
    for (const char *sec : {".xtls", ".tls$"}) {
        n = swofty::api->scan(sec, kRegCtorSite, &site);
        if (n == 1 && site)
            break;
    }
    if ((n != 1 || !site) && swofty::api->module_base) {
        // the known Steam address, if its bytes are the pattern's
        uintptr_t at = swofty::api->module_base() + kRegCtorSteamRva;
        bool same = true;
        for (size_t i = 0; i < std::size(kRegCtorBytes) && same; ++i) {
            uint8_t b = 0;
            same = swofty::mem::read(at + i, b) && (kRegCtorBytes[i] == 0x100 || b == kRegCtorBytes[i]);
        }
        if (same) {
            site = at;
            n = 1;
        }
    }
    if (n != 1 || !site) {
        swofty::log("[immersive-performance] the game's regulation system: the constructor pattern has %d hits on this "
                    "build; the addon undoes the game's changes instead (puts taken upgrades back)",
                    n);
        return false;
    }
    int32_t r1 = 0, r2 = 0;
    std::memcpy(&r1, reinterpret_cast<const void *>(site + 3), 4);
    std::memcpy(&r2, reinterpret_cast<const void *>(site + 13), 4);
    uintptr_t v1 = site + 7 + int64_t(r1), v2 = site + 17 + int64_t(r2);
    if (!in_image(v1) || !in_image(v2) || v2 - v1 != 0x270) {
        swofty::log("[immersive-performance] the game's regulation system: the vtables the pattern gives aren't in the "
                    "game's image; the addon undoes the game's changes instead");
        return false;
    }
    g_reg_vt1 = v1;
    g_reg_vt2 = v2;
    swofty::log("[immersive-performance] the game's regulation system: constructor at base+0x%llx",
                (unsigned long long)(site - swofty::api->module_base()));
    return true;
}

void reg_scan_thread()
{
    auto t0 = GetTickCount64();
    uintptr_t found[8] = {};
    int total = 0;
    size_t bytes = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t a = 0x10000; a < 0x7fffffff0000ull && VirtualQuery(reinterpret_cast<void *>(a), &mbi, sizeof mbi);
         a = uintptr_t(mbi.BaseAddress) + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || mbi.Type != MEM_PRIVATE || (mbi.Protect & 0xff) != PAGE_READWRITE ||
            (mbi.Protect & (PAGE_GUARD | PAGE_NOCACHE | PAGE_WRITECOMBINE)))
            continue; // 1.0.3: graphics memory (write-combined) took most of 1.0.2's 145 s scan
        bytes += mbi.RegionSize;
        int k = reg_scan_region(static_cast<const uint8_t *>(mbi.BaseAddress), mbi.RegionSize, g_reg_vt1, g_reg_vt2,
                                found + std::min(total, 8), 8 - std::min(total, 8));
        total += k;
    }
    int want = g_reg_want.load(), was = -1;
    for (int i = 0; i < std::min(total, 8); ++i) {
        int w = reg_status(found[i], g_reg_vt1, g_reg_vt2, -1);
        if (w < 0)
            continue;
        if (was < 0)
            was = w;
        reg_status(found[i], g_reg_vt1, g_reg_vt2, want);
        g_reg_comp.store(found[i]);
    }
    if (want == 1 && was >= 0)
        reg_restored();
    swofty::log("[immersive-performance] the game's regulation system: %d component(s) found in %.0f MB in %llu ms; "
                "%s",
                total, bytes / 1048576.0, (unsigned long long)(GetTickCount64() - t0),
                !total     ? "none yet (the career isn't built yet); looking again at the next Team HQ visit"
                : want == 0 ? (was == 1 ? "switched OFF (was on): no game regulation changes, no adapting"
                                        : "already off")
                : want == 1 ? (was == 0 ? "switched back ON (Off (base game))" : "on (Off (base game))")
                            : "left alone");
    g_reg_scanning.store(false);
}

// Flow thread. own: the addon's regulation changes are on (switch the game's off); else back on where we turned it off.
void reg_system(bool own)
{
    bool restore;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty())
            return;
        restore = std::as_const(g_data)["game_regs_off"].as_bool(false);
        if (own && !restore) {
            g_data["game_regs_off"] = true;
            g_dirty = true;
        }
    }
    int want = own ? 0 : restore ? 1 : -1;
    g_reg_want.store(want);
    if (want < 0 || !reg_find_vtables())
        return;
    int now = reg_status(g_reg_comp.load(), g_reg_vt1, g_reg_vt2, want);
    if (now >= 0) {
        if (want == 1)
            reg_restored();
        return; // the known component, set
    }
    g_reg_comp.store(0);
    auto t = GetTickCount64();
    if (g_reg_last_scan && t - g_reg_last_scan < 60000)
        return; // at most one heap scan a minute
    if (!g_reg_scanning.exchange(true)) {
        g_reg_last_scan = t;
        std::thread(reg_scan_thread).detach();
    }
}

// 1.0.3: the launcher's site_Career_UpgradeAutoFitDeptGate sits in the function the game runs for each team once
// one of its regulation changes is confirmed (Steam 0x141248b20); its frame keeps the component at rsp+0x38. Catching
// it there switches the system off at once, without the heap scan (which can take minutes on a full heap).
int reg_frame_comp(uintptr_t rsp, uintptr_t vt1, uintptr_t vt2, uintptr_t *out)
{
    __try {
        uintptr_t obj = *reinterpret_cast<const uintptr_t *>(rsp + 0x38);
        if (!obj || *reinterpret_cast<const uintptr_t *>(obj) != vt1 ||
            *reinterpret_cast<const uintptr_t *>(obj + kRegVt2) != vt2)
            return 0;
        *out = obj;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

std::atomic<bool> g_reg_site_logged{false};

void reg_site(SwoftyContext *c)
{
    int want = g_reg_want.load();
    if (want != 0 || !g_reg_vt1 || !c)
        return;
    uintptr_t obj = 0;
    if (!reg_frame_comp(c->rsp, g_reg_vt1, g_reg_vt2, &obj))
        return;
    int was = reg_status(obj, g_reg_vt1, g_reg_vt2, -1);
    reg_status(obj, g_reg_vt1, g_reg_vt2, 0);
    g_reg_comp.store(obj);
    if (!g_reg_site_logged.exchange(true))
        swofty::log("[immersive-performance] the game's regulation system: component caught where the game applies a "
                    "confirmed change; %s",
                    was == 1 ? "switched OFF (was on)" : "already off");
}

const swofty::detail::mixin reg_site_mixin{"site_Career_UpgradeAutoFitDeptGate", SWOFTY_MIXIN_SITE, 0,
                                           (void *)&reg_site, nullptr};

// 1.0.1: a career started before the addon's database edit keeps the game's own regulation schedule in its save (the
// game copies a random schedule in when the career is created), so the game's own changes, with adapting, still come
// in those careers. Nothing else takes a finished upgrade away, so the addon keeps each team's finished upgrades
// (car 0's tree, shared engine rows left out) from its last Team HQ visit and puts back any the game has taken back
// since, before its own regulation reset. The game's change then does nothing, and adapting gains nothing.
bool finished(std::string_view st)
{
    return st == "completed" || st == "pending_fitting";
}

json::Value snap_team(int64_t team)
{
    auto a = json::Value::array();
    auto text = rnd::upgrades(team);
    if (!text)
        return a;
    json::Value j = json::parse(*text);
    if (const auto *arr = j["upgrades"].if_array())
        for (const auto &u : *arr)
            if (u["car"].as_int(0) == 0 && !u["shared"].as_bool(false) && dept_of(u["department"].as_string()) >= 0 &&
                finished(u["state"].as_string()))
                a.push_back(u["upgrade"].as_int(0));
    return a;
}

// Put back the upgrades of snap that are unresearched again, in tree order (a few passes for the prerequisites).
Moved restore_team(int64_t team, const json::Value &snap)
{
    Moved m;
    const auto *want = snap.if_array();
    if (!want || want->empty())
        return m;
    for (int pass = 0; pass < 6; ++pass) {
        auto text = rnd::upgrades(team);
        if (!text)
            break;
        json::Value j = json::parse(*text);
        bool dev = j["lifecycle"].as_string() == "research_develop_fit";
        std::map<int64_t, std::string> st;
        if (const auto *arr = j["upgrades"].if_array())
            for (const auto &u : *arr)
                if (u["car"].as_int(0) == 0 && !u["shared"].as_bool(false))
                    st[u["upgrade"].as_int(0)] = std::string(u["state"].as_string());
        bool any = false;
        m.refused = 0;
        for (const auto &h : *want) {
            int64_t up = h.as_int(0);
            auto it = st.find(up);
            if (it == st.end() || it->second != "available")
                continue;
            std::string q = up_request(team, up);
            int rr = rnd_write("research", q);
            if (rr == SWOFTY_ASSET_LATE)
                return m;
            if (rr != SWOFTY_ASSET_OK) {
                ++m.refused;
                continue;
            }
            if (dev) {
                rnd_follow("develop", q);
                rnd_follow("fit", up_request(team, up, 0));
                rnd_follow("fit", up_request(team, up, 1));
            }
            ++m.added;
            any = true;
        }
        if (!any)
            break;
    }
    return m;
}

// The R&D marker. g_mu NOT held. Our departments -> the game's text frames.
const char *kDeptFrame[kDepts + 1] = {"engine", "aero", "chassis", "maintenance"};
std::map<std::string, std::string> g_lang_orig; // key -> the game's own text
int g_lang_mask = -1;                           // departments marked now (-1 never set)

void reg_mark(int marked)
{
    if (marked == g_lang_mask || !swofty::lang::available())
        return;
    int mask = marked & 0xff, partial = (marked >> 8) & mask; // 1.0.6: partial departments in bits 8..
    int was = g_lang_mask > 0 ? g_lang_mask & 0xff : 0;
    for (int d = 0; d <= kDepts; ++d) {
        std::string name = std::string("lng_rnd_dept_") + kDeptFrame[d];
        std::string desc = name + "_overview_description";
        if (mask & (1 << d)) {
            for (const auto &k : {name, desc})
                if (!g_lang_orig.count(k)) {
                    swofty::lang::clear(k);
                    auto o = swofty::lang::text(k);
                    g_lang_orig[k] = o ? *o : "";
                }
            bool part = partial & (1 << d);
            if (!g_lang_orig[name].empty())
                swofty::lang::set(name, g_lang_orig[name] + (part ? " - PARTIAL RESET" : " - FULL RESET"));
            // 0.2.14: replaces the description (the card has no room for both)
            swofty::lang::set(desc, part ? "Partial regulation reset next season: half of every team's upgrades in "
                                           "this department are taken back, the newest first."
                                         : "New regulations next season: every team's upgrades in this department go "
                                           "back to zero, with no carry-over.");
        } else if (was & (1 << d)) {
            swofty::lang::clear(name);
            swofty::lang::clear(desc);
        }
    }
    if (mask || was)
        swofty::log("[immersive-performance] R&D marker: %s", mask ? ("on the " + reg_kinds(mask, partial)).c_str() : "off");
    g_lang_mask = marked;
}

// g_mu held. The departments to mark: next season's change once announced, until it's applied.
int reg_marked_now()
{
    if (g_career.empty() || g_season < 0 || regs_mode() == "off")
        return 0;
    const auto &r = std::as_const(g_data)["seasons"][std::to_string(g_season + 1)]["regs"];
    return r.is_object() && r["announced"].as_bool(false) && !r["applied"].as_bool(false)
               ? reg_mask(r) | reg_partial(r) << 8
               : 0;
}

// ---- 1.0.8: faulty upgrades, the R&D side -------------------------------------------------------------------------

std::map<std::string, std::string> g_fault_lang; // the part texts set now: key -> text

// The game's own name of a part (lng_rnd_<name>), read before any override of ours.
std::string part_title(const std::string &name)
{
    std::string k = "lng_rnd_" + name;
    auto it = g_lang_orig.find(k);
    if (it == g_lang_orig.end()) {
        std::string o;
        if (swofty::lang::available() && !g_fault_lang.count(k))
            if (auto t = swofty::lang::text(k))
                o = *t;
        it = g_lang_orig.emplace(k, o).first;
    }
    return it->second.empty() ? name : it->second;
}

// g_mu NOT held. The player's disclosed faulty parts: "<part> - FAULTY" and a description in the R&D menu.
void fault_mark()
{
    if (!swofty::lang::available())
        return;
    struct P {
        int kind = 0, size = 0;
        bool fixing = false;
        std::vector<int> cars;
    };
    std::map<std::string, P> parts;
    std::string drv[2];
    bool mt = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_career.empty()) {
            mt = g_my_team;
            std::string mine = g_my_team ? "myteam" : g_you;
            drv[0] = std::string(std::as_const(g_data)["mt_drivers"]["0"].as_string());
            drv[1] = std::string(std::as_const(g_data)["mt_drivers"]["1"].as_string());
            if (const auto *o = std::as_const(g_data)["faults"].if_object())
                for (const auto &[k, f] : *o) {
                    if (mine.empty() || f["team"].as_string() != mine || f["state"].as_string() == "hidden")
                        continue;
                    P &p = parts[std::string(f["name"].as_string())];
                    p.kind = int(f["kind"].as_int(0));
                    p.size = int(f["size"].as_int(0));
                    p.fixing |= f["state"].as_string() == "fixing";
                    p.cars.push_back(int(f["car"].as_int(-1)));
                }
        }
    }
    std::map<std::string, std::string> want;
    for (const auto &[name, p] : parts) {
        std::string k = "lng_rnd_" + name;
        want[k] = part_title(name) + " - FAULTY";
        std::string d = "Not working as expected: it was costing " + fault_effect(p.kind, p.size) +
                        ". The old version is back on the car. ";
        d += auto_rnd ? "Automatic R&D will make it again."
             : mt     ? "Build it again (the research is kept) to get the upgrade."
                      : "Research it again to get the upgrade.";
        if (mt) {
            std::string who;
            for (int c : p.cars) {
                std::string n = c >= 0 && c <= 1 && !drv[c].empty() ? drv[c] : c == 0 ? "the first car" : "the second car";
                if (who.find(n) == std::string::npos)
                    who += (who.empty() ? "" : " and ") + n;
            }
            if (!who.empty())
                d += " Installed on " + who + ".";
        }
        want[k + "_description"] = d;
    }
    if (want == g_fault_lang)
        return;
    for (const auto &[k, v] : g_fault_lang)
        if (!want.count(k))
            swofty::lang::clear(k);
    for (const auto &[k, v] : want) {
        auto it = g_fault_lang.find(k);
        if (it == g_fault_lang.end() || it->second != v)
            swofty::lang::set(k, v);
    }
    swofty::log("[immersive-performance] R&D faulty-part texts: %zu part(s) marked FAULTY", parts.size());
    g_fault_lang = std::move(want);
}

// Each team's built parts since the last visit: roll the new ones; disclose faults that have run in a session (taken
// back to be built again); end faults whose part is built again. baseline: only record what's built (season start, a
// regulation reset). reg_now: this visit's regulation-reset departments (their faults end).
void fault_pass(const json::Array &teams, bool my_team, bool baseline, int reg_now)
{
    double chance = faulty_chance();
    int rolled = 0, made = 0, disclosed = 0, fixed = 0;
    std::string chances; // 1.0.28: each team's chance
    std::string pop_bad; // 1.0.13: no popup when a part is fixed (it comes weeks after the fault)
    for (const auto &t : teams) {
        int64_t key = t["team"].as_int(0), stat = t["team_stat"].as_int(-1);
        bool player = t["player"].as_bool(false);
        bool per_car = player && my_team; // My Team: your two cars have their own trees
        auto n = g_team_names.find(stat);
        std::string team = per_car ? "myteam" : n != g_team_names.end() ? n->second : "";
        if (team.empty())
            continue;
        auto text = rnd::upgrades(key);
        if (!text)
            continue;
        json::Value j = json::parse(*text);
        std::map<std::string, json::Value> rows; // "hash|car"
        std::vector<std::string> built;
        std::map<std::string, bool> rush_seen;
        if (const auto *arr = j["upgrades"].if_array())
            for (const auto &u : *arr) {
                int car = int(u["car"].as_int(0));
                if (u["shared"].as_bool(false) || (!per_car && car != 0))
                    continue;
                std::string id = std::to_string(u["upgrade"].as_int(0)) + "|" + std::to_string(car);
                std::string st(u["state"].as_string());
                if (finished(st))
                    built.push_back(id);
                if (player && (st == "in_progress" || st == "in_development") && u.contains("end_day")) {
                    double want = double((st == "in_development" ? u["develop_days"] : u["days"]).as_int(0));
                    double took = double(u["end_day"].as_int(0) - u["start_day"].as_int(0));
                    if (want > 0)
                        rush_seen[id] = took < want * 0.8; // a rushed build is quicker than the standard time
                }
                rows[id] = u;
            }
        std::vector<std::pair<std::string, json::Value>> mine;
        std::vector<std::string> before;
        bool have_prev;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            for (const auto &[id, r] : rush_seen)
                g_data["rush"][id] = r;
            if (const auto *o = std::as_const(g_data)["faults"].if_object())
                for (const auto &[k, f] : *o)
                    if (f["team"].as_string() == team)
                        mine.push_back({k, f});
            const auto &prev = std::as_const(g_data)["fdone"][team];
            have_prev = prev.is_array();
            if (const auto *a = prev.if_array())
                for (const auto &e : *a)
                    before.push_back(std::string(e.as_string()));
        }
        std::vector<std::string> gone, just_fixed;
        std::vector<std::pair<std::string, json::Value>> keep;
        for (auto &[k, f] : mine) {
            int car = int(f["car"].as_int(-1));
            std::string id = std::to_string(f["hash"].as_int(0)) + "|" + std::to_string(car < 0 ? 0 : car);
            std::string state(f["state"].as_string()), name(f["name"].as_string());
            auto r = rows.find(id);
            int dept = r != rows.end() ? dept_of(r->second["department"].as_string()) : -1;
            bool is_built = std::find(built.begin(), built.end(), id) != built.end();
            std::string title = player ? part_title(name) : name;
            std::string effect = fault_effect(int(f["kind"].as_int(0)), int(f["size"].as_int(0)));
            if (reg_now && dept >= 0 && (reg_now & (1 << dept))) {
                gone.push_back(k);
                swofty::log("[immersive-performance] faulty part %s (%s): ended by the regulation reset", name.c_str(), team.c_str());
            } else if (state == "hidden") {
                if (r == rows.end() || !committed(r->second["state"].as_string())) {
                    gone.push_back(k); // the part was taken back (steering): nothing left to be faulty
                    continue;
                }
                if (!f["driven"].as_bool(false))
                    continue;
                // 1.0.11: the old version goes back on the car, so the loss ends here; the part is taken back to be
                // built again (My Team: its research kept, only the build to redo; the fault is in the build)
                std::string q = up_request(key, f["hash"].as_int(0), per_car ? car : -1);
                int rr = rnd_write("reset", q);
                if (rr == SWOFTY_ASSET_LATE)
                    continue; // 1.0.36: still hidden, disclosed at the next try
                bool kept_research = false;
                if (rr == SWOFTY_ASSET_OK && per_car) {
                    int kr = rnd_follow("research", q); // instant, no RP: back to "to be built"
                    kept_research = kr == SWOFTY_ASSET_OK || kr == SWOFTY_ASSET_LATE;
                }
                f["state"] = "fixing";
                f["driven"] = false;
                if (rr == SWOFTY_ASSET_OK)
                    keep.push_back({k, f});
                else
                    gone.push_back(k); // can't be taken back: the team fixes it in place, the loss ends all the same
                ++disclosed;
                swofty::log("[immersive-performance] faulty part disclosed: %s (%s%s), was costing %s; loss removed, %s",
                            name.c_str(), team.c_str(), player ? ", yours" : "", effect.c_str(),
                            rr != SWOFTY_ASSET_OK ? "could not be taken back (fixed in place)"
                            : per_car          ? (kept_research ? "taken back to be built again (research kept)"
                                                                : "taken back (research could not be kept)")
                                               : "taken back to be researched again");
                if (rr != SWOFTY_ASSET_OK || (per_car && !kept_research)) {
                    auto why = rnd::last();
                    swofty::log("[immersive-performance]   refused: %s", why ? why->substr(0, 300).c_str() : "(no reason given)");
                }
                if (player) {
                    std::string who;
                    if (per_car) {
                        std::lock_guard<std::mutex> lk(g_mu);
                        std::string d(std::as_const(g_data)["mt_drivers"][car == 1 ? "1" : "0"].as_string());
                        who = d.empty() ? (car == 1 ? " on the second car" : " on the first car") : " on " + d + "'s car";
                    }
                    pop_bad += (pop_bad.empty() ? "" : "\n\n") + std::string("Data from the last race weekend shows the new ") +
                               title + who + " wasn't working as expected: it was costing " + effect + ". " +
                               (rr != SWOFTY_ASSET_OK
                                    ? "The team has corrected it: the loss is gone."
                                : auto_rnd ? "The old version is back on the car, so the loss is gone. Automatic R&D "
                                             "will make the part again."
                                : per_car ? "The old version is back on the car, so the loss is gone. The part is marked "
                                            "FAULTY in the R&D menu: build it again (the research is kept) to get the "
                                            "upgrade."
                                          : "The old version is back on the car, so the loss is gone. The part is marked "
                                            "FAULTY in the R&D menu: research it again to get the upgrade.");
                }
            } else if ((state == "fixing" && is_built) || state == "auto") {
                gone.push_back(k);
                just_fixed.push_back(id);
                ++fixed;
                swofty::log("[immersive-performance] faulty part fixed: %s (%s%s)", name.c_str(), team.c_str(), player ? ", yours" : "");
            }
        }
        std::vector<std::pair<std::string, json::Value>> fresh;
        double mult;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            mult = fault_mult(team);
        }
        if (chance > 0) {
            char b[48];
            std::snprintf(b, sizeof b, " %s %.1f %%", team.c_str(), chance * mult * 100);
            chances += b;
        }
        if (have_prev && !baseline && chance > 0) {
            for (const auto &id : built) {
                if (std::find(before.begin(), before.end(), id) != before.end() ||
                    std::find(just_fixed.begin(), just_fixed.end(), id) != just_fixed.end())
                    continue;
                const auto &u = rows[id];
                const auto *part = part_of(u["name"].as_string());
                if (!part)
                    continue; // brakes, tyre wear, durability: no penalty to give
                std::string fk = team + "|" + id;
                bool exists = false;
                for (const auto &[k, f] : mine)
                    exists |= k == fk;
                if (exists)
                    continue;
                bool rushed = false;
                {
                    std::lock_guard<std::mutex> lk(g_mu);
                    rushed = std::as_const(g_data)["rush"][id].as_bool(false);
                }
                double p = chance * mult * (rushed ? 2.5 : 1.0);
                ++rolled;
                if (uniform() >= p)
                    continue;
                ++made;
                auto f = json::Value::object();
                f["team"] = team;
                f["key"] = key;
                f["hash"] = u["upgrade"].as_int(0);
                f["car"] = int64_t(per_car ? u["car"].as_int(0) : -1);
                f["name"] = std::string(part->name);
                f["kind"] = int64_t(part->kind);
                f["size"] = int64_t(part->size);
                f["state"] = "hidden";
                f["driven"] = false;
                fresh.push_back({fk, f});
                swofty::log("[immersive-performance] faulty part built: %s (%s%s%s), costing %s; hidden until it has run in "
                            "a session",
                            part->name, team.c_str(), player ? ", yours" : "", rushed ? ", rushed" : "",
                            fault_effect(part->kind, part->size).c_str());
            }
        }
        std::lock_guard<std::mutex> lk(g_mu);
        auto &fo = g_data["faults"];
        if (!fo.is_object())
            fo = json::Value::object();
        for (const auto &k : gone)
            fo.if_object()->erase(k);
        for (auto &[k, f] : keep)
            fo[k] = f;
        for (auto &[k, f] : fresh)
            fo[k] = f;
        auto a = json::Value::array();
        for (const auto &id : built)
            a.push_back(id);
        g_data["fdone"][team] = a;
        if (auto *ro = g_data["rush"].if_object())
            for (const auto &id : built)
                ro->erase(id);
        g_dirty = true;
    }
    if (rolled || disclosed || fixed)
        swofty::log("[immersive-performance] faulty parts: %d new part(s) rolled (%.0f %% base chance, by team strength "
                    "and resources, x2.5 rushed), %d faulty, %d disclosed, %d fixed",
                    rolled, chance * 100, made, disclosed, fixed);
    if (!chances.empty() && perf_log)
        swofty::log("[immersive-performance] fault chance per part:%s", chances.c_str());
    if (!pop_bad.empty()) {
        auto pr = swofty::popup::show("FAULTY PART", pop_bad);
        swofty::log("[immersive-performance] faulty part popup: %s", swofty::popup::name(pr));
    }
}

// 1.0.39. Flow thread, after a Team HQ visit's R&D changes: every team's own finished durability upgrades (those
// shared with an engine supplier are left out: they are all built from the start).
void dur_read()
{
    auto text = rnd::teams();
    if (!text)
        return;
    bool my_team;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty())
            return;
        my_team = g_my_team;
    }
    json::Value j = json::parse(*text);
    const auto *teams = j["teams"].if_array();
    if (!teams)
        return;
    std::map<std::string, Durability> all;
    json::Value save = json::Value::object();
    std::string line;
    for (const auto &t : *teams) {
        int64_t key = t["team"].as_int(0);
        Durability d;
        d.stat = t["team_stat"].as_int(-1);
        d.per_car = my_team && t["player"].as_bool(false);
        auto n = g_team_names.find(d.stat);
        std::string team = d.per_car ? "myteam" : n != g_team_names.end() ? n->second : "";
        if (team.empty())
            continue;
        json::Array counts;
        bool read = true;
        for (int c = 0; c < 2; ++c) {
            std::vector<Row> rows[kDepts + 1];
            bool dev = false;
            if (c == 0 || d.per_car) {
                read = read && read_rows(key, rows, dev, c);
                for (const auto &r : rows[kDepts]) {
                    bool built = finished(r.state);
                    d.built[c] += built;
                    d.unlocked[c] += built || !r.locked || !dev; // only My Team has facilities
                    ++d.total[c];
                }
            }
            counts.push_back(json::Value(d.built[c]));
            counts.push_back(json::Value(d.unlocked[c]));
            counts.push_back(json::Value(d.total[c]));
        }
        if (!read || !d.total[0])
            continue;
        save[team]["stat"] = d.stat;
        save[team]["per_car"] = d.per_car;
        save[team]["n"] = json::Value(counts);
        char b[96];
        if (d.per_car)
            std::snprintf(b, sizeof b, " %s %d+%d/%d x%.2f x%.2f", team.c_str(), d.built[0], d.built[1], d.total[0],
                          dur_rate(d, 0), dur_rate(d, 1));
        else
            std::snprintf(b, sizeof b, " %s %d/%d x%.2f", team.c_str(), d.built[0], d.total[0], dur_rate(d, 0));
        line += b;
        all[team] = d;
    }
    if (all.empty())
        return;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty())
            return;
        g_data["dur"] = save;
        g_dirty = true;
        std::lock_guard<std::mutex> lk2(g_dur_mu);
        g_dur = std::move(all);
    }
    if (perf_log)
        swofty::log("[immersive-performance] durability upgrades built and part wear (%s):%s",
                    std::string(std::string_view(durability)).c_str(), line.c_str());
}

void steer_all()
{
    reg_system(regs_mode() != "off"); // 1.0.1: the game's own regulation system off with the addon's changes
    read_team_names();
    log_reg_schedule();
    bool again = g_late_retry; // 1.0.36: this visit follows a late answer
    g_rnd_late = g_late_retry = false;
    rnd_replay();
    if (rnd_stopped("writes kept from before"))
        return;
    if (swing() == Swing::off) {
        if (auto tx = rnd::teams()) {
            bool mt;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                mt = g_my_team;
            }
            json::Value tj = json::parse(*tx);
            log_rnd_states(tj, g_team_names, mt);
            if (const auto *ta = tj["teams"].if_array())
                fault_pass(*ta, mt, false, 0); // 1.0.8
            fault_mark();
            rnd_stopped("faulty parts");
            g_need_all.store(true);
        }
        return;
    }
    cal_load();
    cal_learn();
    auto text = rnd::teams();
    if (!text) {
        swofty::log("[immersive-performance] R&D: the launcher's career R&D library is not available (no team changed)");
        return;
    }
    json::Value j = json::parse(*text);
    const auto *teams = j["teams"].if_array();
    if (!teams || teams->empty()) {
        swofty::log("[immersive-performance] R&D: no teams with R&D in this career yet");
        return;
    }
    bool my_team, first_visit;
    std::string season_key;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty())
            return;
        my_team = g_my_team;
        season_key = std::to_string(g_season < 0 ? 0 : g_season);
        first_visit = !std::as_const(g_data)["seasons"][season_key]["set"].as_bool(false);
    }
    if (!again)
        log_rnd_states(j, g_team_names, my_team); // before any change: what the game did since the last visit
    if (my_team && perf_log) {
        // 1.0.15: the parts built on each of your cars, to check which tree car is yours (car 0 is assumed yours)
        for (const auto &t : *teams) {
            if (!t["player"].as_bool(false))
                continue;
            auto text = rnd::upgrades(t["team"].as_int(0));
            if (!text)
                break;
            json::Value uj = json::parse(*text);
            std::string list[2];
            int count[2] = {0, 0};
            if (const auto *arr = uj["upgrades"].if_array())
                for (const auto &u : *arr) {
                    int c = int(u["car"].as_int(0));
                    if (c < 0 || c > 1 || u["shared"].as_bool(false) || !finished(u["state"].as_string()))
                        continue;
                    std::string name(u["name"].as_string());
                    list[c] += (list[c].empty() ? "" : ", ") + part_title(name) + " (" + name + ")";
                    ++count[c];
                }
            std::string dn[2];
            {
                std::lock_guard<std::mutex> lk(g_mu);
                for (int c = 0; c < 2; ++c) {
                    dn[c] = std::string(std::as_const(g_data)["mt_drivers"][c ? "1" : "0"].as_string());
                    if (dn[c].empty())
                        dn[c] = "driver not seen yet";
                }
            }
            swofty::log("[immersive-performance] your cars' parts: car 0 (%s, %d): %s | car 1 (%s, %d): %s",
                        dn[0].c_str(), count[0], list[0].empty() ? "none" : list[0].c_str(), dn[1].c_str(), count[1],
                        list[1].empty() ? "none" : list[1].c_str());
            break;
        }
    }
    if (my_team) {
        // 1.0.14: your team's facilities set its resources (the tier its next curve rolls with)
        if (auto fx = swofty::career::my_team::facilities()) {
            json::Value fj = json::parse(*fx);
            if (const auto *ta = fj["teams"].if_array())
                for (const auto &t : *ta) {
                    if (!t["player"].as_bool(false))
                        continue;
                    const auto &ph = t["phases"];
                    int e = int(ph["engineering"].as_int(1)), p = int(ph["personnel"].as_int(1)),
                        c = int(ph["corporate"].as_int(1));
                    double avg = (e + p + c) / 3.0;
                    std::lock_guard<std::mutex> lk(g_mu);
                    if (avg != g_mt_phase || !g_data["mt_phase"].is_number()) {
                        g_mt_phase = avg;
                        g_data["mt_phase"] = avg;
                        g_dirty = true;
                    }
                    swofty::log("[immersive-performance] your facilities: Engineering Phase %d, Personnel %d, Corporate "
                                "%d (average %.2f): your team rolls as %s",
                                e, p, c, avg, tier_name(tier_of("myteam")));
                    break;
                }
        } else
            swofty::log("[immersive-performance] your facilities could not be read (launcher without My Team "
                        "facilities): your team rolls as %s",
                        tier_name(tier_of("myteam")));
    }
    bool own_regs = regs_mode() != "off";
    if (own_regs) {
        // 1.0.1: undo the game's own regulation change (older careers keep the game's schedule in their save)
        json::Value snap;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            const auto &s = std::as_const(g_data)["snap"];
            int64_t at = s["season"].as_int(-9);
            // 1.0.31: only at a new season's first visit, against last season's last visit: the game's own change
            // lands between seasons. Mid-season, upgrades missing since the last visit come from loading an older save
            // (1.0.30 put those back and said the game's regulations took them)
            if (first_visit && at == g_season - 1)
                snap = s["teams"];
        }
        int put = 0, refused = 0, yours = 0;
        std::string who;
        for (const auto &t : *teams) {
            int64_t key = t["team"].as_int(0);
            Moved m = restore_team(key, snap[std::to_string(key)]);
            if (!m.added && !m.refused)
                continue;
            auto n = g_team_names.find(t["team_stat"].as_int(-1));
            bool player = t["player"].as_bool(false);
            std::string name = player && my_team ? "myteam" : n != g_team_names.end() ? n->second : std::to_string(key);
            who += " " + name + (player ? "(you)" : "") + " +" + std::to_string(m.added) +
                   (m.refused ? " (" + std::to_string(m.refused) + " refused)" : "");
            put += m.added;
            refused += m.refused;
            if (player)
                yours += m.added;
        }
        if (rnd_stopped("putting finished upgrades back"))
            return;
        if (put || refused) {
            swofty::log("[immersive-performance] the game's own regulation change took back finished upgrades (a career "
                        "older than the addon's regulations): %d put back, %d refused |%s",
                        put, refused, who.c_str());
            if (refused) {
                auto why = rnd::last();
                swofty::log("[immersive-performance]   last refusal: %s", why ? why->substr(0, 400).c_str() : "(no reason given)");
            }
        }
        (void)yours; // 1.0.32: no popup (the log line above says it)
    }
    int reg_now = 0;     // this season's new-regulation departments
    int reg_part = 0;    // 1.0.6: those of them with a partial reset
    bool reg_apply = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        const auto &r = std::as_const(g_data)["seasons"][season_key]["regs"];
        reg_now = regs_mode() == "off" ? 0 : reg_mask(r);
        reg_part = reg_now ? reg_partial(r) : 0;
        reg_apply = reg_now && !r["applied"].as_bool(false);
    }
    if (reg_apply) {
        int removed = 0, refused = 0;
        for (const auto &t : *teams) {
            Moved m = reg_reset_team(t["team"].as_int(0), reg_now, reg_part);
            removed += m.removed;
            refused += m.refused;
        }
        if (rnd_stopped("regulation reset"))
            return;
        std::string list = reg_list(reg_now);
        swofty::log("[immersive-performance] new regulations for season %d: %s on every team, %d upgrade(s) taken "
                    "back, %d refused",
                    std::atoi(season_key.c_str()) + 1, reg_kinds(reg_now, reg_part).c_str(), removed, refused);
        if (refused) {
            auto why = rnd::last();
            swofty::log("[immersive-performance]   last refusal: %s", why ? why->substr(0, 400).c_str() : "(no reason given)");
        }
        std::string full = reg_list(reg_now & ~reg_part), part = reg_list(reg_now & reg_part), body;
        if (!full.empty())
            body += "Full reset: every team's " + full + " upgrades, yours included, are back to zero.";
        if (!part.empty())
            body += std::string(body.empty() ? "" : "\n\n") + "Partial reset: half of every team's " + part +
                    " upgrades, yours included, have been taken back, the newest first.";
        auto pr = swofty::popup::show(reg_part == reg_now ? "PARTIAL REGULATION RESET" : "NEW REGULATIONS",
                                      "The new regulations for this season cover the " + list + ".\n\n" + body +
                                          "\n\nThey have to be researched again.");
        swofty::log("[immersive-performance] new regulations popup: %s", swofty::popup::name(pr));
        std::lock_guard<std::mutex> lk(g_mu);
        g_data["seasons"][season_key]["regs"]["applied"] = true;
        g_dirty = true;
    }
    if (real_regs && first_visit) {
        // 1.1.0: a new set of real-world car rules starts this season
        const Era *e = nullptr;
        int year = 0;
        bool show = false;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            year = season_year(std::atoi(season_key.c_str()));
            e = era_for(year);
            auto &s = g_data["seasons"][season_key];
            bool spec = std::as_const(g_data)["car_spec_2026"].as_bool(false) ||
                        g_career.find("f1_career_2026") != std::string::npos;
            if (e && e != era_for(year - 1) && spec && !s["era_popup"].as_bool(false)) {
                s["era_popup"] = true;
                g_dirty = true;
                show = true;
            }
        }
        if (show) {
            auto pr = swofty::popup::show(std::string(e->name) + " CAR REGULATIONS", e->popup);
            swofty::log("[immersive-performance] %s car regulations start this season (popup %s)", e->name,
                        swofty::popup::name(pr));
        }
    }
    int changed = 0;
    std::map<std::string, double> eff_now;
    int reg_held; // next season's departments, once announced: the AI teams add nothing more there
    {
        std::lock_guard<std::mutex> lk(g_mu);
        reg_held = reg_marked_now();
        // announced at this visit (the popup comes after the steering): hold from now too
        const auto &r = std::as_const(g_data)["seasons"][std::to_string(g_season + 1)]["regs"];
        if (!reg_held && !g_career.empty() && g_season >= 0 && regs_mode() != "off" && r.is_object() &&
            !r["announced"].as_bool(false) && g_rounds > 1 && season_x() >= 0.5)
            reg_held = reg_mask(r);
    }
    {
        // 1.0.38: this season's breakthroughs, once every team is known
        std::vector<std::string> names;
        for (const auto &t : *teams) {
            auto n = g_team_names.find(t["team_stat"].as_int(-1));
            std::string name = t["player"].as_bool(false) && my_team ? "myteam" : n != g_team_names.end() ? n->second : "";
            if (!name.empty())
                names.push_back(name);
        }
        std::lock_guard<std::mutex> lk(g_mu);
        form_ensure(names);
    }
    for (const auto &t : *teams) {
        int64_t key = t["team"].as_int(0), stat = t["team_stat"].as_int(-1);
        bool player = t["player"].as_bool(false);
        bool start_only = false; // 1.0.33: your team's once-a-season start share
        auto n = g_team_names.find(stat);
        std::string team = player && my_team ? "myteam" : n != g_team_names.end() ? n->second : "";
        if (team.empty()) {
            swofty::log("[immersive-performance] R&D: team %lld (stat %lld) has no team row; left alone", (long long)key,
                        (long long)stat);
            continue;
        }
        if (player) {
            if (!my_team) {
                std::lock_guard<std::mutex> lk(g_cal_mu);
                g_player_team = team;
            }
            std::lock_guard<std::mutex> lk(g_mu);
            if (g_you != team) {
                g_you = team;
                g_data["you"] = team;
                g_dirty = true;
                g_need_all.store(true);
            }
            if (!auto_rnd) {
                // 1.0.33: once a season your team gets its curve's share like the AI teams (added, never taken back),
                // so a top team doesn't start the season as a backmarker; after that its R&D is yours
                if (g_data["seasons"][season_key]["you_start"].as_bool(false)) {
                    if (perf_log)
                        swofty::log("[immersive-performance] R&D %-12s (yours): left to you", team.c_str());
                    continue; // the player's team: only regulation changes touch its R&D
                }
                start_only = true;
            }
            // 1.0.12 Automatic R&D: your team follows its own development curve like the AI teams
        }
        double target[kDepts + 1];
        double comp = comp_of(team);
        bool wild = swing() == Swing::wild;
        auto share = [&](double v) {
            return wild ? kMinShareW + (kMaxShareW - kMinShareW) * std::clamp(v + comp, 0.0, 1.0)
                        : form::share_realistic(v); // 1.0.38: wider gaps between the top four
        };
        bool breaks = false; // this team goes by the season's breakthroughs
        {
            std::lock_guard<std::mutex> lk(g_mu);
            const Curve &c = curve_for(team);
            double x = season_x();
            for (int d = 0; d < kDepts; ++d)
                target[d] = share(team_value(team, c, x, d));
            target[kDepts] = share(team_avg(team, c, x));
            breaks = form_level(team, x) >= 0;
            for (int d = 0; d <= kDepts; ++d)
                if (reg_now & (1 << d)) {
                    // new regulations: rebuilt through the season (1.0.38: a department that resets again next season
                    // stops growing at the announcement, halfway)
                    double rx = breaks && (reg_held & (1 << d)) ? std::min(x, 0.5) : x;
                    target[d] *= reg_ramp(rx, reg_part & (1 << d));
                }
            eff_now[team] = std::clamp(team_avg(team, c, x) + comp, 0.0, 1.0);
        }
        std::string line;
        int cap[kDepts + 1] = {-1, -1, -1, -1};
        bool record = false;
        // 1.0.38: with breakthroughs the announced departments aren't frozen at each team's count (that froze the order in
        // them for half a season): nothing grows there any more, but a breakthrough still moves teams up and down
        const bool hold = reg_held && !breaks;
        if (hold) {
            std::lock_guard<std::mutex> lk(g_mu);
            const auto &h = std::as_const(g_data)["seasons"][std::to_string(g_season + 1)]["regs"]["held"][team];
            for (int d = 0; d <= kDepts; ++d)
                if (reg_held & (1 << d)) {
                    cap[d] = h.is_array() ? int(h[d].as_int(-2)) : -2;
                    record |= cap[d] == -2;
                }
        }
        Moved m;
        if (player && my_team) {
            // your two cars have their own trees: the same target on each
            for (int car = 0; car < 2; ++car) {
                std::string l;
                Moved mc = steer_team(key, target, first_visit && !start_only, l, hold ? cap : nullptr, car,
                                      start_only);
                line += (car ? " | car 1:" : " car 0:") + l;
                m.added += mc.added;
                m.removed += mc.removed;
                m.refused += mc.refused;
            }
        } else
            m = steer_team(key, target, first_visit && !start_only, line, hold ? cap : nullptr, -1, start_only);
        if (rnd_stopped(team.c_str()))
            return; // 1.0.36: neither the season nor this team is marked as set
        if (start_only) {
            std::lock_guard<std::mutex> lk(g_mu);
            g_data["seasons"][season_key]["you_start"] = true;
            g_dirty = true;
            line += " (this season's start share, added once; from now on your R&D is yours)";
        }
        if (record) {
            std::lock_guard<std::mutex> lk(g_mu);
            auto a = json::Value::array();
            for (int d = 0; d <= kDepts; ++d)
                a.push_back(int64_t(cap[d] < 0 ? -1 : cap[d]));
            g_data["seasons"][std::to_string(g_season + 1)]["regs"]["held"][team] = a;
            g_dirty = true;
        }
        changed += m.added + m.removed;
        if (perf_log)
            swofty::log("[immersive-performance] R&D %-12s%s:%s | +%d -%d, %d refused | stock correction %+.2f", team.c_str(),
                        player ? " (yours)" : "", line.c_str(), m.added, m.removed, m.refused, comp);
        if (m.refused && perf_log) {
            auto why = rnd::last();
            std::string w = why ? why->substr(0, 400) : std::string("(no reason given)");
            swofty::log("[immersive-performance]   last refusal: %s", w.c_str());
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_cal_mu);
        g_last_eff = eff_now;
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (first_visit) {
            g_data["seasons"][season_key]["set"] = true;
            g_dirty = true;
        }
        reg_roll_next();
        log_table();
    }
    // the next season's change: announced with a popup from the season's halfway visit
    std::string popup_list, popup_full, popup_part;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto &r = g_data["seasons"][std::to_string(g_season + 1)]["regs"];
        int mask = r.is_object() && regs_mode() != "off" ? reg_mask(r) : 0;
        if (mask && !r["announced"].as_bool(false) && g_rounds > 1 && season_x() >= 0.5) {
            r["announced"] = true;
            g_dirty = true;
            int part = reg_partial(r);
            popup_list = reg_kinds(mask, part);
            popup_full = reg_list(mask & ~part);
            popup_part = reg_list(mask & part);
        }
    }
    if (!popup_list.empty()) {
        int ny;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            ny = real_regs ? season_year(g_season + 1) : 0;
        }
        auto pr = swofty::popup::show(ny == 2030 ? "2030 POWER UNIT REGULATIONS" : "REGULATION CHANGE",
                                      std::string(ny == 2030 ? "Next season brings the new 2.1-litre V8 power units, "
                                                               "with the battery only a short Boost (about 200 kW "
                                                               "for up to about 15 seconds a lap, in bursts from a 1.5 MJ battery). "
                                                             : "") +
                                      "New regulations next season will cover the " + popup_list + "." +
                                          (popup_full.empty() ? std::string()
                                                              : "\n\nFull reset: every team's " + popup_full +
                                                                    " upgrades, yours included, will be taken back to "
                                                                    "zero at the start of next season.") +
                                          (popup_part.empty() ? std::string()
                                                              : "\n\nPartial reset: half of every team's " + popup_part +
                                                                    " upgrades, yours included, will be taken back at "
                                                                    "the start of next season, the newest first.") +
                                          " Parts can't be carried over.");
        swofty::log("[immersive-performance] regulation change announced for next season: %s (popup %s)",
                    popup_list.c_str(), swofty::popup::name(pr));
    }
    {
        int m;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            m = reg_marked_now();
        }
        reg_mark(m);
    }
    fault_pass(*teams, my_team, first_visit || reg_apply, reg_apply ? reg_now : 0); // 1.0.8
    fault_mark();
    rnd_stopped("faulty parts");
    if (own_regs) {
        // 1.0.1: every team's finished upgrades after this visit's changes, for undoing the game's own regulation change
        auto all = json::Value::object();
        for (const auto &t : *teams) {
            int64_t key = t["team"].as_int(0);
            all[std::to_string(key)] = snap_team(key);
        }
        std::lock_guard<std::mutex> lk(g_mu);
        g_data["snap"]["season"] = int64_t(g_season);
        g_data["snap"]["teams"] = all;
        g_dirty = true;
    }
    swofty::log("[immersive-performance] R&D %s: %d upgrade(s) moved across %zu teams", first_visit ? "set for the season's start" : "steered", changed, teams->size());
    g_need_all.store(true);
}

// ---- the frame ----------------------------------------------------------------------------------------------------

double g_poll = 0;
std::string g_last_setting;

// 1.0.34, flow thread. The career's own season dates: CareerTimeComponent (through the launcher's component call) holds
// a vector of {start, end} pairs, unix seconds, one per season, at +0x290 (begin +0x298, end +0x2a0; the launcher's own
// headers). Read only and guarded; anything that doesn't look like season dates is ignored and the year is counted as
// before. date_base = the year season index 0 stands for: the latest (year of a season's middle day - its index) over
// the seasons up to the current one.
std::string g_dates_for; // "<career>#<season>" the dates were read (or given up) for
int g_dates_tries = 0;

void read_season_dates(bool again)
{
    std::string key;
    int season;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty() || g_season < 0)
            return;
        season = g_season;
        key = g_career + "#" + std::to_string(season);
    }
    static std::string trying;
    if (trying != key) {
        trying = key;
        g_dates_tries = 0;
    }
    if (g_dates_for == key && !again)
        return;
    auto give_up = [&](const char *why) {
        if (++g_dates_tries < 30)
            return; // the components can come up after the career does
        if (g_dates_for != key)
            swofty::log("[immersive-performance] season dates: %s; the year is counted from the career's first", why);
        g_dates_for = key;
    };
    uintptr_t comp = reinterpret_cast<uintptr_t>(swofty::career::component("CareerTimeComponent"));
    if (!comp)
        return give_up("no CareerTimeComponent");
    uintptr_t b = 0, e = 0;
    if (!swofty::mem::read(comp + 0x298, b) || !swofty::mem::read(comp + 0x2a0, e) || !b || e <= b || (e - b) % 16 ||
        (e - b) / 16 > 64 || (e - b) / 16 <= size_t(season))
        return give_up("not readable");
    int base = 0;
    std::string list;
    for (int k = 0; k <= season; ++k) {
        int64_t d[2] = {0, 0};
        if (!swofty::mem::read(b + size_t(k) * 16, d[0]) || !swofty::mem::read(b + size_t(k) * 16 + 8, d[1]))
            return give_up("not readable");
        int64_t days = (d[1] - d[0]) / 86400;
        if (d[0] < 0 || d[0] > 7258118400 || d[1] <= d[0] || days < 30 || days > 500)
            return give_up("not season dates");
        // the year of the middle day (1970 + days, proleptic Gregorian)
        std::chrono::year_month_day ymd{std::chrono::sys_days{std::chrono::days{(d[0] + d[1]) / 2 / 86400}}};
        int y = int(ymd.year());
        base = std::max(base, y - k);
        list += (list.empty() ? "" : ", ") + std::to_string(k + 1) + " = " + std::to_string(y);
    }
    bool first = g_dates_for != key;
    g_dates_for = key;
    bool changed = false;
    int counted, year;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty() || g_season != season)
            return;
        int was = season_year(season);
        if (g_data["date_base"].as_int(0) != base) {
            g_data["date_base"] = int64_t(base);
            g_dirty = true;
        }
        counted = counted_year(season);
        year = season_year(season);
        changed = year != was;
    }
    if (first || changed)
        swofty::log("[immersive-performance] season dates in the career: season %s; counted %d -> year %d%s", list.c_str(),
                    counted, year, year != counted ? " (the career's own dates are ahead: a skipped season)" : "");
    if (changed)
        g_need_all.store(true); // the cars get this year's rules
}

void poll_career()
{
    swofty::career::State st{};
    if (swofty::career::state(&st) != swofty::career::Result::ok || !st.loaded) {
        bool had;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            had = !g_career.empty();
        }
        if (had) {
            save_now();
            unload_career();
            g_need_all.store(true);
            reg_mark(0);
        }
        return;
    }
    std::string id = swofty::career::saves::current();
    if (id.empty())
        id = st.key;
    bool my_team = swofty::career::mode(st) == swofty::career::Mode::my_team;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (id == g_career) {
            id.clear();
        }
    }
    if (!id.empty()) {
        save_now();
        load_career(id, my_team);
        g_need_all.store(true);
        int m;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            m = reg_marked_now();
        }
        reg_mark(m);
    }
    auto rp = swofty::career::current_round();
    if (rp && rp->round > 0) {
        std::lock_guard<std::mutex> lk(g_mu);
        bool moved = rp->round != g_round || rp->rounds != g_rounds || rp->season_index != g_season;
        if (moved) {
            g_round = rp->round;
            g_rounds = rp->rounds;
            g_data["last_round"] = int64_t(g_round);
            g_data["last_rounds"] = int64_t(g_rounds);
            g_data["last_season"] = int64_t(rp->season_index);
            g_dirty = true;
            use_season(rp->season_index);
            g_table_logged = false;
            swofty::log("[immersive-performance] round %d of %d, season %d", g_round, g_rounds, rp->season_index + 1);
        }
    }
}

// 0.2.14: a new season's start (regulation reset, season-start R&D) runs without waiting for a Team HQ visit: in My
// Team the R&D screen can be opened in a new season before the Team HQ event fires. Runs 10 s after the season is
// first seen unset (so the game's own rollover is done), then every 10 s until a run marks the season set.
// 1.0.36: only once Team HQ has been entered in this career (a new career has no player before that, and the game's fit
// code faults). Also runs a visit again after a late answer.
double g_season_wait = -1;
bool g_hub_event = false; // the career.hub event is there

// 1.1.1: each car's top speed in the session, to see whether the AI uses the real-world car rules.
float g_top[kCars] = {};
std::string g_top_team[kCars];
bool g_top_ai[kCars] = {};
std::string g_top_rules; // the car rules in force while they were measured

double g_top_clock = 0;

void report_top_speeds(bool reset = true)
{
    std::vector<std::pair<float, uint32_t>> v;
    for (uint32_t i = 0; i < kCars; ++i)
        if (g_top[i] > 50.f)
            v.emplace_back(g_top[i], i);
    if (!v.empty() && perf_log) {
        std::sort(v.rbegin(), v.rend());
        std::string line;
        float ai_sum = 0, you = 0;
        int ai_n = 0;
        for (const auto &[s, i] : v) {
            char b[64];
            std::snprintf(b, sizeof b, " %s%s %.0f", g_top_team[i].c_str(), g_top_ai[i] ? "" : "(you)", s);
            line += b;
            if (g_top_ai[i]) {
                ai_sum += s;
                ++ai_n;
            } else
                you = std::max(you, s);
        }
        swofty::log("[immersive-performance] %s top speeds (km/h, car rules: %s): AI average %.1f, you %.0f |%s",
                    reset ? "session" : "so far, this session's", g_top_rules.c_str(), ai_n ? ai_sum / ai_n : 0.f, you,
                    line.c_str());
    }
    g_top_clock = 0;
    if (!reset)
        return;
    for (uint32_t i = 0; i < kCars; ++i) {
        g_top[i] = 0;
        g_top_team[i].clear();
    }
}

void season_start_check(double dt)
{
    bool unset;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        unset = !g_career.empty() && g_season >= 0 && g_round > 0 &&
                !std::as_const(g_data)["seasons"][std::to_string(g_season)]["set"].as_bool(false);
    }
    // without the Team HQ event: a career past its first round has its player
    bool ready = g_hub_seen;
    if (!g_hub_event) {
        std::lock_guard<std::mutex> lk(g_mu);
        ready = g_season > 0 || g_round > 1;
    }
    unset &= swing() != Swing::off;
    if (!ready || (!unset && !g_late_retry)) {
        g_season_wait = -1;
        return;
    }
    if (g_season_wait < 0)
        g_season_wait = 0;
    g_season_wait += dt;
    if (g_season_wait < 10.0)
        return;
    g_season_wait = 0;
    swofty::log(g_late_retry ? "[immersive-performance] R&D: trying again after the late answer"
                             : "[immersive-performance] new season seen before a Team HQ visit: setting it up now");
    steer_all();
    dur_read(); // 1.0.39
}

double g_reg_clock = 0;

// 1.0.17: flow thread, every second. The My Team drivers' names by tree car (the R&D text and the log): the team's
// car with the lower grid index is tree car 0 (the left car in R&D). Names come once the session's cars are named.
void note_mt_drivers()
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_career.empty() || !g_my_team)
            return;
    }
    uint32_t cars[2];
    int n = 0;
    for (uint32_t j = 0; j < kCars && n < 2; ++j)
        if (team_of(j) == "myteam")
            cars[n++] = j;
    for (int seat = 0; seat < n; ++seat) {
        uint32_t i = cars[seat];
        std::string name;
        if (auto d = swofty::live::driver_name(i); d && !d->empty())
            name = *d;
        else {
            SwoftyParticipant p{};
            p.version = 2;
            if (swofty::telemetry::participant(i, &p) == swofty::telemetry::Result::ok && p.name[0])
                name.assign(p.name, strnlen(p.name, sizeof p.name));
        }
        if (name.empty())
            continue;
        std::lock_guard<std::mutex> lk(g_mu);
        auto &d = g_data["mt_drivers"][seat ? "1" : "0"];
        if (d.as_string() != name) {
            d = name;
            g_dirty = true;
            swofty::log("[immersive-performance] your team's R&D tree car %d is %s's car (grid car %u)", seat,
                        name.c_str(), i);
        }
    }
}

void frame(double dt, void *)
{
    g_poll += dt;
    bool tick = g_poll >= 1.0;
    sim_look(dt); // 1.0.40: every frame, a simulation is over within one
    pit_file(dt); // 1.0.41
    pit_tell();
    if (tick) {
        double step = g_poll;
        g_poll = 0;
        poll_career();
        read_season_dates(false);
        {
            int m;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                m = reg_marked_now();
            }
            reg_mark(m); // 0.2.14: also when the season rolls over (the marker belongs to the season before)
            fault_mark(); // 1.0.8
        }
        note_mt_drivers(); // 1.0.17
        pit_tick();        // 1.0.41
        season_start_check(step);
        g_reg_clock += step;
        if (g_reg_clock >= 10.0) {
            g_reg_clock = 0;
            bool loaded;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                loaded = !g_career.empty();
            }
            if (loaded)
                reg_system(regs_mode() != "off"); // 1.0.1: keep it off (a career load builds a new component)
        }
        std::string now = dev_str() + (real_regs ? "" : ", Real World Regulations off");
        g_top_clock += step;
        if (g_top_clock >= 120.0)
            report_top_speeds(false); // 1.1.2: every 2 minutes during a session, not only at the next one
        if (now != g_last_setting) {
            report_top_speeds(); // 1.1.2: the speeds under the old setting, then a fresh count
            if (!g_last_setting.empty())
                swofty::log("[immersive-performance] development swing: %s -> %s", g_last_setting.c_str(), now.c_str());
            g_last_setting = now;
            g_need_all.store(true);
        }
        save_now();
    }
    if (!swofty::cars::live::available())
        return;
    if (g_session_new.exchange(false)) {
        report_top_speeds();
        cal_fold();
        for (uint32_t i = 0; i < kCars; ++i)
            clear_car(i);
        g_store_logged = false;
        g_ovt_logs = 0;
        if (reroll_test) {
            std::lock_guard<std::mutex> lk(g_mu);
            if (!g_career.empty()) {
                g_curves.clear();
                g_data["seasons"][std::to_string(g_season < 0 ? 0 : g_season)] = swofty::json::Value::object();
                g_table_logged = false;
                swofty::log("[immersive-performance] testing: new rolls for this session");
            }
        }
    }
    bool all = g_need_all.exchange(false);
    bool any = false;
    int store_ok = 0, store_bad = 0, store_why = 0;
    float store_seen = 0, store_to = 0;
    for (const auto &car : swofty::cars::live::cars()) {
        uint32_t i = car.index();
        if (i >= kCars)
            continue;
        if (auto lc = swofty::live::car(i))
            if (auto kmh = swofty::live::speed_kmh(*lc); kmh && *kmh > g_top[i] && *kmh < 450.f) {
                g_top[i] = *kmh;
                g_top_team[i] = g_layers[i].team.empty() ? std::to_string(i) : g_layers[i].team;
                g_top_ai[i] = car.is_ai();
                int y;
                {
                    std::lock_guard<std::mutex> lk(g_mu);
                    y = g_career.empty() ? 0 : season_year(g_season);
                }
                const Era *e = real_regs ? era_for(y) : nullptr;
                g_top_rules = e ? e->name : "stock";
            }
        if (car.is_ai() && !g_layers[i].team.empty()) {
            if (auto d = swofty::live::car_detail(i))
                if (auto ms = swofty::live::best_lap_ms(*d))
                    cal_note(g_layers[i].team, *ms);
        }
        if (all || g_need[i].load() || g_layers[i].team.empty()) {
            if (apply_car(car))
                g_need[i].store(false);
            else
                g_need[i].store(true);
            any = true;
        }
        // 1.0.21: once a second, put the era's battery size back (a reset or reload rereads the stock 4 MJ)
        if (tick && g_layers[i].store_j > 0 && car.handle() && ers_build().ovt_flag) {
            float was = 0, charge = -1, used = -1;
            int ovt = -1;
            auto &cl = g_layers[i];
            float target = cl.store_j + (cl.ovt_on ? kOvtBonusJ : 0.f);
            int r = ers_store_write(reinterpret_cast<uintptr_t>(car.handle()), target, &was, &charge, &used,
                                    ers_build().ovt_flag, &ovt);
            if (r == 0 && ovt >= 0 && (ovt == 1) != cl.ovt_on) {
                // 1.0.24: Overtake Mode (within a second at the detection point): +0.5 MJ to deploy, harvest and store
                // for as long as the game keeps the car in it (the next lap)
                cl.ovt_on = ovt == 1;
                cl.ovt.clear();
                if (cl.ovt_on) {
                    using swofty::cars::live::Cars;
                    using swofty::cars::live::Layer;
                    auto c = Cars::car(car);
                    cl.ovt.push_back(Layer::set(c, "ers.deploy_limit", cl.lap_j + kOvtBonusJ, 21));
                    cl.ovt.push_back(Layer::set(c, "ers.harvest_limit", cl.lap_j + kOvtBonusJ, 21));
                }
                if (perf_log && (!car.is_ai() || g_ovt_logs < 10)) {
                    g_ovt_logs += car.is_ai();
                    swofty::log("[immersive-performance] car %u (%s)%s: Overtake Mode %s, lap energy %.1f MJ", i,
                                cl.team.c_str(), car.is_ai() ? "" : " (you)", cl.ovt_on ? "on" : "off",
                                (cl.lap_j + (cl.ovt_on ? kOvtBonusJ : 0.f)) / 1e6f);
                }
            }
            if (r == 0 && perf_log && !car.is_ai() && (g_batt_clock += 1.0) >= 20.0) {
                g_batt_clock = 0;
                auto lc = swofty::live::car(i);
                auto kmh = lc ? swofty::live::speed_kmh(*lc) : std::nullopt;
                float lap = cl.lap_j + (cl.ovt_on ? kOvtBonusJ : 0.f);
                swofty::log("[immersive-performance] your battery: %.2f of %.2f MJ (%.0f %%), %.2f MJ of the lap's %.2f MJ "
                            "deployed, Overtake Mode %s, %.0f km/h", charge / 1e6f, target / 1e6f,
                            100.f * charge / target, used / 1e6f, lap / 1e6f, cl.ovt_on ? "on" : "off",
                            kmh ? *kmh : 0.f);
            }
            if (r == 0) {
                ++store_ok;
                if (was != target)
                    store_seen = was;
                store_to = target;
            } else {
                ++store_bad;
                store_why = r;
                store_seen = was;
            }
        }
    }
    static bool build_logged = false;
    if (perf_log && !build_logged) {
        bool any_store = false;
        for (uint32_t k = 0; k < kCars; ++k)
            any_store |= g_layers[k].store_j > 0;
        if (any_store) {
            build_logged = true;
            if (ers_build().ovt_flag)
                swofty::log("[immersive-performance] battery size and Overtake Mode energy on (%s)", ers_build().name);
            else
                swofty::log("[immersive-performance] %s: battery size and Overtake Mode energy left at the game's "
                            "values until IP knows this build; the power, harvest and lap limits still apply",
                            ers_build().name);
        }
    }
    if (perf_log && !g_store_logged && (store_ok || store_bad)) {
        g_store_logged = true;
        if (store_bad)
            swofty::log("[immersive-performance] battery size: left alone on %d car(s) (%s, read %.0f J), set on %d",
                        store_bad,
                        store_why == 1 ? "no ERS system at the expected place"
                        : store_why == 2 ? "the value there isn't a battery size: another game build?"
                                         : "memory fault",
                        store_seen, store_ok);
        else
            swofty::log("[immersive-performance] battery size: %.1f MJ on %d car(s) (was %.1f MJ)", store_to / 1e6f,
                        store_ok, store_seen / 1e6f);
    }
    if (any) {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_career.empty())
            log_table();
    }
}

} // namespace

SWOFTY_ON_LOAD
{
    swofty::log("[immersive-performance] loaded %s: development swing %s, regulation changes set at Team HQ (from the built database), new roll every session "
                "%s, log %s; live car layers %s, career %s",
                kVersion, dev_str().c_str(),
                bool(reroll_test) ? "ON (testing)" : "off", bool(perf_log) ? "on" : "off",
                swofty::cars::live::available() ? "available" : "NOT AVAILABLE on this game build (nothing will change)",
                swofty::career::available() ? "available" : "NOT AVAILABLE");
    auto b = swofty::events::on<swofty::cars::events::Built>().after(
        [](const swofty::cars::events::Built &e, const swofty::events::Context &) {
            uint32_t i = e.car.index();
            if (i < kCars)
                g_need[i].store(true);
            if (i == 0)
                g_session_new.store(true);
        });
    auto ss = swofty::events::on<swofty::career::events::SeasonStart>().after(
        [](const swofty::career::events::SeasonStart &e, const swofty::events::Context &) {
            std::lock_guard<std::mutex> lk(g_mu);
            if (g_career.empty())
                return;
            g_data["last_season"] = int64_t(e.season_index);
            g_data["last_round"] = int64_t(1);
            g_round = 1;
            g_dirty = true;
            use_season(e.season_index);
            if (e.year > 0)
                g_data["seasons"][std::to_string(e.season_index)]["year"] = int64_t(e.year); // 1.1.0: real-world rules
            swofty::log("[immersive-performance] season start event: season %d (%d)", e.season_index + 1,
                        e.year);
        });
    swofty::events::on_frame(frame);
    auto hub = swofty::events::subscribe(
        SWOFTY_EVENT_CAREER_HUB,
        [](const SwoftyEvent *ev, void *) {
            if (!ev || ev->a != 1)
                return; // 1: the Team HQ was entered
            poll_career();
            bool loaded;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                loaded = !g_career.empty();
            }
            if (loaded)
                g_hub_seen = true;
            else
                g_hub_early = std::chrono::steady_clock::now();
            read_season_dates(true); // before the season's regulations are rolled
            steer_all();
            dur_read(); // 1.0.39
        });
    g_hub_event = hub == swofty::events::Result::ok;
    swofty::log("[immersive-performance] Team HQ event %s; career R&D library %s; game database reads %s",
                hub == swofty::events::Result::ok ? "on" : "NOT AVAILABLE", rnd::detail::table() ? "found" : "NOT FOUND (the R&D will not change)",
                swofty::db::available() ? "available" : "not ready yet");
    swofty::log("[immersive-performance] car.built %s, career.season.start %s",
                b == swofty::events::Result::ok ? "on" : "NOT AVAILABLE",
                ss == swofty::events::Result::ok ? "on" : "NOT AVAILABLE");
}

// 1.0.3: SWOFTY_ADDON()'s init, except that a hook whose binding doesn't resolve on this build is left out (with a log
// line) instead of the whole addon being dropped (as Immersive Starts does for the EA app build).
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
        if (n->m.target && !a->resolve(n->m.target)) {
            a->log("[immersive-performance] %s doesn't resolve on this build: left out, with the feature that needs it",
                   n->m.target);
            continue;
        }
        list.push_back(n->m);
    }
    if (!a->register_mixins(list.data(), list.size()))
        return 0;
    sd::init_settings(a);
    return 1;
}
