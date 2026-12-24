# Project 8 Dolly

![License: MIT](https://img.shields.io/badge/license-MIT-green.svg) ![Platform: Windows x64](https://img.shields.io/badge/platform-Windows_x64-blue.svg) ![Game: Project8Native 1.0.1](https://img.shields.io/badge/game-Project8Native_1.0.1-4b6b3c.svg)

A camera tool for filming Tony Hawk's Project 8 on PC. Skate a line, record it, then play it back and film it with your own camera.

It runs on [Project8Native](https://github.com/theokyr/Project8Native), the PC port that uses your own Xbox 360 disc.

![The Dolly menu open over the game, with six camera keys shown as stars on the timeline](assets/screenshots/menu-timeline.jpg)

<table><tr>
  <td width="50%"><img src="assets/screenshots/depth-of-field.jpg" width="100%" alt="The skater in focus beside a white fence, with the house and trees behind blurred"><br><sub>Focus on the skater.</sub></td>
  <td width="50%"><img src="assets/screenshots/camera-tab.jpg" width="100%" alt="The Camera tab open while the skater stands in a garage doorway"><br><sub>The Camera tab.</sub></td>
</tr></table>

## Features

- Record a line and play it back, with pause, scrubbing and slow motion
- Free camera with zoom and roll
- Camera paths with keys on a timeline
- Depth of field on the skater or at a set distance
- Exposure, temperature, glow, grain, vignette and film bars
- Sun direction, height, strength and warmth
- Higher render size, finer shadows and sharpening
- Export to MP4 or PNG, with motion blur

## Build

You need Windows x64, Project8Native 1.0.1 set up with your own disc, CMake, and Visual Studio 2022 with the C++ tools.

```powershell
git clone --recursive https://github.com/Marayco/Project8-Dolly.git
cd Project8-Dolly
cmake -S . -B build -A x64
cmake --build build --config Release
```

## Use

Keep `Project8Dolly.exe` and `dolly.dll` in the same folder. Start the game and run `Project8Dolly.exe`, or let Dolly start the game for you:

```powershell
Project8Dolly.exe --game "C:\path\to\Project8Native"
```

The finer shadows only work when Dolly starts the game. Depth of field needs 2x or 4x anti-aliasing, which you set in the game's launcher.

Press **F8** in the game to open Dolly. Clips and pictures are saved in `Videos\Project 8 Dolly`.

## Controls

Dolly uses the keyboard and mouse, and the controller stays with the game. You can change the keys under Settings.

| Key | Does |
| --- | --- |
| F8 or F2 | Open or close Dolly |
| F6 | Record a take, or end it |
| F3 / F4 | Play the cinematic / stop |
| Right mouse | Look around |
| W A S D | Move |
| Space or E / Ctrl or Q | Up / down |
| Shift / Alt | Faster / slower while held |
| + / - | Flying speed |
| Mouse wheel | Zoom |
| Z / C / R | Roll left / roll right / level |
| K or middle mouse | Add a camera key |
| L / Del | Remove the last key / the selected key |
| [ / ] | Previous key / next key |
| V | Look through the path |
| H | Hide everything |
| Ctrl+Z / Ctrl+Y | Undo / redo |
| Ctrl+K | Search |

## Notes

- Dolly checks the game's files first and won't load on any other version.
- It doesn't change any game files. `Project8Dolly.exe do unload` takes it out of the running game.
- Some antivirus programs flag tools that load a DLL into another program.
- This is an unofficial fan project. It isn't connected to Activision, Neversoft, Tony Hawk or the Project8Native project.
- There are no game files here. The pictures are from the game, and what they show belongs to its owners.

## Credits

Hooks are done with [KinHook](https://github.com/Marayco/KinHook), my hooking library. Everything else Dolly uses is listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

[MIT licence](LICENSE)
