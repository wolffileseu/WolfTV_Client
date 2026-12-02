# WolfTV client patch

A small engine-only patch that lets a local supervisor agent drive the
ET:Legacy client through a newline-delimited JSON protocol over a
loopback TCP socket. The default configuration is a strict no-op for
normal players.

Shipped as the **WolfTV** product (exe `wolftv.exe`). The rebrand is
user-visible only: the internal identifiers keep their historical `wtv`
naming (`cl_wtv*` cvars, `CL_WtvControl_*` functions, `cl_wtvcontrol.c`,
and every wire-protocol field name are unchanged). The only wire change
is the hello `version` value, which carries the product version string
`WolfTV <WOLFTV_VERSION>` (currently `WolfTV 1.2.0`, taken from
`cmake/ETLVersion.cmake`); the protocol `proto` number stays `1`.

### Versions

| WolfTV | Change |
|---|---|
| 1.0.0 | Rebrand, agent protocol, asset pk3, Windows Win32 release |
| 1.1.0 | New platforms: Linux x86_64, i386, aarch64 releases (+ debug-info tarballs, `wolftv-setup.sh`); hello version derived from `WOLFTV_VERSION` |
| 1.1.1 | Packages bundle the unmodified ET:Legacy 2.83.2 mod pk3 (self-contained apart from game data); remote desktop mouse fix (`in_wtvMouseMode`, `in_wtvMouseDebug`) |
| 1.2.0 | Engine rebased on the ET:Legacy **v2.86.2** release (merge, see "Upstream base and upgrade procedure"); bundles the 2.86.2 mod pk3; ET_VERSION now `ET Legacy 2.86-dirty ...`; remaining user-facing ET:Legacy dialog/error texts rebranded; `com_motd` defaults to 0, default player name `WolfTV` |

Release notes per version live in `wolftv/release-notes/<version>.md`; the
release job publishes that file (a generic text if it is missing).

## Cvars

All cvars are registered with `CVAR_INIT` so a remote server cannot
change them via `systeminfo`.

| Cvar             | Default | Purpose                                                          |
|------------------|---------|------------------------------------------------------------------|
| `cl_wtvPort`     | `0`     | TCP port on `127.0.0.1`. `0` disables the feature entirely.      |
| `cl_wtvToken`    | `""`    | Optional shared secret. When set, the agent must include a matching `token` in its hello before `exec` commands are honoured. |
| `cl_wtvTitle`    | `""`    | If non-empty, used as the SDL window title instead of the default. Useful for OBS window capture with multiple concurrent instances. |
| `cl_wtvFallback` | `1`     | If enabled, the fallback director takes over after 60 seconds of no agent contact. |
| `cl_wtvFbMin`    | `120`   | Lower bound (seconds) for the director `follownext` cadence.     |
| `cl_wtvFbMax`    | `300`   | Upper bound (seconds) for the director `follownext` cadence.     |

### Continuous demo recording cvars

These are registered `CVAR_ARCHIVE` (they persist and can be changed at
runtime) but every code path they drive is gated behind `cl_wtvPort > 0`,
so they are completely inert for normal players.

| Cvar             | Default    | Purpose                                                       |
|------------------|------------|---------------------------------------------------------------|
| `cl_wtvDemo`     | `0`        | `1` enables continuous, gap-free segmented recording while `CA_ACTIVE`. |
| `cl_wtvDemoSecs` | `120`      | Segment length in seconds (floored to 5).                     |
| `cl_wtvDemoDir`  | `wtvdemos` | Sub-directory under `fs_homepath/fs_game` where segments are written. |
| `cl_wtvDemoKeep` | `10`       | Ring size: only the newest N segments are kept on disk.       |

## Wire protocol

Newline-delimited JSON, one object per line, on `127.0.0.1:<cl_wtvPort>`.
The engine listens; the agent connects. Only one agent may be attached
at a time; a new incoming connection replaces the previous one.

### Client -> Agent (events)

On agent connect, immediately:

```json
{"ev":"hello","proto":1,"version":"WolfTV 1.2.0","caps":["exec","status","query","action","demo"]}
```

Every 5 seconds and on any state transition:

```json
{"ev":"status","state":"<state>","server":"<host:port>","map":"<map>",
 "following":"<name or empty>","following_slot":<int>,"fps":<int>,"percent":<int>}
```

`<state>` is exactly one of `connecting`, `downloading`, `loading`,
`active`, `disconnected`. While downloading, a `file` field carries the
download name and `percent` is the download progress.

`following_slot` is the client slot (`ps.clientNum`) currently being
followed when the snapshot player state has the `PMF_FOLLOW` flag set, or
`-1` for a free camera or when no valid snapshot is available (only read
when `cls.state == CA_ACTIVE` and `cl.snap.valid`).

