// Checks native/src/wear.hpp (the same header the addon uses): prints the rate table, exit code = failed checks.
#include "../native/src/wear.hpp"
#include "../native/src/pit_plan.hpp"
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
int main()
{
    int bad = 0;
    auto check = [&](bool ok, const char *what) { if (!ok) { ++bad; std::printf("FAIL %s\n", what); } };
    for (const char *s : {"off", "low", "medium", "high"}) {
        std::printf("%-7s", s);
        double prev = 99;
        for (int b = 0; b <= 18; ++b) {
            double f = wear::factor(wear::share(b, 18, 18), wear::worst(s));
            check(f <= prev && f >= 1 && f <= wear::worst(s), "falls with every upgrade, 1..worst");
            prev = f;
            std::printf(" %.2f", f);
            for (float a : {0.f, 0.1f, 0.5f, 1.f, 3.f, 60.f}) {
                double sum = 0;
                wear::extra(a, f, [&](float x) { check(x > 0 && x <= 1, "step in 0..1"); sum += x; });
                double base = std::min(double(a), 1.0);
                check(std::fabs(sum - base * (f - 1)) < 0.006, "extra wear adds up");
            }
        }
        std::printf("\n");
        check(prev == 1, "a full tree wears at the game's rate");
    }
    check(wear::share(3, 3, 18) < 0.4, "small factory not fully upgraded");
    check(wear::share(0, 0, 0) == 1, "no tree: stock");
    check(wear::extra(NAN, 2, [](float) {}) == 0, "NaN amount");
    for (int laps : {0, 1, 3, 57, 78, 500})
        for (double f : {1.0, 1.2, 1.73, 2.5, 4.0}) {
            double sum = 0;
            int n = wear::extra_laps(laps, f, [&](float x) { check(x > 0 && x <= 1, "lap step in 0..1"); sum += x; });
            check(std::fabs(sum - std::min(laps, 100) * (f - 1)) < 0.01 && n <= 301, "extra laps add up");
        }
    { // a driven race, a simulated race (from lap 0), a simulation from lap 20, a flashback, first sight
        wear::LapWatch w;
        for (int l = 0; l <= 57; ++l) for (int k = 0; k < 9; ++k) w.see(l);
        check(w.take() == 0, "driven laps are not simulated");
        w.see(0); w.see(0); w.see(57); w.see(0);
        check(w.take() == 57 && w.take() == 0, "simulated race once, kept over the reset");
        for (int l = 1; l <= 20; ++l) w.see(l);
        w.see(57);
        check(w.take() == 37, "rest of a race simulated");
        w.see(19); w.see(20);
        check(w.take() == 0, "flashback");
        wear::LapWatch f; f.see(30);
        check(f.take() == 0, "first sight is no jump");
    }
    check(pit::same_name("H\xc3\xbclkenberg", "HULKENBERG") && pit::same_name("P\xc3\xa9rez", "P\xc3\x89REZ") &&
              pit::same_name("Sainz", "SAINZ") && !pit::same_name("Sainz", "ALBON") && !pit::same_name("", "ALBON") &&
              !pit::same_name("Norris", "PIASTRI") && !pit::same_name("Bottas", "P\xc3\x89REZ"), "teammates told apart by name");
    // whole seasons with real part wear per weekend (from a 2026 save): the teams' rates of that season, the game fitting
    // a new part from 0.9 wear and fining the ones over the allowance
    std::mt19937 rng(7);
    auto u = [&] { return std::uniform_real_distribution<double>(0, 1)(rng); };
    const double medium[11] = {1.5, 1.55, 1.5, 1.93, 2.02, 2.16, 2.08, 1.91, 1.56, 2.15, 1.94}; // 1.0.40's x2.5 scale, a third of it now
    const char *team[11] = {"mercedes", "ferrari", "redbull", "williams", "astonmartin", "alpine", "racingbulls", "haas",
                            "mclaren", "audi", "cadillac"};
    struct Part { double wear; int allowed; } parts[5] = {{0.128, 4}, {0.078, 3}, {0.069, 3}, {0.121, 4}, {0.053, 3}};
    for (bool swaps : {true, false}) // false: the game never fines a worn-out part, only the addon's own backstop is left
    for (int rounds : {24, 16, 10, 6}) {
        const int N = 2000;
        double per[11] = {}, total = 0, other = 0, late = 0;
        int most = 0, missed = 0, filed = 0;
        for (int s = 0; s < N; ++s) {
            pit::Plan p;
            for (uint32_t d = 0; d < 21; ++d) { // car 21 is the player's
                int t = int(d) / 2, below = 0;
                for (double m : medium) below += m < medium[t];
                pit::add(p, d, team[t], below / 10.0, s % 4 == 3 ? rounds / 3 : 1, rounds, u);
            }
            double worn[21][5] = {};
            int used[21][5], had[21] = {};
            for (auto &x : used) for (int &y : x) y = 1;
            for (int r = 1; r <= rounds; ++r) {
                int now = 0;
                for (auto &[d, c] : p) {
                    double f = 1 + 0.64 * (medium[d / 2] - 1) / 3;
                    bool fined = false;
                    for (int k = 0; k < 5; ++k)
                        if (worn[d][k] >= 0.9) worn[d][k] = 0, fined |= ++used[d][k] > parts[k].allowed;
                    fined = fined && swaps;
                    bool last = fined && pit::take(c, r);
                    other += fined && !last;
                    if (!last && pit::overdue(c, r)) last = pit::take(c, r), ++filed;
                    if (last) ++now, ++had[d], ++per[d / 2], ++total, late += r > rounds / 2;
                    bool out = pit::finish_parts(c, r);
                    for (int k = 0; k < 5; ++k)
                        worn[d][k] = std::min(0.999, worn[d][k] + parts[k].wear * f * (0.8 + 0.4 * u()) +
                                                         (out ? pit::kWear * parts[k].wear / 90 : 0));
                }
                most = std::max(most, now);
            }
            for (int d = 0; d < 21; ++d) missed += had[d] < 1;
        }
        std::printf("%2d rounds%s: %.1f starts from the back a season (%.0f %% in the second half, %.1f filed by the addon), %.1f normal drops, "
                    "most in one race %d, cars without one %d\n   per car:", rounds, swaps ? "" : " (the game never fines)", total / N, 100 * late / total, double(filed) / N, other / N, most, missed);
        for (int t = 0; t < 11; ++t) std::printf(" %s %.2f", team[t], per[t] / N / (t == 10 ? 1 : 2));
        std::printf("\n");
        check(missed == 0 || rounds < 12, "every car at least once");
        if (rounds == 24) check(per[9] > 1.4 * per[0], "the weaker teams more often");
    }
    std::printf("%d failed\n", bad);
    return bad;
}
