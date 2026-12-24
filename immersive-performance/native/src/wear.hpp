#pragma once

#include <algorithm>
#include <string_view>

// 1.0.39: how fast a team's power unit and gearbox wear, from the share of its own durability upgrades it has built.
// Pure logic, shared with tools/wear_check.cpp. 1 = the game's own rate (which its durability upgrades already lower).
namespace wear {

constexpr double kFull = 0.65; // from this share on, parts wear at the game's own rate

// The rate with no durability upgrades at all; 1 = setting Off.
inline double worst(std::string_view setting)
{
    return setting == "off" ? 1.0 : setting == "low" ? 1.25 : setting == "high" ? 2.0 : 1.5; // 1.0.41: softer
}

// The share that counts: of the part of the tree the team's facilities unlock, but never of less than half the tree,
// so a team with a small factory can't be "fully upgraded" with two or three parts.
inline double share(int built, int unlocked, int total)
{
    double of = std::max(double(unlocked), total * 0.5);
    return of > 0 ? std::clamp(built / of, 0.0, 1.0) : 1.0;
}

inline double factor(double share, double worst)
{
    return 1 + (worst - 1) * (1 - std::clamp(share / kFull, 0.0, 1.0));
}

// The game caps the wear of one call at one step, so a rate above 1 is the game's own call plus extra calls. Calls
// step(amount) for each extra one, each at most 1.
template <class F> int extra(float amount, double factor, F &&step)
{
    if (!(amount > 0) || !(factor > 1.005))
        return 0;
    double left = std::min(double(amount), 1.0) * (std::min(factor, 5.0) - 1);
    int n = 0;
    for (; left > 1e-4 && n < 5; ++n, left -= 1)
        step(float(std::min(left, 1.0)));
    return n;
}

// 1.0.40: laps the game simulated for one car, from its lap count sampled every frame. A driven car gains one lap
// between two samples at most; two or more at once were simulated. 1.0.41: the count is 0 on the first lap.
struct LapWatch {
    int last = -1; // the last count seen, -1 = none yet
    int owed = 0;  // simulated laps not yet worn

    void see(int lap)
    {
        if (lap < 0 || lap > 200)
            return;
        if (last >= 0 && lap - last >= 2)
            owed = std::min(owed + lap - last, 100);
        last = lap;
    }
    int take()
    {
        int n = owed;
        owed = 0;
        return n;
    }
};

// The extra wear of n simulated laps in calls of at most one lap each. The game's own rate is per lap.
template <class F> int extra_laps(int n, double factor, F &&step)
{
    if (n <= 0 || !(factor > 1.005))
        return 0;
    double left = std::min(n, 100) * (std::min(factor, 5.0) - 1);
    int calls = 0;
    for (; left > 1e-4 && calls < 400; ++calls, left -= 1)
        step(float(std::min(left, 1.0)));
    return calls;
}

}