On a new gamestate:

```json
{"ev":"mapchange","map":"<mapname>"}
```

On disconnect (with a reason when the server supplied one):

```json
{"ev":"disconnect","reason":"<text>"}
```

In reply to a `query` command (see below):

```json
{"ev":"reply","id":7,"slots_reliable":true,"players":[{"slot":22,"name":"^1Foo","team":1}]}
```

`id` echoes the value from the request. Each player carries a `slot`
(the **absolute client number**, matching the server's own client IDs and
the argument to `follow`/`follownext`), the raw `name` (colour codes kept,
JSON-escaped), and `team` (1 = axis, 2 = allies, 3 = spectator). The list
is capped at `MAX_CLIENTS` entries and omits empty/disconnected slots.

The slot is anchored absolutely rather than counted as an offset within the
block of occupied configstrings — otherwise empty low client slots would
shift every reported number (a server with its first 4 slots empty reported
real client 22 as 18, real 16 as 12). Anchoring works by locating the local
player's own configstring in the block (matching its name against the `name`
cvar, colour codes stripped, case-insensitive) and deriving the block base
from the engine's own `clc.clientNum`. If the local player's entry cannot be
found, the reply falls back to block-relative offsets and sets
`"slots_reliable":false` so the agent knows the numbers may be shifted;
otherwise it is `true`.

All string fields are JSON-escaped (quotes, backslashes, control chars).

### Action events (`"ev":"action"`)

One JSON line per notable game event, newline-terminated, fire-and-forget
(dropped if no agent is connected). Every action carries an `svtime`
field: `cl.snap.serverTime` (int ms) when `cls.state == CA_ACTIVE &&
cl.snap.valid`, otherwise the last known server time. This is the **same
server-time base** used to name demo segments (below), so the agent can
map "action at svtime X" onto "segment S, offset (X − seg_start_svtime)".

```json
{"ev":"action","kind":"kill","svtime":1200500,"attacker":"^1Foo","attacker_slot":5,"victim":"^7Bar","victim_slot":9,"mod":8,"weapon":"mp40"}
{"ev":"action","kind":"selfkill","svtime":1200800,"victim":"^7Bar","victim_slot":9,"mod":33,"weapon":"falling"}
{"ev":"action","kind":"objective_taken","text":"You picked up the objective!","svtime":1200345}
{"ev":"action","kind":"revive","medic":"Doc","text":"[lon]You have been revived by [lof]Doc^7!","svtime":1201000}
{"ev":"action","kind":"round_start","map":"oasis","svtime":1200000}
```

`kind` is one of: `kill`, `selfkill`, `teamkill`, `spawn`, `death`,
`revive`, `dynamite_plant`, `dynamite_defuse`, `dynamite_explode`,
`objective_taken`, `objective_return`, `objective_secured`, `checkpoint`,
`construction`, `round_start`, `round_end`, `other`. Optional extracted
fields (`attacker`, `victim`, `medic`, `target`, `who`, `map`) are
included only when known; the full raw notify text (colour codes kept)
always rides along in `text` so the agent can re-classify. Extracted
names are best-effort and colour-stripped; the authoritative text is
`text`.

**Where these come from — and their limits.** The engine cannot see
cgame's obituary/objective formatting, so — exactly like the server-side
Tracker keys on `Kill:` / `ws ` log lines — the client sniffs the reliable
server-command stream engine-side in `CL_GetServerCommand`
(`CL_WtvControl_ServerCommand`, read-only, never mutates the tokenizer).
The richest engine-visible notify channel is the reliable **`cp`** (center
print) and **`cpm`** (popup) commands: the game sends objective, dynamite,
construction, revive and "Killed by" text through them
(`trap_SendServerCommand(ent, "cp \"…\"")`). Those are the verbs keyed on.
The text is colour-stripped, `[lon]`/`[lof]`/`[lc]` localization markers
are removed, then classified by keyword; anything meaningful but
unclassifiable is emitted as `kind:"other"` with the raw text.

`round_start` is emitted from the frame loop on the first active frame of
each new map (independent of `cp`/`cpm`).

#### Kills — sourced from snapshot entity events

**Kills are NOT in the reliable command stream on the client** — they
arrive as `EV_OBITUARY` *entity events* inside snapshots (what cgame reads
in `CG_Obituary`). So the engine reads the same snapshot entities directly
in `CL_WtvControl_OnSnapshot`, called from `CL_ParseSnapshot` once
`cl.snap` becomes current. This is authoritative and needs no cgame
changes (`cl.snap` / `entityState_t` are engine data). It supersedes the
old keyword guessing: the `cp "Killed by X"` text is no longer classified
as a kill (it falls through to `other`).

