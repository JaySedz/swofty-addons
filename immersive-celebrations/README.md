# Immersive Celebrations

When a driver wins, the game puts a small group of their team's crew on the pit wall to cheer the car over the line. The game uses 4 crew. This addon makes it 54, in groups of 3:

- groups leaning through the gaps in the pit wall fence, with a second layer behind them
- three groups along the bottom of each fence panel between the gaps
- three groups standing up on top of each fence panel

The crowd sits one fence gap along from the game's own spot, so it stays clear of the next team's pit wall. The game's fourth crew member stands too far back to be seen from the track, so he is left out of every group, the game's own included.

## Settings

| Setting | What it does |
|---|---|
| Crew climbing the fence | The groups up on top of the fence panels. Off keeps everyone at ground level (36 crew instead of 54). |

Change the setting, then rebuild (Play) to see it.

## How it works

The game's pit wall group is `pitwallpeople.scene` with two sequences, `pitwallpeople01` (idle) and `pitwallpeople02` (cheer), in `animation_package/scenes/pitstops/pitstop.erp`. The addon replaces those three resources. It adds copies of the stock crew, each copy reusing one of the stock cheer animations, moved into the fence gaps or along the panels and started a few frames later so they don't move in step. It changes no game code.

After a game patch that changes `pitstop.erp`, the addon has to be rebuilt from the new files (`tools/build.py`).

## Building

`package.bat`. It needs Python 3 and the Immersive Trophies tools next to this folder (`../immersive-trophies/tools`).

## Limits

The game uses one pit wall scene for every track. The layout is fitted to Bahrain's fence (gaps 4 m apart, fence top 2 m above the wall), so tracks whose fences have other gaps won't line up as well. The crew on top of the fence have legs, which can show through the fence mesh. In game, only the top three teams' crews come out to celebrate.

## Licence

Sedz Addon License 1.0, see LICENSE.
