#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

// 1.0.41: when in the season each AI car goes over its parts allowance and starts from the back / the pit lane. Pure
// logic, shared with tools/wear_check.cpp. Every car once, late in the season; the weaker the team, the likelier a
// second or third time and the earlier the first.
namespace pit {

constexpr int kPlaces = 22;   // the game's own drop for a power unit changed under parc ferme: the back of the grid
constexpr int kWear = 900;    // laps of wear that finish off a set of parts

struct Car {
    std::string team;
    std::vector<int> at;      // the rounds it is due in
    int done = 0, last = 0;   // how many it has had, and the round of the last one
    bool open() const { return done < int(at.size()); }
    int due() const { return open() ? at[size_t(done)] : 0; }
};
using Plan = std::map<uint32_t, Car>; // by driver stat id

// weak: 0 the best developed team .. 1 the least. u() is uniform 0..1.
template <class U> int starts(double weak, U &&u)
{
    int n = 1;
    if (u() < 0.75 * weak)
        ++n;
    if (weak > 0.7 && u() < 0.25)
        ++n;
    return n;
}

// Adds a car to the plan. A season of under 12 rounds is too short for every car to use up its parts: only some do. now: the running round (0 before the season). Nothing is planned for a round already run, and
// the last rounds stay free while there is room, so a late one still has a race to happen in.
template <class U> void add(Plan &p, uint32_t driver, const std::string &team, double weak, int now, int rounds, U &&u)
{
    Car c;
    c.team = team;
    int hi = std::max(1, rounds - 2);
    int lo = std::clamp(int(rounds * (0.62 - 0.14 * weak) + 0.5), 1, hi);
    lo = std::max({lo, now + 1, 2});
    if (lo > hi)
        hi = rounds - 1;
    if (lo > hi) {
        p[driver] = c; // the season is as good as over
        return;
    }
    int n = std::min(starts(weak, u), 1 + (hi - lo) / 3);
    if (rounds < 12)
        n = u() < rounds / 12.0 * (0.5 + 0.5 * weak) ? 1 : 0;
    for (int k = 0; k < n; ++k) {
        int a = lo + (hi - lo + 1) * k / n, b = std::max(a, lo + (hi - lo + 1) * (k + 1) / n - 1);
        if (k)
            a = std::min(std::max(a, c.at.back() + 3), hi), b = std::max(a, b);
        int best = a;
        double least = 1e9;
        for (int r = a; r <= b; ++r) { // the emptiest round, not one its teammate has
            double load = u() * 1.5;
            for (const auto &[d, o] : p)
                for (int x : o.at)
                    if (x == r)
                        load += o.team == team ? 6 : 1;
            if (load < least)
                least = load, best = r;
        }
        c.at.push_back(best);
    }
    p[driver] = c;
}

// After the race of this round: the car's parts are finished off, so the game fits new ones the next weekend.
// Once a few races early, to use up the allowance, and once right before.
inline bool finish_parts(const Car &c, int round)
{
    return c.open() && (round == c.due() - 1 || (!c.done && round == c.due() - 3));
}

// The game fined this car for new power unit parts: does it start last?
inline bool take(Car &c, int round)
{
    if (!c.open() || round < c.due() - 2 || c.last == round)
        return false;
    ++c.done;
    c.last = round;
    return true;
}

// Qualifying has begun and the game still has not fined it.
inline bool overdue(const Car &c, int round) { return c.open() && round >= c.due() && c.last != round; }

// A surname as the database has it and as the game shows it ("Hülkenberg", "HULKENBERG"): one's plain letters, in order,
// are all in the other.
inline bool same_name(const std::string &a, const std::string &b)
{
    auto plain = [](const std::string &s) {
        std::string o;
        for (char c : s)
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
                o += char(c & ~0x20);
        return o;
    };
    std::string x = plain(a), y = plain(b);
    if (x.size() > y.size())
        std::swap(x, y);
    if (x.size() < 2)
        return false;
    size_t k = 0;
    for (char c : y)
        if (k < x.size() && x[k] == c)
            ++k;
    return k == x.size();
}

}
