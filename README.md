# DroneLock 1.3.0
## Freecam, Follow Drone, Camera Lock

A camera mod for single-player GTA VI. Fly a free camera, let it travel with you like a drone, then lock the shot and keep playing while the camera holds its place beside you, your car or your aircraft. Or leave the camera standing where it is and walk into your own shot.

### Install

Needs Windows x64, VODKA or Tequila with game build 1.0.2.1, and VISE (tested with 1.2.1 and 1.2.2). ViceHook is not required.

1. Close the game. Remove other freecam plugins that are always on, including an older `Freecam.asi` from this mod's test builds.
2. Extract the release ZIP into the folder that contains `vodka.exe` or `tequila.exe`. The plugin belongs in `plugins/DroneLock.asi`.
3. Start the game normally. `plugins/DroneLock.ini` is created the first time.

On Tequila, F3 is also the key for Neural Rendering. Change one of the two: in Tequila under F10, Controls, or `Toggle` in `DroneLock.ini`.

### Follow Drone (controller)

Hold **D-pad Down** and press **R3** to start. It starts from the picture on your screen, the cinematic camera included. The camera moves with you and keeps your framing while time runs on.

| Control | Action |
| --- | --- |
| Left stick | Move forward, back and sideways |
| Right stick | Turn and tilt |
| RT / LT | Up / down |
| LB / RB | Turn left / right, or roll the camera |
| **R3** (without D-pad Down) | **Switch LB / RB between turn and roll** |
| LB + RB together | Level the camera |
| D-pad Left / Right | Zoom out / in |
| **D-pad Down + A** | **Lock or unlock the camera** |
| **D-pad Down + B** | **While locked: turn follow off or on** |
| D-pad Down + R3 | Exit at any time |

On the keyboard, use Down Arrow with X (start and exit), A or B. I J K L aims, the Freecam keys move, Z and C roll, X levels, and Escape exits.

While you frame the shot, the sticks and triggers only move the camera, also under a parachute. To start with X or Y instead of R3, set `StartButton` under `[Controller]` in `plugins/DroneLock.ini`. With X, the game's own camera choice on D-pad Down is hidden.

### Camera Lock

Once locked, the normal game controls are yours again and the shot stays in place.

- **On foot and in cars** the camera follows your heading and keeps the horizon as you set it, level or rolled.
- **In helicopters and planes** it is fixed to the aircraft: it pitches, banks and turns with it.
- **Auto Drive** keeps running. LT and RT change its speed, and steering takes over.
- **Aiming** a gun or binoculars shows the game's own view. The locked shot returns afterwards.
- The shot survives opening the map or pause menu and switching to another window.

### Follow off: a camera that stays put

Frame the shot, lock it with D-pad Down + A, then press **D-pad Down + B**. The camera now stands still in the world while you walk, drive or fly around, also towards it. Press D-pad Down + B again and it follows you from the view it has at that moment. You can unlock it with D-pad Down + A to move it, and it still stays behind.

The sticks keep steering relative to the game's own hidden camera behind you. Far away from the camera the game may show the surroundings in less detail.

### Freecam

**F3** turns it on or off, **F2** stops or resumes time. While it is on, the keys and sticks below only move the camera, not your character.

| Action | Keyboard and mouse | Numpad | Controller |
| --- | --- | --- | --- |
| Move | W A S D | 8 4 5 6 | Left stick |
| Look | Mouse | | Right stick, LB / RB |
| Up / down | E / Q | 9 / 7 | RT / LT |
| Fast | Shift (held) | 0 | L3, until you let go of the stick |
| Slow | Ctrl (held) | . | Tilt the stick less |
| Change the speed | Mouse wheel | + / - | |
| Zoom in / out | R / F | * / / | D-pad Right / Left |
| Roll | Z / C | 1 / 3 | R3, then LB / RB |
| Reset roll and zoom | X | 2 | D-pad Up (LB + RB: roll only) |
| Hold the camera angle | / | | |

Xbox controllers work directly. Other controllers, such as PlayStation ones, are read through the runner. The numpad needs Num Lock on.

### Settings

All keys, speeds, mouse sensitivity, smoothing and the place of the on-screen prompts are in `plugins/DroneLock.ini`, with a comment for each. Save the file while playing and the change works within a second. `PauseTime = 0` lets time run when Freecam starts.

Each action takes up to four keys, for example `Forward = W, Up, Mouse4`. `None` leaves it without a key.

If a key does not do what you set, open `plugins/DroneLock.log`. It shows which file was read, the keys in use, and any name it did not understand.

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

- **1.3.0:** Roll the camera with the controller, in Follow Drone and Freecam: R3 switches LB and RB between turn and roll, both together level it. A locked shot keeps its roll. Z, C and X do the same in Follow Drone on the keyboard.
- **1.2.2:** Follow Drone starts exactly from the view you had, also from the cinematic camera, with the same zoom. Before, starting it in a car could jump to another shot. Freecam (F3) keeps the tilt of the shot as well.
- **1.2.1:** The game's cinematic camera button works again after Follow Drone was used in a car. Before, it stayed blocked until the next start.
- **1.2.0:** Freecam works with WASD, E and Q, Shift, Ctrl and the mouse wheel as well as the numpad, and with more controllers. Up to four keys per action. Changes to `DroneLock.ini` work while you play, unknown key names are reported in the log, and all F-keys can be used. Settings are now found when VISE runs plugins from its `.vise-hot` folder. Tequila support.
- **1.1.1:** With more than one controller connected, the drone follows the one you are using.
- **1.1.0:** D-pad Down + B turns follow off, so a locked camera stays where it is while you move. D-pad Down + R3 exits, and B no longer does. The prompts on the right show all of it.
- **1.0.1:** Follow Drone starts with D-pad Down + R3 instead of X, so the game's own camera choices on D-pad Down stay available. Under a parachute the sticks no longer steer while you frame the shot, and B no longer cuts it loose. New setting `StartButton`.
- **1.0.0:** first public release.

### Credits and license

By Noxxon (timmyty), made with Claude and Codex. MIT license, see `LICENSE`. The VISE header in `sdk/` is by letilav0 under its own MIT license. The drone-style flight was inspired by Photo & Screenshot for VIper; the code here is its own.
