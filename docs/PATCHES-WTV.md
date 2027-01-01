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
`WolfTV <WOLFTV_VERSION>` (currently `WolfTV 1.3.0`, taken from
`cmake/ETLVersion.cmake`); the protocol `proto` number stays `1`. Towards
game servers the client identifies itself as `WolfTV <ver> <cpu> <date>`
(see "Client identity (`cl_wtvIdentity`)").

### Versions

| WolfTV | Change |
|---|---|
| 1.0.0 | Rebrand, agent protocol, asset pk3, Windows Win32 release |
| 1.1.0 | New platforms: Linux x86_64, i386, aarch64 releases (+ debug-info tarballs, `wolftv-setup.sh`); hello version derived from `WOLFTV_VERSION` |
| 1.1.1 | Packages bundle the unmodified ET:Legacy 2.83.2 mod pk3 (self-contained apart from game data); remote desktop mouse fix (`in_wtvMouseMode`, `in_wtvMouseDebug`) |
| 1.2.0 | Engine rebased on the ET:Legacy **v2.86.2** release (merge, see "Upstream base and upgrade procedure"); bundles the 2.86.2 mod pk3; ET_VERSION now `ET Legacy 2.86-dirty ...` (fallback), client identity `WolfTV <ver> <cpu> <date>` (`cl_wtvIdentity`); remaining user-facing ET:Legacy dialog/error texts rebranded; `com_motd` defaults to 0, default player name `WolfTV`; pure client without built-in server (`WOLFTV_CLIENT_ONLY`); WolfTV branding: menus, connect/loading overlay (`cl_wtvBranding`), splash, window/exe icon |
| 1.2.1 | WolfTV credits and changelog pages in the legacy menus (`credits_wolftv`, `wolftv_changelog_*`, generated from `wolftv/changelog/`); continuous demo segments no longer set `cl_demorecording`/`cl_demofilename` (no "RECORDING demo ..." line from the mod on the stream) |
| 1.3.0 | Replay support for the agent: demo root `fs_homepath/<cl_wtvDemoPath>/<mod>/` (was `fs_homepath/fs_game/<cl_wtvDemoDir>/`), `mod` in `demo` events, `path` = `<mod>/<file>`, new `wtvdemo` command and cap |
| 1.4.0 | Chat bridge: `chat`/`tchat` forwarded to the agent as `"ev":"chat"` (`team`, `client`, `name`, `self`, `text`), new `chat` cap; none during demo playback |
| 1.4.1 | Pure client registers the upstream server info / system info cvars again (`protocol` 84, `sv_hostname`, ...): NoQuarter's ui raised an empty error on `protocol` <= 83 -> recursive-error exit after connecting |
| 1.6.0 | control pipe hardening: token also from the environment (`WOLFTV_PIPE_TOKEN`, set by agent v1.12.6+, not visible in the process list); with a token a new connection waits in a pending slot and replaces the agent only after a valid hello within 3 s, an unauthorised connection gets no events and a wrong token closes it; constant-time token compare; Windows listener `SO_EXCLUSIVEADDRUSE`; the tail of an oversize line is discarded; demo ring ordered by file time (not by server time, which restarts with every server) and never deletes the segment being recorded; action event buffer sized for three full fields; JSON integers clamped |
| 1.7.0 | spectator text filter `cl_wtvHideSpecText` (`cl_wtvhudfilter.c`): the mod's "Following ..." line with its icons, "Press ... Limbo Menu / follow ..." and "SPECTATOR" are dropped on the way to the renderer, for every mod (glyphs recognised from charset grid / registered fonts); `2` logs the text runs; tested with the ET:Legacy mod + NoQuarter |
| 1.7.1 | TrueCombat:Elite (`tcetest`): obituaries have eType 137 there (ET_EVENTS 62 + its EV_OBITUARY 75) -> detected from serverinfo `gamename` (`tce*`), no ET weapon name; `cl_wtvObitType` overrides the type for other non-SDK mods; text filter also drops "Spectating" and "Press ..." lines with "deploy" / "to hide"; tested with a TC:E 0.49 server (etlded i386, `libstdc++.so.5`): spectate, follow, chat, kills, demo segments, `wtvdemo` replay |
| 1.7.2 | Obituary eType per mod: mods number ET_EVENTS and EV_OBITUARY differently (ETPro ET_EVENTS 61, silEnT EV_OBITUARY 63, NoQuarter 123 in total, legacy 130, TC:E 137) -> known for gamename `legacy` and `tce*`, learned elsewhere (`WTV_ObitLearn`): candidates = new event entities (eType 32..255, victim a connected client, attacker a client or world); hit = victim's ET_PLAYER entity gets EF_DEAD / followed playerState PM_DEAD within a snapshot, or a console line (`CL_ConsolePrint` hook `CL_WtvControl_OnConsoleText`) with the victim's clean name (>= 3 chars) within 1.5 s; miss = victim seen alive a snapshot later or nothing in the window; lock after 2 hits with misses*3 < hits and one hit on a victim outside slot 0 (many events leave otherEntityNum 0; without that rule RtcwPro taught 36), drop after >= 3 misses with misses*2 > hits; cached per gamename in `cl_wtvObitLearned` (spaces and `:` of the gamename as `_`, e.g. `RtcwPro_1.4`); weapon names only on `legacy`; tested: legacy server learned 130 in free cam, NoQuarter 1.2.7 (i386) learned 123 and reused it after a restart |
| 1.7.3 | Text filter checked against the cgames of ET 2.60b, legacy, ETPub, ETPro, silEnT, N!tmod, Jaymod, NoQuarter (Wolffiles MCP workflow, every text verified twice): new line matches `Deploying in `, `Bonus Life! Deploying in`, `No more deployments this round`; new run-only matches (`WTVH_RUN`, no neighbours) `SHOUTCASTER`, `SCRIPTED CAM`, `Cannot vote as Spectator` / `Can't vote as Spectator` (whole run; legacy's `... Y:%i N:%i` panel footer stays), `Type \ready` / `Type \notready`, `Press ... to start/to unready`, `10 seconds until inactivity drop`; `SPECTATOR`/`Spectating` became run-only (the scoreboard cell took the spectator's name and ping with it); tested with a classifier harness over all audited texts + viewer texts, live on legacy (limbo countdown) |
| 1.7.4 | Mod audit (Wolffiles MCP, every finding verified): player slots anchored by name (exactly one match) or else `CS_PLAYERS` 689 (TV servers, renamed names, duplicate names), one `WTV_PlayerBase` for players/kills/chat, computed for kills only when an obituary needs it; players `"bot":true` (key `skill`); chat: ETPro `c`/`tc`/`bc`, `=XX` decoded on `nitmod`/`etpro`, legacy `\u{N}` decoded, `[lof]`/`[lon]`/`[nol]` and the team `(name) (location): ` prefix removed, `"private":true` for private messages, `"tv":true` for TV-server viewers; kills: learning counts "seen alive" as a miss first (the killing bullet's HIT_FLESH named the shooter), locks after 3 hits only with a lead of one net hit, ignores attacker ENTITYNUM_NONE; weapon names for `etmain`/`etpub` (ET 2.60 `modNames[]` + ETPub tail); `"team_kill":true`, switchteam not sent where the table names it; status `speclock` / `limbo`; demo segment restarted after an outside `stoprecord`; fallback director follows 3 s after `team s` and every 5 s in free cam; text filter: a run is one string (warmup countdown under the follow line stays), ETPro's flag after the line dropped; the `disconnected` event carries the server's refusal text (`clc.serverMessage`, e.g. "Too many connections from your IP") so the agent can block an angle on a per-IP limit |
| 1.7.5 | stealth mode `cl_wtvStealth` (`sdl_input.c` `IN_WtvStealthFrame`, Windows, windowed only, once a second): `ITaskbarList::DeleteTab` (COM loaded at run time from ole32.dll; not `WS_EX_TOOLWINDOW`, which OBS skips in its window list), `SetWindowPos(HWND_BOTTOM, SWP_NOACTIVATE)`, `ShowWindow(SW_SHOWNOACTIVATE)` when `IsIconic`; turning it off gives the taskbar button back. `common.c`: the unfocused frame limit is skipped while it is on. Built only (no Windows test yet) |
| 1.5.0 | `cl_wtvEtkey`: own etkey file per instance (command line only), hello cap `etkey` -- for the agent's camera angles sharing one homepath; fix: the start-up profile (`+set cl_profile`, `defaultprofile.dat`) is no longer reset when `cl_profile` (ROM) is registered, so settings are written to `profiles/<name>/etconfig.cfg` again instead of the shared mod-folder `etconfig.cfg`; tested on an ETLTV TV server |

Release notes per version live in `wolftv/release-notes/<version>.md`; the
release job publishes that file (a generic text if it is missing).

## Cvars

All cvars are registered with `CVAR_INIT` so a remote server cannot
change them via `systeminfo`.

| Cvar             | Default | Purpose                                                          |
|------------------|---------|------------------------------------------------------------------|
| `cl_wtvPort`     | `0`     | TCP port on `127.0.0.1`. `0` disables the feature entirely.      |
| `cl_wtvToken`    | `""`    | Optional shared secret. When set (or, since 1.6.0, when the environment variable `WOLFTV_PIPE_TOKEN` is set -- the agent's way, invisible in the process list), the agent must include a matching `token` in its hello; until then the connection gets nothing and cannot replace an authorised agent. |
| `cl_wtvTitle`    | `""`    | If non-empty, used as the SDL window title instead of the default. Useful for OBS window capture with multiple concurrent instances. |
| `cl_wtvFallback` | `1`     | If enabled, the fallback director takes over after 60 seconds of no agent contact. |
| `cl_wtvFbMin`    | `120`   | Lower bound (seconds) for the director `follownext` cadence.     |
| `cl_wtvFbMax`    | `300`   | Upper bound (seconds) for the director `follownext` cadence.     |
| `cl_wtvIdentity` | `1`     | Client identity sent to servers. `1`: `WolfTV <ver> <cpu> <date>` and 2.60b-client mode; `0`: upstream `ET Legacy <ver> <cpu> <date>`. Not archived, settable at runtime (not `CVAR_INIT`), latched per connection. See "Client identity". |
| `cl_wtvEtkey`    | `""`    | etkey file name in `etmain/` (default `etkey`), e.g. `etkey-a2`; created if missing. Command line only (`CVAR_INIT`). Must start with `etkey`, `[A-Za-z0-9._-]`, max 32 chars, else ignored. Lets several clients share a homepath without "Duplicate etkey" (agent camera angles). Hello cap `etkey`. |
| `cl_wtvHideSpecText` | `1` | Hide the mod's spectator lines ("Following <name>" with its flag/class/rank icons, "Press ... Limbo Menu / follow ...", the free camera's "SPECTATOR"; TrueCombat:Elite: "Spectating", "Press ... Deploy Menu", "Press (key) to hide") -- the stream overlay names the player on air. `0` off, `2` also prints every text run the filter reads (diagnosis). See "Spectator text filter". |
| `cl_wtvStealth` | `0` | Windows, windowed: `1` = no taskbar button, window kept behind all others, restored without focus when minimized (Windows does not draw a minimized window), no unfocused frame limit. Archived. |
| `cl_wtvObitType` | `0` | eType of obituary (kill) event entities. `0` = automatic: `ET_EVENTS + EV_OBITUARY` (130) on gamename `legacy`, 137 on TrueCombat:Elite (`tce*`), learned on every other mod (lock after 3 matched deaths with a lead of one net hit over every other type). `> 0` forces a type, `-1` always learns. Weapon names are attached only on `legacy`, `etmain` and `etpub`. |
| `cl_wtvObitLearned` | `""` | Archived cache of learned obituary eTypes, `gamename:type` separated by spaces; read when the mod changes, a type that keeps missing is removed. |
| `cl_wtvBranding` | `1`     | Draw the WolfTV badge and "Powered by Wolffiles.eu" over the connect and map loading screens (every mod). Archived. See "Branding". |

### Continuous demo recording cvars

These are registered `CVAR_ARCHIVE` (they persist and can be changed at
runtime) but every code path they drive is gated behind `cl_wtvPort > 0`,
so they are completely inert for normal players.

| Cvar             | Default    | Purpose                                                       |
|------------------|------------|---------------------------------------------------------------|
| `cl_wtvDemo`     | `0`        | `1` enables continuous, gap-free segmented recording while `CA_ACTIVE`. |
| `cl_wtvDemoSecs` | `120`      | Segment length in seconds (floored to 5).                     |
| `cl_wtvDemoPath` | `wtvdemos` | Demo root under `fs_homepath` (not under `fs_game`); segments go to `<root>/<mod>/`. Relative, `[A-Za-z0-9._-]` components separated by `/`; anything else falls back to `wtvdemos`. Must match the agent's `replay_demo_dir`. |
| `cl_wtvDemoDir`  | `""`       | Pre-1.3.0 name of the root, used only when `cl_wtvDemoPath` is empty. |
| `cl_wtvDemoKeep` | `10`       | Ring size: only the newest N segments are kept on disk.       |

## Wire protocol

Newline-delimited JSON, one object per line, on `127.0.0.1:<cl_wtvPort>`.
The engine listens; the agent connects. Only one agent may be attached
at a time; a new incoming connection replaces the previous one.

### Client -> Agent (events)

On agent connect, immediately:

```json
{"ev":"hello","proto":1,"version":"WolfTV 1.3.0","caps":["exec","status","query","action","demo","wtvdemo","chat","etkey"]}
```

Every 5 seconds and on any state transition:

```json
{"ev":"status","state":"<state>","server":"<host:port>","map":"<map>",
 "following":"<name or empty>","following_slot":<int>,"fps":<int>,"percent":<int>
 [,"speclock":<1|2|3>][,"limbo":true]}
```

`<state>` is exactly one of `connecting`, `downloading`, `loading`,
`active`, `disconnected`. While downloading, a `file` field carries the
download name and `percent` is the download progress.

`following_slot` is the client slot (`ps.clientNum`) currently being
followed when the snapshot player state has the `PMF_FOLLOW` flag set, or
`-1` for a free camera or when no valid snapshot is available (only read
when `cls.state == CA_ACTIVE` and `cl.snap.valid`).

Optional (1.7.4, absent otherwise, old agents ignore them):

- `speclock`: bitmask of the teams the server locks from spectators
  (1 = axis, 2 = allies), only while the camera floats free and only when
  > 0. Free spectators get `ps.powerups[PW_BLACKOUT]` = the locked teams and
  the cgame blacks out the picture ("The %s team is speclocked!"). Read from
  `powerups[14]` on `legacy`, `etmain` and `nitmod` (index checked in their
  enums), on `etpub` and `nq` from the cvar `ui_blackout`, the cgame's own
  copy (OSP block in their `CG_DrawFlashFade`); never on other mods. That
  copy is only written while it is 0, so there a change from one locked team
  to both shows only after the lock is lifted; the client resets it on
  disconnect, so it never carries over to the next server.
- `limbo`: the followed player is in limbo (`PMF_LIMBO` next to
  `PMF_FOLLOW`); the picture then shows the teammate he watches, so
  `following_slot` can differ from the slot the agent asked for.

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
{"ev":"reply","id":7,"slots_reliable":true,"players":[{"slot":22,"name":"^1Foo","team":1},{"slot":3,"name":"Bot","team":2,"bot":true}]}
```

`id` echoes the value from the request. Each player carries a `slot`
(the **absolute client number**, matching the server's own client IDs and
the argument to `follow`/`follownext`), the raw `name` (colour codes kept,
JSON-escaped), and `team` (1 = axis, 2 = allies, 3 = spectator). The list
is capped at `MAX_CLIENTS` entries and omits empty/disconnected slots.
`"bot":true` (1.7.4) marks a bot: ET 2.60 and its derivatives put the key
`skill` only into a bot's player configstring (the key is tested, its value
may be empty). Mods without it (ETPro, N!tmod, ET:Legacy) never mark bots.

The slot is anchored absolutely rather than counted as an offset within the
block of occupied configstrings — otherwise empty low client slots would
shift every reported number (a server with its first 4 slots empty reported
real client 22 as 18, real 16 as 12). `WTV_PlayerBase` (shared by the reply,
kill names and chat names since 1.7.4) anchors in this order:

1. exactly one player configstring carries our name (`name` cvar, colour
   codes stripped, case-insensitive) -> base = its index - `clc.clientNum`;
2. every player configstring lies in `CS_PLAYERS`..`CS_PLAYERS + 63`
   (689..752; every mod in the Wolffiles knowledge base writes player N at
   689 + N) -> base = `CS_PLAYERS`. This covers ETLTV TV servers (the TV
   viewer has no player configstring of its own), names the server renamed,
   and a second client with our name;
3. otherwise block-relative offsets with `"slots_reliable":false`.

1 and 2 give `"slots_reliable":true`. A name anchor that disagrees with
`CS_PLAYERS` (an unknown layout, e.g. TC:E) prints
`wtv: player configstrings start at N ...` once per map. Kill events compute
the base only when a snapshot holds an obituary (candidate).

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
using the same base as query-players (`WTV_PlayerBase`; raw colour codes,
JSON-escaped). `mod` is always sent as the authoritative numeric value.
`weapon` (a short name) only where the mod's enum is verified, matched on
the exact serverinfo `gamename`: `legacy` (the compiled ET:Legacy enum,
enum-name based), `etmain` and `etpub` (a literal table of ET 2.60's
`modNames[]` from `g_combat.c`, which still has ROCKET, SNOOPERSCOPE, CROSS,
GRABBER and TRIPMINE, plus ETPub's GOOMBA, POISON, FEAR, THROWN_KNIFE,
REFLECTED_FF after SWITCHTEAM). ETPro, N!tmod, Jaymod, NoQuarter, silEnT and
TC:E stay numeric.

Since 1.7.4: `"team_kill":true` on a `kill` whose attacker and victim have
the same `t` in their player configstrings (the server sends a teamkill as
an ordinary obituary). A team switch kills the player with `MOD_SWITCHTEAM`,
which the cgame never shows; where the table above names the mod
(`switchteam`) nothing is sent. Elsewhere it still arrives as a `selfkill`.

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
 "path":"legacy/wtv_oasis_1200000.dm_84","mod":"legacy","map":"oasis","seg_start_svtime":1200000}
{"ev":"demo","state":"stop","file":"wtv_oasis_1200000.dm_84",
 "path":"legacy/wtv_oasis_1200000.dm_84","mod":"legacy","seg_start_svtime":1200000,"seg_end_svtime":1320000}
```

`file` is the segment basename; `path` is `<mod>/<file>`, relative to the
demo root `fs_homepath/<cl_wtvDemoPath>`, and is exactly the argument of
`wtvdemo`; `mod` is the `fs_game` that recorded the segment (`etmain` when
`fs_game` is empty) - only that mod can play the demo back, so the agent
starts its replay instance with it. (Before 1.3.0: no `mod`, and `path` was
`wtvdemos/<file>` relative to `fs_homepath/fs_game`.)

### Chat events (`"ev":"chat"`)

Every `chat` / `tchat` reliable command the client receives is forwarded
(since 1.4.0, cap `chat`), so the agent can mirror the in-game chat to the
web panel and Twitch; since 1.7.4 also ETPro's `c` (public), `tc` (team)
and `bc` (fireteam), which carry the slot in `Argv(1)` (must be a number,
`Argc >= 3`) and the bare message in `Argv(2)`:

```json
{"ev":"chat","team":false,"client":3,"name":"^1Rambo","self":false,
 "text":"^7^1Rambo^7: ^2gg all","svtime":1234567}
```

`text` is the line as the server sent it (colour codes kept, control bytes
such as the `0x19` chat escape and newlines removed), cleaned since 1.7.4:

- `=XX` decoded on gamename `nitmod` (`=` + `[2-9A-F][0-9A-F]`, N!tmod
  encodes `%`, `=` and bytes >= 127 in every chat) and `etpro` (high digit
  0-F, CR/LF/NUL become `.`); other mods keep a typed `=3D`;
- ET:Legacy's `\u{N}` escapes (non-ASCII, `;`, `%`, `"`) decoded with
  `Q_UnescapeUnicodeInPlace`, like the legacy cgame does;
- `text` is valid UTF-8: whole UTF-8 sequences are kept (never cut at the
  length limit), every other byte >= 0x80 is taken as Latin-1 (what 2.60
  clients type) and converted;
- `[lof]`, `[lon]` and a leading `^<c>[nol]` removed, and team chat's
  `(name^7) (location): ` / `(name^7): ` prefix cut, so `text` is the bare
  message there (the agent keeps `name`).

Optional fields (absent otherwise):

- `"private":true` - a private message (ETPub/silEnT `-> ... (N recipients):`,
  ETPro `(private to '...')`, N!tmod's header with sender `-2`). The agent
  must never forward it to Twitch or the public web chat.
- `"tv":true` - a viewer line of an ETLTV TV server
  (`^1TV^7: ^7<name>^7: ^2<msg>`): `client` is `-1`, `name` comes from the
  text and `self` from comparing it with our `name`. Only when the camera's
  own player info string is missing (true on a TV server) and the sender
  slot is not a player named `TV`, so a player called `^1TV` stays a player.

`name` is the sender's raw name
from the configstrings, so the agent can split name and message; `client`
is `-1` (and `name` empty) for server console messages. `self` is true for
lines said by this client itself (the agent's own `say`), so the agent does
not echo them back. `team` = team chat (a spectator only receives the
spectator team chat). Nothing is emitted during demo playback, so a replay
instance never re-announces old chat.

The agent sends chat **into** the game with an ordinary `exec` of `say`.

### Agent -> Client (commands)

```json
{"cmd":"hello","proto":1}
{"cmd":"hello","proto":1,"token":"<secret>"}
{"cmd":"exec","line":"<console line>"}
{"cmd":"query","id":7,"what":"players"}
```

`hello` is authorisation only: when a token is set (`cl_wtvToken` or the
environment variable `WOLFTV_PIPE_TOKEN`), the agent must include a matching
`token` before `exec` will be executed. Since 1.6.0, with a token: the client
sends its own `hello` (and any event) only after the agent's valid hello; a
wrong token closes the connection; every new connection waits in a pending
slot and becomes the agent connection (replacing an attached agent) only if
its first line is a valid hello within 3 s; only an authorised agent counts as
connected (the fallback director stays on otherwise); refused connections and
the agent connection at shutdown are closed abortively (no TIME_WAIT on the
port, which Windows binds exclusively); a replaced agent is closed normally.
Without a token nothing changed. `query`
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

### `wtvdemo` (replay)

`wtvdemo <mod>/<file>` (console command, registered only when
`cl_wtvPort > 0`; the agent sends it as an `exec` line) plays a segment from
the demo root `fs_homepath/<cl_wtvDemoPath>/<mod>/<file>`, which the stock
`demo` command (only `fs_game/demos/`) cannot reach. A bare `<file>` means
the current `fs_game`. The argument is validated like the agent's
`validDemoPath`: `<mod>/<file>` with exactly one directory level or a bare
`<file>`, every component `[A-Za-z0-9._-]`, never `.`/`..`, at most 128
characters - no absolute paths, backslashes, spaces or console
metacharacters. The file is then handed to the stock `demo` command as an
absolute path (`fs_homepath` must be absolute). The agent's replay instance
runs with the recording mod as `fs_game` and the live instance's
`fs_homepath`, so the demo's pk3s are found. Caps advertise `wtvdemo`.

## Fallback director

If `cl_wtvFallback` is `1` and no agent has been seen for at least 60
seconds, the director takes over while `cls.state == CA_ACTIVE`:

1. Five seconds after entering the map, send `team s` once.
2. Three seconds later the first `follownext` (1.7.4; before, the first
   came only after the long cadence, 2-5 minutes of free camera).
3. While floating free (`PM_SPECTATOR` without `PMF_FOLLOW`: nobody
   followed yet, or the followed player left / went to spectator and the mod
   dropped the camera to free cam), `follownext` again at most every 5 s
   (1.7.4). Not in intermission. `follownext` does nothing when nobody can
   be followed.
4. Every random(`cl_wtvFbMin` .. `cl_wtvFbMax`) seconds, send
   `follownext` via `CL_AddReliableCommand` (rotation between players).
5. Reset on any transition out of `CA_ACTIVE`.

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

The segments run in the background: after `CL_Record` the client clears
`cl_demorecording` and `cl_demofilename` again (1.2.1), so mods do not draw
their "RECORDING demo <file>: <n>k" line on the stream. A mod or user
`record` during a segment only gets "Already recording"; a manual `record`
without `cl_wtvDemo` behaves as upstream.

A `stoprecord` from outside (a mod with `cg_autoAction & 1` sends it 5 s
into intermission, without asking who records) closes the running segment.
Since 1.7.4 `WTV_DemoFrame` notices that the engine stopped recording while
a WolfTV segment was running, announces the stop (with the current server
time) and starts the next segment in the same frame; before, nothing was
recorded until the next roll.

### Segment naming

```
<fs_homepath>/<cl_wtvDemoPath>/<mod>/wtv_<mapname>_<segStartSvTime>.<demoext>
```

e.g. `wtvdemos/legacy/wtv_oasis_1200000.dm_84` under `fs_homepath`. One root
for all mods, one directory per mod (`fs_game`, `etmain` if empty): mod and
map names can both contain underscores, so the mod is a path component, not
part of the file name. Written with `CL_RecordEx(..., homeRoot = qtrue)`
(`FS_SV_FOpenFileWrite`, relative to `fs_homepath` itself). The map name is sanitised to
`[A-Za-z0-9_-]`. `<demoext>` is derived from `DEMOEXT` + `PROTOCOL_VERSION`
at runtime (`dm_84` for protocol 84), not hardcoded. Encoding
`segStartSvTime` in the name lets the agent seek: an action at `svtime X`
lives in the segment whose `seg_start_svtime` is the greatest value not
exceeding `X`, at offset `X − seg_start_svtime` ms.

### Ring

After each start/stop the current mod's directory
(`<root>/<mod>/`) is pruned to the newest `cl_wtvDemoKeep` segments
(newest by file modification time since 1.6.0 -- the server time in the name
restarts with every server -- and never the segment being recorded).
Segments are ordered by the `svtime` encoded in their filename (largest =
newest) and the rest are deleted; only `wtv_*` segment files are touched.
Directories of other mods keep their segments until that mod records again.
Because the svtime resets per map, ordering is exact within a map/session;
if this matters across many map changes the agent should reconcile using
the `demo` start/stop events it received.

Recording runs independently of an attached agent — the `demo` pipeline
announcements are simply dropped when nobody is listening, but the files
are still written and the ring maintained.

## Spectator text filter (`cl_wtvHideSpecText`, `cl_wtvhudfilter.c`)

The spectator lines are drawn by the server's cgame (any mod), so the engine
filters them on their way to the renderer, for every mod alike:

- `CG_R_SETCOLOR` / `CG_R_DRAWSTRETCHPIC` of one cgame frame are held back and
  sent on in the same order at the next other draw call (`RenderScene`,
  rotated pic, gradient, 2D polys, render to texture, `R_FINISH`) and after
  `CG_DRAW_ACTIVE_FRAME`.
- Glyphs are recognised from shader + texture coordinates: the 16x16 grid of a
  `gfx/2d/...chars` charset registered by the cgame (old mods' `CG_DrawChar`),
  or the glyph table of a font registered with `CG_R_REGISTERFONT` (ET:Legacy
  and newer mods; another spot on a font page = a drawn blank).
- Glyphs drawn one after another on one line form a run. `WtvHud_IsSpecLine`
  sorts it: a *line* (`Following`, `Deploying in `, `Bonus Life! Deploying in`,
  `No more deployments this round`, `Press `/`Click ` + limbo/follow/...) is
  dropped with the icons and text drawn right before/after it on the same line
  and the icons drawn just before it right above its start (ET:Legacy's team
  flag with its frame); a *run* (labels and hints on their own: `SPECTATOR`,
  `Spectating`, `SHOUTCASTER`, `SCRIPTED CAM`, `Cannot vote as Spectator`, the
  warmup ready hints, the inactivity warning) is dropped alone, so the
  scoreboard's "SPECTATOR" cell does not take the row's name with it.
- A run is one string (1.7.4): a jump back to the left only continues the run
  where a segment of it started (the run's start or a gap: the text pass after
  a 2.60-style shadow pass), and a charset glyph of another size (> 10 %) ends
  it; the forward neighbour scan also stops at text that starts back inside
  the line's span or has another charset size. ET 2.60 and ETPro draw the
  12x18 warmup countdown "(WARMUP) Match begins in: N" at y 120 right after
  the 8x16 follow line at y 118, and it was dropped together with the line.
  The icons drawn just *after* the line right above its start are dropped too
  (ETPro's team flag at 8,102 after "Following" at y 118).
  Everything else (kill feed, chat, votes, compass, HUD) stays. The texts were
  checked in the cgames of ET 2.60b, legacy, ETPub, ETPro, silEnT, N!tmod,
  Jaymod and NoQuarter (Wolffiles ET knowledge base, 2026-12-31).
- Tested 2026-12-04: ET:Legacy 2.86.0 mod (omni-bots, following + free camera)
  and NoQuarter 1.2.7 (i386 build). Another mod drawing these lines differently:
  run with `cl_wtvHideSpecText 2` and read the `wtvhud: run ...` lines.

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
  - `GLimp_SplashImage` — WolfTV splash; window icon from `sdl_wtvicon.h` (see "Branding").
- `src/client/cl_demo.c`
  - `CL_RecordEx` — `CL_Record` with `homeRoot`: write relative to `fs_homepath` (demo root).
- `src/client/cl_main.c` / `cl_scrn.c` (branding, see "Branding")
  - `CL_InitRef` — renderer `FS_FOpenFileRead`/`FS_ReadFile`/`FS_FreeFile` serve `gfx/wolftv/`.
  - `CL_InitRenderer` — `CL_WtvBranding_Register()` (overlay shaders, `cl_wtvBranding`).
  - `SCR_DrawScreenField` — `CL_WtvBranding_DrawOverlay()` while connecting/loading.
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

## Client identity (`cl_wtvIdentity`)

The client identifies itself to game servers through the `etVersion`
userinfo key. With `cl_wtvIdentity 1` (default) it is
`WolfTV <WOLFTV_VERSION> <cpu> <date>` (e.g. `WolfTV 1.3.0 linux-x86_64 Dec  2 2026`,
`WOLFTV_IDENTITY` in `version.c`, built from `WOLFTV_VERSION`, `CPUSTRING`,
`__DATE__`). With `cl_wtvIdentity 0` it is the upstream ET_VERSION
`ET Legacy 2.86-dirty <cpu> <date>`. `--version` prints both
(`Client:` and `Client (cl_wtvIdentity 0):`), `versionInfo` the active one.
Attribution is unchanged (banner `based on ET:Legacy, GPLv3`, COPYING,
headers).

`cl_wtvIdentity` is not archived and not `CVAR_INIT`: the agent can set it
at runtime before `connect`. While disconnected a change updates `etVersion`
immediately; the value is latched when `connect` starts
(`CL_WtvIdentity_Apply`, `cl_main.c`), a change while connected only prints a
note and takes effect on the next connect.

### 2.60b-client mode

ET:Legacy servers recognise ET:Legacy clients only by the `ET Legacy` prefix
of `etVersion` (`Com_ParseUA`, `common.c`, called from `sv_client.c`). With
the WolfTV identity they treat the client as a vanilla 2.60b client
(`agent.compatible` 0). The client decides its own encoding from the
server's info `version`, so it would still see an ET:Legacy server as
compatible, and both ends would disagree as soon as a string with bytes > 127
is involved (netchan key and char strip in `sv_net_chan.c`/`cl_net_chan.c`,
`MSG_EnableCharStrip`). Therefore, with `cl_wtvIdentity 1` latched,
the client forces `clc.agent.compatible = 0` after parsing the server info:
both ends use the existing, upstream-supported 2.60b path. No packet format
or protocol number changes.

Effects of the 2.60b mode: bytes > 127 (UTF-8 umlauts etc. in names/chat)
become `.` in both directions (colour codes are unaffected; this also applies
to names in `query` replies and action/kill events); the ET:Legacy
authentication is not offered (it already required `ET Legacy v2.81.1+`,
which the `-dirty` form never matched); the server uses the 30 s instead of
10 s connection timeout. The legacy server mod does not treat vanilla
clients differently (it only prints `etVersion` in the player list).
`cl_wtvIdentity 0` restores the upstream identity and behaviour exactly.

### Consumers of the identity string

| Where | What is checked | With the WolfTV identity |
|---|---|---|
| `common.c` `Com_ParseUA` via `sv_client.c:705` (`etVersion`), `:2065` (`cg_etVersion`) | `strncmp` prefix `ET Legacy`; `sscanf` `ET Legacy v%d.%d.%d` for auth (>= 2.81.1) | server sees a 2.60b client; client matches it (2.60b mode, above) |
| `sv_net_chan.c:146`, `sv_snapshot.c:1116/1182`, `sv_client.c:2352/2420`, `auth.c:688` | char strip, netchan key, usercmd hash key, timeout, auth prompt | consistent 2.60b path |
| `q_shared.h` `MOD_CHECK_ETLEGACY` (legacy cgame `cg_main.c:2192`, ui `ui_main.c:8769`) | first 13 chars of `etVersion` == `ET Legacy v2.` | not matched - **unchanged**: the `ET Legacy 2.86-dirty` form never matched either (no `v`), so the bundled mod already ran in its vanilla-client mode (no unicode/custom fonts, `IS_FUNC_SUPPORTED` off). No other detection exists without changing the mod. |
| legacy cgame `cg_main.c:2309` | sets `cg_etVersion` userinfo to the `version` cvar (`FAKE_VERSION`, `ET 2.60b ...`) for non-ETL clients | unchanged |
| legacy server mod `g_cmds_ext.c:607` | prints `etVersion` in the player list | shows `WolfTV ...` |
| `irc_client.c` CTCP VERSION / QUIT | identity text | active `etVersion` |
| `--version`, `versionInfo` | display | see above |
| `sv_main.c:750/836` server info `version`, `sv_client.c` | built-in server | not built (`WOLFTV_CLIENT_ONLY`, see "Pure client") |
| `con_win32.c:292`, `sys_win32.c:1137` (crash dump), `common.c:3302` (config header), `db_sqlite3.c:280` | dedicated console title, local only | unchanged (ET_VERSION / Q3_VERSION) |
| HTTP (`dl_main_curl.c`): User-Agent `ID_DOWNLOAD/2.0 <curl>` | no engine identity | unchanged; master (`getservers`) and auth requests carry no client version, MOTD (`version` = `ETLEGACY_VERSION_SHORT`) is off by default |

Internal names (`PRODUCT_NAME`, `PRODUCT_LABEL`, homepath, cvars, pk3
names) are unchanged; none of them leaks into the WolfTV identity.

## Pure client (`WOLFTV_CLIENT_ONLY`)

WolfTV never hosts a game. `WOLFTV_CLIENT_ONLY` (CMake option, default `ON`)
removes `src/server/*` from the client executable: there is no listen server,
and `map`, `devmap`, `spmap`, `spdevmap`, `killserver` and the other server
commands do not exist ("Unknown command"). `BUILD_SERVER` (dedicated
`etlded`) stays `OFF` as before.

`src/client/cl_wtvnoserver.c` (built only with the option) replaces the few
server entry points the engine still calls (`SV_Init`, `SV_Shutdown`,
`SV_Frame`, `SV_PacketEvent`, `SV_GameCommand`, `SV_FrameMsec`,
`SV_SendQueuedPackets`, `SV_ShutdownGameProgs`, `SV_SendServerCommand`) with
no-ops, and defines the server globals referenced by the unreachable server
half of `auth.c` (`svs`, `gvm`) and the `sv_packetloss`/`sv_packetdelay`
cvars that `net_chan.c` reads for every packet. Since 1.4.1 `SV_Init` also
registers the server info / system info cvars upstream `SV_Init` creates
(`protocol`, `timelimit`, `g_gametype`, `sv_hostname`, `sv_maxclients`,
`mapname`, `sv_cheats`, `sv_pure`, `sv_paks`, ...; same defaults and flags):
mods read them from their ui/cgame -- NoQuarter's ui requires `protocol` > 83
and otherwise raises an empty error (recursive-error exit). The botlib stays in the build:
its precompiler (`PC_*`) parses the menu and HUD scripts of the ui and cgame
modules, so `SV_Init` initialises it like upstream `SV_BotInitBotLib`, with
only print, memory and file-system imports.

Client features are unaffected: connecting, spectating, client demo
recording and playback (`dm_84`), downloads, the agent control channel. CI
fails if the server marker string `Server Initialization` is found in any
client binary, and the Linux smoke test checks that `devmap` is unknown.
`-DWOLFTV_CLIENT_ONLY=OFF` restores the upstream client with built-in server.

## Branding

WolfTV shows its own branding wherever the engine or the bundled legacy mod
draws ET:Legacy branding. Images: `wolftv/branding/*.png` (see the README
there for sizes and uses).

**Images compiled into the client.** `cmake/WolfTVBranding.cmake` embeds the
PNGs at build time (`cmake/WolfTVEmbed.cmake` writes
`<build>/wolftv_branding/wtv_branding_data.c`). `src/client/cl_wtvbranding.c`
gives the renderer wrapped `FS_FOpenFileRead`, `FS_ReadFile` and
`FS_FreeFile` (`CL_InitRef`): paths `gfx/wolftv/<name>.png` are answered from
memory, every other path goes to the file system unchanged. The images
therefore cannot be replaced by a server pk3, need no file on disk and do
not touch pure-server checks. Shaders `gfx/wolftv/logo`, `badge`, `powered`,
`menu_bg`, `icon` are implicit 2D shaders (alpha blended).

| Where | How |
|-------|-----|
| Start splash | `GLimp_SplashImage` (`sdl_glimp.c`) loads the built-in `icon.png`; upstream splash as fallback |
| Window / taskbar icon | `src/sdl/sdl_wtvicon.h` (64x64) instead of `sdl_icon.h`; Windows exe icon `misc/wolftv.ico` (`win_resource.rc`). Both generated by `misc/wolftv/make-icons.py` from `icon.png` |
| Connect and map loading screens | engine overlay `CL_WtvBranding_DrawOverlay` (`cl_scrn.c`, `SCR_DrawScreenField`, before the menu/console): badge top left, "Powered by Wolffiles.eu" bottom right, for states `CA_CONNECTING`..`CA_PRIMED`, not during demo playback. Drawn by the engine on top of the mod's own connect/loading screen, so it appears for **every** mod and server. `cl_wtvBranding 0` turns it off |
| Main menu, menu background, Esc menu, first-start profile dialog (legacy mod) | menu overrides `wolftv/menus/*.menu`, see below |

**Legacy menu overrides.** `wolftv/menus/` holds edited copies of the
ET:Legacy 2.86.2 legacy mod menus `global.menu`, `main.menu`,
`ingame_main.menu` and `profile_create_initial.menu` (`etmain/ui/`, identical
to the ones in `legacy_v2.86.2.pk3`). CMake configures them with
`WOLFTV_VERSION` into `<build>/legacy/ui/` and the packages ship them as
loose files `legacy/ui/*.menu`. Loose directories are searched before every
pk3 and `.menu` files may be loaded from disk on pure servers, so the WolfTV
menus win over the mod pk3 and over server pk3s that bring their own
`ui/*.menu` (the bundled `legacy_v2.86.2.pk3` stays unmodified: its checksum
must match servers). Changes against upstream:

- `global.menu`: background `background_1` is `gfx/wolftv/menu_bg` (16:9,
  full width) instead of the ET clouds and the ET:Legacy logo.
- `main.menu`: WolfTV logo instead of the ET:Legacy logo; the Discord box
  is a "WOLFFILES.EU" box (WolfTV icon, opens https://wolffiles.eu); no
  "Host Game" button (pure client; the buttons below move up, `MENU_HEIGHT`
  255 -> 231); no "old client / UPGRADE NOW" notice; version line
  `WolfTV <ver> - Powered by Wolffiles.eu`.
- `ingame_main.menu` (Esc menu): no "UPGRADE NOW" button and no security
  notice; WolfTV badge, "Powered by" image and `WolfTV <ver>` below the menu
  instead of the ET:Legacy logo and version.
- `profile_create_initial.menu`: WolfTV logo.
- `wolftv_credits.menu` (new, `#include`d by `main.menu`): WolfTV credits
  page `credits_wolftv` (main menu "Credits"), with a button to the
  ET:Legacy credits (`credits_etlegacy`, which chain to Splash Damage, id
  Software and Activision - required attribution, unchanged).
- `wolftv_changelog.menu` (new, `#include`d by `main.menu`): WolfTV
  changelog pages `wolftv_changelog_0..n` (main menu and Esc menu
  "Changelog"), newest first, with NEWER/OLDER and a button to the
  ET:Legacy changelog browser (`changelog_popup`). **Generated** by
  `misc/wolftv/make-changelog-menu.py` from `wolftv/changelog/<ver>.changelog`
  (ET:Legacy changelog format and colour codes); CI fails if it is out of
  date. The pages are menus rather than `changelogs/*.changelog` files
  because the mod's changelog browser lists files through the file system,
  which on pure servers sees only the server's pk3s; menus load everywhere.
  New menus are included from `main.menu` instead of being added to
  `ui/menus.txt`, which cannot be overridden on pure servers.

Other mods (etjump, nitmod, ...) draw their own menus; there WolfTV shows the
splash, the icon and the connect/loading overlay. The ET:Legacy credits menu
keeps the ET:Legacy logo (attribution). On a legacy mod upgrade diff the
upstream menus against the new mod pk3 and carry the changes over.

CI: the packages must contain the six menus with `WOLFTV_VERSION`
substituted and WolfTV content; the Linux smoke test fails on menu
parse errors and checks that `gfx/wolftv/logo` and `gfx/wolftv/badge` are
loaded (`imagelist`).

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

Every build job fails if the WolfTV banner is wrong, if the client identity
(`--version` `Client:` line and the string in the binary) is not exactly
`WolfTV <WOLFTV_VERSION> <cpu> <date>`, if the `cl_wtvIdentity 0` fallback
(ET_VERSION) is not exactly `ET Legacy <major>.<minor>-dirty <cpu> <date>`
(`win-x86`, `linux-x86_64`, `linux-i386`, `linux-aarch64`; the `meta` job
pins `<major>.<minor>` via `ETL_BASE_VERSION`), if autoupdate is enabled, or if the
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

1. Bump `set(WOLFTV_VERSION "X.Y.Z")` in `cmake/ETLVersion.cmake`, write
   `wolftv/release-notes/X.Y.Z.md`, the in-game changelog
   `wolftv/changelog/X.Y.Z.changelog` (then run
   `python3 -I misc/wolftv/make-changelog-menu.py`) and update `README.md` (the WolfTV part
   at the top: highlights, settings table, package contents, version and
   ET:Legacy base strings). Every feature change updates the README too.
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
linked statically into `wolftv.exe`, no renderer DLL),
`FEATURE_AUTOUPDATE=OFF` and `WOLFTV_CLIENT_ONLY=ON` (no built-in server,
see "Pure client"). A plain configure is enough.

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
either configure a fresh dir or pass the five options explicitly with
`-D...=OFF`. `easybuild.sh` / `easybuild.bat` and `app/build.gradle`
pass their own `-D` values and are not WolfTV build entry points.

Sources under `src/client/*.c` are `FILE(GLOB)`-ed by
`cmake/ETLSources.cmake`, so `cl_wtvcontrol.c` and `cl_wtvdirector.c`
are picked up automatically after a reconfigure.
