# Design philosophies (draft)

A design direction per R&D department that a team commits to for the season. The R&D tree is reshaped so each department has a shared trunk that forks into two paths. The first upgrade a team researches on one side of the fork commits it for the season, and the other side is locked until the next season.

Status: shelved until R&D tabs or upgrades can be locked (launcher request). The 1.0.28 build is kept in Documents\immersive-performance-backups\1.0.28-philosophies. Based on the stock 2026 trees read from `gamedatabases.2025.bin` on 2026-12-15.

## The stock trees

- R&D trees are database rows: `upgrades.<group>.trees.<supplier>.<department>.upgrade_N`. Each row has a `_metadata_` label, `upgrade_type`, `upgrade_size`, `unlock_at_facility_level`, `grid_coordinates.x/y` (where the tile sits) and `links` (the upgrades it unlocks).
- Unlocking walks `links` out from the hidden hub `upgrades.<group>.trees.<supplier>.fake.upgrade_0` (`central_fake_upgrade`). The hub links one root per department.
- 2026 cars use two groups: `upgrades.2026` (Driver Career) and `upgrades.myteam_om_xm` (My Team). Each group has five supplier trees: mercedes, ferrari, redbull, renault and gm_cadillac.
- Labels are the same in all 10 trees; only the part names (`upgrade_name`), some facility levels and 11 links differ. So one design keyed by label covers all ten, and the ops rewrite every row's `links` in full.
- Counts: Aerodynamics 25, Chassis 23, Durability 18, Powertrain (`engine`) 17.
- **The stock aero tree is a ring.** The outer front and rear downforce upgrades are reached through the drag chain (`drag_minor_1 -> drag_major_1 -> drag_minor_2 -> drag_minor_3 -> front_downforce_minor_5`, `drag_major_2 -> front/rear_downforce_major_3`). Locking one path would cut the other off, so the links have to be rewired. Powertrain and Chassis have the same kind of cross-links.

## The philosophies

Each department lists the shared trunk (open to everyone), then path A and path B. Every new link stays between tiles that already sit near each other in the stock layout, so the tile positions are kept unless noted.

### Aerodynamics: High Downforce or Low Drag

| | Upgrades |
|---|---|
| Shared (7) | front_downforce_minor_2, front_downforce_minor_3, front_downforce_major_1, rear_downforce_minor_2, rear_downforce_minor_3, rear_downforce_major_1, drag_minor_1 (the fork) |
| **High Downforce** (10) | front_downforce_minor_4, front_downforce_minor_5, front_downforce_major_2, front_downforce_major_3, front_downforce_ultimate_1, and the same five on the rear |
| **Low Drag** (8) | drag_major_1, drag_minor_2, drag_minor_3, drag_major_2, drag_ultimate_1, drs_minor_1, drs_major_1, drs_minor_2 |

New links:

```
hub -> front_downforce_minor_2, rear_downforce_minor_2                      (unchanged)
front_downforce_minor_2 -> front_downforce_minor_3 -> front_downforce_major_1 -> drag_minor_1
rear_downforce_minor_2  -> rear_downforce_minor_3  -> rear_downforce_major_1  -> drag_minor_1
drag_minor_1 -> front_downforce_minor_5, rear_downforce_minor_5             (High Downforce)
             -> drag_major_1                                                (Low Drag)
High Downforce:
  front_downforce_minor_5 -> front_downforce_minor_4, front_downforce_major_3
  front_downforce_minor_4 -> front_downforce_major_2
  front_downforce_major_3 -> front_downforce_ultimate_1
  (rear the same)
Low Drag:
  drag_major_1 -> drag_minor_2, drag_major_2, drs_minor_1
  drag_minor_2 -> drag_minor_3
  drag_major_2 -> drag_ultimate_1
  drs_minor_1  -> drs_major_1 -> drs_minor_2
```

The layout already fits: the downforce tiles sit in the outer columns (x = ±3) and drag and DRS in the middle (x = 0..2).

### Powertrain: Combustion or Electrical

The straight-line speed against battery choice.

| | Upgrades |
|---|---|
| Shared (8) | engine_power_minor_2, engine_power_major_1 (the fork), ers_minor_3, the whole fuel chain: fuel_consumption_minor_1, fuel_consumption_minor_2, fuel_consumption_major_1, fuel_consumption_major_2, fuel_consumption_ultimate_1 |
| **Combustion** (4) | engine_power_minor_3, engine_power_major_2, engine_power_minor_4, engine_power_ultimate_1 |
| **Electrical** (5) | ers_minor_1, ers_minor_2, ers_major_1, ers_major_2, ers_ultimate_1 |