Each obituary is a temp entity with `eType == ET_EVENTS + EV_OBITUARY`;
the field mapping mirrors `CG_Obituary`:

| entityState field | meaning                                   |
|-------------------|-------------------------------------------|
| `otherEntityNum`  | victim client number (absolute slot)      |
| `otherEntityNum2` | attacker client number (or world if OOR)  |
| `eventParm`       | means of death (`MOD_*`)                  |

Emitted as:

- `kind:"kill"` with `attacker`/`attacker_slot`, `victim`/`victim_slot`,
  `mod` (numeric `MOD_*`) and, when mapped, a short `weapon` string.
- `kind:"selfkill"` when `attacker == victim` (suicide) or the attacker is
  the world entity (`ENTITYNUM_WORLD`, out of client range); the attacker
  fields are omitted.

`attacker_slot`/`victim_slot` are the **absolute client numbers** carried
by the event itself. Names are resolved from the gamestate configstrings
using the same clc.clientNum-anchored absolute-slot base as query-players
(raw colour codes, JSON-escaped). `weapon` is a compact `MOD_*`→string
mapping (enum-name based, so it survives `MOD_*` reordering); `mod` is
always sent as the authoritative numeric fallback. `teamkill` is left for
the agent to derive from slots + teams. **Bot flags are not emitted**: the
player configstring carries no bot marker, so `attacker_bot`/`victim_bot`
cannot be determined engine-side without fabricating them.

De-duplication: an event entity persists across a few snapshots, so a
per-entity-number "already fired" guard (mirroring cgame's
`centity_t.previousEvent`) emits each obituary exactly once and re-arms
when that entity number is no longer an obituary event in the snapshot.
The guard is cleared on map change / disconnect.

The `cp`/`cpm` classifier is still used for everything else (objectives,
dynamite, construction, revive, round_end) and deliberately over-reports
(`other` fallback) rather than dropping events the agent might want.

### Demo timeline events (`"ev":"demo"`)

Emitted when a recording segment starts and stops so the agent has a
timeline that lines up with the `action` `svtime` values:

```json
{"ev":"demo","state":"start","file":"wtv_oasis_1200000.dm_84",
 "path":"wtvdemos/wtv_oasis_1200000.dm_84","map":"oasis","seg_start_svtime":1200000}
{"ev":"demo","state":"stop","file":"wtv_oasis_1200000.dm_84",
 "path":"wtvdemos/wtv_oasis_1200000.dm_84","seg_start_svtime":1200000,"seg_end_svtime":1320000}
```

`file` is the segment basename; `path` is relative to `fs_homepath/fs_game`
so the agent can resolve the file on disk. See **Continuous demo
recording** below for the naming and ring rules.

### Agent -> Client (commands)

```json
{"cmd":"hello","proto":1}
{"cmd":"hello","proto":1,"token":"<secret>"}
{"cmd":"exec","line":"<console line>"}
{"cmd":"query","id":7,"what":"players"}
```

