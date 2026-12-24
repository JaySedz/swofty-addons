// Simulates championships with the old curves (1.0.29-1.0.37) and with the breakthroughs in native/src/form.hpp.
// The race model is an assumption: score = car (R&D share + AI grip) + a fixed team/driver edge + race noise. The edges
// are set so that equal cars give about the points split of a real 9-round log.
#include "../native/src/form.hpp"
#include <cstdio>
#include <random>
#include <set>
std::mt19937_64 R{12345};
double u() { return std::uniform_real_distribution<double>(0, 1)(R); }
double soft(double r) { constexpr double k = .15; if (r > 1 - k) return 1 - k + k * (1 - std::exp(-(r - (1 - k)) / k)); if (r < k) return k - k * (1 - std::exp(-(k - r) / k)); return r; }
struct Old { double start, dev, turn; double at[3], sz[3];
  double v(double x) const { double b = 0; for (int i = 0; i < 3; ++i) { double q = (x - at[i]) / .12; b += sz[i] * std::exp(-q * q); } return soft(start + dev * form::smooth01((x - turn) / .7 + .5) + b); } };
const char *T[4] = {"mclaren", "redbull", "ferrari", "mercedes"};
const double EDGE[4] = {.040, .034, .024, .012};
const int PTS[4] = {25, 18, 15, 12};
int main() {
  const int careers = 4000, seasons = 5, rounds = 23;
  for (int model = 0; model < 2; ++model) {
    int titles[4] = {}, wins[4] = {}, samet = 0, seasonsN = 0; double leaders = 0, winners = 0, champwins = 0, lchg = 0, gap12 = 0, gap14 = 0; int leadTitle = 0; int open = 0;
    for (int c = 0; c < careers; ++c) {
      double prev[4] = {-1, -1, -1, -1}; int lastChamp = -1;
      for (int s = 0; s < seasons; ++s) {
        Old o[4]; std::vector<form::Entry> e;
        for (int i = 0; i < 4; ++i) { double st = .45 + .55 * std::pow(u(), .8); if (prev[i] >= 0) st = .6 * prev[i] + .4 * st;
          o[i] = {st, -.2 + .5 * std::pow(u(), .8), .2 + .6 * u(), {}, {}};
          for (int k = 0; k < 3; ++k) { o[i].at[k] = (k + .15 + .7 * u()) / 3; o[i].sz[k] = (.1 + .12 * u()) * (u() < .5 ? -1 : 1); }
          e.push_back({T[i], st}); }
        auto g = form::roll(e, form::Kind::top, rounds, u);
        int pts[4] = {}, w[4] = {}; std::set<int> ld, wn; int last = -1, ch = 0;
        for (int r = 0; r < rounds; ++r) { double x = r / double(rounds - 1); double car[4]; std::vector<std::pair<double, int>> q, cs;
          for (int i = 0; i < 4; ++i) { double lv = model ? form::level_at(g.at, g.level[T[i]], x) : o[i].v(x); double v = .64 + .36 * lv;
            double sh = model ? form::share_realistic(v) : .15 + .4 * v; car[i] = sh + .3 * v; cs.push_back({sh, i});
            q.push_back({car[i] + EDGE[i] + .05 * std::normal_distribution<double>()(R), i}); }
          std::sort(cs.rbegin(), cs.rend()); std::sort(q.rbegin(), q.rend()); gap12 += cs[0].first - cs[1].first; gap14 += cs[0].first - cs[3].first;
          ld.insert(cs[0].second); if (last >= 0 && cs[0].second != last) ++ch; last = cs[0].second;
          for (int k = 0; k < 4; ++k) pts[q[k].second] += PTS[k]; ++w[q[0].second]; ++wins[q[0].second]; wn.insert(q[0].second); }
        int ch2 = int(std::max_element(pts, pts + 4) - pts); ++titles[ch2]; champwins += w[ch2]; if (lastChamp == ch2) ++samet; if (s) ++open; lastChamp = ch2; ++seasonsN;
        leaders += double(ld.size()); winners += double(wn.size()); lchg += ch;
        for (int i = 0; i < 4; ++i) prev[i] = model ? g.level[T[i]].back() : o[i].v(1); } }
    double n = seasonsN; printf("%s\n", model ? "NEW breakthroughs" : "OLD curves");
    for (int i = 0; i < 4; ++i) printf("  %-9s titles %4.1f %%  wins/season %.1f\n", T[i], 100 * titles[i] / n, wins[i] / n);
    printf("  fastest car changes/season %.1f, different fastest cars %.1f, different winners %.1f, champion's wins %.1f, champion repeats %.0f %%\n", lchg / n, leaders / n, winners / n, champwins / n, 100. * samet / open);
    printf("  aero upgrades (of 25): 1st to 2nd %.1f, 1st to 4th %.1f\n", 25 * gap12 / n / rounds, 25 * gap14 / n / rounds); }
  // checks: levels within 0..1, leader of consecutive phases never the same, ordered breakthroughs, short calendars, group sizes
  int bad = 0;
  for (int it = 0; it < 200000; ++it) { int n = 1 + int(u() * 12), rounds = 1 + int(u() * 26); std::vector<form::Entry> e; for (int i = 0; i < n; ++i) e.push_back({std::to_string(i), u()});
    auto k = form::Kind(it % 3); auto g = form::roll(e, k, rounds, u); std::string was;
    for (size_t i = 0; i < g.at.size(); ++i) if (g.at[i] <= (i ? g.at[i - 1] : 0) || g.at[i] >= 1) ++bad;
    if (g.level.size() != size_t(n)) ++bad;
    for (size_t p = 0; p <= g.at.size(); ++p) { double best = -1; std::string who; for (auto &[t, l] : g.level) { if (l.size() != g.at.size() + 1 || !(l[p] >= 0 && l[p] <= 1)) { ++bad; continue; } if (l[p] > best) best = l[p], who = t; } if (p && who == was) ++bad; was = who; } }
  printf("checks: %d bad of 200000 rolls\n", bad);
  { int none[5] = {}, most[9] = {}, N = 100000; double teamnone[4] = {};
    for (int it = 0; it < N; ++it) { std::vector<form::Entry> e; for (int i = 0; i < 4; ++i) e.push_back({T[i], .45 + .55 * u()});
      auto g = form::roll(e, form::Kind::top, rounds, u); int led[4] = {}; for (size_t p = 0; p <= g.at.size(); ++p) { int b = 0; for (int i = 1; i < 4; ++i) if (g.level[T[i]][p] > g.level[T[b]][p]) b = i; ++led[b]; }
      int z = 0, m = 0; for (int i = 0; i < 4; ++i) { z += !led[i]; teamnone[i] += !led[i]; m = std::max(m, led[i]); } ++none[z]; ++most[m]; }
    printf("top four, spells in front per season: every team leads %.0f %%, one never does %.0f %%, two never do %.0f %%; busiest team 1x %.0f %% 2x %.0f %% 3x %.0f %% 4x %.0f %%; a given team has no spell %.0f %%\n", 100. * none[0] / N, 100. * none[1] / N, 100. * none[2] / N, 100. * most[1] / N, 100. * most[2] / N, 100. * most[3] / N, 100. * most[4] / N, 100. * teamnone[0] / N); }
  for (int k = 0; k < 2; ++k) { std::vector<form::Entry> e; for (int i = 0; i < 4; ++i) e.push_back({T[i], .5 + .4 * u()}); auto g = form::roll(e, form::Kind::top, rounds, u);
    printf("sample season, aero upgrades by round\n"); for (auto t : T) { printf("  %-9s", t); for (int r = 0; r < rounds; ++r) printf("%3.0f", 25 * form::share_realistic(.64 + .36 * form::level_at(g.at, g.level[t], r / 22.))); puts(""); } }
  return bad != 0; }
