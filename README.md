# DroneLock 1.1.1
## Freecam, Follow Drone, Camera Lock

A camera mod for single-player GTA VI. Fly a free camera, let it travel with you like a drone, then lock the shot and keep playing while the camera holds its place beside you, your car or your aircraft. Or leave the camera standing where it is and walk into your own shot.

### Install

Needs Windows x64, VODKA with game build 1.0.2.1, and VISE (tested with 1.2.1 and 1.2.2). ViceHook is not required.

1. Close the game. Remove other freecam plugins that are always on, including an older `Freecam.asi` from this mod's test builds.
2. Extract the release ZIP into the folder that contains `vodka.exe`. The plugin belongs in `plugins/DroneLock.asi`.
3. Start the game normally. `plugins/DroneLock.ini` is created the first time.

Restart the game after changing settings, and avoid hot reload.

### Follow Drone (controller)

Hold **D-pad Down** and press **R3** to start. The camera moves with you and keeps your framing while time runs on.

| Control | Action |
| --- | --- |
| Left stick | Move forward, back and sideways |
| Right stick | Turn and tilt |
| RT / LT | Up / down |
| LB / RB | Turn left / right |
| D-pad Left / Right | Zoom out / in |
| **D-pad Down + A** | **Lock or unlock the camera** |
| **D-pad Down + B** | **While locked: turn follow off or on** |
| D-pad Down + R3 | Exit at any time |

On the keyboard, use Down Arrow with X (start and exit), A or B. I J K L aims, the numpad moves, and Escape exits.

While you frame the shot, the sticks and triggers only move the camera, also under a parachute. To start with X or Y instead of R3, set `StartButton` under `[Controller]` in `plugins/DroneLock.ini`. With X, the game's own camera choice on D-pad Down is hidden.

### Camera Lock

Once locked, the normal game controls are yours again and the shot stays in place.

- **On foot and in cars** the camera follows your heading and keeps the horizon level.
- **In helicopters and planes** it is fixed to the aircraft: it pitches, banks and turns with it.
- **Auto Drive** keeps running. LT and RT change its speed, and steering takes over.
- **Aiming** a gun or binoculars shows the game's own view. The locked shot returns afterwards.
- The shot survives opening the map or pause menu and switching to another window.

### Follow off: a camera that stays put

Frame the shot, lock it with D-pad Down + A, then press **D-pad Down + B**. The camera now stands still in the world while you walk, drive or fly around, also towards it. Press D-pad Down + B again and it follows you from the view it has at that moment. You can unlock it with D-pad Down + A to move it, and it still stays behind.

The sticks keep steering relative to the game's own hidden camera behind you. Far away from the camera the game may show the surroundings in less detail.

### Freecam (keyboard and mouse)

**F3** turns it on or off, **F2** stops or resumes time. The mouse looks around. A controller works too, with the Follow Drone sticks and triggers.

| Key | Action |
| --- | --- |
| Num 8 / 5 / 4 / 6 | Forward / back / left / right |
| Num 9 / 7 | Up / down |
| Num 0 / Num . | Fast / slow while held |
| Num + / - | Change the speed |
| Num 1 / 3 | Roll |
| Num * / Num / | Zoom in / out |
| Num 2 | Reset roll and zoom |
| / | Hold the camera angle |

### Settings

All keys, speeds, mouse sensitivity, smoothing and the place of the on-screen prompts are in `plugins/DroneLock.ini`, with a comment for each. `PauseTime = 0` lets time run when Freecam starts.

### Good to know

- Works only with game build 1.0.2.1. On any other build it changes nothing and says why in `plugins/DroneLock.log`.
- Only one always-on camera plugin can take over the game camera at a time.
- The camera passes through walls.
- Auto Drive with Follow Drone needs a destination, Auto Drive switched on in the game's Gameplay settings, and a car already moving when you start. Without it, lock the camera to drive.
- Aircraft have no autopilot. While the camera is unlocked, the aircraft gets no stick input.
- For single-player only.

### Building from source

On Windows, run `build.cmd` in an x64 Native Tools prompt of Visual Studio (MSVC, Windows SDK, MASM). On Linux, run `ZIG=/path/to/zig ./build.sh`. The release was built with Zig. Both also build the offline tests.

`src/DroneLock.cpp` holds the freecam and the camera hook, `src/FollowDrone.h` the Follow Drone, camera lock and prompts. Another mod can ask a locked camera to make way for its own sight by setting the process variable `VI_AIM_VIEW` to the tick count until which it is valid.

### Changes

- **1.1.1:** With more than one controller connected, the drone follows the one you are using.
- **1.1.0:** D-pad Down + B turns follow off, so a locked camera stays where it is while you move. D-pad Down + R3 exits, and B no longer does. The prompts on the right show all of it.
- **1.0.1:** Follow Drone starts with D-pad Down + R3 instead of X, so the game's own camera choices on D-pad Down stay available. Under a parachute the sticks no longer steer while you frame the shot, and B no longer cuts it loose. New setting `StartButton`.
- **1.0.0:** first public release.

### Credits and license

By Noxxon (timmyty), made with Claude and Codex. MIT license, see `LICENSE`. The VISE header in `sdk/` is by letilav0 under its own MIT license. The drone-style flight was inspired by Photo & Screenshot for VIper; the code here is its own.