`hello` is authorisation only: when `cl_wtvToken` is set, the agent must
include a matching `token` before `exec` will be executed. `query`
requests read-only state and is answered with a single `reply` line; it
is gated by the same authorisation as `exec`. The only `what` currently
supported is `players`, sourced by scanning the gamestate configstrings
for player info strings (mod-independent: any string starting with `n\`
that carries a `\t\` team field), so it does not depend on a hardcoded
`CS_PLAYERS` index. `exec` lines
are appended to the console via `Cbuf_AddText`; lines starting with
`follow ` are additionally tracked to populate the status `following`
field. Unknown keys and unknown command names are ignored silently for
forward compatibility. Lines longer than 1024 bytes are dropped.

## Fallback director

If `cl_wtvFallback` is `1` and no agent has been seen for at least 60
seconds, the director takes over while `cls.state == CA_ACTIVE`:

1. Five seconds after entering the map, send `team s` once.
2. Every random(`cl_wtvFbMin` .. `cl_wtvFbMax`) seconds, send
   `follownext` via `CL_AddReliableCommand`.
3. Reset on any transition out of `CA_ACTIVE`.

## Continuous demo recording

When `cl_wtvDemo` is `1` and `cls.state == CA_ACTIVE`, the client records
the game into fixed-length demo segments with **no gaps** between them,
driven from `CL_WtvControl_Frame` → `WTV_DemoFrame`:

1. On entering a map (valid gamestate, first active frame) recording of
   segment 1 begins.
2. Every `cl_wtvDemoSecs` seconds the current segment is rolled over
   **atomically within one frame**: the current demo is stopped and the
   next started in the same `WTV_DemoRoll` call, so there is no
   lost-frame gap between consecutive segments. The engine's own
   `CL_Record` / `CL_StopRecord_f` are driven directly (not via `Cbuf`)
   to keep the rollover synchronous.
3. On map change or disconnect the current segment is stopped cleanly;
   recording resumes on the next map with a fresh server-time base.

### Segment naming

```
<cl_wtvDemoDir>/wtv_<mapname>_<segStartSvTime>.<demoext>
```

e.g. `wtvdemos/wtv_oasis_1200000.dm_84`. The map name is sanitised to
`[A-Za-z0-9_-]`. `<demoext>` is derived from `DEMOEXT` + `PROTOCOL_VERSION`
at runtime (`dm_84` for protocol 84), not hardcoded. Encoding
`segStartSvTime` in the name lets the agent seek: an action at `svtime X`
lives in the segment whose `seg_start_svtime` is the greatest value not
exceeding `X`, at offset `X − seg_start_svtime` ms.

### Ring

After each start/stop the directory is pruned to the newest
`cl_wtvDemoKeep` segments. Segments are ordered by the `svtime` encoded in
their filename (largest = newest) and the rest are deleted via `FS_Delete`.
Because the svtime resets per map, ordering is exact within a map/session;
if this matters across many map changes the agent should reconcile using
the `demo` start/stop events it received.

Recording runs independently of an attached agent — the `demo` pipeline
announcements are simply dropped when nobody is listening, but the files
are still written and the ring maintained.

## Hooks (all marked `/* Wolffiles TV */`)

- `src/client/client.h` — prototypes for the new public functions.
- `src/client/cl_main.c`
  - `CL_Init` — `CL_WtvControl_Init()` (cvars + listen socket).
  - `CL_Frame` — `CL_WtvControl_Frame(); CL_WtvDirector_Frame();`.
  - `CL_Shutdown` — `CL_WtvControl_Shutdown()`.
  - `CL_Disconnect` — emits the disconnect event.
- `src/client/cl_parse.c`
  - `CL_ParseGamestate` — emits the mapchange event.
  - `CL_ParseSnapshot` — one `CL_WtvControl_OnSnapshot()` call once
    `cl.snap` becomes current, to read obituary entity events into `kill`
    actions.
  - server `disconnect` command — forwards the reason.
- `src/client/cl_cgame.c`
  - `CL_GetServerCommand` — one `CL_WtvControl_ServerCommand()` call after
    the command is tokenized, to sniff the reliable stream for `action`
    events. Read-only; it never mutates the tokenizer.
- `src/client/cl_wtvcontrol.c`
  - `CL_WtvControl_Frame` — `WTV_DemoFrame()` drives continuous recording.
  - `CL_WtvControl_OnMapChange` / `CL_WtvControl_OnDisconnect` — stop the
    active segment and re-arm `round_start`.
- `src/sdl/sdl_glimp.c`
  - `SDL_CreateWindow` — uses `cl_wtvTitle` when non-empty.
- `src/sdl/sdl_input.c` (remote desktop mouse, see above)
  - `IN_Init` — registers `in_wtvMouseMode` / `in_wtvMouseDebug`, logs the mode.
  - `IN_ActivateMouse` / `IN_DeactivateMouse` — absolute mode setup / cursor restore.
  - `IN_ProcessEvents` (`SDL_MOUSEMOTION`) — statistics, absolute deltas.
  - `IN_Frame` — `IN_WtvMouseFrame()` (auto switch, debug log).

## Remote desktop mouse (`in_wtvMouseMode`, `in_wtvMouseDebug`)

Under remote desktops (xrdp, VNC, Windows RDP) the pointer is an absolute
device and SDL's relative mouse mode often delivers no motion at all: the
system cursor vanishes and the menus do not react. The ET UI only receives
deltas (`SE_MOUSE` -> `CL_MouseEvent` -> `UI_MOUSE_EVENT`) and draws its own
cursor, so the engine (`src/sdl/sdl_input.c`) can feed it from absolute
positions instead. Like the autoupdater change this is a deliberate exception
to the "behind `cl_wtvPort > 0`" rule: it is for interactive use and applies to
every launch. `in_wtvMouseMode 0` restores the exact upstream behaviour.

| Cvar | Default | Purpose |
|---|---|---|
| `in_wtvMouseMode` | `2` | `0` upstream relative mouse, `1` absolute mouse in menus/UI, `2` auto (`CVAR_ARCHIVE`) |
| `in_wtvMouseDebug` | `0` | `1` logs mouse statistics once per second (`CVAR_TEMP`) |

- **Absolute mode** is used only in cursor contexts (`KEYCATCH_UI`,
  `KEYCATCH_CGAME`). There SDL relative mode and the window grab are off, the
  absolute `SDL_MOUSEMOTION` x/y become deltas (y corrected for the widescreen
  ratio so the UI cursor stays under the pointer), the UI cursor is homed to
  the pointer on every (re)entry, and the system cursor is hidden only while it
  is over the window. Leaving the window or losing focus shows the system
  cursor again; nothing is warped. In-game mouselook (no catcher) always uses
  the upstream relative path in every mode.
- **Auto** (`2`) chooses absolute at startup when `XRDP_SESSION` or
  `VNCDESKTOP` is set or Windows reports `SM_REMOTESESSION`. Otherwise it
  starts upstream-relative and switches to absolute once, if relative mode
  delivers no motion for 2 s in a cursor context while the window has focus
  and the pointer position (`SDL_GetGlobalMouseState`) keeps changing.
- Startup log: `WolfTV mouse: in_wtvMouseMode <n> -> ...` with the reason;
  a runtime switch logs `... switching to absolute mouse in menus/UI: ...`.
- `in_wtvMouseDebug 1` prints once per second:
  `wtvmouse: motion events N, xrel sum X, yrel sum Y, last abs x,y | mode
  relative|absolute|inactive (in_wtvMouseMode n[, auto->absolute]) | SDL
  relative r, grab g | focus input i mouse m | catcher 0x..`.

Note: with `in_mouse 1` upstream forces `SDL_HINT_MOUSE_RELATIVE_MODE_WARP`
to `0` with override priority, so the `SDL_MOUSE_RELATIVE_MODE_WARP`
environment variable has no effect; `in_mouse 2` selects warp mode.

## Upstream autoupdater disabled

`FEATURE_AUTOUPDATE` defaults to `OFF` (`CMakeLists.txt`). This is a
deliberate exception to the "everything behind `cl_wtvPort > 0`" rule:
the change is at build level and applies to every launch, agent or not.

Reason: the upstream updater would download upstream ET:Legacy files,
install them into the WolfTV install (`fs_basepath`) and restart
`wolftv.exe`; and when the update server reports "update available"
without a package, the popup's YES button opens etlegacy.com and quits
the client. Neither is acceptable for an unattended 24/7 client.

With the feature off, no `getUpdateInfo` request is sent, the popup,
"(UPDATE AVAILABLE)" console tag and loading-screen notice never appear,
and the `update` console command is a no-op. MOTD (`com_motd`) is a
separate request and is unaffected. `update.c` itself is unchanged.

Re-checked for v2.86.2: the release adds no new update or notification path.
`com_updateavailable` is only set by `Com_UpdateInfoPacket`, which returns
early because the update server address is never resolved without
`FEATURE_AUTOUPDATE` (it stays `NA_BAD`), so neither the engine console nor
the legacy mod UI can show "update available".

## WolfTV defaults: no MOTD, player name

- `com_motd` defaults to `0` (`src/qcommon/common.c`; upstream `1`): the
  client sends no `getmotd` request to `motd.etlegacy.com` and the legacy main
  menu shows no upstream message of the day. `+set com_motd 1` restores it.
- The `name` cvar defaults to `WolfTV` (`src/client/cl_cvars.c`; upstream
  `DEFAULT_NAME` "ETLegacyPlayer", which stays unchanged in `q_shared.h`).
  `name` is archived, so existing profiles keep their name.

Both apply to every launch (build-level defaults, not behind `cl_wtvPort`).

## Upstream base and upgrade procedure

| | |
|---|---|
| Upstream release | ET:Legacy **v2.86.2**, commit `fdb40f8706b4e5081bf721cdc5726b2791a6e1f9` |
| Previous base | upstream master `a72a9bf9a` (626 commits after v2.83.2), WolfTV 1.0.0 - 1.1.1 |
| Method | `git merge` of the release commit (published `wtv:` hashes are never rewritten) |

Upstream tags are **never** fetched or pushed: a `v*` tag in the repo would
make `git describe` (`cmake/ETLVersion.cmake`) succeed and change ET_VERSION,
the protocol-visible version string. `git tag -l 'v*'` must stay empty.

To move to a newer release `vX.Y.Z`:

1. Branch off `wolffiles-tv` (the branch is the backup):
   `git switch -c wtv-upgrade-etl-X.Y.Z wolffiles-tv`
2. Fetch only the release commit, without tags, into a non-tag ref:
   ```
   git remote add upstream https://github.com/etlegacy/etlegacy.git   # once
   git config remote.upstream.tagOpt --no-tags                          # once
   git fetch --no-tags upstream refs/tags/vX.Y.Z:refs/upstream-release/vX.Y.Z
   git tag -l 'v*'          # must print nothing
   ```
3. Review before merging: `git merge-tree --write-tree --name-only HEAD
   'refs/upstream-release/vX.Y.Z^{commit}'` lists conflicts; diff the base
   against the release for `src/qcommon/update.c`, `cl_console.c`,
   `cl_cvars.c`, MOTD in `cl_main.c`, `sdl_input.c`, `cl_main.c`/`cl_parse.c`/
   `cl_cgame.c`, `version.c/.h`, `ETLVersion.cmake`, `win_resource.rc`, CMake
   options, and grep for new update/notification paths.
4. Merge: `git merge --no-ff 'refs/upstream-release/vX.Y.Z^{commit}'` with a
   `wtv:` message; resolve conflicts keeping upstream behaviour plus the wtv
   code. Check that the WolfTV delta survived: the `+`/`-` lines of
   `git diff <old-base> wolffiles-tv` and `git diff <release> HEAD` should
   match apart from intended changes.
5. CI pins: set `ETL_BASE_VERSION` and the `ETL_MOD_*` URL/zip/pk3 names and
   both SHA-256 values in `.github/workflows/wolftv-client.yml` (compare the
   zip hash with the checksum on etlegacy.com/download). ET_VERSION becomes
   `ET Legacy <major>.<minor>-dirty <cpu> <date>`, checked by every build job.
6. Bump `WOLFTV_VERSION`, update this file, `README.md` and
   `wolftv/release-notes/<version>.md`; build locally and run
   `./wolftv.x86_64 --version`; push the branch and run the workflow
   (`gh workflow run wolftv-client.yml --ref <branch>`).

## Asset pk3 (`wolftv_assets.pk3`)

`cmake/WolfTVAssets.cmake` (client builds only, target `wolftv_pk3`) packs
the tracked folder `wolftv/assets/` plus a generated `wolftv/version.txt`
(`WolfTV <WOLFTV_VERSION>`, from `cmake/wolftv_version.txt.in`) into:

- build: `build-wolftv/legacy/wolftv_assets.pk3`
- install: `<moddir>/legacy/wolftv_assets.pk3`

The file list is collected at build time by `cmake/WolfTVPackAssets.cmake`,
which re-packs only when files or their content changed (SHA1 signature),
so adding or removing an asset takes effect in the same build.

It must sit in the `legacy/` mod folder, never next to the exe: the
filesystem only scans game folders, `legacy/` paks take precedence over
`etmain/`, and within a folder the alphabetically later name wins, so
`wolftv_assets.pk3` beats `legacy_*.pk3`.

The name is fixed on purpose. pk3s are ordered by `FS_PathCmp`, a plain
character compare, so versioned names would sort `wolftv_1.0.10` before
`wolftv_1.0.9` and an old pk3 would win; leftover versions would also stay
loaded. The version lives inside the pk3 (`wolftv/version.txt`).

Limitation: on `sv_pure 1` servers the pk3 is not on the server's pak list
and is ignored (`FS_PakIsPure`), so its content only applies in the main
menu and on non-pure servers.

Rules for content: images and shaders only, never `.menu`/`.cfg` files or
binaries (see `wolftv/assets/README.md`). The WolfTV agent's PK3 cleanup
must exclude `legacy/wolftv_assets.pk3`.

## CI and releases

`.github/workflows/wolftv-client.yml` (jobs: `meta`, `windows`, `linux` x3,
`setup-script`, `release`). The upstream ET:Legacy workflows live unchanged
in `.github/workflows-upstream-disabled/` and never run.

- **windows**: `windows-2022`, MSVC, Win32, same commands as the local build
  (`cmake -B build-wolftv -A Win32`, `cmake --build build-wolftv --config Release`).
- **linux** (matrix `x86_64`, `i386`, `aarch64`): built with `docker run`
  inside the upstream ET:Legacy release images, pinned by tag:
  `etlegacy/lnx-build:20240201125503` (CentOS 7, glibc 2.17, multilib;
  x86_64 with `-DCROSS_COMPILE32=OFF`, i386 with `-DCROSS_COMPILE32=ON` and
  `CC="gcc -m32"`) and `etlegacy/lnx-aarch64-build:20240206123350`
  (Debian 11, cross toolchain `cmake/Toolchain-cross-aarch64-linux.cmake`).
  The org has no arm64 runners (free plan), so aarch64 is cross-compiled
  like upstream and its `--version` is run under qemu-user (best effort;
  the version check itself uses `strings`). The bundled-lib build dir is
  cached per arch on branch builds; tags always build clean.
- **setup-script**: runs `wolftv-setup.sh --check` for the x86_64 and i386
  tarballs in Ubuntu, Debian, Fedora, Arch and openSUSE containers.
- **release** (tags only): one GitHub Release with all assets.

Outputs (push: artifacts kept 30 days; tag `wolftv-X.Y.Z`: release assets):

| Asset | Content |
|---|---|
| `WolfTV-X.Y.Z-win-x86.zip` | `wolftv.exe`, `legacy/legacy_v2.86.2.pk3`, `legacy/wolftv_assets.pk3`, `COPYING.txt`, `README-WolfTV.txt` |
| `wolftv.pdb` | Windows debug symbols |
| `WolfTV-X.Y.Z-linux-<arch>.tar.gz` | `wolftv.<arch>` (stripped), `legacy/legacy_v2.86.2.pk3`, `legacy/wolftv_assets.pk3`, `COPYING.txt`, `README-WolfTV.txt`, `wolftv-setup.sh` (755) |
| `WolfTV-X.Y.Z-linux-<arch>-debug.tar.gz` | `wolftv.<arch>.debug` (debug info) |

Linux binaries are shipped stripped (`objcopy --strip-all`). The debug info
is split off first (`objcopy --only-keep-debug`) and linked back by name and
CRC (`--add-gnu-debuglink=wolftv.<arch>.debug`), the Linux counterpart of
`wolftv.pdb`: put `wolftv.<arch>.debug` next to the binary (or into the
debugger's debug-file-directory) and gdb picks it up automatically. Keep the
file name; the link stores it.

Release matrix (the client loads the mod's cgame/ui for its own architecture):

| Build | Runs these mods |
|---|---|
| Windows `win-x86` | all mods (32-bit, like ET 2.60b) |
| Linux `i386` | all mods, including 32-bit-only ones; needs 32-bit libraries on x86_64 hosts (`wolftv-setup.sh`) |
| Linux `x86_64` | only mods that ship x86_64 binaries (legacy, etjump, etrun, nitmod, ...) |
| Linux `aarch64` | only mods that ship aarch64 binaries (legacy) |

Every build job fails if the WolfTV banner is wrong, if the ET_VERSION
string (sent as `etVersion` userinfo and server info `version`) is not
`ET Legacy <major>.<minor>-dirty <cpu> <date>` (`win-x86`, `linux-x86_64`,
`linux-i386`, `linux-aarch64`), if autoupdate is enabled, or if the
package holds anything else than listed above (no DLLs / shared libs). The
`meta` job rejects annotated tags and tags that differ from `WOLFTV_VERSION`.

### Bundled ET:Legacy mod pk3

`BUILD_MOD` is off, so the client build produces no `legacy` mod; without it
a fresh install stops with "VM_Create on ui failed". Every package therefore
ships the **unmodified** official ET:Legacy 2.86.2 mod pk3 (GPLv3) next to
`wolftv_assets.pk3`:

| | |
|---|---|
| Source | `etlegacy-mod-v2.86.2.zip` from etlegacy.com, `https://www.etlegacy.com/download/file/797` (63,280,602 bytes) |
| Archive SHA-256 | `f5b268f64c989c0060bb944649fbeee7be6d0b0c38b66b209cb362ad1dade741` (matches the checksum published on etlegacy.com/download) |
| `legacy_v2.86.2.pk3` SHA-256 | `5cf7dceefa33a0551e401c9ea6a4dc6baaa15d641ac37a182b11cdeab26f9e46` (34,337,984 bytes) |
| UI/cgame inside | `ui_mp_x86.dll`/`cgame_mp_x86.dll`, `ui.mp.{i386,x86_64,aarch64}.so`/`cgame.mp.*.so` (plus x64, macOS, Android) |

The `mod-pk3` CI job downloads it once from the pinned URL, fails on any hash
mismatch, extracts the pk3 unchanged and hands it to all build jobs. Each
package job re-checks the hash of the pk3 inside the finished package and that
the pk3 holds the ui/cgame binaries for its platform. On linux x86_64 and i386
a smoke test (`misc/wolftv/ci-smoke.sh`, ubuntu container, Xvfb + Mesa
llvmpipe, placeholder `etmain/pak0.pk3`, no game data) must log
`Initializing legacy ui`, and a control run without the mod pk3 must fail with
`VM_Create on ui`.

The engine loads every pk3 in `legacy/` whatever its name; only the disabled
autoupdater builds a `legacy_<version>.pk3` name, so the `2.86-dirty` version
string does not affect which mod pk3 is used. The mod sees the engine as
`ETLEGACY_VERSION_INT` 286020000 (2.86.2). Game data (`pak0.pk3`-`pak2.pk3`)
is **not** included and must be copied from an original Wolfenstein: Enemy
Territory installation into `etmain/`.

Since 1.2.0 engine and bundled mod are the same ET:Legacy release (v2.86.2),
so the mod's cgame/ui match the engine exactly. CI pins that release as
`ETL_BASE_VERSION` and fails if `VERSION.txt` or `ETL_MOD_PK3` disagree.

### Linux runtime libraries (`wolftv-setup.sh`)

`misc/wolftv/wolftv-setup.sh` ships in every Linux tarball. It finds the
`wolftv.<arch>` next to it, detects the distro family (apt, dnf, pacman,
zypper; anything else: it lists the missing libraries and exits) and checks
the binary's `NEEDED` libraries plus those SDL loads at runtime (X11, ALSA /
PulseAudio). For `i386` on x86_64 it also checks the 32-bit loader/libc and
the 32-bit mesa OpenGL driver, and on Debian/Ubuntu adds
`dpkg --add-architecture i386` to the plan; with an NVIDIA driver it points
to the vendor's 32-bit GL package instead of installing it. It prints the
exact commands and installs only after `y` (sudo only for that step;
non-interactive runs install nothing). `--check` reports only. Re-running is
safe: only missing packages are installed.

