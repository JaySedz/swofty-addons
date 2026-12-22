// Podium Team Member: a different team member collects the constructors' trophy at each podium.
//
// The game spawns the winning team's lead engineer once for each shot of the ceremony. Each time it looks up the scene
// engineer_<team> by name. tools/build.py adds a scene for each spare face to the same files; while the podium is on,
// this plugin answers the lookup with one of those. The pick is kept for the whole ceremony. The kit isn't part of the
// scene: the game puts the winning team's on whatever it spawns.
//
// Only the launcher's named bindings are used: no addresses, offsets or patches of our own.
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <mutex>
#include <random>
#include <vector>

#include <swofty/events.hpp>
#include <swofty/mixin.hpp>

#include "faces.hpp"

namespace {

using clock = std::chrono::steady_clock;
constexpr auto kSameCeremony = std::chrono::minutes(5); // between two shots of one ceremony, at most
constexpr size_t kRecent = 10;                          // faces that can't come back yet

thread_local bool t_engineer = false; // inside the lead engineer's spawn
thread_local bool t_grid = false;     // on the starting grid: the stock engineer

std::mutex g_lock;
const char *g_face = nullptr;
clock::time_point g_last{};
bool g_new_session = false;
std::deque<const char *> g_recent;

const char *face()
{
    std::scoped_lock l(g_lock);
    auto now = clock::now();
    // a new session on its own could still be this ceremony, so it only counts after a minute without a shot
    bool fresh = !g_face || now - g_last > kSameCeremony || (g_new_session && now - g_last > std::chrono::minutes(1));
    g_last = now;
    if (!fresh)
        return g_face;
    g_new_session = false;
    std::vector<const char *> left;
    for (const char *f : kFaces)
        if (std::find(g_recent.begin(), g_recent.end(), f) == g_recent.end())
            left.push_back(f);
    static std::mt19937 rng{std::random_device{}()};
    g_face = left[std::uniform_int_distribution<size_t>(0, left.size() - 1)(rng)];
    g_recent.push_back(g_face);
    if (g_recent.size() > kRecent)
        g_recent.pop_front();
    swofty::log("[immersive-podiums] new podium: %s", g_face);
    return g_face;
}
static_assert(std::size(kFaces) > kRecent);

using spawn_t = void *(void *script, void *team, uint8_t flag);
spawn_t *orig_spawn = nullptr;
void *spawn(void *script, void *team, uint8_t flag)
{
    bool was = t_engineer;
    t_engineer = true;
    void *r = orig_spawn(script, team, flag);
    t_engineer = was;
    return r;
}
const swofty::detail::mixin reg_spawn{"Game_CutSceneScript_SpawnLeadEngineer", SWOFTY_MIXIN_WRAP, 0, (void *)&spawn,
                                      (void **)&orig_spawn};

// A virtual with only its object; the other registers are passed on as they came.
using init_t = uintptr_t(void *self, uintptr_t a, uintptr_t b, uintptr_t c);
init_t *orig_grid = nullptr;
uintptr_t grid(void *self, uintptr_t a, uintptr_t b, uintptr_t c)
{
    t_grid = true;
    uintptr_t r = orig_grid(self, a, b, c);
    t_grid = false;
    return r;
}
const swofty::detail::mixin reg_grid{"Game_GridLeadEngineer_Initialise", SWOFTY_MIXIN_WRAP, 0, (void *)&grid,
                                     (void **)&orig_grid};

using find_t = void *(void *scene_mgr, const char *name, bool log_on_miss);
find_t *orig_find = nullptr;
void *find(void *mgr, const char *name, bool log_on_miss)
{
    if (!t_engineer || !name || std::strncmp(name, "engineer_", 9) != 0)
        return orig_find(mgr, name, log_on_miss);
    // the podium's own scene file is loaded only for the ceremony; the garage and the grid keep the stock engineer
    if (t_grid || !orig_find(mgr, "champagne_bottles", false)) {
        swofty::log("[immersive-podiums] %s: not the podium, stock face", name);
        return orig_find(mgr, name, log_on_miss);
    }
    const char *f = face();
    void *scene = orig_find(mgr, f, false);
    swofty::log("[immersive-podiums] shot: %s -> %s%s", name, f, scene ? "" : " NOT FOUND, stock face");
    return scene ? scene : orig_find(mgr, name, log_on_miss);
}
const swofty::detail::mixin reg_find{"Game_Scene_FindByName", SWOFTY_MIXIN_WRAP, 0, (void *)&find, (void **)&orig_find};

} // namespace

SWOFTY_ON_LOAD
{
    auto r = swofty::events::subscribe(SWOFTY_EVENT_SESSION_START, [](const SwoftyEvent *, void *) {
        std::scoped_lock l(g_lock);
        g_new_session = true;
    });
    swofty::log("[immersive-podiums] constructors' trophy plugin loaded: %zu faces, session start %s", std::size(kFaces),
                r == swofty::events::Result::ok ? "on" : "not available");
}

SWOFTY_ADDON()
