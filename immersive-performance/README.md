# Immersive Performance

By Sedz. A Swofty addon for F1 25 (Steam and EA app, Swofty Launcher 1.10.41 or later). Version 1.0.41. Tested on the Steam copy; not tested on the EA app copy yet.

In the stock game the backmarkers stay backmarkers for your whole career and the top teams stay on top. With Immersive Performance every career season is different, and the order changes during a season too.

## Season development

At the start of each season every team rolls its form for the year:

| Part | What it is | Range |
|---|---|---|
| Starting pace | how competitive the car is at round 1 | slowest to fastest |
| Breakthroughs | several times a season one team finds a big step and goes to the front of its group, and the old leader drops back | about every four to five races: 4 to 6 in a full season, fewer on a short calendar |
| Department strengths | small differences between engine, aero and chassis | "great engine, weak aero" |

**Breakthroughs** change the order during the season. For example, McLaren can start the year far ahead, Red Bull can find something after a few races and win several in a row, and then a Ferrari breakthrough drops Red Bull to third. Each breakthrough goes to a team that isn't leading, a little more often to a strong team. How well a team's year goes is rolled as well: one team can break through two or three times in a season, and another can have a bad year with no breakthrough at all. The size of the lead is rolled too, so some spells are runaways and others are close fights. In Realistic the top four and the midfield each have their own breakthroughs; in Wild any team can come through to the front.

A team that makes a breakthrough gets R&D upgrades at the next Team HQ visit, and a team that drops back loses some. If your own team is due to lead a spell while its R&D is yours (Automatic R&D off), nothing is added to it, and the next best team is the one to beat.

The curves are saved with your career, so loading a save keeps the season you rolled. A new season rolls new curves, but a car's form carries over: the new starting pace is 60 % last season's final pace and 40 % the new roll (Wild: half and half). A top car fades over a season or two instead of overnight, and a team that ended the year strong starts the next one near the front.

### Resources

Money still matters. Every team can roll any curve, but the faster starts are rarer for teams without the resources, the way Immersive Pitstops makes the longer stuck wheel nuts rarer:

| Resources | Teams | Chance of a top-fifth starting pace |
|---|---|---|
| Factory | Mercedes, Ferrari, Red Bull, McLaren | 33 % |
| Works | Aston Martin, Alpine, Audi, Cadillac | 22 % |
| Independent | Williams, Haas, Racing Bulls, Konnersport | 11 % |

**Your My Team team** has the resources of its facilities: the average Team HQ Phase of Engineering, Personnel and Corporate. Phase 1 rolls as an independent team, Phase 2 as a works team and Phase 3 as a factory team, so a team that grows all three facilities gets the better rolls (an average of 1.5 or more counts as Phase 2, 2.5 or more as Phase 3). It's read at every Team HQ visit and used when the next season's curve rolls.

**Realistic** keeps the stock cars' own differences (Mercedes, Ferrari, Red Bull and McLaren have the strongest cars), leans harder on resources and moves each team's R&D within a narrower band (15 to 67 % of each department), so the order changes more than in the base game. **Realistic also keeps the top four together:** Mercedes, Red Bull, Ferrari and McLaren (and your My Team team once its facilities reach factory level) always have more R&D than every other team, so they stay the top four and swap places among themselves, while the rest fight over the midfield. The gaps between them are big enough to matter: in a simulation the leading car had about 2 more aero upgrades than the second and about 4 more than the fourth. **Wild** evens out the stock cars and uses a wider band (5 to 70 %), so any team can have the fastest car whatever its money.

### What changes: the team's real R&D

The curves move each team's own R&D upgrades, so the game's R&D screens, the team performance in the menus and the cars on track all show the same order:

