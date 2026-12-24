// Sedz Addon License 1.0, all rights reserved (see LICENSE).
// Immersive Performance 1.0.38: breakthroughs. A season is split into phases; at the start of each a team that isn't in
// front makes a breakthrough and goes to the front of its group, and the old leader drops back. Plain logic with no game
// calls, so the simulation (tools/form_sim.cpp) runs the same code as the addon.
#pragma once

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace form {

struct Entry {
    std::string team;
    double start = 0.5; // the season's starting pace, 0 .. 1 (last season's form carried over + this season's roll)
};

struct Group {
    std::vector<double> at;                          // where each breakthrough lands, 0 .. 1 of the season, in order
    std::map<std::string, std::vector<double>> level; // team -> its level in each phase (at.size() + 1 of them), 0 .. 1
};

enum class Kind { top, midfield, wild };

inline double smooth01(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// A team's level at x (0 the first round, 1 the last); a breakthrough takes effect over about a round.
inline double level_at(const std::vector<double> &at, const std::vector<double> &lv, double x)
{
    if (lv.empty())
        return 0.5;
    double v = lv[0];
    for (size_t k = 0; k < at.size() && k + 1 < lv.size(); ++k)
        v += (lv[k + 1] - lv[k]) * smooth01((x - at[k]) / 0.04 + 0.5);
    return v;
}

// u: a function returning an even random number 0 .. 1.
template <class U>
Group roll(std::vector<Entry> teams, Kind kind, int rounds, U &&u)
{
    Group g;
    if (teams.empty())
        return g;
    if (rounds < 2)
        rounds = 24;
    const size_t n = teams.size();
    // a breakthrough about every four to five rounds: 4 to 6 in a full season, fewer on a short calendar
    int count = int(std::lround(rounds / 4.6 + (u() - 0.5) * 2.0));
    count = n < 2 ? 0 : std::clamp(count, 1, std::max(1, rounds - 1));
    std::vector<double> part(size_t(count) + 1);
    double sum = 0;
    for (double &p : part)
        sum += p = 0.6 + 0.8 * u();
    double x = 0;
    for (int k = 0; k < count; ++k)
        g.at.push_back(x += part[size_t(k)] / sum);

    // the order at round 1: the starting paces, shaken up a little
    std::vector<std::pair<double, size_t>> first;
    for (size_t i = 0; i < n; ++i)
        first.emplace_back(teams[i].start + (u() - 0.5) * 0.5, i);
    std::sort(first.rbegin(), first.rend());
    std::vector<size_t> order;
    for (auto &f : first)
        order.push_back(f.second);

    // 1.0.40: how well each team's year goes. One team can find several breakthroughs and another none at all: a bad year.
    std::vector<double> luck(n);
    for (double &l : luck)
        l = 0.04 + std::pow(u(), 1.6);
    for (int k = 0; k <= count; ++k) {
        if (k > 0) {
            // who breaks through: anyone but the leader, stronger teams a little more often, weighted by how their year goes
            std::vector<double> w(n, 0.0);
            double total = 0;
            for (size_t r = 1; r < n; ++r) {
                size_t i = order[r];
                double base = std::clamp(teams[i].start, 0.0, 1.0);
                w[r] = (kind == Kind::top ? 0.7 + 0.6 * base : 0.25 + base) * luck[i];
                total += w[r];
            }
            double pick = u() * total;
            size_t r = 1;
            while (r + 1 < n && (pick -= w[r]) > 0)
                ++r;
            size_t riser = order[r], old = order[0];
            order.erase(order.begin() + std::ptrdiff_t(r));
            order.erase(order.begin());
            // the old leader drops to second .. fourth (a bigger group: up to five places)
            size_t most = std::min<size_t>(n - 1, kind == Kind::top ? 3 : 5);
            size_t drop = std::min(most, size_t(1) + size_t(u() * double(most)));
            order.insert(order.begin() + std::ptrdiff_t(drop - 1), old);
            order.insert(order.begin(), riser);
            // and sometimes two teams behind swap as well
            if (n > 3 && u() < 0.4) {
                size_t s = 1 + size_t(u() * double(n - 2));
                std::swap(order[s], order[s + 1]);
            }
        }
        // the gaps between them: sometimes a runaway leader, sometimes a close fight
        std::vector<double> gap(n, 0.0);
        double span = 0;
        for (size_t r = 1; r < n; ++r) {
            gap[r] = kind == Kind::top ? (r == 1 ? 0.14 + 0.28 * u() : 0.08 + 0.18 * u()) : 0.5 + u();
            span += gap[r];
        }
        double v = 0.92 + 0.06 * u();
        double scale = span <= 0 ? 0 : kind == Kind::top ? std::min(1.0, 0.88 / span) : 0.86 / span;
        for (size_t r = 0; r < n; ++r) {
            v -= gap[r] * scale;
            g.level[teams[order[r]].team].push_back(v);
        }
    }
    return g;
}

// Realistic: the share of a department's R&D tree for a value 0 .. 1. The midfield (0 .. 0.60) as before; from 0.64 on,
// the top four's band, steeper, so the gaps between them are worth several upgrades instead of one.
inline double share_realistic(double v)
{
    v = std::clamp(v, 0.0, 1.0);
    return v <= 0.64 ? 0.15 + 0.40 * v : 0.406 + (v - 0.64) / 0.36 * 0.26;
}

} // namespace form
