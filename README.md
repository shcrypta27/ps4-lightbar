<p align="center">
  <img src="assets/icon0.png" alt="Lightbar Studio Logo" width="160" />
</p>

<h1 align="center">Lightbar Studio PRX</h1>

<p align="center">
  <strong>GoldHEN Plugin & In-Game Overlay for DualShock 4 Lightbar Customization</strong>
</p>

---

## Overview

**Lightbar Studio PRX** (`lightbar_custom.prx`) is a lightweight GoldHEN plugin for jailbroken PlayStation 4 consoles. It hooks into the controller lightbar system to override the default system color and apply custom static colors or dynamic RGB effects—even while in-game—via a built-in on-screen overlay.

## Features

- **In-Game Overlay** — Adjust your DualShock 4 lightbar color and effects on the fly without leaving your game.
- **Dynamic Lighting Effects** — Switch between static RGB values and animated lighting modes.
- **Persistent Override** — Hooks `scePadSetLightBar` to prevent games or the PS4 system from resetting your custom color.
- **Lightweight PRX** — Low memory footprint designed for GoldHEN's plugin loader.

## Installation

1. Download the latest `lightbar_custom.prx` from the **Releases** or **Actions** tab.
2. Connect to your jailbroken PS4 via FTP (or use PS4-Xplorer) and copy `lightbar_custom.prx` to:
   ```text
   /data/GoldHEN/plugins/
   ```
3. Open `/data/GoldHEN/plugins.ini` and add the following line under `[default]` (or under a specific Title ID):
   ```ini
   /data/GoldHEN/plugins/lightbar_custom.prx
   ```
4. Reboot your PS4 or reload GoldHEN plugins to activate.

## Building from Source

This project is built with the [OpenOrbis PS4 Toolchain](https://github.com) and includes an automated GitHub Actions workflow (`.github/workflows/build.yml`).

```bash
cd PS4_Lightbar_Custom
export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis-PS4-Toolchain
make clean && make
```

## Credits

- **Developer:** [shcrypta27](https://github.com)
- **Toolchain & SDK:** OpenOrbis PS4 Toolchain / GoldHEN Plugin SDK