Release builds emit `wolftv.pdb` (`/Zi`, `/DEBUG /OPT:REF /OPT:ICF`,
`/PDBALTPATH:%_PDB%`, see `cmake/ETLBuildClient.cmake`). Keep the pdb under
that name; the exe references it by name.

### Tags must be lightweight

`cmake/ETLVersion.cmake` runs `git describe` without `--match`. Lightweight
tags are ignored by it, but an annotated tag of any name (also
`wolftv-1.0.0`) would replace `2.86-dirty` in ET_VERSION and change the
protocol-visible version string. CI rejects annotated tags and deletes all
tags from its checkout before configuring. Locally: never create annotated
tags (`git tag -a`/`-s`) in this repo and do not fetch upstream `v*` tags.

### Release process

1. Bump `set(WOLFTV_VERSION "X.Y.Z")` in `cmake/ETLVersion.cmake`.
2. Commit (`wtv: release X.Y.Z`) and push `wolffiles-tv`; wait for the
   branch build to pass.
3. Create a **lightweight** tag on that commit: `git tag wolftv-X.Y.Z`.
4. Push the tag: `git push wolftv wolftv-X.Y.Z`. CI builds and publishes the
   release.

## Smoke tests (localhost, no game server needed)

1. `./etl +set cl_wtvPort 8790`
2. From another shell:
   ```
   nc 127.0.0.1 8790
   ```
   You should immediately see a `{"ev":"hello",...}` line, followed by a
   `{"ev":"status",...}` line every 5 seconds.
