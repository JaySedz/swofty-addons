// SPDX-License-Identifier: MIT
// Immersive Starts, the native part (0.1.0, first test version). A companion to Immersive Pitstops: things that go
// wrong before and at the start of a race. No penalties (left to a penalty addon).
//
// 1. Did not start (0.1.5). A car that rolls a DNS breaks down on the grid before the formation lap (3-8 s after the
//    race loads), so it never takes part. It is retired with the game's own MessageVehicleStatusRequest (status 7, as
//    the pause menu's Retire posts it; Immersive Pitstops' method), an AI car is put in its garage
//    (Game_Pitlane_SetVehicleStatus 9), the game's grid placement is kept from moving it back (an empty grid box),
//    and a car the game sets running again is retired again.
//
// 2. Stalls and slow getaways. At lights out a chosen car is held where it is: a slow getaway for 0.5-1.5 s, a stall
//    for 4-9 s. AI cars: the launcher's ai.controller.update hook (throttle 0, brake on) while held. Every held car:
//    the race start system's own start lock (CarLive+0x1fc bit 0x2, which the game sets on the grid until
//    MessageRaceStarted), and for a stall the gearbox in neutral (GearBox +0x680/+0x684 = 1).
//
// (0.1.19: grid overheating removed. The game doesn't simulate AI engine temperatures, so it only ever affected the
// player, and every feature has to work for the AI as well.)
//
// Offsets (CarLive +0x1fc / +0x538, GearBox +0x8 / +0x680) are from the launcher's notes, so they may move after a game
// update: every one is checked (the gearbox points back at its car) before anything is written, and a failed check is
// logged and skipped.
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <vector>
#include <algorithm>
#include <chrono>
#include <cctype>

#include <swofty/events.hpp>
#include <swofty/hud.hpp>
#include <swofty/live.hpp>
#include <swofty/mem.hpp>
#include <swofty/mixin.hpp>
#include <swofty/systems/ai.hpp>
#include <swofty/systems/cars.hpp>
#include <swofty/systems/pitlane.hpp>
#include <swofty/systems/race_control.hpp>
#include <swofty/services.hpp>

#include "ip_link.hpp" // 1.0.1: Immersive Pitstops' Ferrari Mode (the same file as in Immersive Pitstops)
// 1.0.5: alerts as our own HUD card while Nexus Hub or the F1 Broadcast Overlay hides the game's notifications
// (the same file as in Immersive Pitstops)
#define NEXUS_CARD_NAME "Immersive Starts Alerts"
#define NEXUS_CARD_SAMPLE_TITLE "STALLED"
#define NEXUS_CARD_SAMPLE_TEXT "The engine stalled on the grid"
#define NEXUS_CARD_FONT "sedz_is_card"
#define NEXUS_CARD_LOG "[immersive-starts]"
#include "nexus_card.hpp"

// chances in whole percent, per car and race
SWOFTY_SETTING(float, dns_chance, 0.2f);   // did not start (formation lap or grid), 0.1.13: decimal percent
SWOFTY_SETTING(float, stall_chance, 0.2f); // stalls at lights out, 0.1.12: a decimal percent (0.1 steps, 0-10)
SWOFTY_SETTING(float, slow_chance, 0.2f);   // slow getaway, 0.1.13: decimal percent
SWOFTY_SETTING(bool, player_issues, false); // your car can get them too
SWOFTY_SETTING(bool, dns_messages, true);   // 0.1.12: a HUD message for each car that doesn't start
// testing
SWOFTY_SETTING(bool, test_all_stall, false);  // 0.1.3: every AI car stalls at lights out (easy to see)
SWOFTY_SETTING(bool, test_ai, false);         // every race: one AI car DNS, one stalls, one slow getaway
SWOFTY_SETTING(bool, test_player_dns, false); // your car doesn't start
SWOFTY_SETTING(bool, test_player_stall, false); // your car stalls
SWOFTY_SETTING(bool, start_log, false);       // log the rolls and what happened

namespace {

constexpr uint32_t kCars = 32;
constexpr uintptr_t kInput = 0x1fc, kGearBox = 0x538; // CarLive
constexpr uint32_t kStartLock = 0x2;
constexpr uintptr_t kGear = 0x680, kTargetGear = 0x684; // GearBox: 0 R, 1 N, 2 1st

std::mt19937 &rng()
{
    static std::mt19937 r{std::random_device{}() ^ uint32_t(GetTickCount64())};
    return r;
}
double uniform(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng()); }
bool roll(int pc) { return pc > 0 && std::uniform_int_distribution<int>(0, 9999)(rng()) < pc * 100; }
// 0.1.12: a decimal percent (0.1 steps), rolled in hundredths of a percent
bool roll_pc(float pc) { return pc > 0 && std::uniform_int_distribution<int>(0, 9999)(rng()) < int(pc * 100.0f + 0.5f); }

// 0.1.12: why a car doesn't start, for the HUD message
constexpr const char *kWhy[] = {"Power unit problem", "Hydraulics problem", "Gearbox problem", "Electrical problem",
                                "Fuel pressure problem", "Clutch problem", "Water leak", "Brake problem"};
constexpr int kWhyN = int(sizeof kWhy / sizeof kWhy[0]);

enum Phase { pre, started };
enum Hold { none, slow, stall };

struct CarState {
    bool present = false, player = false;
    bool dns = false, dns_done = false;
    double dns_at = 0; // 0.1.5: seconds after the race loads, on the grid before the formation lap
    int why = 0;       // 0.1.12: the reason in the HUD message (kWhy)
    bool told = false; // 0.1.12: the HUD message has been shown
    int hold = none;
    double hold_s = 0;
};

// flow thread
CarState g_car[kCars];
bool g_rolled = false;
double g_form_t = -1; // seconds into the formation lap, -1 before it
double g_grid_t = 0;  // 0.1.5: seconds since the rolls, before lights out
bool g_form_over = false; // 0.1.9: the formation lap has ended
double g_still_t = 0;     // 0.1.9: how long every other car has stood still

// shared with the game thread
std::atomic<int> g_phase{pre};
std::atomic<bool> g_red_seen{false}; // 0.1.11: a red flag this race (a later start is its restart)
std::atomic<uint64_t> g_out_at{0};            // GetTickCount64 at lights out
std::atomic<uint32_t> g_hold_ms[kCars];       // hold length after lights out
std::atomic<int> g_hold_kind[kCars];
std::atomic<bool> g_hold_cleared[kCars];
std::atomic<uintptr_t> g_handle[kCars];       // CarLive per car, refreshed every frame
std::atomic<bool> g_retire_req[kCars];
std::atomic<bool> g_ai_hook_seen{false};
std::atomic<bool> g_game_tick_seen{false};

// EA fallbacks: a hook whose binding doesn't resolve on the running build (the EA app copy can lack some) is left out
// at init instead of the launcher dropping the whole addon (SwoftyAddonInit at the end). Each feature is only rolled
// when everything it needs is there (set at load, logged as "features").
std::vector<std::string> g_missing;
bool have(const char *n)
{
    for (const std::string &m : g_missing)
        if (m == n)
            return false;
    return true;
}
bool g_tick_by_antistall = true; // false: the game tick runs from the placement or pit crew hook instead
bool g_ok_hold = true;           // stalls and slow getaways
bool g_ok_ai_dns = true;         // AI cars that don't start
bool g_ok_player_dns = true;     // your car's power unit problem
bool g_ok_box = true;            // ... with the box call on the formation lap (else it fails on lap 1, no wear)

#define LOG(...)                                                                                                       \
    do {                                                                                                               \
        if (bool(start_log))                                                                                           \
            swofty::log(__VA_ARGS__);                                                                                  \
    } while (0)

