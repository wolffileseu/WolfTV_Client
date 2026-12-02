# WolfTV branding images

Compiled into the client (`cmake/WolfTVBranding.cmake`) and served to the
renderer as `gfx/wolftv/<name>` - see "Branding" in `docs/PATCHES-WTV.md`.

| File          | Size (px)  | Alpha | Used for |
|---------------|------------|-------|----------|
| `logo.png`    | 1024 x 512 | yes   | main menu logo, first-start profile dialog |
| `badge.png`   | 512 x 128  | yes   | connect/loading overlay (top left), Esc menu |
| `powered.png` | 512 x 64   | yes   | "Powered by Wolffiles.eu": overlay (bottom right), Esc menu |
| `menu_bg.png` | 1920 x 1080| no    | menu background (`background_1` in `global.menu`) |
| `icon.png`    | 1024 x 1024| yes   | start splash, main menu Wolffiles.eu box; source of the window/exe icons |

To replace an image keep the file name and aspect ratio and rebuild. After
changing `icon.png` also run `python3 -I misc/wolftv/make-icons.py`, which
regenerates `src/sdl/sdl_wtvicon.h` (window icon) and `misc/wolftv.ico`
(Windows executable icon); commit both.

The images were created for Wolffiles.eu / WolfTV.