3. Send an exec:
   ```
   printf '{"cmd":"exec","line":"echo WTV_OK"}\n' | nc 127.0.0.1 8790
   ```
   `WTV_OK` should appear in the game console.
4. A connect attempt from another host must fail — the listen socket is
   bound strictly to `127.0.0.1`, and non-loopback peers are refused on
   `accept()`.

### Action / demo unit harness

`cl_wtvcontrol.c` is also exercised off-target by a loopback harness that
compiles the real source with real `q_shared.c` and stubbed engine
symbols. It feeds synthetic `cp` reliable commands and asserts the emitted
`action` JSON (kind / svtime / extracted names / escaping); synthesizes
snapshots carrying an `EV_OBITUARY` entity and asserts exactly one
`kill`/`selfkill` action with correct slots, names, weapon and svtime,
including the dedup (same event across two snapshots fires once) and the
re-arm; and asserts the demo segment filename (svtime encoding), the
`demo` start/stop pipeline lines, the atomic rollover, and the
ring-deletion logic. The live `CL_Record` path (which needs real game
data) is verified on the Windows box; here it is compile-checked and
statically reviewed.

## Build

The repo defaults produce the WolfTV single-exe client build:
`BUILD_SERVER=OFF`, `BUILD_MOD=OFF`, `RENDERER_DYNAMIC=OFF` (renderer
linked statically into `wolftv.exe`, no renderer DLL) and
`FEATURE_AUTOUPDATE=OFF`. A plain configure is enough.

Windows (Developer PowerShell for VS):

```
cmake -B build-wolftv
cmake --build build-wolftv --config Release
```

Output: `build-wolftv/wolftv.exe`.

Linux:

```
cmake -B build -DCROSS_COMPILE32=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build --target etl -j
```

CMake caches options: an existing build dir keeps its old values, so
either configure a fresh dir or pass the four options explicitly with
`-D...=OFF`. `easybuild.sh` / `easybuild.bat` and `app/build.gradle`
pass their own `-D` values and are not WolfTV build entry points.

Sources under `src/client/*.c` are `FILE(GLOB)`-ed by
`cmake/ETLSources.cmake`, so `cl_wtvcontrol.c` and `cl_wtvdirector.c`
are picked up automatically after a reconfigure.
