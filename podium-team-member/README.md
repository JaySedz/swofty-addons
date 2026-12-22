# Podium Team Member (test)

A different team member collects the constructors' trophy at each podium, in the winning team's kit, instead of the same person every time. The same person stays for the whole ceremony. 39 faces; the last 10 used don't come back.

## How it works

The game sends the winning team's lead engineer to the podium, and each team has one fixed face. The addon adds a scene for each of the game's generic men's faces to the lead engineer files (`animation_package/scenes/careerhub/lead_engineer`). A small plugin (`native/src/podium_team_member.cpp`) picks one when a podium starts. On the grid and in the garage the engineer keeps the game's face.

The plugin uses three of the launcher's named bindings (`Game_CutSceneScript_SpawnLeadEngineer`, `Game_Scene_FindByName`, `Game_GridLeadEngineer_Initialise`) and no addresses of its own. It has no network access and starts no programs.

## Building

`package.bat`, with the game closed. It needs Python 3, Visual Studio 2022 with C++, and the Immersive Trophies tools (`../immersive-trophies/tools`) next to this folder.

## Licence

Sedz Addon License 1.0, see LICENSE.
