<div align="center">

<img src="wolftv/branding/logo.png" alt="WolfTV - Powered by Wolffiles.eu" width="560">

### The broadcast client for Wolfenstein: Enemy Territory

[![Build](https://github.com/wolffileseu/WolfTV_Client/actions/workflows/wolftv-client.yml/badge.svg?branch=wolffiles-tv)](https://github.com/wolffileseu/WolfTV_Client/actions/workflows/wolftv-client.yml)
[![Release](https://img.shields.io/github/v/release/wolffileseu/WolfTV_Client?label=release&color=dc3c28)](https://github.com/wolffileseu/WolfTV_Client/releases/latest)
[![Based on ET: Legacy 2.86.2](https://img.shields.io/badge/based%20on-ET%3A%20Legacy%202.86.2-555)](https://github.com/etlegacy/etlegacy)
[![License: GPLv3](https://img.shields.io/badge/license-GPLv3-blue)](COPYING.txt)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20x86__64%20%7C%20i386%20%7C%20aarch64-2b2b2b)

**[Download](https://github.com/wolffileseu/WolfTV_Client/releases/latest)** ·
**[Wolffiles.eu](https://wolffiles.eu)** ·
**[Technical docs](docs/PATCHES-WTV.md)** ·
**[Release notes](wolftv/release-notes/)**

</div>

---

WolfTV is the spectator and broadcast client behind **Wolffiles.eu WolfTV**. It is a fork of the
[ET: Legacy](https://github.com/etlegacy/etlegacy) client that a local agent can drive: it joins
servers, follows the action, records gap-free demos and reports what happens in the game. You can
also run it as a normal ET client with its own look.

<p align="center">
  <img src="docs/images/wolftv-main-menu.png" alt="WolfTV main menu" width="820">
</p>
<p align="center">
  <a href="https://wolffileseu.github.io/WolfTV/assets/shots/stream.webp"><img src="https://wolffileseu.github.io/WolfTV/assets/shots/stream.webp" alt="WolfTV on air: the client as the camera, with a second instance as picture in picture" width="820"></a><br>
  <sub>On air: the client is the camera (spectator), the agent adds the overlay and a second angle as picture in picture.</sub>
</p>

## ✨ Highlights

| | |
|---|---|
| 📡 **Agent control** | A local JSON-over-TCP channel (`127.0.0.1` only, optional token) lets the WolfTV agent query the game, run commands and receive live events. Since 1.6.0 the agent hands every instance a secret pipe token, so no other local program can drive the client. It is completely off for normal players (`cl_wtvPort 0`). |
| 🧹 **Clean picture** | Since 1.7.0 the mod's spectator lines ("Following ...", "Press L to open Limbo Menu ...", "SPECTATOR"; since 1.7.3 also "Deploying in ...", "Cannot vote as Spectator", warmup "Press F3 to start", checked against ETPub, ETPro, silEnT, N!tmod, Jaymod and NoQuarter) are hidden for every mod — the overlay names the player on air. Since 1.7.4 the warmup countdown under the follow line stays, and ETPro's team flag above it goes too. `cl_wtvHideSpecText 0` shows them again. |
| 💀 **Kills on every mod** | Since 1.7.2 the camera learns each mod's kill event by itself (silEnT, N!tmod, ETPro, NoQuarter, Jaymod, ...) and remembers it, so kill highlights and replays work on every server, not only on the ET:Legacy mod. Since 1.7.4 team kills are marked, team switches are not counted as deaths, weapon names also come on ET 2.60 and ETPub servers, and the killing bullet can no longer be mistaken for the kill event. |
| 🎯 **TrueCombat:Elite** | Since 1.7.1 the cameras also work on TC:E servers (32-bit builds, TC:E's game modules are 32-bit): kills reach the agent and TC:E's spectator lines ("Spectating", "Press L to open Deploy Menu") are hidden too. |
| 🎯 **Action events** | Kills, revives, dynamite, objectives, constructions and round start/end are reported live with the server time, so the director can cut to where the fight is and find the moment in the demo. |
| 🎬 **Gap-free demo recording** | Continuous, segmented `dm_84` recording with no gap between segments, invisible on the stream. The newest segments are kept on disk as a ring. |
| ⏪ **Instant replays** | The agent can replay any highlight from the recorded demos on a second WolfTV instance (`wtvdemo`), then cut back to live. |
| 💬 **Chat bridge** | In-game chat is forwarded to the agent, which mirrors it to the WolfTV panel and Twitch — and says web and Twitch messages back into the game. Since 1.7.4 also on ETPro, with umlauts and `=`/`%` readable on N!tmod, ETPro and ET:Legacy, team chat without its `[lof](name) (location)` decoration, private messages marked so they never reach the stream, and TV-server viewers named right. |
| 🎥 **Fallback director** | If the agent goes quiet, the client keeps spectating on its own and follows other players at random intervals. Since 1.7.4 it follows someone 3 s after joining and within 5 s whenever it is left in free cam. |
| 🖥️ **Remote desktop friendly** | The menu mouse switches to absolute mode by itself under RDP, xrdp and VNC. |
| 🐺 **WolfTV look everywhere** | WolfTV splash, window icon, main and Esc menus, WolfTV credits and changelog, plus a *Powered by Wolffiles.eu* overlay on every connect and loading screen. Server menus cannot replace it. |
| 🔒 **Pure client** | No built-in server, no ET: Legacy auto-updater and no message-of-the-day request. |
| 🤝 **Compatible** | Same engine as ET: Legacy 2.86.2: original ET 2.60b servers, the Legacy mod and the usual mods all work. |

## 📦 Install

1. Download the package for your system from the
   **[latest release](https://github.com/wolffileseu/WolfTV_Client/releases/latest)**:

   | System | Package |
   |---|---|
   | Windows | `WolfTV-<version>-win-x86.zip` |
   | Linux 64-bit | `WolfTV-<version>-linux-x86_64.tar.gz` |
   | Linux 32-bit (runs every mod) | `WolfTV-<version>-linux-i386.tar.gz` |
   | Linux ARM 64-bit | `WolfTV-<version>-linux-aarch64.tar.gz` |

2. Unpack it into a folder of its own.
3. Copy **`pak0.pk3`, `pak1.pk3` and `pak2.pk3`** from an original Wolfenstein: Enemy Territory
   installation into `etmain/`. The game data is not included and must never be committed here.
4. Start **`wolftv.exe`** (Windows) or **`./wolftv.x86_64`**, `./wolftv.i386` or `./wolftv.aarch64` (Linux).
   On Linux, `./wolftv-setup.sh --check` lists any missing system libraries, and `./wolftv-setup.sh`
   installs them.

<details>
<summary><b>What is in the package?</b></summary>

```
wolftv(.exe)                  the client
legacy/legacy_v2.86.2.pk3     unmodified ET: Legacy 2.86.2 mod (GPLv3)
legacy/wolftv_assets.pk3      WolfTV assets
legacy/ui/*.menu              WolfTV menus
COPYING.txt                   GPLv3 license
README-WolfTV.txt             short install notes
wolftv-setup.sh               Linux only: system library check/installer
```
</details>

> **Agent config:** the WolfTV agent starts the client by executable name (`et_path` /
> `et_exe_name`). It must point to `wolftv.exe`. An agent still configured for `etl.exe`
> will not find the client.

## ⚙️ Settings

All WolfTV settings start with `cl_wtv`. Normal players never need to change them.

| Cvar | Default | What it does |
|---|---|---|
| `cl_wtvPort` | `0` | Agent control port on `127.0.0.1`. `0` turns the agent channel off. |
| `cl_wtvToken` | *(empty)* | Optional shared secret for the agent. Agent v1.12.6+ sets one by itself through the environment (`WOLFTV_PIPE_TOKEN`): then only the agent can drive the client. |
| `cl_wtvTitle` | *(empty)* | Custom window title, handy for OBS window capture. |
| `cl_wtvFallback` | `1` | Fallback director when the agent is silent for 60 seconds. |
| `cl_wtvDemo` | `0` | Continuous demo recording (`cl_wtvDemoSecs`, `cl_wtvDemoKeep`). |
| `cl_wtvDemoPath` | `wtvdemos` | Demo folder under the homepath, one sub-folder per mod. Must match the agent's `replay_demo_dir`. |
| `cl_wtvIdentity` | `1` | `1`: servers see `WolfTV <version>`. `0`: they see the original ET: Legacy identity. |
| `cl_wtvBranding` | `1` | WolfTV overlay on the connect and loading screens. |
| `cl_wtvEtkey` | *(empty)* | Own etkey file (e.g. `etkey-a2`, command line only), so several WolfTV clients can share one folder on the same server — used for the agent's camera angles. |
| `cl_wtvHideSpecText` | `1` | Hides the mod's spectator lines ("Following ...", "Deploying in ...", "Press L to open Limbo Menu ...", "SPECTATOR", "Cannot vote as Spectator"; on TC:E "Spectating", "Press L to open Deploy Menu") in the picture; the stream overlay shows the player on air. Works for any mod; `2` logs what the filter reads. |
| `cl_wtvStealth` | `0` | Windows, windowed: `1` keeps the camera window out of the way while OBS still captures it -- no taskbar button, always behind other windows, restored at once when minimized (a minimized window is not drawn, OBS would show black), full frame rate without focus. Capture with Window Capture "Windows 10 (1903 and up)" or Game Capture. Since 1.7.5. |
| `cl_wtvObitType` | `0` | Event type of kill messages (obituaries). `0` = automatic: known for the ET:Legacy mod and TrueCombat:Elite, learned on every other mod (after three deaths, with a clear lead over every other event type). A number forces a type, `-1` always learns. |
| `cl_wtvObitLearned` | `""` | Kill event types the camera has learned, per mod (`gamename:type`, e.g. `nq:123`); kept across restarts. Clear it to learn again. |
| `in_wtvMouseMode` | `2` | Menu mouse: `2` automatic, `1` always absolute, `0` stock. |

The full reference, including the agent wire protocol, is in **[docs/PATCHES-WTV.md](docs/PATCHES-WTV.md)**.

## 🛠️ Building

WolfTV builds like ET: Legacy (see [Compile and install](#compile-and-install) below). The
WolfTV defaults are already set in CMake:

```sh
git clone https://github.com/wolffileseu/WolfTV_Client.git
cd WolfTV_Client
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Releases are built by GitHub Actions ([`wolftv-client.yml`](.github/workflows/wolftv-client.yml)).
Branch: `wolffiles-tv`, release tags: `wolftv-X.Y.Z`. The process is in the technical docs.

## ❤️ Credits & license

WolfTV is built on the excellent work of the **[ET: Legacy team](https://www.etlegacy.com)**, on
**Wolfenstein: Enemy Territory** by Splash Damage and id Software, released under the GPLv3, and
on the ET community. WolfTV is licensed under the **GNU GPL v3**, like ET: Legacy. All original
copyright and license notices are kept: see [COPYING.txt](COPYING.txt) and the license section
below. The `wtv:` commits are the WolfTV changes. Everything else is upstream ET: Legacy.

<div align="center">
<img src="wolftv/branding/powered.png" alt="Powered by Wolffiles.eu" width="320">
</div>

---

<details>
<summary><b>For developers: what differs from upstream ET: Legacy</b></summary>

* The client binary is **`wolftv` / `wolftv.exe`** (upstream: `etl` / `etl.exe`). The window title is
  "WolfTV", and the banner/console show `WolfTV 1.7.5 (based on ET:Legacy, GPLv3)`.
* Engine contracts are unchanged: `etmain`, `legacy` and other `fs_game` dirs, pk3 names, cvar names
  and the homepath still use the ET: Legacy names. Servers see the client as `WolfTV <ver> <platform> <date>`
  (`cl_wtvIdentity 0` restores the upstream `ET Legacy ...` identity).
* Pure client: there is no built-in server (`map`/`devmap` do not exist; `WOLFTV_CLIENT_ONLY`). The server info
  cvars old mods read (`protocol`, `sv_hostname`, ...) are still registered, so NoQuarter and co. load.
* WolfTV branding (`wolftv/branding/`): the images are compiled into the client. It covers the splash,
  the window/exe icon, the legacy menus (`legacy/ui/*.menu`) and the connect/loading overlay
  (`cl_wtvBranding`), plus WolfTV credits and changelog pages (in-game changelog: `wolftv/changelog/`,
  menu generated by `misc/wolftv/make-changelog-menu.py`).
* Packages include the unmodified ET: Legacy 2.86.2 mod pk3 (`legacy/legacy_v2.86.2.pk3`, GPLv3).
</details>

<br>

<div align="center"><sub>The original ET: Legacy README follows. It still applies to the engine.</sub></div>


ET: Legacy [![CI](https://github.com/etlegacy/etlegacy/actions/workflows/ci.yml/badge.svg?branch=master)](https://github.com/etlegacy/etlegacy/actions/workflows/ci.yml?query=branch%3Amaster) [![ETLBuild](https://github.com/etlegacy/etlegacy/actions/workflows/build.yml/badge.svg?branch=master)](https://github.com/etlegacy/etlegacy/actions/workflows/build.yml) [![etlegacy](https://snapcraft.io/etlegacy/badge.svg)](https://snapcraft.io/etlegacy)  [![Analysis status](https://scan.coverity.com/projects/1160/badge.svg)](https://scan.coverity.com/projects/1160)  
[![chat](https://img.shields.io/discord/260750790203932672.svg?logo=discord)](https://discord.gg/UBAZFys)
==========

*A second breath of life for Wolfenstein: Enemy Territory*

* Website: [https://www.etlegacy.com](https://www.etlegacy.com)
* Downloads: [https://www.etlegacy.com/download](https://www.etlegacy.com/download)
* Wiki/FAQ: [https://github.com/etlegacy/etlegacy/wiki](https://github.com/etlegacy/etlegacy/wiki)
* Development: [https://github.com/etlegacy/etlegacy](https://github.com/etlegacy/etlegacy)
* Assets Repository: [https://drive.google.com](https://drive.google.com/drive/folders/0Bw7Yu-pqzcSaLXEtVEVjZF82UEU?resourcekey=0-QYA6QCoHTcUQdnDm8-z0AQ&usp=sharing)
* Documentation: [https://etlegacy.readthedocs.io/](https://etlegacy.readthedocs.io/)
* Lua API: [https://etlegacy-lua-docs.readthedocs.io](https://etlegacy-lua-docs.readthedocs.io)
* Translation: [https://app.transifex.com/etlegacy/etlegacy](https://app.transifex.com/etlegacy/etlegacy)
* Contact: [#etlegacy](https://web.libera.chat/?channels=#etlegacy) on irc.libera.chat and [etlegacy/#etlegacy](https://discordapp.com/channels/260750790203932672/346956915814957067) on Discord.
* SignPath: [etlegacy](https://signpath.org/projects/etlegacy/) on SignPath

## INTRODUCTION

ET: Legacy is an open source project based on the code of [Wolfenstein: Enemy Territory](https://www.splashdamage.com/games/wolfenstein-enemy-territory/) which [was released](https://www.splashdamage.com/news/wolfenstein-enemy-territory-goes-open-source/) in 2010 under the terms of the GPLv3.

There are two aspects to this project:

* An updated game engine, **ET: Legacy**, which aims to fix bugs and security exploits, remove old dependencies, add useful features and modernize its graphics while still remaining compatible with ET 2.60b and as many of its mods as possible.
* A new mod, **Legacy**, which aims to add many useful features and improvements while staying close to the original gameplay, as well as being lightweight and extensible through Lua scripts.

For more information consult our [wiki](https://github.com/etlegacy/etlegacy/wiki).

## CONTRIBUTING

See [CONTRIBUTING](CONTRIBUTING.md).

## SECURITY POLICY

See [SECURITY](SECURITY.md).

## CERTIFICATE SIGNING

ET: Legacy Windows installers are now signed thanks to [SignPath Foundation](https://signpath.org/)

## GENERAL NOTES

### Game data

Wolfenstein: Enemy Territory is a free release, and can be downloaded from [Splash Damage](https://www.splashdamage.com/games/wolfenstein-enemy-territory/).

This source release contains only the engine and mod code but not any game data,
which is still covered by the original EULA and must be obeyed as usual.

In order to run ET: Legacy you will need to copy the original *pak0.pk3* assets file
to the etmain folder. In addition, third party mods might also require the *pak1.pk3*
and *pak2.pk3* assets files.


### Compatibility with Enemy Territory 2.60b

ET: Legacy remains compatible with the ET 2.60b version as much as possible.

Please note that ET: Legacy is *not* compatible with PunkBuster enabled servers.
ET: Legacy clients also cannot connect to servers running the ETPro mod.


### Linux 64 bit

Please remember that 64 bit ET: Legacy clients can only connect to servers running
mods providing a 64 bit version. You will be able to play 32 bit-only mods only if
you compile ET: Legacy on a 32 bit system or cross-compile it for 32 bit architecture
on a 64 bit system.

At the moment, only the ETrun, ETJump, N!tmod and Legacy mods are available in 64 bit version, while all other
existing mods are available in 32 bit only version. Read more on the [Compatible mods](https://github.com/etlegacy/etlegacy/wiki/Compatible-Mods) wiki page.

In case you are a running a 64 bit system, you probably might want to use the
**bundled libraries** which are located in a separate *etlegacy-libs* repository and
can be automatically downloaded using the `git submodule` command. See the next
section for more details.


## DEPENDENCIES

Required:
* **CMake** (compile-time only)
* **OpenGL**
* **GLEW**
* **SDL**
* **ZLib**
* **MiniZip**
* **libjpeg-turbo** or **libjpeg**

Optional, enabled by default:
* **libcurl**
* **WolfSSL** or **OpenSSL**
* **Lua**
* **Ogg Vorbis**
* **Theora**
* **Freetype**
* **libpng**
* **SQLite**
* **OpenAL**

Grab info about current lib versions from our [Libs Changelog](https://github.com/etlegacy/etlegacy/wiki/Libs-Changelog) wiki page.

To get the latest source code install [git](https://git-scm.com/) and
clone our repository hosted at [Github.com](https://github.com/etlegacy/etlegacy):

```sh
$ git clone git@github.com:etlegacy/etlegacy.git
```

If the required dependencies are not installed on your system run:

```sh
$ git submodule init
$ git submodule update
```

This downloads the essential dependencies into the `libs/`directory. You can choose
whether to use bundled libraries instead of the system ones by changing the
`BUNDLED_LIBS` variable in the CMakeList.txt configuration file. You can then select
which bundled libraries to use by toggling the respective `BUNDLED_XXX` variable.


## COMPILE AND INSTALL

To install the binaries system-wide, you need to compile ET: Legacy with hardcoded
`fs_basepath`.

The following variables can be adjusted in CMake:

  * **`INSTALL_DEFAULT_BASEDIR`**: sets default `fs_basepath`, i.e. where etl and etlded
    executables look for data files. In most cases it is `CMAKE_INSTALL_PREFIX`+`INSTALL_DEFAULT_MODDIR`.
    Defaults to empty value, because we want `fs_basepath` to be the current working directory
    when not installing the game system-wide.

  * (optional) **`INSTALL_DEFAULT_BINDIR`**: Location for executables. Appended to `CMAKE_INSTALL_PREFIX`.
    Defaults to `bin`.

  * (optional) **`INSTALL_DEFAULT_SHAREDIR`**: Location for shared data. Appended to `CMAKE_INSTALL_PREFIX`.
    Defaults to `share`.

  * (optional) **`INSTALL_DEFAULT_MODDIR`**: Location for libraries and paks. Appended to `CMAKE_INSTALL_PREFIX`.
    Defaults to `lib/etlegacy` and then `legacy` is appended to it.

  * (optional) **`DOCDIR`**: Location for documentation. Defaults to `INSTALL_DEFAULT_SHAREDIR/doc/etlegacy`.

### Linux

Install required dependencies.

* option A: **easybuild**

In terminal, run one of the following:

```sh
$ ./easybuild.sh        # for compiling a 32 bit version or
$ ./easybuild.sh -64    # for compiling a 64 bit version
```

ET: Legacy will be installed in `~/etlegacy`.

* option B: **command line**

In terminal, run:

```sh
$ mkdir build && cd build && cmake ..
```

To compile, run:

```sh
$ make
```

If you wish to install ET: Legacy system-wide, run:

```sh
$ make install
```

Be sure to set the CMake variables (see above) beforehand.


**NOTES:**

  * Even if you have a 64 bit linux distribution which provides 32 bit versions of all
  the required libraries, you might also need the development libraries (-devel packages)
  installed on your system.

  * In order to compile the jpeg-turbo library properly you will need the **nasm** assembler.

  * On some systems, CMake might have trouble locating 32-bit libraries and tries to use 64-bit ones when building 32-bit. This can be fixed by setting the following enviromental variables before running CMake (note: running easybuild takes care of this for you)

```sh
$ export CC="gcc -m32"
$ export CXX="g++ -m32"

# or simply run cmake with
$ CC="gcc -m32" CXX="g++ -m32" cmake ..
```

  * If you are using X11 and experience:
    * missing sound ( `SDL_Init( SDL_INIT_AUDIO )... FAILED (dsp: No such audio device)` in console):
      * install  `libpulse-dev` (PulseAudio) or `libasound2-dev` (ALSA) package and rebuild the project.
    * weird mouse acceleration input: 
      * install `libxi-dev` package and rebuild the project.


### Crosscompiling on Linux with MinGW-w64

In terminal, run:

```sh
$ mkdir build && cd build
$ cmake -DCMAKE_TOOLCHAIN_FILE=../cmake/Toolchain-cross-mingw-linux.cmake ..
$ make
```

By default, MinGW name is set to **`i686-w64-mingw32`**. You may have to change it in
`cmake/Toolchain-cross-mingw-linux.cmake` depending on how it is called on your system.


### Windows

Install:

  1. [Visual Studio Community](https://visualstudio.microsoft.com/) with the _Desktop Development with C++_ workload
  2. [CMake](https://cmake.org/) and make sure it is added to your system PATH

* option A: **easybuild**

    1. run easybuild.bat

ET: Legacy will be installed in `My Documents\ETLegacy-Build`.

* option B: **Visual Studio**

    1. create a `build` directory inside the directory which contains ET: Legacy sources
    2. open *Visual Studio Command Prompt* in the Start menu
    3. change directory with `cd` to the newly created build directory

In the command prompt, run:

```sh
$ cmake -G "NMake Makefiles" -DBUNDLED_LIBS=YES .. && nmake
```

or

```sh
$ cmake -G "Visual Studio 16" -A Win32 -DBUNDLED_LIBS=YES .. # Visual Studio 2019
# or "Visual Studio 17" for Visual Studio 2022
```

and open the resulting project in Visual Studio.


**NOTES:**

  * If compilation of bundled libraries is aborted for any reason, you will probably need to clean the
  libs directory and start over. This can be done by executing `git clean -df && git reset --hard HEAD`
  inside `libs/` directory.

  * If the build fails during libcurl compilation because of missing *sed* utility, download it from
  [GnuWin](http://gnuwin32.sourceforge.net/packages/sed.htm) and place it into your system path or
  copy it into `MSVC/VC/bin`. It also comes with Git and can be placed into your system path
  automatically if you select that option during Git installation.


### macOS

Install:

1. Xcode:
 * At least a recent Version of Xcode Command Line Tools (Terminal -> `xcode-select --install`)
 * or a complete Xcode IDE (through App Store or https://developer.apple.com/xcode/downloads/)
2. Homebrew (https://brew.sh/)

Then brew the following packages in the terminal app:

```sh
# all compilation tools needed
$ brew install cmake autoconf nasm automake libtool

# Libraries if you do not wish to compile and use the provided sources (BUNDLED_LIBS)
$ brew install glew sdl2 minizip jpeg-turbo curl lua libogg libvorbis theora freetype libpng sqlite openal-soft
```

Alternative way to install the dependencies is to run
```sh
$ brew bundle
$ brew bundle --file=misc/macos/libs.Brewfile
```

Depending on what brew version you're using (mostly older ones), you have to specify `brew install --universal` to get both 32bit and 64bit libs. If it throws an error, just use the command listed above. Although your system curl library supports both architectures, you also need to install its headers.

* option A: **easybuild**

There are many flags and options provided by easybuild.sh. The ET: Legacy version you can compile depends on the used macOS version.

If you're running **up to macOS 10.14 (Mojave)**, use one the following flags in Terminal.app:

```sh
$ ./easybuild.sh        # for compiling a 32 bit version or
$ ./easybuild.sh -64    # for compiling a 64 bit version
```

This will put an 'etlegacy' folder with the selected arch into your user folder.

With **macOS 10.15 (Catalina) and above**, your only option is to compile and run a 64 bit client. Therefore you need to use the following flags:

```sh
$ ./easybuild.sh -64 --osx=10.15    #watch out for the double dash at --osx !
```

Take a look into easybuild.sh for more information and further options/flags.

* option B: **command line**

In terminal, run:

```sh
$ mkdir build && cd build && cmake ..
```

Look into easybuild.sh for all available CMake options.

To compile, run:

```sh
$ make
```

If you wish to install ET: Legacy system-wide, run:

```sh
$ make install
```

Be sure to set the CMake variables (see above) beforehand.


**NOTES**:

  * In the legacy mod folder, the cgame_mac and ui_mac files are redundant since they are in the 
  mod .pk3 and will be extracted at runtime, so you can delete those. The client is named "ET Legacy.app"
  (and can safely be renamed), while the dedicated server is just a command-line binary named "etlded".


### Raspberry Pi / Others that run on aarch64 architecture

ET: Legacy supports both OpenGL and OpenGL ES.

**Required Devices**

RPI 4+ (64bit Operating System) or any that runs aarch64 arch

**Required dependencies**

```sh
$ sudo apt-get install build-essential libfreeimage-dev libopenal-dev libpango1.0-dev libsndfile-dev libudev-dev \
libasound2-dev libjpeg8-dev libwebp-dev automake libgl1-mesa-glx libjpeg62-turbo libogg0 libopenal1 libvorbis0a \
libvorbisfile3 zlib1g libraspberrypi0 libraspberrypi-bin libraspberrypi-dev libx11-dev libglew-dev libegl1-mesa-dev \
nasm autoconf git cmake zip gcc g++ libtool libxrandr-dev x11proto-randr-dev
```

**Pi 4+ install instructions**

The OpenGL driver used is the Fake KMS driver and currently both OpenGL and GLES are ran within an X11 session.
If you want to switch between OpenGL and GLES when installing ET: Legacy on the Pi 4, simply set the `FEATURE_RENDERER_GLES` flag to 0
or 1 under the `RPI` section within the `easybuild.sh` script and run `./easybuild.sh -RPI -j4`.

**Others**

If you want to switch between OpenGL and GLES when installing ET: Legacy, simply set the `FEATURE_RENDERER_GLES` flag to 0
or 1 under the `RPI` section within the `easybuild.sh` script and run `./easybuild.sh -RPI -j4`.

### Snap Store/Snapcraft

To install ET Legacy using Snap Store/Snapcraft follow instructions in: 
[etlegacy-snap repo](https://github.com/etlegacy/etlegacy-snap)

## LICENSE

### ET: Legacy

Wolfenstein: Enemy Territory GPL Source Code
Copyright (C) 1999-2010 id Software LLC, a ZeniMax Media company.

OpenWolf GPL Source Code
Copyright (C) 2011 Dusan Jocic

XreaL GPL Source Code (renderer2)
Copyright (C) 2010-2011 Robert Beckebans

Quake3e GPL Source Code
Copyright (C) 2016 Eugene

ET: Legacy
Copyright (C) 2012-2024 ET:Legacy Team <mail@etlegacy.com>

  ET: Legacy is free software: you can redistribute it and/or modify it under
  the terms of the GNU General Public License as published by the Free Software
  Foundation, either version 3 of the License, or (at your option) any later
  version.

  ET: Legacy is distributed in the hope that it will be useful, but WITHOUT ANY
  WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR
  A PARTICULAR PURPOSE.  See the GNU General Public License for more details.

  You should have received a copy of the GNU General Public License along with
  ET: Legacy (see COPYING.txt). If not, see <https://www.gnu.org/licenses/>.

  ADDITIONAL TERMS:  The Wolfenstein: Enemy Territory GPL Source Code is also
  subject to certain additional terms. You should have received a copy of these
  additional terms immediately following the terms and conditions of the GNU GPL
  which accompanied the Wolf ET Source Code.  If not, please request a copy in
  writing from id Software at id Software LLC, c/o ZeniMax Media Inc., Suite 120,
  Rockville, Maryland 20850 USA.

  EXCLUDED CODE:  The code described below and contained in the Wolfenstein:
  Enemy Territory GPL Source Code release is not part of the Program covered by
  the GPL and is expressly excluded from its terms.  You are solely responsible
  for obtaining from the copyright holder a license for such code and complying
  with the applicable license terms.


### MD4 Message-Digest Algorithm

Copyright (C) 1991-1992, RSA Data Security, Inc. Created 1991. All rights reserved.

  License to copy and use this software is granted provided that it is identified
  as the "RSA Data Security, Inc. MD4 Message-Digest Algorithm" in all mater
  ial mentioning or referencing this software or this function.

  License is also granted to make and use derivative works provided that such work
  s are identified as "derived from the RSA Data Security, Inc. MD4 Message-Digest
  Algorithm" in all material mentioning or referencing the derived work.

  RSA Data Security, Inc. makes no representations concerning either the merchanta
  bility of this software or the suitability of this software for any particular p
  urpose. It is provided "as is" without express or implied warranty of any
  kind.


### MD5 Message-Digest Algorithm

The MD5 algorithm was developed by Ron Rivest. The public domain C language
implementation used in this program was written by Colin Plumb in 1993, no copyright
is claimed.

  This software is in the public domain. Permission to use, copy, modify, and
  distribute this software and its documentation for any purpose and without fee is
  hereby granted, without any conditions or restrictions. This software is provided
  "as is" without express or implied warranty.
