LIGHTBAR CUSTOMIZER - GoldHEN plugin for the DualShock 4

STATUS
  Compiles with OpenOrbis v0.5.4 and the GoldHEN Plugins SDK.
  NOT tested on a console. No kernel or firmware offsets are used.

INSTALL
  1. Copy lightbar_custom.prx to /data/GoldHEN/plugins/
  2. Add to /data/GoldHEN/plugins.ini:
       [default]
       /data/GoldHEN/plugins/lightbar_custom.prx
  3. Enable the Plugin Loader in the GoldHEN menu and start a game.

CONTROLS
  L1+R1+D-Pad Down   Open / close the menu (settings are saved on close)
  D-Pad Up/Down      Select row
  D-Pad Left/Right   Change value (hold to repeat)
  Cross              Enter the color palette / apply the preset
  Cross or Circle    Leave the color palette

LIMITATIONS
  - The overlay needs a 32-bit game framebuffer. It is not drawn for HDR
    16-bit buffers, or for tiled buffers while a PS4 Pro runs a game in
    Pro (Neo) mode. The menu then works through system notifications.
  - Controls the first (initial) user's controller only.
  - The overlay may flicker or tear in some games.

SETTINGS FILE
  /data/GoldHEN/lightbar_config.ini

BUILD (Linux, clang + lld)
  export OO_PS4_TOOLCHAIN=/path/to/OpenOrbis/PS4Toolchain
  export GOLDHEN_SDK=/path/to/GoldHEN_Plugins_SDK
  ./build.sh

LICENSE
  GPL-2.0-or-later. The tiled framebuffer addressing is derived from
  shadPS4 (https://github.com/shadps4-emu/shadPS4).
