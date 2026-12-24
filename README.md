# 🏁 VI Speedometer — v1.1.2

[![Discord](https://img.shields.io/badge/Discord-Join%20our%20community-5865F2?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/y5n4WAd8M)

**A customizable speedometer for GTA VI, with five themes and its own in-game menu. Powered by VODKA and VISE.**

Press **End** while playing, pick a theme, choose your colour, and drop the speedometer wherever you like with the mouse. No trainer or mod menu to open.

![The five themes: Dial, Horizon, Fusion, Sport and Original](images/themes.png)

*Rendered outside the game by the mod's own drawing code. From top to bottom: Dial, Horizon, Fusion, Sport, Original. The two columns on the right use a more transparent background, or none.*

## ✨ Features

### 🎨 Five Themes

| Theme | Style |
|---|---|
| **Dial** | Clean round gauge |
| **Horizon** | Round gauge with lit segments |
| **Fusion** | Compact horizontal strip |
| **Sport** | Wide arc above the speed |
| **Original** | Based on the VISE speedometer |

- 7 colours, for every theme.
- Adjustable background, from solid to fully transparent.
- Smooth, animated gauges.

### 🚗 Speed and Engine RPM

- KM/H or MPH.
- Engine RPM with a red zone. It can be hidden, and the gauge then follows your speed.
- Appears when you enter a vehicle and disappears when you leave it.
- Hides while the game is paused.

### 🖱️ Place It Anywhere

- Move it with the mouse, the arrow keys or a controller's D-pad.
- Size from 50 % to 200 %.
- It adapts to your resolution and always stays inside the game window.

### ⚙️ Its Own Menu

- Live preview, even on foot.
- English and French. The first launch follows your Windows language.
- Settings are saved automatically.
- Works alone, or from [Atlas Menu](https://github.com/Litchy88/Atlas-Menu), an optional shared menu. When Atlas Menu is installed, **End** opens Atlas Menu instead.

![The settings menu](images/menu.png)

## 📋 Requirements

| Component | Version |
|---|---|
| Operating system | Windows x64 |
| GTA VI | build 1.0.2.1 |
| VODKA | tested in game with 0.9.2 |
| VISE | 0.8.0 or newer, tested in game with 0.9.7 |

### 🔄 Compatibility

| Version | Status |
|---|---|
| VISE 0.9.7 with VODKA 0.9.2 | ✅ Tested in game |
| VISE 0.9.1 | 🟡 Version 1.0.0 was tested in game. Later versions were only loaded outside the game |
| VISE 0.8.0, 0.9.0, 0.9.5 | 🟡 Not tested in game |
| Newer VISE versions | 🟡 Should work as long as the plugin interface stays at version 1 |
| Other VODKA versions | 🟡 Should work: the mod calls no VODKA function directly |

The mod does not hook DirectX. It was tested in game with XeSS frame generation ×2 turned on.

## 📥 Installation

1. Download `VI-Speedometer-1.1.2.zip` from the [Releases](https://github.com/Litchy88/VI-Speedometer/releases) section.
2. Close the game and VODKA completely.
3. Extract the archive and copy the `plugins` folder into your main VODKA directory, next to `vodka.exe`.
4. Launch the game and press **End**.

Your file should be at `plugins/VI_Speedometer.asi`.

## 🎮 Controls

| Key | Action |
|---|---|
| **End** | Open / close the menu |
| **Up / Down** | Select a setting |
| **Left / Right** | Change it (hold to go faster) |
| **Enter** | Confirm |
| **Backspace** or **Esc** | Close the menu |

### Moving the Speedometer

1. Select **Move the speedometer** and press **Enter**.
2. Move the mouse, or use the arrow keys or the D-pad.
3. Press **Enter** (**Cross** / **A**) to confirm, or **Esc** (**Circle** / **B**) to cancel.

The game's keyboard controls are blocked while the menu is open, so stop your vehicle first. The camera may still turn while you move the speedometer with the mouse. With Atlas Menu, the game is paused during the placement.

## 💾 Settings File

Settings are stored in `plugins/VI_Speedometer.ini`. Everything can be changed from the menu. To start over, use **Default settings** in the menu, or delete this file while the game is closed.

## 🧪 Testing

Played on the developer's PC at 2560×1440. Version 1.0.0 and earlier were played with VODKA 0.9.0, VISE 0.9.1 and XeSS ×2:

- **Version 1.1.2:** several sessions with VODKA 0.9.2 and VISE 0.9.7, on foot and in vehicles, with no error in the log. Placement with a controller was only tested outside the game.
- **Version 1.1.1:** a short session with VODKA 0.9.2 and VISE 0.9.7: driving, the pause menu, the map, and one placement from Atlas Menu, with no error in the log.
- **Version 1.0.0:** a session of about 9 minutes with the Horizon theme and two placements, with no speedometer error in the log. Drawing took 0.79 ms on average over 1,000 draws (20.84 ms at worst), on its own thread.
- **Version 0.8.0:** themes, menu and mouse placement.
- **English texts:** checked with automated tests and rendered images only.

The automated tests run the mod against a simulated game, at resolutions from 720p to 4K and ultrawide. They do not replace real gameplay testing, so feedback is welcome.

## ⚠️ Known Limitations

- Use borderless or windowed mode. The speedometer is a separate transparent window, so it may not appear in exclusive fullscreen.
- For the same reason, some recording tools may not capture it in "game capture" mode. Try display capture instead.
- It may stay visible over cutscenes when you are in a vehicle.
- Leonida Atlas 1.1.2 and older do not tell the speedometer that the map is open, so it stays visible over the map.
- Its own menu needs a keyboard: a controller only works while you move the speedometer. To change the settings with a controller, use Atlas Menu.
- DualShock 4, Xbox controllers and Bluetooth were not tested on real hardware.
- With VISE 0.8.0, the game may still react to the keys used in the menu.
- Engine RPM relies on a game function identified for build 1.0.2.1. A game update may require a new version of the mod.

## 💬 Join our Discord Community

Questions, ideas or bugs? Join us on [Discord](https://discord.gg/y5n4WAd8M)!

## 🐛 Bug Reports

Please open an [Issue](https://github.com/Litchy88/VI-Speedometer/issues) with:

- Your VI Speedometer, VODKA and VISE versions.
- Your resolution, and whether frame generation is on.
- Other installed mods.
- What happened, and how to reproduce it.
- The `[VI_Speedometer]` lines from `vise.log`. Copy the file before restarting the game, because it is erased at every launch.

Please remove personal information from your logs before uploading them.

## 🗑️ Uninstallation

Close the game and VODKA, then delete `plugins/VI_Speedometer.asi` and `plugins/VI_Speedometer.ini`.

Do not delete the entire `plugins` directory, as other mods depend on it.

## 🛠️ Source Code

The full source is in `src`. See [BUILD.md](BUILD.md) to compile it and run the tests.

## 🤝 Credits

- **Litchy** — VI Speedometer project, design and in-game testing.
- **Claude (Anthropic)** — Programming assistance.
- **VISE developers** — Modding framework and the speedometer behind the Original theme (MIT).
- **VODKA developers** — Runtime and game compatibility.

Original code is under the [MIT license](LICENSE). Third-party licenses are in [CREDITS.txt](CREDITS.txt).

## 📜 Disclaimer

VI Speedometer is an unofficial, community-created project. It is not affiliated with, endorsed by or sponsored by Rockstar Games or Take-Two Interactive. It contains no game files. All trademarks belong to their respective owners.

This project is intended for single-player use.

## ❤️ Support

If you enjoy the mod, consider leaving a ⭐ on the repository. You may also like [Leonida Atlas](https://github.com/Litchy88/Leonida-Atlas), an interactive in-game map, and [VI Ringtones](https://github.com/Litchy88/VI-Ringtones), custom phone ringtones.

**Enjoy the ride! 🏁🌴**
