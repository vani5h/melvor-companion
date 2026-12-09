<div align="center">

# Melvor Companion

[![Latest release](https://img.shields.io/github/v/release/vani5h/melvor-companion?label=latest%20release)](https://github.com/vani5h/melvor-companion/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/vani5h/melvor-companion/total)](https://github.com/vani5h/melvor-companion/releases)
[![MIT License](https://img.shields.io/github/license/vani5h/melvor-companion)](LICENSE)
[![Stars](https://img.shields.io/github/stars/vani5h/melvor-companion?style=flat)](https://github.com/vani5h/melvor-companion/stargazers)
[![Last commit](https://img.shields.io/github/last-commit/vani5h/melvor-companion)](https://github.com/vani5h/melvor-companion/commits/main)
[![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11-blue)](#requirements)

</div>

**A free, lightweight companion for Melvor Idle 2 on Windows.** Tuck the game into your system tray away from your screen, cut its RAM use by 90%+ while it's hidden, get a personalized GP grinding ranking built from *your own save* to maximize GP earnings, and keep an eye on your progress without staying in the game.

> Download the Windows x64 ZIP from the [latest release](https://github.com/vani5h/melvor-companion/releases/latest), extract it, and run `MelvorCompanion.exe`. The portable executable includes the C++ runtime.

> **Windows only for now.** Melvor Companion runs on Windows 10 and 11 with the Steam version of Melvor Idle 2.

> **Unofficial.** Melvor Companion is a fan-made tool. It is not affiliated with or endorsed by Games by Malcs. Melvor Idle is their trademark.

## What it does

### 1. Hide the game, cut its RAM usage.

Hide the game with one click (or **Ctrl+M**) and it keeps playing in the background with its sound muted. Turn on **Limit RAM when hidden** and Windows keeps only a small slice of the game in memory until you show it again.

<table>
  <tr>
    <td align="center" valign="bottom"><img src="docs/images/tray.png" alt="Melvor Companion in the notification area"><br><sub><b>[1]</b> In the tray</sub></td>
    <td align="center" valign="bottom"><img src="docs/images/taskbar.png" alt="Taskbar widget showing time hidden and the current activity"><br><sub><b>[2]</b> On the taskbar</sub></td>
  </tr>
</table>

Task Manager, same game and same character, before and after turning on **Limit RAM when hidden**.  

| Before: **1,939 MB** | After: **96.6 MB** |
| --- | --- |
| ![Task Manager showing Melvor Idle 2 at 1,939.0 MB](docs/images/ram-before.png) | ![Task Manager showing Melvor Idle 2 at 96.6 MB](docs/images/ram-after.png) |

CPU stayed the same (about 1.3 to 1.4%). Longer runs on Windows 11 with the game running in the background:

| | RAM the hidden game holds |
| --- | --- |
| Before (no limit) | **730 MB to 1,110 MB** |
| After, **150 MB** limit (default) | about **145 MB** |
| After, **250 MB** limit | about **245 MB**  |

The game kept running at its normal rate and kept saving every ten seconds. Showing it again may stutter for a moment while Windows loads pages back in, and the limit is lifted automatically when you show the game or exit. Results on other PCs may differ, so the **250 MB** choice is there for lower-end machines. Hover **Limit RAM when hidden** in the menu to pick **Off**, **150 MB** or **250 MB**. The option is off until you turn it on.

### 2. A GP/hr ranking built from your own character

Right-click the switch and choose **GP ranking...**. Melvor Companion reads your latest save and your installed game, then ranks the methods **you can actually do right now** by estimated net GP per hour: crafting and selling, or gathering materials.

![The Gathering tab of the GP ranking](docs/images/gp-ranking.png)

It accounts for what you have unlocked and equipped: skill levels, pets, Astrology nodes, shop upgrades, equipment sets, the Mastery Guild ranks you have reached, bait and the potions or tools you own. Hover a method for its breakdown and the boost you would get from each supported consumable you own.

Here is the same fishing method before and after buying the **+5% rare drops** shop upgrade. The ranking updates from the new save, with no setup:

| Before | After |
| --- | --- |
| ![Glowing Rift before the upgrade: 109,807 GP/h](docs/images/gp-ranking-before.png) | ![Glowing Rift after the upgrade: 111,632 GP/h](docs/images/gp-ranking-after.png) |

Rare or one-off recipes will show the total GP and how long it takes (for example "211,868 GP in 1m 10s") instead of a misleading hourly rate (10,000,000 GP/hr).

Hover the methods for additional information.

### 3. Progress at a glance

- **A glance at your progress.** Hover the icon to see how long the game has been hidden and what your character is doing, read from your latest save. The taskbar widget can show it all the time.
- **"While you were away".** When you show the game again, get a summary of the XP, levels, items, and GP you earned, as a quick notification or a **Detailed Summary** window with XP per hour.
- **Idle and death warnings.** If your character stops training while the game is hidden you get a notification and a red box on the icon. If your character dies you get a notification and a skull.
- **Goals.** A simple checklist for your plans: add, check off, rename, reorder.
- **Launch through Steam** from the tray menu, optionally hiding the game as soon as it starts.

<table>
  <tr>
    <td align="center" valign="bottom"><img src="docs/images/tray.png" alt="Melvor Companion in the notification area"><br><sub><b>[1]</b> In the tray</sub></td>
    <td align="center" valign="bottom"><img src="docs/images/taskbar.png" alt="Taskbar widget showing time hidden and the current activity"><br><sub><b>[2]</b> On the taskbar</sub></td>
  </tr>
</table>

![Detailed Summary window](docs/images/summary.png)    ![Goals window](docs/images/goals.png)

## Combat tools (work in progress)

A combat simulator and combat estimates for the GP ranking are in development and will come in a future release. The **Combat** tab in the GP ranking is a placeholder until then.

## Getting started

1. Extract the Windows x64 ZIP from the [latest release](https://github.com/vani5h/melvor-companion/releases/latest) into a folder you will keep.
2. Run it. Windows may show a SmartScreen warning because the app is new and not code-signed: choose **More info**, then **Run anyway**.
3. Look for the switch icon in the notification area by the clock. On Windows 11 new icons start hidden under the **^** arrow; drag it onto the taskbar to keep it visible.

   ![The switch icon in the notification area](docs/images/tray.png)

4. Right-click the icon for the menu. Turn on **Start with Windows** if you want it running every time you sign in.

The switch shows a mint **M** while Melvor is visible, an amber moon while it's hidden, and a gray **×** when Melvor isn't running. While hidden, a red box means your character went idle, and a red switch with a skull means your character died.

## Detailed Features

|  |  |
| --- | --- |
| Hide or show Melvor | Double-click the icon, or use **Hide game** / **Show game** in the menu |
| Use a keyboard shortcut | Turn on **Enable hotkeys** (**Ctrl+M** by default) |
| Hover the icon | Lists time hidden, character name, and current activity.  |
| Show it on taskbar | Displays useful information on taskbar, such as current activity, hidden time total, etc. |
| Hide Melvor automatically on launch | Turn on **Hide Melvor when it starts** |
| Edit goals | **Goals...**: Enter adds, Space checks off, F2 renames, drag or Ctrl+↑/↓ reorders, Delete removes (or just use your mouse)|
| Choose summaries and warnings | **Notifications** submenu |

Showing the game brings it back behind your current window, so it doesn't force the screen on it. Exiting Melvor Companion always shows the game again first.

If the companion closes unexpectedly while Melvor is hidden, reopen the companion. It recognizes the window it previously hid and shows it once, even with **Start minimized** enabled.

**Notes**

- Whatever consumable, such as bait and food, currently equipped will be considered in the GP/hr calculation. To see how your rates change with other consumables, simply equip it.
- The main rate excludes optional consumable boosts such as Rabbit Oven Mitts or skill potions. Hover to compare up to three supported items you own. Each estimate applies one item at a time and shows the boosted GP/h, estimated units used per hour, and current stock. Potion sale value is excluded from costs. Ingredients, required supplies, and other modeled consumables still count toward costs. The boosted rate applies while that stock lasts. Items with unmodeled effects or use conditions are omitted.
- Activity and summaries come from your **save file**, which Melvor writes about every ten seconds, so they can lag slightly behind the game.
- With several characters, the most recently saved one is shown.
- The **taskbar widget** may fail for specific instances. It finds space beside the notification area, shrinks to just the icon on a crowded taskbar, and falls back to the regular tray icon when there's no room. On a taskbar docked to the left or right it shows the switch alone, just above the notification area. With an auto-hiding taskbar it slides away and back with the taskbar. Multiple monitors are not well tested yet. If it fails for any reason, please let me know or open an issue.

## Possible Issues

- If MI2 stays muted while opened, manually unmute it in volume mixer

## Updating

Exit the running companion, extract the new ZIP, and run `MelvorCompanion.exe`. Existing Melvor Switch settings and goals carry over. If an older copy is still running, Melvor Companion offers to close it for you (showing the game first if it was hidden) and start the new one. Your settings and goals are kept.

To hear about new versions, turn on **Check for updates** in the menu. It asks GitHub once a day and shows **Update available** at the top of the menu.

If Melvor updates its save format, Melvor Companion checks whether it can still read it correctly. If not, the activity shows **Update needed** until a matching Melvor Companion release is out. Hiding and showing the game keeps working either way.

## Uninstalling

1. Turn off **Start with Windows** in the menu, then choose **Exit**.
2. Delete `MelvorCompanion.exe`.
3. Optional, to remove everything: delete the registry key `HKEY_CURRENT_USER\Software\Melvor Companion` (settings and goals) and the folder `%LOCALAPPDATA%\Melvor Companion` (a small log).

## Privacy

- Melvor Companion **reads** your local Melvor save files to show activity and summaries. It never changes them, never touches the game's files, and does not inject anything into the game.
- Nothing about you or your game is sent anywhere. The only network access is the optional **Check for updates**, which asks GitHub for the latest release number.
- Settings stay on your PC, in your Windows account's registry.

## Troubleshooting

- **I can't find the icon.** Check under the **^** arrow by the clock. Starting Melvor Companion again while it's running shows a notification pointing to it.
- **Nothing happens when I start it.** It's probably already running; see above.
- **"Game not detected".** Melvor Companion looks for the Steam version of Melvor Idle 2. Make sure the game is running from Steam.
- **"Activity unavailable" or "Update needed".** No save could be read yet, or the save format changed after a game update. Check for a newer Melvor Companion.
- **Something else.** Open **About Melvor Companion** in the menu and use **Open the log folder**; the log helps when reporting an issue.

## Requirements

Windows 10 or 11 (tested on Windows 11) and the Steam version of Melvor Idle 2. Windows only for now; macOS may come later.

## Building from source

### 1. Download the source for the version you want

Open the [releases page](https://github.com/vani5h/melvor-companion/releases), choose a version, and download **Source code (zip)** under **Assets**. Extract it somewhere you can easily find. Open the extracted folder that contains `CMakeLists.txt` and `src`. Copy its path from File Explorer’s address bar. This method works without Git.

### 2. Install the Windows build tools

In the Visual Studio Installer, select **Desktop development with C++**. In the installation details, make sure the **MSVC x64/x86 build tools**, a **Windows SDK**, and **C++ CMake tools for Windows** are selected. The standalone Build Tools edition is sufficient. [Microsoft’s installation guide](https://learn.microsoft.com/en-us/cpp/build/vscpp-step-0-installation)

### 3. Compile a 64-bit Release build

From the Windows Start menu, open **x64 Native Tools Command Prompt** for your Visual Studio installation. This prompt sets up the compiler and SDK for you. Change to the source folder, replacing the example path with the one you copied. Keep the quotes if the path contains spaces.

```bat
cd /d "C:\Projects\melvor-companion"
```

Run these commands in order. The first uses CMake to generate an x64 Visual Studio project in the `build` folder. The second uses MSVC to compile and link the Release executable.

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
```

### 4. Run your copy

If Melvor Companion is already running, right-click its switch icon and choose **Exit**. Run your newly built executable from the same prompt.

```bat
build\Release\MelvorCompanion.exe
```

## License

Melvor Companion is free and open source under the [MIT License](LICENSE). It includes the Brotli decoder by the Brotli Authors, also under the MIT License; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Melvor Idle is a trademark of Games by Malcs. Melvor Companion is an unofficial fan project and is not affiliated with or endorsed by them.
