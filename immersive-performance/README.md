# Immersive Performance

By Sedz. A Swofty addon for F1 25 (Steam, Swofty Launcher 1.10.41 or later). Test build 0.2.0.

In the stock game the backmarkers stay backmarkers for your whole career and the top teams stay on top. With Immersive Performance every career season is different, and the order changes during a season too.

## Season development

At the start of each season every team rolls a **development curve**:

| Part | What it is | Range |
|---|---|---|
| Starting pace | how competitive the car is at round 1 | slowest to fastest |
| Development | how much the team gains (or loses) over the season | a big step back to a big step forward |
| Turning point | when in the season most of that development lands | from a quarter to three quarters of the way through |
| Department strengths | small differences between engine, aero and chassis | "great engine, weak aero" |

So a team can start the year with the fastest car and be caught by a team that develops faster, or a slow starter can come good late in the season.

The curves are saved with your career, so loading a save keeps the season you rolled. A new season rolls new curves.

### Resources

Money still matters. Every team can roll any curve, but the faster starts are rarer for teams without the resources, the way Immersive Pitstops makes the longer stuck wheel nuts rarer:

| Resources | Teams | Chance of a top-fifth starting pace |
|---|---|---|
| Factory | Mercedes, Ferrari, Red Bull, McLaren | 33 % |
| Works | Aston Martin, Alpine, Audi, Cadillac | 22 % |
| Independent | Williams, Haas, Racing Bulls, Konnersport, your My Team team | 11 % |

Factory teams also develop a little better on average. In a simulation of 20,000 seasons (Realistic), the best car of the season was a factory team's 56 % of the time, a works team's 33 % and an independent's 11 %. The fastest team changed during the season in 62 % of seasons. Wild makes upsets more common (46 / 37 / 17 %).

### What changes: the team's real R&D

The curves move each team's own R&D upgrades, so the game's R&D screens, the team performance in the menus and the cars on track all show the same order:

- **At a season's first visit to Team HQ** every team's R&D is set to its starting pace: each department (aero, chassis, powertrain, durability) gets a share of its upgrade tree, up to 40 % for a team at the top of its curve. Upgrades a team has beyond that are taken back.
- **At every later visit** each team is moved towards where its curve is at the current round: a developing team gets new upgrades, and a team that has peaked stops gaining while the others catch up. The game's own AI R&D still runs; a team more than two upgrades past its curve has the newest ones taken back.
- **Your own team.** My Team: your R&D is yours (unless you switch on "your car follows a curve too"). Driver Career: your team is set to its roll at the season's start, then develops with the R&D points you spend.
- **Engine upgrades shared with an engine supplier's other teams** are left alone, so one team's roll doesn't change its customers.
- **AI grip** follows the curve too, so the AI corners like the car it now has.

## Settings

| Setting | Default | |
|---|---|---|
| Season development | Realistic | Realistic, Wild or Off |
| Mercedes worst car (testing) | On | Mercedes gets no upgrades and every other team is lifted: start a new career and Mercedes should be last in the R&D screens and the first race |
| My Team: your car follows a curve too | Off | Off: your own My Team car is left to your R&D |
| New roll every session (testing) | Off | rolls new curves at every session load |
| Detailed logging | On | the season's pace order and each car's changes |

## Checking it works

Every line in `swofty/loader.log` starts with `[immersive-performance]`:

1. `loaded 0.2.0` and `Team HQ event on; career R&D library found`.
2. `career ... loaded`, then at Team HQ `N team rows read from the game database`.
3. One line per team: `R&D williams: engine 0->12/31 aero 0->9/24 ... | +40 -0, 0 refused`. The numbers are upgrades before -> target / in the tree.
4. `R&D set for the season's start: N upgrade(s) moved across 11 teams` and the season table with each team's pace now.
5. `last refusal:` says why the game refused an upgrade.

## Limits

- **The AI can't go faster than its baked data.** The AI drives from EA's per-team tables, so a backmarker with a much faster car gains only part of it. Slower cars are slower in full.
- **Simulated sessions** use the game's own lap times, not the car changes.
- **Driver Career and My Team only.** Grand Prix and Time Trial are untouched.
- **The R&D library is experimental in the launcher.** This test checks that it moves the AI teams' upgrades.
- The round comes from the launcher's career position. If it isn't available in a mode, the log says round 0 and the curve stays at its round 1 value.

## Licence

MIT.