New links:

```
hub -> engine_power_minor_2 -> engine_power_major_1                          (unchanged)
engine_power_major_1 -> fuel_consumption_minor_1, ers_minor_3               (shared)
                     -> engine_power_minor_3                                 (Combustion)
                     -> ers_minor_1                                          (Electrical)
fuel_consumption_minor_1 -> _minor_2 -> _major_1 -> _major_2 -> _ultimate_1  (shared chain)
Combustion:  engine_power_minor_3 -> engine_power_major_2 -> engine_power_minor_4 -> engine_power_ultimate_1
Electrical:  ers_minor_1 -> ers_minor_2 -> ers_major_1 -> ers_major_2 -> ers_ultimate_1
```

The engine-power tiles are the middle row (y = 0), ERS below (y = 1..2) and fuel above (y = -1..-2), so each path is its own row. The cross-links removed are the ones from the engine-power tiles into ERS and fuel, and the My Team tree's extra `ers_minor_3 -> ers_major_1`.

The path's own on-track effect (more ICE power, or a bigger battery) is in "On-track effects" below.

### Chassis: Lightweight or Tyre & Brake Management

| | Upgrades |
|---|---|
| Shared (6) | chassis_weight_reduction_minor_1, chassis_weight_reduction_minor_2, chassis_weight_reduction_minor_3, chassis_weight_reduction_major_1 (the fork), chassis_weight_redistribution_minor_1, tyre_wear_minor_1 |
| **Lightweight** (9) | chassis_weight_reduction_minor_4, chassis_weight_reduction_major_2, chassis_weight_reduction_major_3, chassis_weight_reduction_ultimate_1, chassis_weight_redistribution_minor_2, chassis_weight_redistribution_minor_3, chassis_weight_redistribution_major_1, chassis_weight_redistribution_major_2, chassis_weight_redistribution_ultimate_1 |
| **Tyre & Brake Management** (8) | tyre_wear_minor_2, tyre_wear_minor_3, tyre_wear_major_1, tyre_wear_ultimate_1, brakes_minor_1, brakes_minor_2, brakes_major_1, brakes_ultimate_1 |

New links:

```
hub -> chassis_weight_reduction_minor_1 -> _minor_2 -> _minor_3 -> _major_1   (unchanged trunk)
chassis_weight_reduction_minor_2 -> chassis_weight_redistribution_minor_1, tyre_wear_minor_1   (shared dead ends)
chassis_weight_reduction_major_1 -> chassis_weight_reduction_minor_4, chassis_weight_redistribution_major_1   (Lightweight)
                                 -> tyre_wear_minor_2                                              (Tyre & Brake)
Lightweight:
  chassis_weight_reduction_minor_4 -> _major_2 -> _major_3 -> _ultimate_1
  chassis_weight_reduction_major_2 -> chassis_weight_redistribution_minor_3
  chassis_weight_redistribution_major_1 -> chassis_weight_redistribution_minor_2, chassis_weight_redistribution_major_2
  chassis_weight_redistribution_minor_3 -> chassis_weight_redistribution_major_2 -> chassis_weight_redistribution_ultimate_1
Tyre & Brake:
  tyre_wear_minor_2 -> tyre_wear_major_1, tyre_wear_minor_3
  tyre_wear_major_1 -> tyre_wear_ultimate_1;  tyre_wear_minor_3 -> tyre_wear_ultimate_1
  tyre_wear_ultimate_1 -> brakes_ultimate_1 -> brakes_minor_1 -> brakes_minor_2 -> brakes_major_1
```

The brake tiles sit in the far column (x = 10, y = -2..2), next to the end of the Lightweight row. If the connecting lines look wrong there, move them into a row under the tyre tiles (y = 3, x = 6..9) with `grid_coordinates`.

### Durability: no philosophy

Durability stays fully open. It's reliability, and locking it would mostly punish players. Optional later: tie only its ultimates to the Powertrain choice (Combustion: ICE, turbo and gearbox ultimates; Electrical: energy store, MGU-K and control electronics ultimates). Those ultimates are already dead ends, so no links would change.

