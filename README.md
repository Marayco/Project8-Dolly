# Project 8 Dolly

![License: MIT](https://img.shields.io/badge/license-MIT-green.svg) ![Platform: Windows x64](https://img.shields.io/badge/platform-Windows_x64-blue.svg) ![Game: Project8Native 1.0.1](https://img.shields.io/badge/game-Project8Native_1.0.1-4b6b3c.svg)

An unofficial camera tool for filming Tony Hawk's Project 8 on PC. Skate a line, record it, then play it back and film it with your own camera.

It runs on [Project8Native](https://github.com/theokyr/Project8Native), the PC port that uses your own Xbox 360 disc. It is for offline single player.

![A line filmed with Dolly: he rides along a ledge, jumps off and flips the board in slow motion](assets/clip.gif)

![The Dolly menu open over the game, with the camera keys as stars on the timeline](assets/screenshots/menu-timeline.jpg)

<table><tr>
  <td width="50%"><img src="assets/screenshots/depth-of-field.jpg" width="100%" alt="The skater in the air above his turning board, sharp in front of a blurred street, houses and trees"><br><sub>Focus on the skater.</sub></td>
  <td width="50%"><img src="assets/screenshots/camera-tab.jpg" width="100%" alt="The Camera tab open while the skater stands in a garage doorway"><br><sub>The Camera tab.</sub></td>
</tr></table>

## Features

- Record a line and play it back, with pause, scrubbing and slow motion
- Open a take from the game's main menu, and choose who skates it in Free Skate
- Free camera with zoom and roll
- Camera paths with keys on a timeline you can zoom into
- Depth of field on the skater or at a set distance
- Exposure, temperature, glow, grain, vignette, film bars, sun rays and a sun you can move
- Quality presets with a higher render size, finer shadows and sharpening
- Export to MP4 or PNG, or just one frame, up to 4K and with motion blur

## Download

Get the zip from the [newest release](https://github.com/Marayco/Project8-Dolly/releases/latest) and unpack all of it into a folder of its own. `Project8Dolly.exe` and `dolly.dll` have to stay together.

You need Windows x64 and the official Windows release of Project8Native 1.0.1, set up with your own disc. I use it on Windows 11 with an NVIDIA card. AMD and Intel cards are untested. Dolly checks the game's files first and won't load on any other version.

The files aren't signed, so Windows may ask before it runs them (More info, then Run anyway). Some antivirus programs flag tools that load a DLL into another program.

## Use

Start the game and run `Project8Dolly.exe`. Or let Dolly start the game for you, from PowerShell in Dolly's folder:

```powershell
.\Project8Dolly.exe --game "C:\path\to\Project8Native"
```

The folder is the one with `thps_p8.exe` in it. Finer shadows, and ground and walls that stay sharp at a slant, only work when Dolly starts the game.

1. Go into a level and press **F6** to record a line, and **F6** again to end it. The recording is saved by itself.
2. Press **F8** to open Dolly. Your takes are under Files.
3. Click a moment on the timeline. Hold the right mouse button to look around, fly with W A S D, and press **K** to add a camera key. Do the same at another moment.
4. **F3** plays it with your camera. The Export tab makes the file.

The sign at the top of the menu says whether your take, path and look are saved. **Ctrl+S** saves what isn't.

The game shows a short note when Dolly is ready. If it doesn't come and F8 does nothing, `dolly.log` next to `dolly.dll` says why.

The High quality preset is on from the first start, and it stays on while you skate with Dolly closed. If the game gets too slow, go to Quality and set Picture to Game's own.

For a clip larger than your window, raise Drawn at under Quality, then choose the larger size under Export.

Clips and pictures are saved in `Videos\Project 8 Dolly`. Takes, paths, looks and settings are in `%LOCALAPPDATA%\Project8Dolly`.

To remove Dolly, close the game and delete its folder and `%LOCALAPPDATA%\Project8Dolly`, which has your takes in it.

## Controls

Dolly uses the keyboard and mouse, and the controller stays with the game. You can change the keys under Settings.

| Key | Does |
| --- | --- |
| F8 or F2 | Open or close Dolly |
| F6 | Record a take, or end it |
| Backspace | Discard what you just recorded, while the message shows |
| F3 / F4 | Play the cinematic / stop |
| Esc | Stop the export or the cinematic, or close Dolly |
| Right mouse | Look around while held |
| Tab | Keep the mouse on the camera |
| W A S D | Move |
| E / Q | Up / down, also Space / Ctrl while you look around |
| Shift / Alt | Faster / slower while held |
| + / - | Flying speed |
| Mouse wheel | Zoom |
| Z / C / R | Roll left / roll right / level |
| K or middle mouse | Add a camera key |
| L / Del | Remove the last key / the key at the playhead |
| [ / ] | Previous key / next key |
| V | Look through the path |
| Space or N | Play or pause, only N while you look around |
| Left / Right | Step one frame, or change the game's speed while you look around |
| Home / End | Go to the start / the end |
| Wheel over the timeline, or Ctrl+Plus / Ctrl+Minus | Zoom into the timeline / out of it |
| Shift+wheel over the timeline | Move along it |
| Ctrl+0 | Show the whole take |
| P | Export this frame |
| H | Hide everything |
| Ctrl+Z / Ctrl+Y | Undo / redo |
| Ctrl+S / Ctrl+Shift+S / Ctrl+O | Save / save under a new name / open |
| Ctrl+K | Search |

## Known limits

- Exported clips have no sound.
- The game's own words and meters are not part of a take. The special meter stays faintly visible at the top left, also in clips.
- You can only change the skater in Free Skate, and only to skaters you have unlocked.
- Shadows that are baked into the level don't turn with the sun.
- I have only opened takes from the main menu that were recorded in Suburbia.
- A deleted take goes to the Recycle Bin. If yours is turned off in Windows, the take is gone.

## Build

You need Windows x64, CMake, and Visual Studio 2022 or newer with the C++ tools.

```powershell
git clone --recursive https://github.com/Marayco/Project8-Dolly.git
cd Project8-Dolly
cmake -S . -B build -A x64
cmake --build build --config Release
```

`Project8Dolly.exe` and `dolly.dll` are then in `build\Release`. The tests run with `ctest --test-dir build -C Release`.

## Notes

- This is an unofficial fan project. It isn't connected to Activision, Neversoft, Tony Hawk or the Project8Native project.
- Dolly doesn't change any game files, and there are none here. The menu's font and brush strokes are read from your own copy while the game runs.
- The pictures are from the game, and what they show belongs to its owners.

## Credits

Hooks are done with [KinHook](https://github.com/Marayco/KinHook), my hooking library. Everything else Dolly uses is listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

[MIT licence](LICENSE)
