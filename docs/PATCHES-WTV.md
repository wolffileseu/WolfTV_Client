# WolfTV client patch

A small engine-only patch that lets a local supervisor agent drive the
ET:Legacy client through a newline-delimited JSON protocol over a
loopback TCP socket. The default configuration is a strict no-op for
normal players.

Shipped as the **WolfTV** product (exe `wolftv.exe`). The rebrand is
user-visible only: the internal identifiers keep their historical `wtv`
naming (`cl_wtv*` cvars, `CL_WtvControl_*` functions, `cl_wtvcontrol.c`,
and every wire-protocol field name are unchanged). The only wire change
is the hello `version` value, which now carries the product version
string `WolfTV 1.0.0`; the protocol `proto` number stays `1`.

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

## Wire protocol

Newline-delimited JSON, one object per line, on `127.0.0.1:<cl_wtvPort>`.
The engine listens; the agent connects. Only one agent may be attached
at a time; a new incoming connection replaces the previous one.

### Client -> Agent (events)

On agent connect, immediately:

```json
{"ev":"hello","proto":1,"version":"WolfTV 1.0.0","caps":["exec","status","query"]}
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

## Hooks (all marked `/* Wolffiles TV */`)

- `src/client/client.h` — prototypes for the new public functions.
- `src/client/cl_main.c`
  - `CL_Init` — `CL_WtvControl_Init()` (cvars + listen socket).
  - `CL_Frame` — `CL_WtvControl_Frame(); CL_WtvDirector_Frame();`.
  - `CL_Shutdown` — `CL_WtvControl_Shutdown()`.
  - `CL_Disconnect` — emits the disconnect event.
- `src/client/cl_parse.c`
  - `CL_ParseGamestate` — emits the mapchange event.
  - server `disconnect` command — forwards the reason.
- `src/sdl/sdl_glimp.c`
  - `SDL_CreateWindow` — uses `cl_wtvTitle` when non-empty.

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

## Build

Uses the standard bundled-libs cmake flow, e.g.:

```
mkdir build && cd build
cmake -DBUILD_SERVER=OFF -DBUILD_MOD=OFF -DBUNDLED_LIBS=ON \
      -DCROSS_COMPILE32=OFF -DCMAKE_BUILD_TYPE=Release ..
make etl -j
```

Sources under `src/client/*.c` are `FILE(GLOB)`-ed by
`cmake/ETLSources.cmake`, so `cl_wtvcontrol.c` and `cl_wtvdirector.c`
are picked up automatically after a reconfigure.
