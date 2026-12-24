# Project 8 Dolly

![License: MIT](https://img.shields.io/badge/license-MIT-green.svg) ![Platform: Windows x64](https://img.shields.io/badge/platform-Windows_x64-blue.svg) ![Game: Project8Native 1.0.1](https://img.shields.io/badge/game-Project8Native_1.0.1-4b6b3c.svg)

A camera tool for filming Tony Hawk's Project 8 on PC. The plan is to skate a line, record it, then play it back and film it with your own camera moves.

It runs on [Project8Native](https://github.com/theokyr/Project8Native), the PC port that uses your own Xbox 360 disc.

I only just started this. The free camera works, recording is close, and there's nothing to download yet.

<table><tr>
  <td width="50%"><img src="assets/screenshots/game-camera.jpg" width="100%" alt="The game's normal view, behind the skater on a suburban street"><br><sub>The game's own camera.</sub></td>
  <td width="50%"><img src="assets/screenshots/free-camera.jpg" width="100%" alt="The same spot from above, with the camera tilted and looking down over the street"><br><sub>The same spot with the free camera.</sub></td>
</tr></table>

## Where it's at

**Works**

- Free camera. It takes over without a jump and gives the game its own camera back when you turn it off.
- Freeze. The world stops and the camera can still move.
- You can unload Dolly while the game is running, and load it again.

**Still being tested**

- Recording a line and playing it back. The skater, the animation and the shadow come back. The board was missing the first time, and I haven't tested the fix yet.
- Camera paths with keys. I haven't tried them in the game yet.
- Turning on the free camera from the controller. It has missed a press before.
- Hiding the HUD.

**Not started**

- Depth of field and colour
- Time of day, fog and other world settings
- Video export
- A window with buttons. It's all keys for now.

## Try it

You need Windows x64, Project8Native 1.0.1 set up with your own disc, CMake, and Visual Studio 2022 with the C++ tools.

```powershell
git clone --recursive https://github.com/Marayco/Project8-Dolly.git
cd Project8-Dolly
cmake -S . -B build -A x64
cmake --build build --config Release
```

Start the game, then run `Project8Dolly.exe`. Keep it in the same folder as `dolly.dll`.

Dolly checks the game's files first and won't load on any other version.

## Controls

| Key | Controller | Does |
| --- | --- | --- |
| F2 | Back + Y | Free camera on or off |
| F6 | B while flying | Freeze the world |
| F8 | Y while flying | Hide or show the HUD |
| F11 | | Record |
| F12 | | Play back |

You fly with a controller:

| Control | Does |
| --- | --- |
| Left stick | Move |
| Right stick | Look around |
| Triggers | Down and up |
| LB / RB | Roll |
| D-pad up / down | Zoom |
| A / X | Faster / slower |

## Notes

- This is an unofficial fan project. It isn't connected to Activision, Neversoft, Tony Hawk or the Project8Native project.
- There are no game files here. The pictures are from the game, and what they show belongs to its owners.
- Hooks are done with [KinHook](https://github.com/Marayco/KinHook), my hooking library.
- The code is under the [MIT licence](LICENSE).