## On-track effects

The choice has to show on track. A High Downforce car should be clearly quicker at Monaco and a Low Drag / Combustion car at Monza, and no car should be quickest everywhere. So every path adds its own live car layers on top of its upgrades. Each path has a **gain and a cost**, so choosing one path makes the car weaker somewhere else.

| Path | Gain | Cost | Strongest at |
|---|---|---|---|
| **High Downforce** | `aero.lift_scale` x1.05 | `aero.drag_scale` x1.02 | Monaco, Hungary, Singapore, Zandvoort |
| **Low Drag** | `aero.drag_scale` x0.96 | `aero.lift_scale` x0.97 | Monza, Baku, Las Vegas, Spa, Jeddah |
| **Combustion** | `engine.power_scale` x1.03 | `fuel_ecu.fuel_burn_scale` x1.03 (about one more lap of fuel per race), `ers.deploy_limit` x0.9 | long straights, full-throttle tracks |
| **Electrical** | battery size x1.25, `ers.deploy_limit` and `ers.harvest_limit` x1.15, `ers.max_brake_torque_mguk` x1.1 | `engine.power_scale` x0.99, `chassis.ballast_kg` +3 | stop-start tracks with heavy braking (Canada, Baku, Mexico), overtaking and defending |
| **Lightweight** | `chassis.ballast_kg` -6 | tyre wear x1.04 (when the launcher offers a wear layer) | qualifying, short stints, low-wear tracks |
| **Tyre & Brake Management** | its stock tyre and brake upgrades; tyre wear x0.92 (when available) | `chassis.ballast_kg` +2 | high-wear tracks, long stints, hot races |

- **Grows along the path.** The effect starts at 40 % of the values above when the team commits and rises to 100 % as it builds the path's upgrades: `factor^(0.4 + 0.6 x built / path size)`. Committing changes the car straight away, and finishing the path pays off.
- **Strength setting.** Subtle (half the values), Realistic (the table, the default) or Strong (1.5x).
- **Rough estimates, to be confirmed in game:** +5 % lift is about 0.2-0.3 s a lap at Monaco. -4 % drag is about +4 km/h at the end of Monza's straights. Combined, a Low Drag + Combustion car and a High Downforce + Electrical car should swap places between the two tracks.
- **Stacking.** The layers stack with IP's era layers (priority 20, regulations) and fault layers (21). They use priority 22. In 2030+ eras the Electrical battery bonus multiplies the era's 1.5 MJ battery, and Combustion's fuel cost multiplies the era's fuel compensation.
- **Battery size** uses IP's own ERS offsets, only on the builds IP knows (as in 2030+ eras). After a game update that part is left off with a log line, and the deploy and harvest limits (launcher layers) still apply.
- **Tyre wear.** The launcher has no live tyre wear layer yet: the per-vehicle `tyre_wear_scale` only applies at boot, not per team. Until there is one, the tyre-wear rows above are not used, and the Tyre & Brake path gets its gain from the stock tyre and brake upgrades (x0.825 tyre wear each). Ask Swofty for a `tyres.wear_scale` live layer.

## Committing and locking