// --- memory helpers -------------------------------------------------------------------------------------------------
template <class T> bool write(uintptr_t at, T v)
{
    if (!at || !swofty::mem::readable(at, sizeof v))
        return false;
    __try {
        *reinterpret_cast<volatile T *>(at) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// A part of the car that points back at it (+8), as the engine and the gearbox do.
uintptr_t part(uintptr_t car, uintptr_t off)
{
    uintptr_t p = 0, back = 0;
    if (!car || !swofty::mem::read(car + off, p) || !p || !swofty::mem::read(p + 8, back) || back != car)
        return 0;
    return p;
}

// --- retirement (Immersive Pitstops' method, from the launcher's bindings or Terminal Damage's pattern) -------------
constexpr const char *kStatusRequestSite =
    "48 8B 0D ?? ?? ?? ?? 48 C7 84 24 90 00 00 00 00 00 00 00 48 8D 15 ?? ?? ?? ?? 48 89 94 24 88 00 00 00 89 84 24 "
    "98 00 00 00 48 8B 49 08 4C 89 F2 E8 ?? ?? ?? ??";
constexpr uint32_t kStatusRetired = 7, kReasonRetired = 2;
const void *g_status_vtable = nullptr;
uintptr_t g_bus_holder = 0;
uint64_t (*g_post)(void *, void *) = nullptr; // Ne_Post_BusMessage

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

int32_t rel32(uintptr_t at)
{
    int32_t r = 0;
    swofty::mem::read(at, r);
    return r;
}

uintptr_t through_jumps(uintptr_t a)
{
    for (int n = 0; a && n < 4; ++n) {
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
    return a;
}

bool find_by_bindings(bool follow)
{
    uintptr_t retire = uintptr_t(swofty::api->resolve("Game_Game_RetireLocalPlayer"));
    uintptr_t holder = uintptr_t(swofty::api->resolve("g_Game_MessageBus"));
    if (!retire || !holder)
        return false;
    if (follow)
        retire = through_jumps(retire);
    uint8_t op = 0;
    for (uintptr_t c = retire; c < retire + 0x100; ++c) {
        if (!swofty::mem::read(c, op) || op != 0xE8)
            continue;
        uintptr_t fn = c + 5 + int64_t(rel32(c + 1));
        if (follow)
            fn = through_jumps(fn);
        uint8_t b[3];
        for (uintptr_t i = fn; i < fn + 0x600; ++i) {
            if (!swofty::mem::read(i, b) || b[0] != 0x48 || b[1] != 0x8B || b[2] != 0x0D ||
                i + 7 + int64_t(rel32(i + 3)) != holder)
                continue;
            for (uintptr_t j = i + 7; j < i + 0x30; ++j) {
                if (!swofty::mem::read(j, b) || b[0] != 0x48 || b[1] != 0x8D || b[2] != 0x15)
                    continue;
                uintptr_t vt = j + 7 + int64_t(rel32(j + 3));
                if (!good_vtable(reinterpret_cast<const void *>(vt)))
                    break;
                g_bus_holder = holder;
                g_status_vtable = reinterpret_cast<const void *>(vt);
                return true;
            }
        }
    }
    return false;
}

void find_status_request()
{
    if (!swofty::api || !swofty::api->scan || !swofty::api->resolve)
        return;
    g_post = reinterpret_cast<uint64_t (*)(void *, void *)>(swofty::api->resolve("Ne_Post_BusMessage"));
    if (find_by_bindings(false) || find_by_bindings(true)) {
        swofty::log("[immersive-starts] retirement: found from the launcher's bindings (bus post %s)",
                    g_post ? "bound" : "NOT BOUND");
        return;
    }
    uintptr_t site = 0;
    int n = swofty::api->scan(".xtls", kStatusRequestSite, &site);
    if (n != 1 || !site) {
        swofty::log("[immersive-starts] retirement off: the status request pattern has %d hits (no DNS)", n);
        return;
    }
    g_bus_holder = site + 7 + int64_t(rel32(site + 3));
    g_status_vtable = reinterpret_cast<const void *>(site + 0x1a + int64_t(rel32(site + 0x16)));
    if (!good_vtable(g_status_vtable)) {
        g_status_vtable = nullptr;
        g_bus_holder = 0;
        swofty::log("[immersive-starts] retirement off: the pattern's status request isn't in the game's image");
        return;
    }
    swofty::log("[immersive-starts] retirement: found by the byte pattern (bus post %s)", g_post ? "bound" : "NOT BOUND");
}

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

// --- game thread ----------------------------------------------------------------------------------------------------
bool race_session()
{
    auto s = swofty::live::session();
    return s && s->type >= 15 && s->type <= 17;
}

// How long after lights out a car is still held (0 when it isn't).
bool held(uint32_t car, int *kind = nullptr)
{
    uint64_t out = g_out_at.load(), ms = g_hold_ms[car].load();
    if (g_phase.load() != started || !out || !ms)
        return false;
    uint64_t now = GetTickCount64();
    if (now < out || now - out >= ms)
        return false;
    if (kind)
        *kind = g_hold_kind[car].load();
    return true;
}

// 0.1.2: the retirement message alone marks an AI car retired but leaves it driving (2026-12-02 test: every DNS car
// took the start). As Immersive Pitstops does for its retired AI cars, the car is then put in its garage with the
// pit lane's own Game_Pitlane_SetVehicleStatus(system, car, 9). The system is caught from the game's own calls (the
// cars' statuses are set as the session loads), and each car's last status is kept: a car parked in its pit box at
// the start (status 4/5) is the safety car, which the launcher's safety car check misses on this build.
constexpr uint32_t kInGarage = 9;
constexpr uint64_t kToGarageMs = 2500; // after the retirement message
void (*orig_set_status)(void *, uint8_t, uint32_t) = nullptr;
std::atomic<void *> g_pit_system{nullptr};
std::atomic<uint32_t> g_pit[kCars];
thread_local bool t_own_move = false; // inside our own Game_Pitlane_SetVehicleStatus(..., 9): never blocked
// 0.1.8: an AI DNS car is put in its garage before the formation lap without being retired, and kept there for the
// rest of the session: any pit status other than in garage (9) the game sets for it is refused. It is retired at
// lights out. (0.1.2-0.1.7 retired it first; the game then brought it back to its grid box during the formation lap.)
std::atomic<bool> g_hold_garage[kCars];
// 0.1.24: your car, boxed to retire on the formation lap: once in its box (4) it isn't let out again (5 crew done,
// 6/7/14 leaving, 0/1 on track are refused), and it is retired at lights out.
std::atomic<bool> g_box_hold[kCars];
// 1.0.8: Pit Lane Starts (rmdesigns.pit-lane-start). It picks its pit lane starters after our roll and doesn't share
// them, so a starter is known when it is sent to its garage or out of it before lights out by someone else (it does
// that as the start lights begin). From then on the car gets nothing from us: its stall or slow getaway is dropped,
// a did not start not yet happened is dropped, and your own box-to-retire ends (the problem was checked and fixed:
// you start from the pit lane). An AI car we keep in its garage (did not start) is never counted: its garage exit
// is still refused, which Pit Lane Starts reads as "another add-on keeps it there" and takes it out of its queue.
std::atomic<bool> g_pls[kCars];
std::atomic<bool> g_limp_pls{false}; // your car became a pit lane starter: the flow thread ends its problem
std::atomic<bool> g_rolled_seen{false};
void pit_lane_starter(uint32_t car, uint32_t status);
// 0.1.25: your car + 1 while the team's box call is on (the formation lap), else 0
std::atomic<uint32_t> g_box_call{0};
// 0.1.26: the pit lane doesn't take over a car it let in on the formation lap (0.1.25 test: you drove the empty pit
// lane yourself). When the reset to track is skipped, your car is given the pit lane's own "in the pit lane" status
// (2) on the next game frame, so the pit lane guides it to its box. car + 1, else 0.
std::atomic<uint32_t> g_pit_in_req{0};
std::atomic<bool> g_pit_entered{false}; // your car is in the pit lane on the formation lap
std::atomic<uint32_t> g_refused_logged[kCars]; // statuses already logged, as a bit mask
void set_status(void *self, uint8_t car, uint32_t status)
{
    g_pit_system.store(self);
    if (car < kCars && g_hold_garage[car].load() && status != kInGarage && !t_own_move) {
        uint32_t bit = 1u << (status & 31);
        if (!(g_refused_logged[car].fetch_or(bit) & bit))
            swofty::log("[immersive-starts] car %u: pit status %u -> %u refused: it stays in its garage", car,
                        g_pit[car].load(), status);
        return;
    }
    if (car < kCars && !t_own_move && status >= kInGarage && status <= 14 && g_phase.load() == pre &&
        g_rolled_seen.load() && g_car[car].present && !g_pls[car].load()) // 1.0.8: a pit lane start
        pit_lane_starter(car, status);
    if (car < kCars && g_box_hold[car].load() && g_pit[car].load() == 4 && status != 4 && !t_own_move) {
        uint32_t bit = 1u << (status & 31);
        if (!(g_refused_logged[car].fetch_or(bit) & bit))
            swofty::log("[immersive-starts] car %u: pit status 4 -> %u refused: it stays in its box", car, status);
        return;
    }
    orig_set_status(self, car, status);
    if (car < kCars)
        g_pit[car].store(status);
}
const swofty::detail::mixin reg_status{"Game_Pitlane_SetVehicleStatus", SWOFTY_MIXIN_WRAP, 0, (void *)&set_status,
                                       (void **)&orig_set_status};
bool parked(uint32_t car)
{
    uint32_t st = g_pit[car].load();
    return st == 4 || st == 5;
}
std::atomic<bool> g_ai_dns[kCars];        // the DNS car is an AI car: put it in its garage after the retirement
std::atomic<uint64_t> g_garage_at[kCars]; // when
// 0.1.4: the game's grid line-up at the end of the formation lap puts every car back on the grid as running
// (2026-12-02 test: six garaged DNS cars were "running (was disqualified)" 7 s before the first light, then raced).
// A DNS car that turns running again is retired and garaged again (at most kRedo times, at most once per 3 s: a
// garaged car's status also flips between retired, disqualified and running on its own during the formation lap).
constexpr int kRedo = 20;
constexpr uint64_t kRedoGapMs = 3000;
std::atomic<bool> g_dns_out[kCars]; // retired by us: keep it out of the race
std::atomic<int> g_redo[kCars];
std::atomic<uint64_t> g_redo_at[kCars];

void keep_out(uint32_t car, const char *why)
{
    if (car >= kCars || !g_dns_out[car].load() || g_hold_garage[car].load()) // 0.1.8: held in the garage on purpose
        return;
    uint64_t now = GetTickCount64(), last = g_redo_at[car].load();
    if (last && now - last < kRedoGapMs)
        return;
    g_redo_at[car].store(now);
    int n = g_redo[car].fetch_add(1) + 1;
    if (n > kRedo) {
        if (n == kRedo + 1)
            swofty::log("[immersive-starts] car %u: back in the race again (%s); giving up after %d retirements", car,
                        why, kRedo);
        return;
    }
    swofty::log("[immersive-starts] car %u: back in the race (%s): retired again (%d)", car, why, n);
    g_retire_req[car].store(true);
}

// 0.1.5: an empty grid box. At the end of the formation lap the game sends every car, garaged ones too, to its grid
// slot (the 0.1.3 test: the DNS cars were teleported from their garages to the grid and raced). Once a DNS car has
// been in its garage for kKeepGarageMs (so our own move into the garage isn't stopped), the game's placement
// requests for it (Game_Place_Vehicle) and immediate teleports (Game_Teleport_Vehicle), both launcher bindings, are
// dropped until lights out, so it stays in its garage. (Improved Parc Ferme's garage starts show the start lights
// don't wait for a car in its garage.)
constexpr uint64_t kKeepGarageMs = 0; // 0.1.7: at once (0.1.5-0.1.6: 1 s, unlogged; our own move is t_own_move)
std::atomic<uint64_t> g_garaged_at[kCars]; // when the DNS car was put in its garage
std::atomic<int> g_blocked_logs{0};
int car_of(void *car)
{
    uintptr_t c = reinterpret_cast<uintptr_t>(car);
    for (uint32_t i = 0; c && i < kCars; ++i)
        if (g_handle[i].load() == c)
            return int(i);
    return -1;
}

// 0.1.6: the moves seen per car (each logged once), and the pit lane's own garage moves are never stopped: 0.1.5
// dropped "PitLaneMovementManager::holdInGarage" (the pit lane keeping the car in its garage, every frame), so the DNS
// cars weren't kept in their garages and stood in their grid boxes at the start (2026-12-03 test, red flag at the
// start; the 40-line log cap hid the grid move).
std::mutex g_seen_mu;
std::vector<std::string> g_seen; // "car:what:tag"

bool keep_in_garage(void *car, const char *tag, const char *what)
{
    int i = t_own_move ? -1 : car_of(car);
    if (i < 0 || g_phase.load() != pre)
        return false;
    if (uint32_t call = g_box_call.load(); call && uint32_t(i) == call - 1) { // 0.1.25: log only
        char nm[64] = {};
        if (tag && swofty::mem::readable(tag, 1))
            for (int k = 0; k < 63 && swofty::mem::readable(tag + k, 1) && tag[k]; ++k)
                nm[k] = (tag[k] >= 32 && tag[k] < 127) ? tag[k] : '?';
        std::string key = std::to_string(i) + ":call:" + what + ":" + nm;
        std::lock_guard<std::mutex> lk(g_seen_mu);
        if (std::find(g_seen.begin(), g_seen.end(), key) == g_seen.end()) {
            g_seen.push_back(key);
            swofty::log("[immersive-starts] your car (box call on): %s \"%s\" let through", what, nm);
        }
    }
    bool boxed = g_box_hold[i].load(); // 0.1.24: your car boxed to retire: no move back to the grid either
    if (!boxed && !g_dns_out[i].load())
        return false;
    uint64_t at = g_garaged_at[i].load();
    if (!boxed && (!at || GetTickCount64() - at < kKeepGarageMs))
        return false;
    // 0.1.7: the car's visible model follows its physics body with "VehicleProxyActor" placements. 0.1.6 dropped them,
    // so 3 of 4 DNS cars stood in their grid boxes (visibly) all formation lap while their bodies were in the garage;
    // the one whose model move got through (in the then-unlogged first second) disappeared.
    char name[64] = {};
    if (tag && swofty::mem::readable(tag, 1))
        for (int k = 0; k < 63 && swofty::mem::readable(tag + k, 1) && tag[k]; ++k)
            name[k] = (tag[k] >= 32 && tag[k] < 127) ? tag[k] : '?';
    bool garage = std::strstr(name, "Garage") || std::strstr(name, "garage") || std::strstr(name, "Proxy") ||
                  (boxed && (std::strstr(name, "Pit") || std::strstr(name, "pit")));
    {
        std::string key = std::to_string(i) + ":" + what + ":" + name;
        std::lock_guard<std::mutex> lk(g_seen_mu);
        if (std::find(g_seen.begin(), g_seen.end(), key) == g_seen.end()) {
            g_seen.push_back(key);
            swofty::log("[immersive-starts] car %d: %s \"%s\" %s", i, what, name,
                        garage ? "let through (the garage hold or the car's model)"
                                   : (boxed ? "dropped: it stays in the pit lane" : "dropped: it stays in its garage"));
        }
    }
    return !garage;
}

void game_tick();
// EA fallback: without the anti-stall hook the game tick runs from the hooks below, at most every 4 ms
void fallback_tick()
{
    if (g_tick_by_antistall || t_own_move)
        return;
    static thread_local bool in = false;
    static std::atomic<int64_t> last{0};
    int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now().time_since_epoch()).count(),
            l = last.load();
    if (in || now - l < 4 || !last.compare_exchange_strong(l, now))
        return;
    in = true;
    game_tick();
    in = false;
}

void (*orig_place)(void *, const char *, int, const float *, const float *, float, uint32_t) = nullptr;
void place(void *car, const char *tag, int priority, const float *a, const float *b, float dt, uint32_t flags)
{
    fallback_tick();
    if (keep_in_garage(car, tag, "placement"))
        return;
    orig_place(car, tag, priority, a, b, dt, flags);
}
const swofty::detail::mixin reg_place{"Game_Place_Vehicle", SWOFTY_MIXIN_WRAP, 0, (void *)&place, (void **)&orig_place};

void (*orig_teleport)(void *, const char *, float *, float *, float, uint32_t) = nullptr;
void teleport(void *car, const char *tag, float *prev, float *mtx, float dt, uint32_t flags)
{
    if (keep_in_garage(car, tag, "teleport"))
        return;
    orig_teleport(car, tag, prev, mtx, dt, flags);
}
const swofty::detail::mixin reg_teleport{"Game_Teleport_Vehicle", SWOFTY_MIXIN_WRAP, 0, (void *)&teleport,
                                         (void **)&orig_teleport};

// 0.1.9: the formation lap ends only when every car is parked in its grid slot (Sess_FormationLapLogic_CheckAllParked,
// a launcher binding, sets the logic's +0x42 once every car record is parked); a DNS car held in its garage never
// parks, so the 0.1.8 test waited forever. Once the formation lap is over and every other car has stood still for
// kStillS seconds, the flag is set here.
constexpr double kStillS = 4.0;
constexpr double kMinFormS = 30.0; // 0.1.10
constexpr uintptr_t kAllParked = 0x42;
std::atomic<bool> g_force_parked{false};
std::atomic<bool> g_parked_seen{false};
std::atomic<bool> g_forced_logged{false};
std::atomic<uintptr_t> g_fll{0};
std::atomic<bool> g_retired_held[kCars]; // retired at the end of the formation lap

void force_parked(uintptr_t logic)
{
    uint8_t v = 0;
    if (!logic || !g_force_parked.load() || !swofty::mem::read(logic + kAllParked, v) || v != 0)
        return;
    if (write<uint8_t>(logic + kAllParked, 1) && !g_forced_logged.exchange(true))
        swofty::log("[immersive-starts] every other car is parked: the start can go ahead without the garaged cars");
}

uint64_t (*orig_parked)(void *, void *, void *, void *) = nullptr;
uint64_t parked_check(void *a, void *b, void *c, void *d)
{
    uint64_t r = orig_parked(a, b, c, d);
    if (!g_parked_seen.exchange(true))
        swofty::log("[immersive-starts] the game's parked check runs (logic %p)", a);
    g_fll.store(reinterpret_cast<uintptr_t>(a));
    force_parked(reinterpret_cast<uintptr_t>(a));
    return r;
}
const swofty::detail::mixin reg_parked{"Sess_FormationLapLogic_CheckAllParked", SWOFTY_MIXIN_WRAP, 0,
                                       (void *)&parked_check, (void **)&orig_parked};

// 0.1.25: the pit lane is closed on the formation lap: a car entering it is "attempting an illegal pit entry"
// (PitLaneSystem, Game_PitLane_IllegalPitEntry(system, car)) and put back on track (Game_PitLane_ResetCarToTrack);
// the 0.1.24 test was put back on track at the pit entry. While the team's box call is on, both are skipped for your
// car (the AI cars don't pit on the formation lap), so it can drive in. Each call is logged once with its arguments.
std::atomic<int> g_pit_entry_logs{0};
bool box_call_car(uint64_t arg, const char *what, uint64_t a, uint64_t b, uint64_t c)
{
    uint32_t call = g_box_call.load();
    bool mine = call && g_phase.load() == pre && (arg & 0xff) == call - 1;
    if (g_pit_entry_logs.fetch_add(1) < 12)
        swofty::log("[immersive-starts] %s(%p, %llx, %llx, %llx)%s", what, (void *)a, (unsigned long long)b,
                    (unsigned long long)c, (unsigned long long)arg,
                    mine ? ": your car, boxing to retire: skipped" : (call ? ": not your car, let through" : ""));
    return mine;
}
uint64_t (*orig_illegal)(void *, uint64_t, uint64_t, uint64_t) = nullptr;
uint64_t illegal_entry(void *a, uint64_t b, uint64_t c, uint64_t d)
{
    if (box_call_car(b, "illegal pit entry", uint64_t(a), b, c))
        return 0;
    return orig_illegal(a, b, c, d);
}
const swofty::detail::mixin reg_illegal{"Game_PitLane_IllegalPitEntry", SWOFTY_MIXIN_WRAP, 0, (void *)&illegal_entry,
                                        (void **)&orig_illegal};
uint64_t (*orig_reset_track)(void *, uint64_t, uint64_t, uint64_t) = nullptr;
uint64_t reset_to_track(void *a, uint64_t b, uint64_t c, uint64_t d)
{
    // the car is the second argument if it is like the other PitLaneSystem calls; while the box call is on, any call
    // is skipped (no other car is in the pit lane on the formation lap)
    uint32_t call = g_box_call.load();
    if (box_call_car(call && g_phase.load() == pre ? call - 1 : b, "reset car to track", uint64_t(a), b, c)) {
        g_pit_system.store(a);
        if (!g_pit_entered.exchange(true))
            g_pit_in_req.store(call);
        return 0;
    }
    return orig_reset_track(a, b, c, d);
}
const swofty::detail::mixin reg_reset_track{"Game_PitLane_ResetCarToTrack", SWOFTY_MIXIN_WRAP, 0,
                                            (void *)&reset_to_track, (void **)&orig_reset_track};

// 0.1.27: no pit stop for a car boxed to retire (the 0.1.26 test: the crew came out and changed the tyres). The pit
// lane calls the crew out of the garage with MessageCarEnteredPitLane {vtable, 0, u8 vehicle @+0x10}, sent from
// Game_PitLane_EnterLimitZone through Ne_Post_BusMessage (Immersive Pitstops' crew hold, 0.2.23, keeps it back the
// same way). While the box call is on, that message for your car is dropped, so the crew stay in the garage and the
// car waits in its box. The message type is read from the code of Game_PitLane_EnterLimitZone: `mov rax,
// [rip+g_Game_MessageBus]`, then `lea rcx, [rip+vtable]` a few instructions later.
const void *g_crew_vt = nullptr;
void find_crew_call()
{
    if (!swofty::api || !swofty::api->resolve)
        return;
    uintptr_t fn = uintptr_t(swofty::api->resolve("Game_PitLane_EnterLimitZone"));
    uintptr_t holder = uintptr_t(swofty::api->resolve("g_Game_MessageBus"));
    if (!fn || !holder) {
        swofty::log("[immersive-starts] crew call-out: launcher bindings missing: the crew may come out when you box");
        return;
    }
    fn = through_jumps(fn);
    uint8_t b[3];
    for (uintptr_t i = fn; i < fn + 0x800; ++i) {
        if (!swofty::mem::read(i, b) || b[0] != 0x48 || b[1] != 0x8B || b[2] != 0x05 ||
            i + 7 + int64_t(rel32(i + 3)) != holder)
            continue;
        for (uintptr_t j = i + 7; j < i + 0x30; ++j) {
            if (!swofty::mem::read(j, b) || b[0] != 0x48 || b[1] != 0x8D || b[2] != 0x0D)
                continue;
            uintptr_t vt = j + 7 + int64_t(rel32(j + 3));
            if (good_vtable(reinterpret_cast<const void *>(vt))) {
                g_crew_vt = reinterpret_cast<const void *>(vt);
                swofty::log("[immersive-starts] crew call-out message found from the launcher's bindings");
                return;
            }
            break;
        }
    }
    swofty::log("[immersive-starts] crew call-out message not found: the crew may come out when you box");
}
uint64_t (*orig_post)(void *, void *) = nullptr;
uint64_t post_message(void *bus, void *msg)
{
    uint32_t call = g_box_call.load();
    if (call && g_crew_vt && msg && swofty::mem::readable(msg, 0x11)) {
        const void *vt = *reinterpret_cast<const void *const *>(msg);
        uint8_t car = *(reinterpret_cast<const uint8_t *>(msg) + 0x10);
        if (vt == g_crew_vt && car == call - 1) {
            static std::atomic<int> logged{0};
            if (logged.fetch_add(1) < 4)
                swofty::log("[immersive-starts] your car: the crew's call-out kept back: they stay in the garage");
            return 0;
        }
    }
    return orig_post(bus, msg);
}
const swofty::detail::mixin reg_post{"Ne_Post_BusMessage", SWOFTY_MIXIN_WRAP, 0, (void *)&post_message,
                                     (void **)&orig_post};

// 0.1.29: keeping the call-out back isn't enough: when the car reaches its box the pit stop job starts the crew anyway
// and plays their run-out at a catch-up rate (the 0.1.28 test: they sprinted out at the last second). The launcher
// binding Sess_PitStopUpdateJob_Update(job) advances a crew's animation by the frame time at job+0x10 (job+0x08 the
// crew's PitStopInstance); 0 holds the crew still (Immersive Pitstops' uncalled stop does the same). While your car
// waits in the pit lane to retire, before lights out, and for kCrewHoldAfterS after them (your race ends at once), every
// crew's frame time is 0: on the formation lap no other car is in the pits, so only the garage crews' idle stops too.
constexpr uint64_t kCrewHoldAfterMs = 40000; // 0.1.31: a fallback; the hold ends when your car is in its garage
// 0.1.31: 15 s after lights out was still inside your retirement (0.1.30 test: the crews were let go, walked to the
// ready line and started the stop's run to the car, a sprint by design, just before the fade). Now your retired car
// is put in its garage kBoxToGarageMs after lights out, past the fade, as the game does with retired AI cars, so the
// stop is over before the crews are let go (for addons that let you watch on).
constexpr uint64_t kBoxToGarageMs = 30000;
// 0.1.30: let go, your crew's run-out plays at the game's catch-up rate (PitStopInstance +0x3bc, the crew rate the
// update job scales the frame time by; Immersive Pitstops 1.0.1 reads the same field) and looked like a sprint;
// for kCrewPaceMs after the hold, a crew above x1.05 has it divided out, so they jog out at the normal pace.
constexpr uint64_t kCrewPaceMs = 30000;
std::atomic<bool> g_crew_logged{false};
std::atomic<bool> g_pace_logged{false};
void (*orig_job)(void *) = nullptr;
void job_update(void *job)
{
    int boxed = -1;
    for (uint32_t i = 0; i < kCars && boxed < 0; ++i)
        if (g_box_hold[i].load())
            boxed = int(i);
    bool hold = boxed >= 0, pace = false;
    if (boxed >= 0) {
        static thread_local uint64_t s_let_go = 0;
        uint64_t out = g_out_at.load(), now = GetTickCount64();
        bool garaged = out && g_pit[boxed].load() == kInGarage;
        if (out && (garaged || now - out > kCrewHoldAfterMs)) {
            hold = false;
            if (!s_let_go || s_let_go < out)
                s_let_go = now;
            pace = now - s_let_go <= kCrewPaceMs;
        }
    }
    uintptr_t j = reinterpret_cast<uintptr_t>(job), inst = 0;
    float dt = 0;
    if ((hold || pace) && j && swofty::mem::read(j + 8, inst) && inst && swofty::mem::read(j + 0x10, dt) &&
        dt > 0.0f && dt < 0.5f) {
        if (hold) {
            float zero = 0.0f;
            if (write<float>(j + 0x10, zero) && !g_crew_logged.exchange(true))
                swofty::log("[immersive-starts] your car is boxed to retire: the pit crews are held still");
        } else {
            float r = 0;
            if (swofty::mem::read(inst + 0x3bc, r) && r > 1.05f && r < 20.0f && write<float>(j + 0x10, dt / r) &&
                !g_pace_logged.exchange(true))
                swofty::log("[immersive-starts] the crews are let go: a run-out at x%.2f is played at normal pace", r);
        }
    }
    orig_job(job);
    fallback_tick();
}
const swofty::detail::mixin reg_job{"Sess_PitStopUpdateJob_Update", SWOFTY_MIXIN_WRAP, 0, (void *)&job_update,
                                    (void **)&orig_job};

// Every game frame (the race start system's update): retirements and held cars.
void game_tick()
{
    if (uint32_t req = g_pit_in_req.exchange(0)) { // 0.1.26: into the pit lane's hands
        uint32_t car = req - 1;
        void *sys = g_pit_system.load();
        uint32_t was = g_pit[car].load();
        if (sys && orig_set_status && car < kCars && was < 2) {
            t_own_move = true;
            orig_set_status(sys, uint8_t(car), 2);
            t_own_move = false;
            g_pit[car].store(2);
            swofty::log("[immersive-starts] your car: given pit status %u -> 2 (in the pit lane), so the pit lane takes "
                        "it to its box", was);
        } else {
            swofty::log("[immersive-starts] your car: in the pit lane (pit status %u, pit lane system %s)", was,
                        sys ? "found" : "NOT SEEN");
        }
    }
    g_game_tick_seen.store(true);
    force_parked(g_fll.load());
    uint64_t now = GetTickCount64();
    for (uint32_t car = 0; car < kCars; ++car) {
        if (g_retire_req[car].exchange(false)) {
            bool ok = post_retired(car);
            swofty::log("[immersive-starts] car %u: did not start: retirement %s", car, ok ? "sent" : "COULD NOT BE SENT");
            if (g_ai_dns[car].load())
                g_garage_at[car].store(now + kToGarageMs);
        }
        if (uint64_t at = g_garage_at[car].load(); at && now >= at) {
            g_garage_at[car].store(0);
            void *sys = g_pit_system.load();
            if (sys && orig_set_status) {
                t_own_move = true;
                orig_set_status(sys, uint8_t(car), kInGarage);
                t_own_move = false;
                g_pit[car].store(kInGarage);
                if (!g_garaged_at[car].load())
                    g_garaged_at[car].store(GetTickCount64());
                swofty::log("[immersive-starts] car %u: put in its garage", car);
            } else {
                swofty::log("[immersive-starts] car %u: can't be put in its garage (pit lane system %s)", car,
                            sys ? "found" : "NOT SEEN");
            }
        }
        uintptr_t h = g_handle[car].load();
        if (!h || !g_hold_ms[car].load())
            continue;
        int kind = none;
        uint32_t in = 0;
        if (held(car, &kind)) {
            if (swofty::mem::read(h + kInput, in))
                write<uint32_t>(h + kInput, in | kStartLock);
            if (kind == stall)
                if (uintptr_t gb = part(h, kGearBox)) {
                    write<uint32_t>(gb + kGear, 1);
                    write<uint32_t>(gb + kTargetGear, 1);
                }
        } else if (g_phase.load() == started && !g_hold_cleared[car].exchange(true)) {
            if (swofty::mem::read(h + kInput, in))
                write<uint32_t>(h + kInput, in & ~kStartLock);
            swofty::log("[immersive-starts] car %u: %s over, the car is released", car,
                        g_hold_kind[car].load() == stall ? "stall" : "slow getaway");
        }
    }
}

uint64_t (*orig_antistall)(void *, void *, void *, void *) = nullptr;
uint64_t antistall(void *a, void *b, void *c, void *d)
{
    uint64_t r = orig_antistall(a, b, c, d);
    game_tick();
    return r;
}
const swofty::detail::mixin reg_antistall{"Game_VehicleAntiStallSystem_Update", SWOFTY_MIXIN_WRAP, 0,
                                          (void *)&antistall, (void **)&orig_antistall};

// --- flow thread ----------------------------------------------------------------------------------------------------
void limp_reset(); // 0.1.21

void reset()
{
    limp_reset();
    for (uint32_t i = 0; i < kCars; ++i) {
        g_car[i] = CarState{};
        g_hold_ms[i].store(0);
        g_hold_kind[i].store(none);
        g_hold_cleared[i].store(false);
        g_retire_req[i].store(false);
        g_ai_dns[i].store(false);
        g_garage_at[i].store(0);
        g_dns_out[i].store(false);
        g_redo[i].store(0);
        g_redo_at[i].store(0);
        g_garaged_at[i].store(0);
        g_hold_garage[i].store(false);
        g_box_hold[i].store(false);
        g_crew_logged.store(false);
        g_pace_logged.store(false);
        g_retired_held[i].store(false);
        g_pls[i].store(false);
        g_refused_logged[i].store(0);
    }
    g_rolled = false;
    g_rolled_seen.store(false);
    g_form_t = -1;
    g_grid_t = 0;
    g_form_over = false;
    g_still_t = 0;
    g_force_parked.store(false);
    g_forced_logged.store(false);
    g_parked_seen.store(false);
    g_fll.store(0);
    g_blocked_logs.store(0);
    {
        std::lock_guard<std::mutex> lk(g_seen_mu);
        g_seen.clear();
    }
    g_phase.store(pre);
    g_red_seen.store(false);
    g_out_at.store(0);
}

const char *who(uint32_t car) { return g_car[car].player ? "your car" : "AI car"; }

// one AI car at random for a test, not one already picked for something else
int pick_ai(int skip_kind)
{
    int list[kCars], n = 0;
    for (uint32_t i = 0; i < kCars; ++i) {
        const CarState &c = g_car[i];
        if (!c.present || c.player || c.dns || c.hold != none)
            continue;
        list[n++] = int(i);
    }
    (void)skip_kind;
    return n ? list[std::uniform_int_distribution<int>(0, n - 1)(rng())] : -1;
}

void set_hold(uint32_t car, int kind)
{
    g_car[car].hold = kind;
    g_car[car].hold_s = kind == stall ? uniform(4.0, 9.0) : uniform(0.5, 1.5);
}

void roll_all()
{
    g_rolled = true;
    g_rolled_seen.store(true);
    auto me = swofty::live::player();
    for (uint32_t i = 0; i < kCars; ++i) {
        auto c = swofty::live::car(i);
        CarState &s = g_car[i];
        s.present = c.has_value() && !swofty::pitlane::safety_car(*c) && !parked(i);
        s.player = s.present && me && me->vehicle == i;
        if (!s.present || (s.player && !bool(player_issues)))
            continue;
        if ((s.player ? g_ok_player_dns : g_ok_ai_dns) && roll_pc(float(dns_chance))) {
            s.dns = true;
            continue;
        }
        if (!g_ok_hold)
            continue;
        if (roll_pc(float(stall_chance)))
            set_hold(i, stall);
        else if (roll_pc(float(slow_chance)))
            set_hold(i, slow);
    }
    if (me && me->vehicle < kCars && g_car[me->vehicle].present) {
        CarState &p = g_car[me->vehicle];
        if (bool(test_player_dns) && g_ok_player_dns)
            p.dns = true;
        if (bool(test_player_stall) && g_ok_hold)
            set_hold(me->vehicle, stall);
    }
    if (bool(test_ai)) {
        if (int i = g_ok_ai_dns ? pick_ai(0) : -1; i >= 0)
            g_car[i].dns = true;
        if (int i = g_ok_hold ? pick_ai(0) : -1; i >= 0)
            set_hold(uint32_t(i), stall);
        if (int i = g_ok_hold ? pick_ai(0) : -1; i >= 0)
            set_hold(uint32_t(i), slow);
    }
    // 0.1.33: after the test picks (0.1.32 and before stalled every AI car first, so AI issues every race found no
    // car left for its DNS)
    if (bool(test_all_stall) && g_ok_hold) // 0.1.3: every AI car that starts stalls
        for (uint32_t i = 0; i < kCars; ++i)
            if (g_car[i].present && !g_car[i].player && !g_car[i].dns)
                set_hold(i, stall);
    int n = 0;
    for (uint32_t i = 0; i < kCars; ++i) {
        CarState &s = g_car[i];
        if (!s.present)
            continue;
        ++n;
        if (s.dns) {
            s.dns_at = uniform(3.0, 8.0);
            s.why = std::uniform_int_distribution<int>(0, kWhyN - 1)(rng());
        }
        if (s.hold != none) {
            g_hold_ms[i].store(uint32_t(s.hold_s * 1000.0));
            g_hold_kind[i].store(s.hold);
        }
        if (s.dns)
            swofty::log("[immersive-starts] car %u (%s): will not start (fails on the grid %.0f s after the race loads)",
                        i, who(i), s.dns_at);
        if (s.hold != none)
            swofty::log("[immersive-starts] car %u (%s): %s at lights out (%.1f s)", i, who(i),
                        s.hold == stall ? "stalls" : "slow getaway", s.hold_s);
    }
    LOG("[immersive-starts] rolled %d cars (DNS %.1f %%, stall %.1f %%, slow %.1f %%, your car %s)", n,
        double(float(dns_chance)), double(float(stall_chance)), double(float(slow_chance)),
        bool(player_issues) ? "in" : "out");
}

// 0.1.12: the race HUD's own notification, once per car that doesn't start: who, and why
void tell_dns(uint32_t car)
{
    CarState &s = g_car[car];
    if (!s.dns || s.told || !bool(dns_messages))
        return;
    s.told = true;
    auto name = swofty::live::driver_name(car);
    std::string who_s = name && !name->empty() ? *name : "Car " + std::to_string(car);
    const char *why = kWhy[s.why % kWhyN];
    auto r = nexus_card::toast(who_s + " - DID NOT START", std::string(why) + ". The team has retired the car.", 6.0f);
    swofty::log("[immersive-starts] car %u: message \"%s did not start: %s\"%s", car, who_s.c_str(), why,
                r == swofty::hud::Result::ok ? "" : " (the HUD could not show it)");
}

// --- 0.1.21: your car's did not start ---------------------------------------------------------------------------------
// A retirement only ends your race once it is running (0.1.20 kept you in the garage until lights out). So your car
// isn't garaged: its power unit fades on the way to the grid (the launcher's engine.power_scale layer, 100 % -> 70 %
// over kLimpFadeS), it takes the start, and 15-35 s after lights out a part fails as the game's own failures do: its
// wear goes to 100 % (the Engine fields Ai_CannedAccident_ApplyFailure writes), the drive is cut and the car is
// retired (the game's retirement sequence). 0.1.22: the wear is kept, so in a career the part is used up and a new one
// counts against the power unit allocation (0.1.21 put it back).
constexpr uintptr_t kEngine = 0x530;
struct PuPart { const char *name; uintptr_t off; };
constexpr PuPart kIce{"ICE", 0x254c}, kTc{"turbocharger", 0x2550}, kEs{"energy store", 0x2554},
    kMguH{"MGU-H", 0x2558}, kMguK{"MGU-K", 0x255c}, kCe{"control electronics", 0x2560};
constexpr float kLimpTo = 0.7f;
constexpr double kLimpFadeS = 90.0; // from the problem message (0.1.23: 20 s from the first start light)
constexpr int kLimpWhy[] = {0, 3, 4, 6}; // power unit, electrical, fuel pressure, water leak
int g_limp = -1;                         // flow thread: your car, when it is failing
uint64_t g_limp_t0 = 0, g_limp_fail_at = 0, g_limp_failed_at = 0, g_limp_retired_at = 0;
float g_limp_scale = 1.0f;
std::atomic<bool> g_limp_lights{false}; // 0.1.23: set by the start lights
// 0.1.24: with a formation lap, the team calls you in to retire the car: box, and you are kept in your box and retired
// at lights out (no part wear); stay out and go to the grid, and the part fails on the first lap and is used up (full
// wear: you ignored the team). With no formation lap the problem shows at the first light, and the failure on lap 1
// uses no part up.
enum LimpMode { limp_quiet, limp_box_call, limp_boxed, limp_grid };
int g_limp_mode = limp_quiet;
bool g_limp_ignored = false; // stayed out after the box call: the part is used up
// 1.0.1: Immersive Pitstops' Ferrari Mode (Light or Full), from its service (ip_link.hpp): a Ferrari driver isn't told
// to box, only "Losing Power. We Are Checking". Without Immersive Pitstops (or an older one) nothing changes.
std::atomic<bool (*)()> g_ip_fmode{nullptr};
bool ferrari_mode_car(uint32_t car)
{
    auto f = g_ip_fmode.load();
    if (!f || !f())
        return false;
    auto b = swofty::live::team_badge(car); // e.g. "ferrari_26", as Immersive Pitstops checks it
    if (!b)
        return false;
    std::string k = *b;
    for (char &c : k)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return k.find("ferrari") != std::string::npos;
}
uint64_t g_box_alert_at = 0;  // 0.1.28: when the "retiring" alert was last posted
swofty::cars::live::Layer &g_limp_layer = *new swofty::cars::live::Layer(); // never destroyed: no core call at exit

// The part that fails, by the reason given: a power unit problem is any of the ICE, turbo, MGU-H or MGU-K; an
// electrical one the control electronics or energy store; fuel pressure and a water leak the ICE.
PuPart limp_part(int why)
{
    int r = std::uniform_int_distribution<int>(0, 3)(rng());
    switch (why) {
    case 0: { const PuPart p[] = {kIce, kTc, kMguH, kMguK}; return p[r]; }
    case 3: return r < 2 ? kCe : kEs;
    default: return kIce;
    }
}

void limp_power(uint32_t car, float scale)
{
    if (std::fabs(scale - g_limp_scale) < 0.02f && g_limp_layer.ok())
        return;
    g_limp_layer = swofty::cars::live::Layer::scale(swofty::cars::live::Cars::car(swofty::cars::live::Car(car)),
                                                    "engine.power_scale", scale, 50);
    g_limp_scale = scale;
    LOG("[immersive-starts] car %u: power %.0f %%%s", car, scale * 100.0f, g_limp_layer.ok() ? "" : " (NOT applied)");
}

void limp_reset()
{
    g_limp_lights.store(false);
    g_limp_mode = limp_quiet;
    g_limp_ignored = false;
    g_box_alert_at = 0;
    g_box_call.store(0);
    g_pit_in_req.store(0);
    g_pit_entered.store(false);
    g_pit_entry_logs.store(0);
    g_limp_layer.release();
    g_limp = -1;
    g_limp_t0 = g_limp_fail_at = g_limp_failed_at = g_limp_retired_at = 0;
    g_limp_scale = 1.0f;
}

void limp_step()
{
    if (g_limp_pls.exchange(false) && g_limp >= 0) { // 1.0.8: checked and fixed, a pit lane start instead
        uint32_t car = uint32_t(g_limp);
        limp_reset();
        g_car[car].dns = false;
        swofty::log("[immersive-starts] your car: a pit lane start (Pit Lane Starts): the problem is fixed, no "
                    "retirement");
        nexus_card::toast("Problem Fixed", "The car will start from the pit lane.", 6.0f);
        return;
    }
    if (g_limp < 0)
        return;
    uint32_t car = uint32_t(g_limp);
    uint64_t now = GetTickCount64(), out = g_out_at.load();
    const char *why = kWhy[g_car[car].why % kWhyN];
    if (g_limp_mode == limp_quiet) {
        if (g_ok_box && g_form_t >= 0 && g_phase.load() == pre && !g_limp_lights.load()) { // 0.1.24: formation lap
            g_limp_mode = limp_box_call;
            g_box_call.store(car + 1);
            g_limp_t0 = now;
            if (ferrari_mode_car(car)) { // 1.0.1: Ferrari Mode: no box call
                swofty::log("[immersive-starts] your car: %s on the formation lap (Ferrari Mode: \"we are checking\", "
                            "no box call)", why);
                nexus_card::toast("Losing Power", "We Are Checking", 8.0f);
            } else {
                swofty::log("[immersive-starts] your car: %s on the formation lap: box to retire the car", why);
                nexus_card::toast(why, "Box this lap to retire the car.", 8.0f);
            }
        } else if (g_limp_lights.load()) { // no formation lap: it shows on the grid (0.1.23)
            g_limp_mode = limp_grid;
            g_limp_t0 = now;
            if (ferrari_mode_car(car)) { // no formation lap: Ferrari Mode's message here too
                swofty::log("[immersive-starts] your car: lined up on the grid: %s (Ferrari Mode: \"we are checking\")",
                            why);
                nexus_card::toast("Losing Power", "We Are Checking", 6.0f);
            } else {
                swofty::log("[immersive-starts] your car: lined up on the grid: %s, losing power", why);
                nexus_card::toast(why, "The power unit is losing power.", 6.0f);
            }
        } else {
            return;
        }
    }
    if (g_limp_mode == limp_box_call) {
        uint32_t pit = g_pit[car].load();
        if ((pit >= 2 && pit <= 5) || g_pit_entered.load()) { // in the pit lane: kept in the box, retired at lights out
            g_limp_mode = limp_boxed;
            g_box_hold[car].store(true); // the box call stays on: the pit lane's resets are skipped until lights out
            g_limp_layer.release();
            g_limp_scale = 1.0f;
            swofty::log("[immersive-starts] your car: boxed (pit status %u): kept in the pits, retired at lights out",
                        pit);
            return;
        }
        if (g_limp_lights.load() || out) { // went to the grid instead
            g_limp_mode = limp_grid;
            g_limp_ignored = true;
            g_box_call.store(0);
            swofty::log("[immersive-starts] your car: stayed out and went to the grid: the part will fail and be used up");
        }
    }
    if (g_limp_mode == limp_boxed) {
        // 0.1.28: in the box until lights out, an alert stays up so the empty pit lane doesn't look like a hang: the
        // longest toast (30 s) is posted again as it runs out
        if (!out && g_pit[car].load() == 4 && (!g_box_alert_at || now - g_box_alert_at >= 30500)) {
            if (!g_box_alert_at)
                swofty::log("[immersive-starts] your car: in its box, waiting for lights out");
            g_box_alert_at = now;
            nexus_card::toast("Retiring car after lights out", kWhy[g_car[car].why % kWhyN], 30.0f);
        }
        if (out && !g_limp_retired_at) {
            g_limp_retired_at = now;
            g_retire_req[car].store(true);
            g_garage_at[car].store(now + kBoxToGarageMs); // 0.1.31: in its garage after the fade, then the crews go
            swofty::log("[immersive-starts] your car: retired in the pits at lights out (pit status %u); in its garage "
                        "in %llu s", g_pit[car].load(), (unsigned long long)(kBoxToGarageMs / 1000));
        }
        return;
    }
    if (!g_limp_failed_at) {
        if (!out || now < g_limp_fail_at || !g_limp_fail_at) { // fading on the way to the grid, and after the start
            double f = std::min(1.0, (now - g_limp_t0) / (kLimpFadeS * 1000.0));
            limp_power(car, float(1.0 - (1.0 - kLimpTo) * f));
            return;
        }
        g_limp_failed_at = now; // it fails
        limp_power(car, 0.0f);
        PuPart pt = limp_part(g_car[car].why);
        uintptr_t e = part(g_handle[car].load(), kEngine);
        float w = -1;
        if (!g_limp_ignored) {
            swofty::log("[immersive-starts] your car: the %s fails %.0f s after lights out (no formation lap to box on: "
                        "no part wear)", pt.name, (now - out) / 1000.0);
        } else if (e && swofty::mem::read(e + pt.off, w) && std::isfinite(w) && w >= 0.0f && w <= 100.0f) {
            float full = w <= 1.5f ? 1.0f : 100.0f;
            bool ok = write<float>(e + pt.off, full);
            swofty::log("[immersive-starts] your car: the %s fails %.0f s after lights out (wear %.3f -> %.0f%s)",
                        pt.name, (now - out) / 1000.0, w, full, ok ? "" : ", write FAILED");
        } else {
            swofty::log("[immersive-starts] your car: the %s fails %.0f s after lights out (wear not readable: "
                        "drive cut only)", pt.name, (now - out) / 1000.0);
        }
        nexus_card::toast(std::string(why) + " - RETIRED", "The car has lost drive. Pull over.", 6.0f);
        return;
    }
    if (!g_limp_retired_at) { // retired once it has nearly stopped, or 8 s after the failure
        auto c = swofty::live::car(car);
        if ((c && c->speed < 3.0f && now - g_limp_failed_at > 2000) || now - g_limp_failed_at > 8000) {
            g_limp_retired_at = now;
            g_retire_req[car].store(true);
            swofty::log("[immersive-starts] your car: retired after the failure");
        }
    }
}

// 1.0.8: called on the game thread from the status wrap
void pit_lane_starter(uint32_t car, uint32_t status)
{
    g_pls[car].store(true);
    bool had = g_hold_ms[car].exchange(0) != 0;
    g_hold_kind[car].store(none);
    g_car[car].hold = none;
    if (!g_car[car].dns_done)
        g_car[car].dns = false;
    bool mine = g_limp == int(car);
    if (mine) { // your car: let the pit lane take it (box hold, box call and crew hold end now)
        g_box_hold[car].store(false);
        g_box_call.store(0);
        g_pit_in_req.store(0);
        g_limp_pls.store(true);
    }
    swofty::log("[immersive-starts] car %u: sent to pit status %u before the start by another add-on: a pit lane "
                "start, left out of Immersive Starts%s%s", car, status, had ? " (its start hold dropped)" : "",
                mine ? " (your problem ends)" : "");
}

void retire_dns(uint32_t car, const char *where)
{
    if (g_pls[car].load()) // 1.0.8: a pit lane starter
        return;
    CarState &s = g_car[car];
    if (!s.dns || s.dns_done)
        return;
    s.dns_done = true;
    if (parked(car)) { // the safety car (parked in its box), or a car already in the pit lane
        swofty::log("[immersive-starts] car %u: in its pit box (pit status %u): no DNS", car, g_pit[car].load());
        return;
    }
    if (s.player) { // 0.1.21: a power unit that fades on the way to the grid, then fails on lap 1
        s.told = true;
        s.why = kLimpWhy[std::uniform_int_distribution<int>(0, 3)(rng())];
        s.why = 0; // 0.1.24: always a power unit problem; the box call comes on the formation lap
        g_limp = int(car);
        g_limp_t0 = 0;
        swofty::log("[immersive-starts] car %u (your car): %s: box call on the formation lap (or it fails on lap 1)",
                    car, kWhy[s.why]);
        return;
    }
    g_ai_dns[car].store(true); // 0.1.20: your car is garaged again after its retirement too
    g_dns_out[car].store(true);
    // 0.1.8: to its garage now, retired when the formation lap ends (or at lights out). 0.1.20: your car too (0.1.19
    // retired it on the spot, so it sat in its grid box through the formation lap and the AI then drove it).
    g_hold_garage[car].store(true);
    g_garage_at[car].store(GetTickCount64());
    swofty::log("[immersive-starts] car %u (%s): fails %s: to its garage, retired when the formation lap ends", car,
                who(car), where);
    if (s.player) {
        s.told = true; // 0.1.12: your own message names the problem
        nexus_card::toast("DID NOT START", std::string(kWhy[s.why % kWhyN]) + " " + where + ". The team retires the car.",
                           6.0f);
    }
}

void on_lights(const swofty::race_control::events::StartLights &e)
{
    if (!race_session())
        return;
    if (!g_rolled)
        roll_all();
    if (g_limp >= 0)
        g_limp_lights.store(true); // 0.1.23: the first light on (or lights out): your failing car is on the grid
    if (e.out) {
        if (g_phase.exchange(started) == started)
            return;
        g_out_at.store(GetTickCount64());
        if (g_limp >= 0 && !g_limp_fail_at) // 0.1.21: your failing car goes 15-35 s into the race
            g_limp_fail_at = GetTickCount64() + uint64_t(uniform(15.0, 35.0) * 1000.0);
        for (uint32_t i = 0; i < kCars; ++i) { // the garaged DNS cars: retired now if not yet, or running again
            if (!g_hold_garage[i].load())
                continue;
            auto c = swofty::live::car(i);
            auto st = c ? swofty::race_control::status(*c) : std::nullopt;
            if (!g_retired_held[i].load() || (st && *st == swofty::race_control::Status::running))
                g_retire_req[i].store(true);
            tell_dns(i); // 0.1.12: formation lap off (or not seen to end): the message comes at lights out
        }
        for (uint32_t i = 0; i < kCars; ++i) { // 1.0.8: a car in the pit lane or its garage doesn't stall
            uint32_t pit = g_pit[i].load();
            if (!g_hold_ms[i].load() || (!g_pls[i].load() && !(pit >= 2 && pit <= 14)))
                continue;
            g_hold_ms[i].store(0);
            g_car[i].hold = none;
            swofty::log("[immersive-starts] car %u: in the pit lane at lights out (pit status %u): no %s", i, pit,
                        g_hold_kind[i].load() == stall ? "stall" : "slow getaway");
            g_hold_kind[i].store(none);
        }
        int me = -1;
        if (auto p = swofty::live::player(); p && p->vehicle < kCars)
            me = int(p->vehicle);
        for (uint32_t i = 0; i < kCars; ++i) {
            if (g_car[i].hold != none && g_car[i].player)
                nexus_card::toast(g_car[i].hold == stall ? "STALLED" : "ANTI-STALL",
                                   g_car[i].hold == stall ? "The engine stalled on the grid" : "Slow getaway", 4.0f);
        }
        swofty::log("[immersive-starts] lights out (AI hook %s, game tick %s)",
                    g_ai_hook_seen.load() ? "seen" : "NOT SEEN", g_game_tick_seen.load() ? "seen" : "NOT SEEN");
        return;
    }
    if (e.lights >= 1 && g_phase.load() == started) {
        if (g_red_seen.load() || e.lap > 0) {
            // 0.1.11: the restart after a red flag. Nothing is rolled again (0.1.10 rolled new stalls at every restart:
            // a red flag loop); the cars that didn't start stay out, nobody stalls or gets away slowly.
            for (uint32_t i = 0; i < kCars; ++i) {
                uint32_t in = 0; // a car still held when the red flag came: let go of its start lock
                uintptr_t h = g_handle[i].load();
                if (g_hold_ms[i].load() && !g_hold_cleared[i].exchange(true) && h && swofty::mem::read(h + kInput, in))
                    write<uint32_t>(h + kInput, in & ~kStartLock);
                g_hold_ms[i].store(0);
                g_car[i].hold = none; // 0.1.32: no STALLED / ANTI-STALL message at the restart's lights out
            }
            g_out_at.store(0);
            g_phase.store(pre);
            g_red_seen.store(false);
            swofty::log("[immersive-starts] restart after a red flag (lap %d): no new stalls or failures", e.lap);
            return;
        }
        reset();
        roll_all();
    }
    if (e.lights >= 1)
        for (uint32_t i = 0; i < kCars; ++i)
            retire_dns(i, "on the grid");
    if (e.lights == 1) // 0.1.4: a DNS car the grid line-up put back as running
        for (uint32_t i = 0; i < kCars; ++i) {
            if (!g_dns_out[i].load())
                continue;
            auto c = swofty::live::car(i);
            auto st = c ? swofty::race_control::status(*c) : std::nullopt;
            if (st && *st == swofty::race_control::Status::running)
                keep_out(i, "running at the first start light");
        }
}

// 0.1.8: where each DNS car is (log on), every 2 s until 15 s after lights out
void where_log(double dt)
{
    static double t = 0;
    if (!bool(start_log))
        return;
    uint64_t out = g_out_at.load();
    if (out && GetTickCount64() - out > 15000)
        return;
    t += dt;
    if (t < 2.0)
        return;
    t = 0;
    for (uint32_t i = 0; i < kCars; ++i) {
        if (!g_car[i].dns_done || !g_dns_out[i].load())
            continue;
        auto c = swofty::live::car(i);
        if (!c)
            continue;
        auto st = swofty::race_control::status(*c);
        swofty::log("[immersive-starts] car %u at (%.1f, %.1f, %.1f), speed %.1f, pit status %u, race status %d%s", i,
                    c->world_pos[0], c->world_pos[1], c->world_pos[2], c->speed, g_pit[i].load(),
                    st ? int(*st) : -1, g_phase.load() == pre ? "" : " (after lights out)");
    }
}

constexpr double kRollWaitS = 10.0;
void frame(double dt, void *)
{
    for (uint32_t i = 0; i < kCars; ++i)
        g_handle[i].store(0);
    for (auto &c : swofty::cars::live::cars())
        if (c.index() < kCars)
            g_handle[c.index()].store(reinterpret_cast<uintptr_t>(c.handle()));
    if (!race_session())
        return;
    if (!g_rolled) {
        bool any = false;
        for (uint32_t i = 0; i < kCars && !any; ++i)
            any = swofty::live::car(i).has_value();
        // 1.0.0: wait for your car to be known (a restarted race's cars are there before the player is: the
        // 2026-12-03 test rolled without it, so "Your car doesn't start" missed you), at most kRollWaitS
        static double s_wait = 0;
        s_wait = any ? s_wait + dt : 0;
        auto me = swofty::live::player();
        if (any && ((me && me->vehicle < kCars && swofty::live::car(me->vehicle)) || s_wait >= kRollWaitS)) {
            if (!me)
                swofty::log("[immersive-starts] your car isn't known after %.0f s: rolled without it", s_wait);
            s_wait = 0;
            roll_all();
        }
        return;
    }
    where_log(dt);
    limp_step(); // 0.1.21
    if (g_phase.load() == pre) {
        // 0.1.5: a DNS car fails on the grid before the formation lap (3-8 s after the race loads, or as soon as the
        // formation lap starts), so it never takes part in it. 0.1.1-0.1.4 failed it during the formation lap.
        g_grid_t += dt;
        auto s = swofty::live::session();
        bool formation = s && swofty::live::safety_car(*s) == swofty::live::SafetyCar::formation;
        if (formation && g_form_t < 0) {
            g_form_t = 0;
            {
                std::lock_guard<std::mutex> lk(g_seen_mu);
                g_seen.clear(); // 0.1.7: log the moves of the formation lap again
            }
            swofty::log("[immersive-starts] formation lap");
        }
        if (formation)
            g_form_t += dt;
        for (uint32_t i = 0; i < kCars; ++i)
            if (g_car[i].dns && (formation || g_grid_t >= g_car[i].dns_at))
                retire_dns(i, "on the grid");
        // 0.1.10: race control reports "formation" until the start, so the end of the formation lap is the field back
        // on the grid: at least kMinFormS into it, every car but the garaged ones standing still for kStillS. (0.1.9
        // waited for the formation state to end, which it never does while the start waits: the 0.1.9 test.)
        if (g_form_t >= kMinFormS && !g_force_parked.load()) {
            bool held = false, still = true;
            for (uint32_t i = 0; i < kCars; ++i) {
                if (!g_car[i].present)
                    continue;
                if (g_hold_garage[i].load() || g_box_hold[i].load()) { // 0.1.24: your car in the pits too
                    held = true;
                    continue;
                }
                auto c = swofty::live::car(i);
                if (!c || c->speed > 0.5f)
                    still = false;
            }
            g_still_t = still ? g_still_t + dt : 0;
            if (held && g_still_t >= kStillS) {
                int n = 0;
                for (uint32_t i = 0; i < kCars; ++i)
                    if (g_hold_garage[i].load()) {
                        g_retire_req[i].store(true);
                        g_retired_held[i].store(true);
                        tell_dns(i);
                        ++n;
                    }
                g_form_over = true;
                g_force_parked.store(true);
                swofty::log("[immersive-starts] formation lap over (%.0f s, every other car has stood still %.0f s): %d "
                            "garaged car(s) retired, the start goes ahead (parked check %s)",
                            g_form_t, kStillS, n, g_parked_seen.load() ? "seen" : "NOT SEEN");
            }
        }
        return;
    }
}

} // namespace

SWOFTY_ON_LOAD
{
    nexus_card::init(); // the alert card's paint and fonts (nexus_card.hpp)
    swofty::log("[immersive-starts] loaded 1.0.8: DNS %.1f %%, stall %.1f %%, slow getaway %.1f %%, your car %s; "
                "log %s", double(float(dns_chance)), double(float(stall_chance)), double(float(slow_chance)),
                bool(player_issues) ? "included" : "left out", bool(start_log) ? "on" : "off");
    find_status_request();
    find_crew_call(); // 0.1.27
    {
        // EA fallbacks: what each feature needs
        g_tick_by_antistall = have("Game_VehicleAntiStallSystem_Update");
        bool tick = g_tick_by_antistall || have("Game_Place_Vehicle") || have("Sess_PitStopUpdateJob_Update");
        bool retire = g_post && g_status_vtable && g_bus_holder;
        bool pits = have("Game_Pitlane_SetVehicleStatus");
        bool grid = have("Game_Place_Vehicle") && have("Game_Teleport_Vehicle");
        g_ok_hold = tick;
        g_ok_ai_dns = tick && retire && pits && grid && have("Sess_FormationLapLogic_CheckAllParked");
        g_ok_player_dns = tick && retire;
        g_ok_box = g_ok_player_dns && pits && grid && have("Game_PitLane_IllegalPitEntry") &&
                   have("Game_PitLane_ResetCarToTrack") && have("Ne_Post_BusMessage") &&
                   have("Sess_PitStopUpdateJob_Update") && g_crew_vt;
        std::string miss;
        for (const std::string &m : g_missing)
            miss += (miss.empty() ? "" : ", ") + m;
        swofty::log("[immersive-starts] features: stalls/slow getaways %s, AI did not start %s, your did not start %s "
                    "(box call %s); game tick from %s; hooks not on this build: %s",
                    g_ok_hold ? "on" : "OFF", g_ok_ai_dns ? "on" : "OFF", g_ok_player_dns ? "on" : "OFF",
                    g_ok_box ? "on" : "OFF", g_tick_by_antistall ? "anti-stall" : (tick ? "fallback" : "NONE"),
                    miss.empty() ? "none" : miss.c_str());
    }
    auto ipr = swofty::services::when<ip_link::State>([](const ip_link::State &s) {
        if (s.size >= sizeof(ip_link::State) && s.ferrari_mode) { // Immersive Pitstops 1.0.23+
            g_ip_fmode.store(s.ferrari_mode);
            swofty::log("[immersive-starts] immersive pitstops: Ferrari Mode linked");
        }
    });
    (void)ipr;
    reset();
    auto ss = swofty::events::subscribe(SWOFTY_EVENT_SESSION_START, [](const SwoftyEvent *, void *) { reset(); });
    swofty::events::on<swofty::race_control::events::RedFlag>().after(
        [](const swofty::race_control::events::RedFlag &e, const swofty::events::Context &) {
            if (g_phase.load() == started && e.state != swofty::race_control::RedFlag::none)
                g_red_seen.store(true);
        });
    auto cs = swofty::events::on<swofty::race_control::events::CarStatus>().after(
        [](const swofty::race_control::events::CarStatus &e, const swofty::events::Context &) {
            if (e.status == swofty::race_control::Status::running && g_phase.load() == pre)
                keep_out(e.car, "running again");
        });
    auto sl = swofty::events::on<swofty::race_control::events::StartLights>().after(
        [](const swofty::race_control::events::StartLights &e, const swofty::events::Context &) { on_lights(e); });
    auto ai = swofty::events::on<swofty::ai::events::ControllerUpdate>().after(
        [](const swofty::ai::events::ControllerUpdate &, const swofty::events::Context &) { g_ai_hook_seen.store(true); });
    auto aib = swofty::events::on<swofty::ai::events::ControllerUpdate>().before(
        [](swofty::ai::events::ControllerUpdate &e, const swofty::events::Context &) {
            if (e.vehicle < 0 || uint32_t(e.vehicle) >= kCars || !held(uint32_t(e.vehicle)))
                return;
            e.throttle = 0.0f;
            e.brake = 1.0f;
        });
    swofty::events::on_frame(frame);
    auto found = [](const char *n) { return swofty::api && swofty::api->resolve && swofty::api->resolve(n); };
    swofty::log("[immersive-starts] start lights %s, AI controller %s, session start %s, car status %s, race start system %s, pit status %s, placement %s/%s",
                sl == swofty::events::Result::ok ? "on" : "NOT AVAILABLE",
                ai == swofty::events::Result::ok && aib == swofty::events::Result::ok ? "on" : "NOT AVAILABLE",
                ss == swofty::events::Result::ok ? "on" : "not available",
                cs == swofty::events::Result::ok ? "on" : "NOT AVAILABLE",
                found("Game_VehicleAntiStallSystem_Update") ? "found" : "NOT FOUND",
                found("Game_Pitlane_SetVehicleStatus") ? "found" : "NOT FOUND",
                found("Game_Place_Vehicle") ? "found" : "NOT FOUND", found("Game_Teleport_Vehicle") ? "found" : "NOT FOUND");
}

// EA fallbacks: SWOFTY_ADDON()'s init, except that a hook whose binding doesn't resolve on this build is left out
// (and noted for have()) instead of the whole addon being dropped.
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
            g_missing.push_back(n->m.target);
            a->log("[immersive-starts] %s doesn't resolve on this build: left out, with the features that need it",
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
