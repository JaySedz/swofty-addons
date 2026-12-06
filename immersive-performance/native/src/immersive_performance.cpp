// SPDX-License-Identifier: MIT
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
// set exactly to its starting value. Your own team: in My Team left to you (unless myteam_own); in Driver Career set
// at the season's start only, then left to the R&D points you spend. Engine rows shared with an engine supplier's
// other teams are left alone.
// The live layer kept: ai.grip_scale on AI cars from the curve, so the AI corners like the car it has.
// 0.1.0 changed power, downforce, drag and weight with live layers instead; the menus didn't show it.
// Not used: car.upgrades.fit is declared by the launcher but its core never fires it (checked 2026-12-05).
// Only launcher APIs: no offsets or byte patterns of our own.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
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

SWOFTY_SETTING(std::string_view, development, "realistic"); // off, realistic, wild
SWOFTY_SETTING(bool, myteam_own, false);                     // your own My Team car follows a curve too
SWOFTY_SETTING(bool, reroll_test, false);                    // a new roll at every session (testing)
SWOFTY_SETTING(bool, perf_log, true);                        // the season table and each team's R&D
SWOFTY_SETTING(bool, test_mercedes_worst, true);             // testing: Mercedes gets the worst car on the grid

namespace {

constexpr const char *kAddon = "sedz.immersive-performance";
constexpr const char *kVersion = "0.2.0";
constexpr double kMaxShare = 0.40; // a team at 1 on its curve has 40 % of each department's tree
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
Tier tier_of(const std::string &team)
{
    if (team == "mercedes" || team == "ferrari" || team == "redbull" || team == "mclaren")
        return Tier::factory;
    if (team == "williams" || team == "haas" || team == "racingbulls" || team == "konnersport" || team == "myteam")
        return Tier::independent;
    return Tier::works;
}

// A car's team: "myteam" for a My Team car, else its badge without "_26", underscores and season (as Immersive Pitstops
// reads it: "red_bull_26" -> "redbull"). A Swofty Seasons badge "sw10_force_india" -> "force_india".
std::string team_of(uint32_t car)
{
    SwoftyParticipant p{};
    p.version = 2;
    if (swofty::telemetry::participant(car, &p) == swofty::telemetry::Result::ok && p.my_team)
        return "myteam";
    auto b = swofty::live::team_badge(car);
    if (!b || b->empty())
        return "";
    std::string raw;
    for (char c : *b)
        raw += char(std::tolower(static_cast<unsigned char>(c)));
    if (raw.size() > 5 && raw[0] == 's' && raw[1] == 'w' && std::isdigit(static_cast<unsigned char>(raw[2])) &&
        std::isdigit(static_cast<unsigned char>(raw[3])) && raw[4] == '_')
        raw = raw.substr(5);
    std::string k;
    for (char c : raw)
        if (c != '_')
            k += c;
    if (k.size() > 2 && k.compare(k.size() - 2, 2, "26") == 0)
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

// ---- the curves ---------------------------------------------------------------------------------------------------

struct Curve {
    double start = 0.5, dev = 0, turn = 0.5;
    double dept[kDepts] = {0, 0, 0};
    std::string tier;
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
double value_at(const Curve &c, double x, int d)
{
    double grown = c.start + c.dev * smooth((x - c.turn) / 0.7 + 0.5);
    return std::clamp(grown + c.dept[d], 0.0, 1.0);
}

double value_avg(const Curve &c, double x)
{
    double s = 0;
    for (int d = 0; d < kDepts; ++d)
        s += value_at(c, x, d);
    return s / double(kDepts);
}

// The value used for a team: its curve, or, with the Mercedes test on, Mercedes at 0 and every other team lifted to
// 0.25 .. 1 so Mercedes is clearly last.
double team_value(const std::string &team, const Curve &c, double x, int d)
{
    if (bool(test_mercedes_worst)) {
        if (team == "mercedes")
            return 0;
        return 0.25 + 0.75 * value_at(c, x, d);
    }
    return value_at(c, x, d);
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

// The resource tilt (like the stuck nut lengths: the higher the start, the rarer it is for a team without the money).
// start = U^p. Chance of a start in the top fifth (above 0.8): factory 33 %, works 22 %, independent 11 %.
// Wild halves each tilt's distance from an even roll, so upsets come more often.
Curve roll(const std::string &team, Swing s)
{
    Tier t = tier_of(team);
    double p = t == Tier::factory ? 0.55 : t == Tier::works ? 0.9 : 1.9;   // start tilt
    double q = t == Tier::factory ? 0.85 : t == Tier::works ? 1.0 : 1.15;  // development tilt
    if (s == Swing::wild) {
        p = 1 + (p - 1) * 0.5;
        q = 1 + (q - 1) * 0.5;
    }
    Curve c;
    c.tier = tier_name(t);
    c.start = std::pow(uniform(), p);
    c.dev = -0.30 + 0.75 * std::pow(uniform(), q);
    c.turn = 0.2 + 0.6 * uniform();
    double spread = s == Swing::wild ? 0.36 : 0.24;
    for (int d = 0; d < kDepts; ++d)
        c.dept[d] = (uniform() - 0.5) * spread;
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
    return c;
}

// g_mu held. A team's curve this season: the stored one, else a new roll (saved later).
const Curve &curve_for(const std::string &team)
{
    auto it = g_curves.find(team);
    if (it != g_curves.end())
        return it->second;
    Curve c = roll(team, swing());
    auto &season = g_data["seasons"][std::to_string(g_season < 0 ? 0 : g_season)];
    season["teams"][team] = curve_json(c);
    if (!season["rolled_with"].is_string())
        season["rolled_with"] = dev_str();
    g_dirty = true;
    return g_curves.emplace(team, c).first->second;
}

// g_mu held. Make `season` the current one: read its stored curves (none: they roll as the teams are seen).
void use_season(int season)
{
    if (season == g_season && !g_curves.empty())
        return;
    g_season = season;
    g_curves.clear();
    g_table_logged = false;
    const auto &s = std::as_const(g_data)["seasons"][std::to_string(season)];
    if (const auto *teams = s["teams"].if_object())
        for (const auto &[team, v] : *teams)
            g_curves.emplace(team, curve_from(v));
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

void load_career(const std::string &id, bool my_team)
{
    swofty::json::Value data = swofty::json::Value::object();
    auto got = swofty::career::saves::data(kAddon).get(id);
    if (got && got->value.is_object())
        data = got->value;
    std::lock_guard<std::mutex> lk(g_mu);
    g_career = id;
    g_my_team = my_team;
    g_data = data;
    if (!g_data["seasons"].is_object())
        g_data["seasons"] = swofty::json::Value::object();
    g_dirty = false;
    g_season = -1;
    g_curves.clear();
    g_round = int(g_data["last_round"].as_int(0));
    g_rounds = int(g_data["last_rounds"].as_int(0));
    int season = int(g_data["last_season"].as_int(0));
    swofty::log("[immersive-performance] career %s (%s) loaded: %s", id.c_str(), my_team ? "My Team" : "Driver Career",
                got ? "stored curves found" : "no stored curves yet");
    use_season(season);
}

void unload_career()
{
    std::lock_guard<std::mutex> lk(g_mu);
    g_career.clear();
    g_curves.clear();
    g_season = -1;
    g_round = g_rounds = 0;
}

// ---- the layers ---------------------------------------------------------------------------------------------------

struct CarLayers {
    std::vector<swofty::cars::live::Layer> layers;
    std::string team;
};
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
    if (s == Swing::wild)
        a = {0.045, 0.07, 0.035, 14.0, 0.045};
    return a;
}

void clear_car(uint32_t i)
{
    g_layers[i].layers.clear(); // each Layer removes itself
    g_layers[i].team.clear();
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
        if (team == "myteam" && g_my_team && !bool(myteam_own))
            why = "your own My Team car: left to your R&D";
        const Curve &c = curve_for(team);
        x = season_x();
        for (int d = 0; d < kDepts; ++d)
            v[d] = team_value(team, c, x, d);
        avg = team_avg(team, c, x);
        round = g_round;
        rounds = g_rounds;
    }
    g_layers[i].team = team;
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
        swofty::log("[immersive-performance]   %-12s %.2f now | start %.2f, development %+.2f around %.0f %% of the "
                    "season, ends %.2f | engine %+.2f aero %+.2f chassis %+.2f (%s)",
                    team.c_str(), val, c.start, c.dev, c.turn * 100, team_avg(team, c, 1.0), c.dept[engine], c.dept[aero],
                    c.dept[chassis], c.tier.c_str());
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

struct Row {
    int64_t hash;
    std::string state;
};

// One team's rows for one car tree (car 0), by our department; shared engine rows left out.
bool read_rows(int64_t team, std::vector<Row> rows[kDepts + 1], bool &develop_lifecycle)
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
            if (u["car"].as_int(0) != 0 || u["shared"].as_bool(false))
                continue;
            int d = dept_of(u["department"].as_string());
            if (d < 0)
                continue;
            rows[d].push_back({u["upgrade"].as_int(0), std::string(u["state"].as_string())});
        }
    return true;
}

struct Moved {
    int added = 0, removed = 0, refused = 0;
};

// Move one team's tree towards its targets. exact: also remove extra upgrades with no slack (a season's start).
Moved steer_team(int64_t team, const double target[kDepts + 1], bool exact, std::string &line)
{
    Moved m;
    std::vector<Row> rows[kDepts + 1];
    bool dev = false;
    for (int pass = 0; pass < 8; ++pass) {
        if (!read_rows(team, rows, dev))
            return m;
        bool any = false;
        for (int d = 0; d <= kDepts; ++d) {
            int total = int(rows[d].size()), have = 0;
            for (const auto &r : rows[d])
                have += committed(r.state);
            int want = int(std::lround(target[d] * total));
            if (pass == 0) {
                char b[64];
                std::snprintf(b, sizeof b, " %s %d->%d/%d", d == kDepts ? "durability" : kDeptName[d], have, want, total);
                line += b;
            }
            if (have < want) {
                for (const auto &r : rows[d]) {
                    if (have >= want)
                        break;
                    if (r.state != "available")
                        continue;
                    std::string q = up_request(team, r.hash);
                    if (rnd::research(q) != SWOFTY_ASSET_OK) {
                        ++m.refused;
                        continue;
                    }
                    if (dev) {
                        rnd::develop(q);
                        rnd::fit(up_request(team, r.hash, 0));
                        rnd::fit(up_request(team, r.hash, 1));
                    }
                    ++have;
                    ++m.added;
                    any = true;
                }
            } else if (have > want + (exact ? 0 : 2)) {
                // newest last: cancel or reset from the end of the tree
                for (auto it = rows[d].rbegin(); it != rows[d].rend() && have > want; ++it) {
                    if (!committed(it->state))
                        continue;
                    int r = it->state == "completed" ? rnd::reset(up_request(team, it->hash))
                                                     : rnd::cancel(up_request(team, it->hash));
                    if (r == SWOFTY_ASSET_OK && it->state != "completed")
                        rnd::reset(up_request(team, it->hash));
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

// Flow thread, at Team HQ. Every team's R&D towards its curve at the current round.
void steer_all()
{
    if (swing() == Swing::off)
        return;
    read_team_names();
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
    int changed = 0;
    for (const auto &t : *teams) {
        int64_t key = t["team"].as_int(0), stat = t["team_stat"].as_int(-1);
        bool player = t["player"].as_bool(false);
        auto n = g_team_names.find(stat);
        std::string team = player && my_team ? "myteam" : n != g_team_names.end() ? n->second : "";
        if (team.empty()) {
            swofty::log("[immersive-performance] R&D: team %lld (stat %lld) has no team row; left alone", (long long)key,
                        (long long)stat);
            continue;
        }
        if (player && my_team && !bool(myteam_own))
            continue; // your own My Team team: your R&D
        if (player && !my_team && !first_visit)
            continue; // Driver Career: your team is set at the season's start, then it's your R&D points
        double target[kDepts + 1];
        std::string curve_note;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            const Curve &c = curve_for(team);
            double x = season_x();
            for (int d = 0; d < kDepts; ++d)
                target[d] = kMaxShare * team_value(team, c, x, d);
            target[kDepts] = kMaxShare * team_avg(team, c, x);
        }
        std::string line;
        Moved m = steer_team(key, target, first_visit, line);
        changed += m.added + m.removed;
        if (perf_log)
            swofty::log("[immersive-performance] R&D %-12s%s:%s | +%d -%d, %d refused", team.c_str(),
                        player ? " (yours)" : "", line.c_str(), m.added, m.removed, m.refused);
        if (m.refused && perf_log) {
            auto why = rnd::last();
            std::string w = why ? why->substr(0, 400) : std::string("(no reason given)");
            swofty::log("[immersive-performance]   last refusal: %s", w.c_str());
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (first_visit) {
            g_data["seasons"][season_key]["set"] = true;
            g_dirty = true;
        }
        log_table();
    }
    swofty::log("[immersive-performance] R&D %s: %d upgrade(s) moved across %zu teams", first_visit ? "set for the season's start" : "steered", changed, teams->size());
    g_need_all.store(true);
}

// ---- the frame ----------------------------------------------------------------------------------------------------

double g_poll = 0;
std::string g_last_setting;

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

void frame(double dt, void *)
{
    g_poll += dt;
    if (g_poll >= 1.0) {
        g_poll = 0;
        poll_career();
        std::string now = dev_str();
        if (now != g_last_setting) {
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
        for (uint32_t i = 0; i < kCars; ++i)
            clear_car(i);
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
    for (const auto &car : swofty::cars::live::cars()) {
        uint32_t i = car.index();
        if (i >= kCars)
            continue;
        if (all || g_need[i].load() || g_layers[i].team.empty()) {
            if (apply_car(car))
                g_need[i].store(false);
            else
                g_need[i].store(true);
            any = true;
        }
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
    swofty::log("[immersive-performance] loaded %s: development swing %s, own My Team car %s, new roll every session "
                "%s, log %s; live car layers %s, career %s",
                kVersion, dev_str().c_str(), bool(myteam_own) ? "follows a curve" : "left alone",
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
            swofty::log("[immersive-performance] season %d (%d) starts: new development curves", e.season_index + 1,
                        e.year);
        });
    swofty::events::on_frame(frame);
    auto hub = swofty::events::subscribe(
        SWOFTY_EVENT_CAREER_HUB,
        [](const SwoftyEvent *ev, void *) {
            if (!ev || ev->a != 1)
                return; // 1: the Team HQ was entered
            poll_career();
            steer_all();
        });
    swofty::log("[immersive-performance] Team HQ event %s; career R&D library %s; game database reads %s",
                hub == swofty::events::Result::ok ? "on" : "NOT AVAILABLE", rnd::detail::table() ? "found" : "NOT FOUND (the R&D will not change)",
                swofty::db::available() ? "available" : "not ready yet");
    swofty::log("[immersive-performance] car.built %s, career.season.start %s",
                b == swofty::events::Result::ok ? "on" : "NOT AVAILABLE",
                ss == swofty::events::Result::ok ? "on" : "NOT AVAILABLE");
}

SWOFTY_ADDON()
