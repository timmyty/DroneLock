# DroneLock 1.3.0 | Freecam, Follow Drone, Camera Lock

## Short (viper-mods.com, under 386 characters)

Fly a free camera, let it follow you like a drone, lock the shot and keep playing. Or leave it in place and walk into it. On foot, in cars, aircraft. D-pad Down + R3 starts/exits, Down + A locks, Down + B turns follow on or off. R3: roll with LB/RB. F3: freecam for controller or WASD and mouse. Requires VISE, VODKA or Tequila, 1.0.2.1, single-player. Ko-fi: https://ko-fi.com/noxxon

## Description

DroneLock is a camera mod for single-player GTA VI. Fly a free camera, let it travel with you like a drone, then lock the shot and keep playing while the camera holds its place.

Follow Drone: hold D-pad Down and press R3. The camera moves with you while you frame the shot. R3 alone switches LB and RB between turning and rolling the camera, and both together level it. D-pad Down + A locks it and gives you the normal controls back. D-pad Down + R3 exits at any time.

Camera Lock: on foot and in cars the camera follows your heading and keeps the horizon as you set it. In helicopters and planes it is fixed to the aircraft and banks with it. Auto Drive keeps running, and LT and RT change its speed. Aiming shows the game's own view, then the locked shot returns.

Follow off: with the camera locked, D-pad Down + B leaves it standing where it is, so you can walk, drive or fly around it or towards it. Press it again and the camera follows you from there.

Freecam: F3 turns it on or off and F2 stops or resumes time. Controller, WASD and mouse, or the numpad all work, with roll, zoom and smooth drone-style movement.

All keys, speeds and prompt positions can be changed in plugins/DroneLock.ini, also while you play. Each action takes up to four keys, and DroneLock.log lists any key name it did not understand.

Requires VISE (tested with 1.2.1 and 1.2.2), single-player GTA VI Xbox Series build 1.0.2.1 under VODKA or Tequila, and Windows x64. ViceHook is not required.

## Installation

1. Close the game.
2. Remove other freecam plugins that are always on.
3. Extract the ZIP into the folder that contains vodka.exe or tequila.exe. The plugin must end up at plugins/DroneLock.asi.
4. Start the game normally. The settings file plugins/DroneLock.ini is created the first time.

On Tequila, F3 is also the key for Neural Rendering. Change one of the two: in Tequila under F10, Controls, or Toggle in DroneLock.ini.

To uninstall: close the game and delete DroneLock.asi and DroneLock.ini from the plugins folder.

## Changelog

1.3.0
- Roll the camera with the controller, in Follow Drone and Freecam. R3 switches LB and RB between turn and roll, LB + RB together level it. Hold D-pad Down in Follow Drone to see it on screen.
- A locked shot keeps its roll.
- Follow Drone on the keyboard: Z and C roll, X levels.

1.2.2
- Follow Drone starts exactly from the view you had, also from the cinematic camera, with the same zoom. Before, starting it in a car could jump to another shot.
- Freecam (F3) keeps the tilt of the shot it starts from. X or D-pad Up levels it.

1.2.1
- The game's cinematic camera button works again after Follow Drone was used in a car. Before, it stayed blocked until the next start.

1.2.0
- Freecam: move with W A S D, E and Q for up and down, Shift fast, Ctrl slow, mouse wheel for speed, R and F zoom. The numpad still works.
- Freecam: controller support for pads that Windows does not treat as Xbox pads. L3 is fast, D-pad Left and Right zoom, D-pad Up resets.
- Changed keys now take effect. DroneLock.ini is read again while you play, more key names are understood, and the log reports any it does not know.
- Works on Tequila.

1.1.1
- With more than one controller connected, the drone follows the one you are using.

1.1.0
- D-pad Down + B turns follow off, so a locked camera stays where it is while you move. Press it again to follow.
- D-pad Down + R3 now exits. B no longer does. The prompts on the right show all of it.

1.0.1
- Follow Drone starts with D-pad Down + R3 instead of X, so the game's own camera choices on D-pad Down stay available. StartButton in DroneLock.ini changes it.
- Under a parachute the sticks no longer steer while you frame the shot, and B no longer cuts it loose.

1.0.0
- First public release.