- **No philosophy at season start.** The shared trunk is open to everyone, and both paths are researchable until a team commits.
- **Commit.** The first research a team starts on a path commits that department's philosophy for the season. IP logs it and shows a popup to the player: "Aerodynamics philosophy: Low Drag. High Downforce upgrades are locked until next season."
- **Lock.** IP watches the player's R&D each frame on the flow thread (`rnd::upgrades(player)`). If research starts on the locked path, IP cancels it with `rnd::cancel` (the game's own refund) and shows a popup. In My Team the two cars share one philosophy.
- **Locked text.** Locked upgrades get "- LOCKED" in their R&D title and a description naming the chosen philosophy, using the same text override IP uses for "- FAULTY".
- **Season rollover.** All philosophies clear. Upgrades already built on the old path stay on the car.
- **Optional switching cost** (setting, default Keep): Keep / Lose half (`rnd::reset` of the newest half of the old path's built upgrades, as a partial reset does) / Lose all.
- **Regulation resets.** A full reset clears the department's philosophy at once. A partial reset keeps it.
- **Automatic R&D.** It steers the player along the committed path, or picks one (by the team's season curve) if none is committed.
- **Faulty upgrades.** Unchanged.

## AI teams: split across the grid

The grid is split about half and half in every department, so different teams are quick at different tracks.

- **AI teams commit at season start** (before round 1), so their effects run from the first race and grow as IP's steering builds their path.
- **Split by strength.** IP ranks the AI teams by this season's development curve. Then, for each department, every neighbouring pair of teams (1st and 2nd, 3rd and 4th, ...) gets one of each path, with a coin flip for who gets which. The two strongest teams always take opposite paths, so neither is fastest everywhere.
- **Mixed combinations.** Powertrain pairs are offset by one place (2nd and 3rd, 4th and 5th, ...) and Chassis is shuffled, so the combinations vary: a High Downforce team can be Combustion or Electrical.
- **Team leanings (optional).** A small per-team table can bias the coin flip, e.g. a team with a low-drag history leans Low Drag, so seasons feel in character but still change.
- **Player team.** It isn't part of the split. Your choice is your own, and the AI split is worked out without you. In My Team, the AI teams are split as above.
- **Steering.** IP's curve steering only takes rows from the shared trunk and the chosen path.
- **Season-start popup:** the grid's philosophies, e.g. "Red Bull: Low Drag, Electrical, Lightweight". It tells the player which rivals to expect at which tracks.
- **Log:** each team's picks, and each car's philosophy layers with their current strength.

## What it uses

- **Database ops** (update-safe): every row's `links` in Aerodynamics, Chassis and Powertrain, in the 2 groups × 5 suppliers. That's about 650 `set` ops, generated by a script from the tables above (`tools/make_philosophy_tree.py`). Durability and the `fake` hub are untouched, so it stays compatible with R&D: Tyres & Thermal Management, which rewrites the hub's links.
- **Launcher R&D API:** `rnd::upgrades`, `rnd::cancel`, `rnd::reset`, `rnd::research` (AI steering). No hooks and no own offsets, apart from the optional battery bonus.
- **Text overrides** for "- LOCKED", as for "- FAULTY".
- **Live car layers** at priority 22: `aero.lift_scale`, `aero.drag_scale`, `engine.power_scale`, `fuel_ecu.fuel_burn_scale.<mix>`, `ers.deploy_limit`, `ers.harvest_limit`, `ers.max_brake_torque_mguk`, `chassis.ballast_kg`; plus the battery size by IP's own offsets (known builds only).
- **Wanted from the launcher:** a real lock (the request to Swofty). It would show the other path greyed out with a reason, instead of cancel and refund. Also a live tyre wear layer per car for the Chassis paths.

## Risks and checks

- **Unknown link rules.** It isn't known whether the R&D screen draws a connecting line for any `links` edge or only between neighbouring tiles. Check the screen before committing to the layout.
- **Old careers.** Saves restore each upgrade by its label hash, so progress is kept. An upgrade a save already researched whose new parent isn't researched should stay researched; check an old career.
- **The 2025 cars** (`upgrades.2022`, `upgrades.myteam_2025`) have different labels and counts (24/23/21/16). They need their own tables in a second phase. Until then, philosophies are 2026-spec only.
- **Balance.** The paths aren't equal in size (Aero 10 against 8, Powertrain 4 against 5). The live effects matter more than the tile count; tune their values after testing.
- **`chassis.ballast_kg`** resets the chassis, and the fuel mass drops out until the next fuel update. Apply it while the car is built for the session, not mid-race.
- **`aero.lift_scale` and `aero.drag_scale`** are reset by the game's upgrade replay (`car.upgrades.replayed`). IP's layers already survive that for the era values; the philosophy layers use the same mechanism.

## Test plan

1. **Driver Career, new career.** Check the trunk and both paths are researchable before committing. Start a Low Drag upgrade: the commit popup and "- LOCKED" texts appear. Try a High Downforce upgrade: it's cancelled and refunded.
2. **My Team.** Same checks with both cars. The philosophy is shared.
3. **Season rollover.** The locks clear, and the switching cost applies.
4. **Old career save.** Load one from before the change: progress is kept and nothing is stranded.
5. **AI.** The log shows each team's picks, about half on each path, the top two opposite, and their builds stay on their path.
6. **On track.** In a 2026 car with Strong strength, compare top speed at Monza and lap time at Monaco on each Aero path, against the same car with the addon's philosophies off.
7. **With R&D: Tyres & Thermal Management on.** The fifth department still unlocks.