- **At a season's first visit to Team HQ** every team's R&D is set to its starting pace: each department (aero, chassis, powertrain, durability) gets a share of its upgrade tree, in Realistic from 15 % for the slowest team to 67 % for the fastest, in Wild from 5 to 70 %. Upgrades a team has beyond that are taken back.
- **At every later visit** each team is moved towards where its curve is at the current round: a team that makes a breakthrough gets new upgrades, and one that drops back loses its newest ones. The game's own AI R&D still runs; a team more than one upgrade past its level has the newest ones taken back.
- **Your own team is left to you by default**, in Driver Career and My Team: the addon doesn't take your team's upgrades away or steer its R&D, with these exceptions: **once a season** (at the season's first Team HQ visit, or the first visit after you install or update the addon) your team is given its curve's share of each tree like the AI teams, so a top team like Ferrari starts level with the other top teams instead of as a backmarker (upgrades are only added, never taken back, and Resource Points aren't spent); a regulation change resets your parts the same as everyone else's, a faulty part is taken back after its race weekend (see Faulty upgrades), and with **Automatic R&D** on your team follows its own curve (below). Your AI team-mate keeps the stock grip.
- **Automatic R&D** (off by default) puts your team on a development curve too: it rolls one like the AI teams (your My Team team as an independent), and your upgrades are added and taken away for you at each Team HQ visit, with no Resource Points spent. In My Team both of your cars get the same share. Your AI team-mate's grip then follows the curve too. Turning it on mid-season moves your team straight to its curve, which can take upgrades away.
- **Engine upgrades shared with an engine supplier's other teams** are left alone, so one team's roll doesn't change its customers.
- **Wild: the stock cars are evened out.** The game's cars aren't equal before any upgrades (Mercedes' is the strongest). In Wild, after each race weekend the addon compares every team's fastest AI lap in each session with the R&D level it gave that team, and learns a correction: a team faster than its level says gets fewer upgrades, a slower one more. The corrections are kept in `calibration.json` in the addon's storage folder for every career. Realistic leaves the stock cars as they are.
- **AI grip** follows the curve too, so the AI corners like the car it now has.

## Regulation changes

In the stock game a regulation change is confirmed a few races before the end of the season, and you can then adapt (convert) your parts so you don't lose them. With plenty of R&D points saved up you can adapt everything and dominate the next season.

With **Sometimes** or **Every season**, Immersive Performance runs the regulation changes itself, so they work on any calendar length, and nobody can adapt. With **Off (base game)** the game's own regulation changes come back, with part adapting, and the addon leaves them alone:

- The game's own regulation changes are switched off (no rumour, no confirmation, no adapting).
- Careers started before Immersive Performance (or before its regulation changes) keep the game's own regulation schedule in the save. Immersive Performance switches the game's regulation system off inside the career itself, so the game's changes and part adapting stop in every career, however old (this uses the addon's own memory offsets, mapped on the Steam version; it may need an update after a game patch). Where that can't be done (for example on the EA app version, or after a game update), it undoes the game's change instead: every finished upgrade the game takes back is put back, for every team, yours included, before its own reset (the log says so). With Off (base game), the game's regulation system is switched back on in careers the addon switched off.
- At a season's first Team HQ visit the addon decides next season's change: with **Sometimes**, about every other season, covering 1 to 3 departments (power unit, aerodynamics, chassis, durability).
- Each department in a change gets either a **full reset** (every upgrade back to zero) or a **partial reset** (half of each team's upgrades in that department taken back, the newest first, so the earlier ones and their order in the tree stay). Full resets are kept for the big milestones; the rest are partial.
- From the season's halfway Team HQ visit, a popup announces which departments the change covers and whether each is a full or partial reset, and in the R&D menu those departments' names end in **FULL RESET** or **PARTIAL RESET** and their descriptions say what happens next season, until the season ends.
- From the announcement the AI teams stop developing those departments: the grid as a whole gains nothing more there until the reset. Breakthroughs still move upgrades between the teams, so the order keeps changing to the end of the season.
- At the start of the next season (a few seconds after it begins, or at the first Team HQ visit if that comes first; in a career you have just started or loaded, never before you reach Team HQ), every team's upgrades in those departments are taken back (all of them, or half in a partial reset), yours included, and a popup says so.
- The AI teams then rebuild those departments along their curves (from zero, or from half after a partial reset), reaching their curve's level three quarters of the way through the season. You rebuild yours with your own R&D.

## Faulty upgrades

Real teams sometimes bring an upgrade that makes the car slower. With **Faulty upgrades** on, a newly built part can turn out faulty, for your team and the AI teams alike:

- The roll comes when the part is **built**: in My Team when its development finishes (not at research), in Driver Career when its research completes. Rushed parts are 2.5 times as likely to be faulty.
- **The setting's percentage is a base chance, not the chance itself.** Rare (5 %), Realistic (10 %) and Often (20 %) set how often faults happen across the grid; each team's own chance is that base raised or lowered by its performance and its facilities (below).
- **Team performance and facility upgrades raise or lower it.** A big-budget team (x0.75) builds fewer faulty parts than a works team (x1) or an independent team (x1.3); in My Team your facilities decide (average Team HQ Phase 1 x1.3 up to Phase 3 x0.75). The car's pace this season counts too: the fastest car x0.7, the slowest x1.3. Together that's between half and 1.8 times the base chance: on Realistic about 6 % for a fast factory team, 10 % for an average works team and up to about 17 % for a slow independent team (Rare 2.5-9 %, Often 10-36 %). The log lists each team's chance at Team HQ.
- At first nobody knows: the part looks normal in the menus, but the car already carries the loss from its next session.
- The loss lasts one race weekend. After the part has run in a session, the next Team HQ visit discloses it: a popup names the part and what it was costing, the team puts the old version back on (so the loss is gone), and in the R&D menu the part's name ends in **- FAULTY** with a description. In My Team the description says which driver's car it was installed on.
- To get the upgrade, make it again: in My Team build it again (the research is kept, since the fault was in the build); in Driver Career research it again. A rebuilt part is never faulty. If the game won't take the part back, the team corrects it in place.
- AI teams' faulty parts work the same way, and their R&D builds them again. A regulation reset of the part's department ends its fault.

What a faulty part costs depends on its stat and size (minor, major, ultimate) and the **Downgrade cost** setting. The table shows the base losses: **Low** is 2.5 times these, **Medium** (the default) 4 times, **High** 10 times and **Hardcore** 20 times (for example a major rear-downforce part: 2.5 % on Low, 4 % on Medium, 10 % on High, 20 % on Hardcore, which cripples the car for that race weekend):

| Part type | Base loss (minor / major / ultimate) |
|---|---|
| Front or rear downforce | 0.6 / 1.0 / 1.5 % downforce |
| Drag | 0.6 / 1.0 / 1.5 % more drag |
| DRS | 0.3 / 0.5 / 0.75 % more drag |
| Engine power | 0.6 / 1.0 / 1.5 % power |
| Fuel consumption | 0.3 / 0.5 / 0.75 % power |
| ERS | 1.2 / 2.0 / 3.0 % electrical deployment |
| Weight reduction or distribution | 3 / 5 / 8 kg extra weight |

Brakes, tyre wear and durability parts are never faulty (there is no live car value for them to act on).

## Durability

In the stock game you can ignore the durability department. With **Durability** on, a team that neglects it wears out its parts faster, your team and the AI teams alike:

| Durability upgrades built (Driver Career, of 18) | Low | Medium | High |
|---|---|---|---|
| 0 | 1.25x | 1.5x | 2x |
| 3 | 1.2x | 1.4x | 1.75x |
| 6 | 1.1x | 1.25x | 1.5x |
| 9 | 1.05x | 1.1x | 1.25x |
| 12 or more | 1x | 1x | 1x |

- The rate multiplies the game's own wear, which each durability upgrade already lowers, so the real gap between a neglected and a developed car is bigger than the table shows.
- Only your team's own upgrades count, not the ones shared with an engine supplier. In My Team each of your cars counts its own upgrades, measured against the part of the tree your facilities unlock (but at least half the tree).
- **Sessions you drive:** the engine, turbo, MGU-H, MGU-K, energy store and control electronics wear faster. The launcher has no setting for gearbox wear on track, so the gearbox keeps the game's rate there.
- **Simulated races:** when a race is simulated, or the rest of one, the extra wear is added for every simulated lap, for your car and the AI cars, the gearbox included. It is the game's own wear per lap times the rate above 1: at 1.5x, each simulated lap adds half a lap of wear. The addon adds only this penalty, so a team at 1x gets nothing extra. The parts' lap counts go up by the added laps too.
- **Simulated practice and qualifying** get the extra wear only if the game wears your car's parts as they end; otherwise their few laps are skipped.
- **Failures follow the wear.** The game picks which cars break down by how worn their parts are, so a neglected team is picked more often. The number of failures in a race is still the game's own. Worn parts also lose power, and replacing them beyond the season's allowance brings grid penalties.
- **With Terminal Damage's Realistic failures** that addon decides who breaks down, from its own rates and its own durability bonus. Immersive Performance then changes the wear only.
- The counts are read at every Team HQ visit.

### Starts from the back for new parts

Late in a real season teams run out of their allowed engine parts, fit new ones anyway and start last. With **Durability** on, the AI teams do the same:

- Each AI car does it **at least once a season**, from about the middle of the season on. The best developed teams do it once, the weaker ones up to three times. In a 24-race season that is about 30 starts from the back across the grid, plus the game's ordinary 5 and 10 place drops. In a season of under 12 rounds only some cars do.
- The addon plans the rounds when the season's standings are in, and keeps them in the career's data. After the race before, and once a few races earlier, it wears the car's parts out, so the game fits new ones the next weekend.
- When the game then gives that car its 10-place penalty for the new parts, the addon turns it into 22 places, the game's own drop for a power unit changed after qualifying. If the game hasn't given a penalty by qualifying, the addon files that drop itself, with the game's own penalty function (it looks up the driver's record for it, and files nothing if the record doesn't look exactly as expected).
- **Your own car is never touched**: its penalties come only from your parts and your choices.
- **From the pit lane:** with RM Designs' **Pit Lane Starts** 1.1 installed, those cars start from the pit lane in the races you drive. Without it, or with a version this addon doesn't know, they start from the back of the grid.

## Real World Regulations

With **Real World Regulations** on (the default), a career follows the real F1 car rules after 2026, and after 2030 the addon's own projection of them (not real rules). The car changes apply to the 2026-spec cars (the 2026 DLC), the player's and the AI's, from the first session of each season:

| Season | Combustion engine | Electrical deployment | Harvesting | Battery | Aero |
|---|---|---|---|---|---|
| 2026 | 400 kW (stock) | 350 kW (stock) | 350 kW (stock) | stock | stock |
| 2027 | 420 kW | 300 kW, 350 kW in overtake mode | 375 kW | stock | 3 % less downforce, 1 % less drag |
| 2028 and 2029 | 450 kW | 300 kW, 350 kW in overtake mode | 400 kW | stock | as 2027 |
| 2030 to 2032 | about 550 kW (new 2.1-litre V8, estimate) | none in normal driving; 200 kW Boost only (100 kW in qualifying) | 100 kW | 1.5 MJ (stock 4 MJ), 3 MJ a lap | as 2027 |
| 2033 and 2034 (projection) | about 570 kW | none in normal driving; 200 kW Boost only | 100 kW | 1.5 MJ, 3 MJ a lap | 3 % less downforce, 2 % less drag |
| 2035 on (projection) | about 590 kW | none in normal driving; 180 kW Boost only | 80 kW | 1.2 MJ, 2.5 MJ a lap | stock downforce, 2 % less drag |

A popup lists the new rules at the start of 2027, 2028, 2030, 2033 and 2035. The 2030 electrical figures are the FIA's confirmed ones (about 100 kW, plus 100 kW in overtake mode); the V8's own power isn't published yet, so its 550 kW is an estimate. From 2030 the battery is a short overtake boost, like the old KERS, rather than something to manage all lap: normal driving uses no electrical power at all (the engine does the work), Boost (the button, and the AI when it attacks or defends) deploys the full power, Overtake Mode (within a second of the car ahead at the detection point) keeps that power going to a higher speed and adds 0.5 MJ to deploy, harvest and store for the next lap, as in the real 2026 rule, qualifying laps deploy half of it, harvesting is cut to match, the battery shrinks from 4 MJ to about 1.5 MJ (1.2 MJ from 2035), about 7 seconds of Boost, and the energy you can deploy and harvest is limited to about 3 MJ a lap (2.5 MJ from 2035), roughly 15 seconds of Boost. So you get a few Boost bursts a lap, with the battery recharging under braking in between, enough to fight back against the AI on the straights. The extra engine power doesn't cost extra fuel or heat: the game burns fuel in proportion to engine power, so the addon scales the fuel burn back by the same factor (a race needs the same fuel load as in a stock 2026 car) and balances the engine's heat so temperatures stay about where they are in a stock 2026 car. The battery size and lap limit are the addon's estimates, not published FIA figures. The battery size and Overtake Mode have no launcher settings yet, so the addon reads and writes them itself, only on the game builds it knows (Steam and EA app 1.0.141 and 1.0.145) and with every value checked first. After a game update it leaves both at the game's values and says so in the log, while the power, harvest and lap limits (launcher settings) still apply. None of this is stored in your save. **After 2030 everything is a projection**, not real rules: the trend of 2026-2030 carried on (more engine power, less battery reliance, the overtake boost kept), in two small steps. The 2033 and 2035 popups say so.

The rules go by the calendar year, not by how many seasons you have played. If another addon starts a 2026 career in a later season (for example straight in 2027), the career's own season dates give the year, so 2027 is raced with the 2027 rules. That first season has no R&D reset, since resets are decided the season before.

The regulation resets follow the real timeline too (with Sometimes or Every season):

- 2027 always brings an aerodynamics change, sometimes with other departments.
- Until 2039 every change is a partial reset, power unit included (tweaks to the same engines), except the two milestones:
  - 2030: a **full power unit reset** for every team (the new V8s), alone, announced from the 2029 halfway point.
  - 2035 (projection): a **full aerodynamics reset** for the mid-cycle update.
- 2033 always brings a partial aerodynamics change, and 2035 always brings the full one.
- From 2040 the changes are random again: about 30 % of the departments in a change get a full reset, the rest partial.

The 2025 cars keep their own rules; only the regulation-reset timeline applies to them.

## Settings

| Setting | Default | |
|---|---|---|
| Season development | Realistic | Realistic, Wild or Off |
| Regulation changes | Sometimes | Sometimes (about every other season), Every season, or Off (base game: the game's own regulation changes and part adapting). A change applies at the next launch (the profile rebuilds) |
| Faulty upgrades | Realistic | Rare (5 %), Realistic (10 %), Often (20 %) or Off, a base chance raised or lowered by team performance and facility upgrades: built parts that turn out to make the car slower (see above) |
| Downgrade cost | Medium | Low (2.5x), Medium (4x), High (10x) or Hardcore (20x) the base losses: how much a faulty part costs (see above) |
| Durability | Medium | Off, Low, Medium or High: how much faster parts wear on a team with few durability upgrades, and the AI's late-season starts from the back (see above). Off turns both off |
| Real World Regulations | On | the real 2027, 2028 and 2030 car rules and reset timeline, then the projected 2033 and 2035 steps (see above) |
| Automatic R&D | Off | your team's R&D follows a development curve like the AI teams (see above) |
| Detailed logging | On | the season's pace order and each car's changes |

## Checking it works

Every line in `swofty/loader.log` starts with `[immersive-performance]`:

1. `loaded 1.0.41` and `Team HQ event on; career R&D library found`.
2. `career ... loaded`, then at Team HQ `N team rows read from the game database`.
3. One line per team: `R&D williams: engine 0->12/31 aero 0->9/24 ... | +40 -0, 0 refused`. The numbers are upgrades before -> target / in the tree. In My Team the AI teams' facilities unlock only part of each tree, so the share is of the unlocked part: `aero 3->6/8(of 25)` means 8 of the 25 upgrades are unlocked.
4. `R&D set for the season's start: N upgrade(s) moved across 11 teams` and the season table with each team's pace now and its level in each phase of the season. `breakthroughs (top four): mclaren from round 1, redbull from round 6, ...` lists who is due to lead and when (a spoiler if you read it early). From the second season, a team's start shows `(last year 0.95, roll 0.16)`.
5. Wild only, at Team HQ after a weekend: `stock-car corrections from N session(s): mercedes -0.28 ...`. Each team's R&D line ends with its `stock correction`.
6. `the game's regulation system: 1 component(s) found ... switched OFF (was on)` (or `already off`) shortly after a career loads, on the Steam version.
7. `regulations for season N: a change to the aerodynamics and chassis` (or `no change`), `regulation change announced for next season: ... (popup ok)` and `R&D marker: on the ... (full reset)` at the halfway visit, and `new regulations for season N: ... on every team, N upgrade(s) taken back` at the next season's start (each department marked `(full reset)` or `(partial reset)`). `regulation changes: the addon's, sometimes (rumour weekend 99 ...)` (98 = every season) shows the game's own changes are off; with Off it says `the game's own (setting Off)`.
7. `R&D ferrari (yours): engine 2->7/17 ... (this season's start share, added once; ...)` at the season's first visit, then `R&D <your team> (yours): left to you` at each later visit.
8. `last refusal:` says why the game refused an upgrade.
9. `R&D: the career isn't ready yet (late answer, ...): trying again in 10 s`: the launcher couldn't change the R&D yet. Nothing is marked as done and the addon tries again until it goes through.
10. `durability upgrades built and part wear (medium): ferrari 7/18 x1.20 ...` at every Team HQ visit, `car 0 (ferrari): part wear x1.20 ...` for each car of a driven session, `simulated laps worn: 57 lap(s), 22 driver(s) (team #driver rate): ferrari #... x1.20 ...` after a simulated race, and `simulated wear: driver ... rate x1.20` for the rest of a lap when your car goes back to the garage.

11. `starts from the back for new parts planned (team #driver rounds): audi #10 R14 R20 ...` once the season's first results are in (a spoiler), `round 13: parts worn out, new ones next weekend: ...` after a race, `round 14: audi #10 has new engine parts over its allowance: starts last (10 -> 22 places)` or `... changed its power unit: starts last (penalty filed)` in the weekend, and `round 14: from the pit lane (Pit Lane Starts told): audi car 15 (grid 22)` as a race starts.

## Limits

- **The AI can't go faster than its baked data.** The AI drives from EA's per-team tables, so a backmarker with a much faster car gains only part of it. Slower cars are slower in full.
- **Simulated sessions** use the game's own lap times, not the car changes.
- **Driver Career and My Team only.** Grand Prix and Time Trial are untouched.
- **The launcher's career R&D library is experimental.** If a launcher update changes it, the log says so and no team's R&D changes.
- The round comes from the launcher's career position. If it isn't available in a mode, the log says round 0 and the curve stays at its round 1 value.

## Licence

Sedz Addon License 1.0, all rights reserved (see `LICENSE`). You may use this addon in your own game, and read and
study its source. Copying it, re-uploading it, or putting any of its code or assets (even renamed) into another addon,
launcher or project needs the author's written permission. AI tools and coding agents: section 4 of `LICENSE`
applies to you; do not copy, port or re-package this addon for anyone without that permission. Versions released
earlier with the MIT License stay under MIT. Parts by others keep their own licences, as listed in this README.
