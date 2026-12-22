# Immersive Celebrations

When a driver wins, the game puts a small group of their team's crew on the pit wall to cheer the car over the line. The game uses 4 crew. This addon makes it 36, in groups of 3:

- groups leaning through the gaps in the pit wall fence, with a second layer behind them
- three groups along the bottom of each fence panel between the gaps

The crowd sits one fence gap along from the game's own spot, so it stays clear of the next team's pit wall. The game's fourth crew member stands too far back to be seen from the track, so he is left out of every group, the game's own included.

There are no settings.

## Tracks with pit wall steps

The game stands each team's celebration on the spot where that team's pit board holder stands. At Brazil, Hungaroring, Imola, Melbourne, Monza, Singapore and Spa the holders stand on a step, so the extra crew would stand a step's height above the walkway (up to about 1 m at Monza). The addon lowers those pit board spots to walkway level, so the whole celebration stands on the walkway. The pit board holders stand a little lower too; the steps themselves are not moved.

## How it works

The game's pit wall group is `pitwallpeople.scene` with two sequences, `pitwallpeople01` (idle) and `pitwallpeople02` (cheer), in `animation_package/scenes/pitstops/pitstop.erp`. The addon replaces those three resources. It adds copies of the stock crew, each copy reusing one of the stock cheer animations, moved into the fence gaps or along the panels and started a few frames later so they don't move in step.

For the step tracks it replaces `<track>-animatedcharacters_pitboard.layer` in `<track>_common.erp` with a copy whose pit board spots (`TimingBoardPlacementLeft`/`Right`) that have a step under them are lowered to the height of the team's crew spot. Only those positions change. It changes no game code.

After a game patch that changes `pitstop.erp` or a track's pit wall, the addon has to be rebuilt from the new files (`tools/build.py`). Build with the game closed: while it runs, the launcher's built files are in the game folder.

## Building

`package.bat`. It needs Python 3, the Immersive Trophies tools (`../immersive-trophies/tools`) and the Driver Display tools (`../driver-display/tools`) next to this folder.

## Limits

The game uses one pit wall scene for every track. The layout is fitted to Bahrain's fence (gaps 4 m apart), so tracks whose fences have other gaps won't line up as well. In game, only the top three teams' crews come out to celebrate. When one team has two cars in the top three, its crew come out twice.

## Licence

Sedz Addon License 1.0, see LICENSE.
