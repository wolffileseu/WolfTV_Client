/*
 * Wolfenstein: Enemy Territory GPL Source Code
 * Copyright (C) 1999-2010 id Software LLC, a ZeniMax Media company.
 *
 * ET: Legacy
 * Copyright (C) 2012-2024 ET:Legacy team <mail@etlegacy.com>
 *
 * This file is part of ET: Legacy - http://www.etlegacy.com
 *
 * ET: Legacy is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * ET: Legacy is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with ET: Legacy. If not, see <http://www.gnu.org/licenses/>.
 *
 * In addition, Wolfenstein: Enemy Territory GPL Source Code is also
 * subject to certain additional terms. You should have received a copy
 * of these additional terms immediately following the terms and conditions
 * of the GNU General Public License which accompanied the source code.
 * If not, please request a copy in writing from id Software at the address below.
 *
 * id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.
 */
/**
 * @file cl_wtvcontrol.c
 * @brief Wolffiles TV local control channel (single-threaded, non-blocking TCP
 *        listener bound to 127.0.0.1). A local supervisor agent connects and
 *        exchanges newline-delimited JSON messages with the engine.
 *
 * Wolffiles TV - see docs/PATCHES-WTV.md
 */

#include "client.h"
#include "../qcommon/q_unicode.h"

#ifdef _WIN32
#   ifdef __MINGW32__
#       undef _WIN32_WINNT
#       define _WIN32_WINNT 0x0501
#   endif
#   include <winsock2.h>
#   include <ws2tcpip.h>
typedef int socklen_t;
#   define WTV_SOCKERR      WSAGetLastError()
#   define WTV_EWOULDBLOCK  WSAEWOULDBLOCK
#   define WTV_EAGAIN       WSAEWOULDBLOCK
#   define WTV_EINTR        WSAEINTR
#else
#   include <sys/socket.h>
#   include <netinet/in.h>
#   include <arpa/inet.h>
#   include <sys/select.h>
#   include <sys/types.h>
#   include <sys/ioctl.h>
#   include <unistd.h>
#   include <fcntl.h>
#   include <errno.h>
typedef int SOCKET;
#   define INVALID_SOCKET   -1
#   define SOCKET_ERROR     -1
#   define closesocket      close
#   define WTV_SOCKERR      errno
#   define WTV_EWOULDBLOCK  EWOULDBLOCK
#   define WTV_EAGAIN       EAGAIN
#   define WTV_EINTR        EINTR
#endif

/* Wolffiles TV */

#define WTV_PROTO_VERSION  1
#define WTV_VERSION_STR    va("%s %s", WOLFTV_LABEL, WOLFTV_VERSION) /* product version (WOLFTV_VERSION) reported in the hello; proto stays 1 */
#define WTV_RECV_BUF       2048
#define WTV_SEND_BUF       16384 /* large enough for a full MAX_CLIENTS query reply */
#define WTV_MAX_LINE       1024
#define WTV_STATUS_MS      5000
#define WTV_FOLLOW_LEN     64

typedef enum
{
	WTV_ST_DISCONNECTED = 0,
	WTV_ST_CONNECTING,
	WTV_ST_DOWNLOADING,
	WTV_ST_LOADING,
	WTV_ST_ACTIVE
} wtvClientState_t;

static cvar_t *cl_wtvPort     = NULL;
static cvar_t *cl_wtvToken    = NULL;

/* Continuous demo recording (PART 2) - all inert unless cl_wtvPort > 0 */
static cvar_t *cl_wtvDemo     = NULL; /* 1 = enable continuous recording */
static cvar_t *cl_wtvDemoSecs = NULL; /* segment length in seconds */
static cvar_t *cl_wtvDemoPath = NULL; /* demo root under fs_homepath, one subdir per mod */
static cvar_t *cl_wtvDemoDir  = NULL; /* pre-1.3.0 name of the root, used if cl_wtvDemoPath is "" */
static cvar_t *cl_wtvDemoKeep = NULL; /* ring size: newest N segments kept */
static cvar_t *cl_wtvObitType = NULL; /* obituary eType: 0 = known mod or learned, > 0 forced, -1 always learned */
static cvar_t *cl_wtvObitLearned = NULL; /* learned obituary eTypes, "gamename:type ..." (kept across restarts) */

static qboolean wtv_initialized = qfalse;

#ifdef _WIN32
static qboolean wtv_wsaStarted = qfalse;
#endif

static SOCKET wtv_listenSock = INVALID_SOCKET;
static SOCKET wtv_clientSock = INVALID_SOCKET;

static char     wtv_recvBuf[WTV_RECV_BUF];
static int      wtv_recvLen = 0;

static char     wtv_sendBuf[WTV_SEND_BUF];
static int      wtv_sendLen = 0;

static qboolean wtv_helloSent = qfalse;
static qboolean wtv_authorized = qfalse; /* set once agent hello token matches (or no token required) */

/* Pipe token: cl_wtvToken, or the agent's WOLFTV_PIPE_TOKEN environment variable
 * (not visible in the process list like a +set argument). With a token, a new
 * connection only replaces the agent after a valid hello: it waits in the
 * pending slot meanwhile and gets nothing. */
static char     wtv_envToken[128];
static SOCKET   wtv_pendSock = INVALID_SOCKET;
static char     wtv_pendBuf[WTV_MAX_LINE + 1];
static int      wtv_pendLen     = 0;
static int      wtv_pendSinceMs = 0;
static qboolean wtv_recvDiscard = qfalse; /* skip the rest of an oversize line */

static int  wtv_lastStatusMs  = 0;
static int  wtv_lastConnectMs = 0; /* used by director fallback */
static wtvClientState_t wtv_lastReportedState = WTV_ST_DISCONNECTED;
static char wtv_lastReportedFile[MAX_QPATH] = { 0 };
static int  wtv_lastReportedPercent = -1;

static char wtv_following[WTV_FOLLOW_LEN] = { 0 };

/* Server-time base, shared by action events and demo segment naming so the
 * agent can map "action at svtime X" onto "segment S". Updated whenever a
 * valid snapshot is current; otherwise the last known value is reused. */
static int wtv_lastServerTime = 0;

/* Continuous demo recording state (PART 2) */
static qboolean wtv_demoRecording      = qfalse;
static char     wtv_demoFile[MAX_QPATH]  = { 0 }; /* current segment basename */
static char     wtv_demoPath[MAX_OSPATH] = { 0 }; /* <mod>/<basename>, relative to the demo root */
static char     wtv_demoMod[MAX_QPATH]   = { 0 }; /* fs_game that records the current segment */
static char     wtv_demoMap[MAX_QPATH]   = { 0 }; /* map of the current segment */
static int      wtv_demoSegStartSvTime   = 0;
static int      wtv_demoSegStartMs       = 0;

/* round_start edge detection: last map we announced a round for */
static char wtv_roundMap[MAX_QPATH] = { 0 };

/* per-entity "already fired this obituary" guard, mirroring cgame's
 * centity_t.previousEvent: set when we emit a kill for an event entity, cleared
 * when that entity number is no longer an obituary event in the snapshot. */
static qboolean wtv_obitFired[MAX_GENTITIES] = { qfalse };

/* forward decls (demo control is used by the map-change/disconnect hooks, which
 * are defined earlier in this file than the demo implementation; WTV_IsPlayerCs
 * lives in the query section but is reused by the snapshot kill path) */
static void     WTV_DemoStop(void);
static qboolean WTV_IsPlayerCs(const char *cs);
static const char *WTV_ServerGame(void);

/* Rolling FPS average from cls.realFrametime */
#define WTV_FPS_SAMPLES 32
static int wtv_fpsSamples[WTV_FPS_SAMPLES];
static int wtv_fpsIdx  = 0;
static int wtv_fpsFill = 0;

/**
 * @brief Return the last agent connect time (used by the fallback director).
 */
int CL_WtvControl_LastAgentMs(void)
{
	return wtv_lastConnectMs;
}

/**
 * @brief Whether an agent is currently connected.
 */
qboolean CL_WtvControl_AgentConnected(void)
{
	/* only an agent that showed the token counts (keeps the fallback director
	 * on while just some local program holds a connection) */
	return (qboolean)(wtv_clientSock != INVALID_SOCKET && wtv_authorized);
}

/**
 * @brief Whether the feature is enabled at all (cvar port > 0).
 */
qboolean CL_WtvControl_Enabled(void)
{
	return (qboolean)(wtv_initialized && cl_wtvPort && cl_wtvPort->integer > 0);
}

/**
 * @brief Current server time in ms, the common base for action events and demo
 *        segment names. Uses cl.snap.serverTime when a valid snapshot is
 *        current, otherwise the last value seen (so events emitted between
 *        snapshots still carry a monotonic-ish timestamp).
 */
static int WTV_ServerTime(void)
{
	if (cls.state == CA_ACTIVE && cl.snap.valid)
	{
		wtv_lastServerTime = cl.snap.serverTime;
	}
	return wtv_lastServerTime;
}

/*
================================================================================
Non-blocking helpers
================================================================================
*/

static void WTV_SetNonBlocking(SOCKET s)
{
#ifdef _WIN32
	u_long mode = 1;
	ioctlsocket(s, FIONBIO, &mode);
#else
	int flags = fcntl(s, F_GETFL, 0);
	if (flags < 0)
	{
		flags = 0;
	}
	fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif
}

/** Close without TIME_WAIT on our port, so a restarted ET can bind it again
 *  at once (Windows binds it exclusively). Drops unread data: only for
 *  connections we refuse and for the agent connection when ET exits. */
static void WTV_CloseAbort(SOCKET s)
{
	struct linger lg;

	lg.l_onoff  = 1;
	lg.l_linger = 0;
	setsockopt(s, SOL_SOCKET, SO_LINGER, (const char *)&lg, sizeof(lg));
	closesocket(s);
}

static void WTV_CloseClientEx(qboolean abortive)
{
	if (wtv_clientSock != INVALID_SOCKET)
	{
		if (abortive)
		{
			WTV_CloseAbort(wtv_clientSock);
		}
		else
		{
			closesocket(wtv_clientSock); /* the agent still reads what we sent */
		}
		wtv_clientSock = INVALID_SOCKET;
	}
	wtv_recvLen        = 0;
	wtv_sendLen        = 0;
	wtv_helloSent      = qfalse;
	wtv_authorized     = qfalse;
	wtv_lastReportedState = WTV_ST_DISCONNECTED;
}

static void WTV_CloseClient(void)
{
	WTV_CloseClientEx(qfalse);
}

static void WTV_AdoptClient(SOCKET s);
static void WTV_SendHello(void);

static void WTV_ClosePending(void)
{
	if (wtv_pendSock != INVALID_SOCKET)
	{
		WTV_CloseAbort(wtv_pendSock);
		wtv_pendSock = INVALID_SOCKET;
	}
	wtv_pendLen = 0;
}

/** The token the agent must send in its hello, or NULL if none is set. */
static const char *WTV_Token(void)
{
	if (cl_wtvToken && cl_wtvToken->string[0] != '\0')
	{
		return cl_wtvToken->string;
	}
	return wtv_envToken[0] != '\0' ? wtv_envToken : NULL;
}

/** Constant-time comparison of two NUL-terminated strings. */
static qboolean WTV_TokenEqual(const char *a, const char *b)
{
	size_t        la = strlen(a), lb = strlen(b), i;
	unsigned char diff = (unsigned char)(la != lb);

	for (i = 0; i < la && i < lb; i++)
	{
		diff |= (unsigned char)(a[i] ^ b[i]);
	}
	return (qboolean)(diff == 0);
}

static void WTV_CloseListener(void)
{
	if (wtv_listenSock != INVALID_SOCKET)
	{
		closesocket(wtv_listenSock);
		wtv_listenSock = INVALID_SOCKET;
	}
}

/*
================================================================================
JSON output helpers - Com_sprintf / Q_strcat based
================================================================================
*/

/**
 * @brief Append a JSON-escaped string (without surrounding quotes) into dest.
 */
static void WTV_JsonEscape(char *dest, size_t destSize, const char *src)
{
	size_t len = strlen(dest);

	if (!src)
	{
		return;
	}
	while (*src && len + 2 < destSize)
	{
		unsigned char c = (unsigned char)*src++;
		switch (c)
		{
		case '"':  if (len + 3 < destSize) { dest[len++] = '\\'; dest[len++] = '"'; } break;
		case '\\': if (len + 3 < destSize) { dest[len++] = '\\'; dest[len++] = '\\'; } break;
		case '\n': if (len + 3 < destSize) { dest[len++] = '\\'; dest[len++] = 'n'; } break;
		case '\r': if (len + 3 < destSize) { dest[len++] = '\\'; dest[len++] = 'r'; } break;
		case '\t': if (len + 3 < destSize) { dest[len++] = '\\'; dest[len++] = 't'; } break;
		default:
			if (c < 0x20)
			{
				if (len + 7 < destSize)
				{
					dest[len++] = '\\';
					dest[len++] = 'u';
					dest[len++] = '0';
					dest[len++] = '0';
					dest[len++] = "0123456789abcdef"[(c >> 4) & 0xF];
					dest[len++] = "0123456789abcdef"[c & 0xF];
				}
			}
			else
			{
				dest[len++] = (char)c;
			}
			break;
		}
	}
	dest[len] = '\0';
}

/*
================================================================================
Send queue
================================================================================
*/

/**
 * @brief Enqueue a single JSON line (adds trailing '\n'). Drops silently if no
 *        agent connected or buffer would overflow.
 */
static void WTV_QueueLine(const char *line)
{
	int len;

	if (wtv_clientSock == INVALID_SOCKET || !line)
	{
		return;
	}
	if (!wtv_authorized)
	{
		return; /* nothing for a connection that has not shown the token */
	}
	len = (int)strlen(line);
	if (len <= 0)
	{
		return;
	}
	if (wtv_sendLen + len + 1 >= WTV_SEND_BUF)
	{
		/* buffer full - drop rather than block */
		return;
	}
	Com_Memcpy(wtv_sendBuf + wtv_sendLen, line, len);
	wtv_sendLen += len;
	wtv_sendBuf[wtv_sendLen++] = '\n';
}

/**
 * @brief Attempt to flush queued bytes. Non-blocking. Closes the client on
 *        fatal error.
 */
static void WTV_TryFlush(void)
{
	int sent;

	if (wtv_clientSock == INVALID_SOCKET || wtv_sendLen <= 0)
	{
		return;
	}
	sent = (int)send(wtv_clientSock, wtv_sendBuf, wtv_sendLen, 0);
	if (sent > 0)
	{
		if (sent < wtv_sendLen)
		{
			memmove(wtv_sendBuf, wtv_sendBuf + sent, wtv_sendLen - sent);
		}
		wtv_sendLen -= sent;
	}
	else if (sent == SOCKET_ERROR)
	{
		int err = WTV_SOCKERR;
		if (err != WTV_EWOULDBLOCK && err != WTV_EAGAIN && err != WTV_EINTR)
		{
			Com_DPrintf("WTV: send error %d, closing client\n", err);
			WTV_CloseClient();
		}
	}
}

/*
================================================================================
Public event helpers
================================================================================
*/

/**
 * @brief Emit the hello event to a freshly connected agent.
 */
static void WTV_SendHello(void)
{
	char line[256];

	Com_sprintf(line, sizeof(line),
	            "{\"ev\":\"hello\",\"proto\":%d,\"version\":\"%s\","
	            "\"caps\":[\"exec\",\"status\",\"query\",\"action\",\"demo\",\"wtvdemo\",\"chat\",\"etkey\"]}",
	            WTV_PROTO_VERSION, WTV_VERSION_STR);
	WTV_QueueLine(line);
	wtv_helloSent = qtrue;
}

/*
================================================================================
Minimal JSON extraction - pulls the string value of two known keys ("cmd",
"line", "token") out of a single JSON object. Unknown keys are ignored.
================================================================================
*/

static const char *WTV_SkipWs(const char *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
	{
		p++;
	}
	return p;
}

/**
 * @brief Copy a JSON string starting at *p (which must point at the opening
 *        quote) into dest, honouring common escapes. Returns the position after
 *        the closing quote, or NULL on parse error.
 */
static const char *WTV_ParseString(const char *p, char *dest, size_t destSize)
{
	size_t o = 0;

	if (*p != '"')
	{
		return NULL;
	}
	p++;
	while (*p && *p != '"')
	{
		char c = *p++;
		if (c == '\\' && *p)
		{
			char esc = *p++;
			switch (esc)
			{
			case '"':  c = '"'; break;
			case '\\': c = '\\'; break;
			case '/':  c = '/'; break;
			case 'n':  c = '\n'; break;
			case 'r':  c = '\r'; break;
			case 't':  c = '\t'; break;
			case 'b':  c = '\b'; break;
			case 'f':  c = '\f'; break;
			case 'u':
				if (p[0] && p[1] && p[2] && p[3])
				{
					p += 4;
				}
				c = '?';
				break;
			default: c = esc; break;
			}
		}
		if (o + 1 < destSize)
		{
			dest[o++] = c;
		}
	}
	if (*p != '"')
	{
		return NULL;
	}
	if (o < destSize)
	{
		dest[o] = '\0';
	}
	else
	{
		dest[destSize - 1] = '\0';
	}
	return p + 1;
}

/**
 * @brief Extract the string value of the given key from a JSON object.
 * @return qtrue if found, qfalse otherwise.
 */
static qboolean WTV_ExtractKey(const char *json, const char *key, char *dest, size_t destSize)
{
	const char *p = json;
	size_t      keyLen = strlen(key);

	dest[0] = '\0';
	while (*p)
	{
		if (*p == '"')
		{
			const char *end = p + 1;
			while (*end && *end != '"')
			{
				if (*end == '\\' && end[1])
				{
					end += 2;
				}
				else
				{
					end++;
				}
			}
			if (*end == '"' && (size_t)(end - (p + 1)) == keyLen && !Q_strncmp(p + 1, key, keyLen))
			{
				const char *q = WTV_SkipWs(end + 1);

				/* Only treat this occurrence as our key if it is actually used
				 * as an object key (followed by ':' and a string value). A value
				 * string whose contents happen to equal the key name must not
				 * abort the search - keep scanning for the real key. */
				if (*q == ':')
				{
					q = WTV_SkipWs(q + 1);
					if (*q == '"')
					{
						return (qboolean)(WTV_ParseString(q, dest, destSize) != NULL);
					}
				}
			}
			p = end;
			if (*p)
			{
				p++;
			}
		}
		else
		{
			p++;
		}
	}
	return qfalse;
}

/**
 * @brief Extract the integer value of the given key from a JSON object.
 *        Used for numeric fields such as the query "id" that must be echoed
 *        back verbatim in the reply.
 * @return qtrue if a numeric value was found, qfalse otherwise.
 */
static qboolean WTV_ExtractInt(const char *json, const char *key, int *out)
{
	const char *p = json;
	size_t      keyLen = strlen(key);

	while (*p)
	{
		if (*p == '"')
		{
			const char *end = p + 1;
			while (*end && *end != '"')
			{
				if (*end == '\\' && end[1])
				{
					end += 2;
				}
				else
				{
					end++;
				}
			}
			if (*end == '"' && (size_t)(end - (p + 1)) == keyLen && !Q_strncmp(p + 1, key, keyLen))
			{
				const char *q = WTV_SkipWs(end + 1);
				if (*q == ':')
				{
					int      sign = 1;
					int      val  = 0;
					qboolean any  = qfalse;

					q = WTV_SkipWs(q + 1);
					if (*q == '-')
					{
						sign = -1;
						q++;
					}
					while (*q >= '0' && *q <= '9')
					{
						if (val < 100000000) { val = val * 10 + (*q - '0'); } /* clamp: no int overflow */
						q++;
						any = qtrue;
					}
					if (any)
					{
						*out = val * sign;
						return qtrue;
					}
				}
			}
			p = end;
			if (*p)
			{
				p++;
			}
		}
		else
		{
			p++;
		}
	}
	return qfalse;
}

/*
================================================================================
Follow tracking
================================================================================
*/

/**
 * @brief Parse a console line and, if it is a "follow ..." command, remember
 *        the followed name so it can be reported in status events.
 */
void CL_WtvControl_NoteFollow(const char *line)
{
	const char *p;
	size_t      o = 0;

	if (!line)
	{
		return;
	}
	while (*line == ' ' || *line == '\t')
	{
		line++;
	}
	if (Q_strncmp(line, "follow ", 7) != 0 && Q_strncmp(line, "follow\t", 7) != 0)
	{
		return;
	}
	p = line + 7;
	while (*p == ' ' || *p == '\t')
	{
		p++;
	}
	if (*p == '"')
	{
		p++;
		while (*p && *p != '"' && o + 1 < sizeof(wtv_following))
		{
			wtv_following[o++] = *p++;
		}
	}
	else
	{
		while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' && o + 1 < sizeof(wtv_following))
		{
			wtv_following[o++] = *p++;
		}
	}
	wtv_following[o] = '\0';
}

/*
================================================================================
State / status
================================================================================
*/

static const char *wtv_stateNames[] =
{
	"disconnected",
	"connecting",
	"downloading",
	"loading",
	"active"
};

static wtvClientState_t WTV_DeriveState(void)
{
	const char *dl;

	dl = Cvar_VariableString("cl_downloadName");
	if (dl && dl[0] != '\0')
	{
		return WTV_ST_DOWNLOADING;
	}

	switch (cls.state)
	{
	case CA_DISCONNECTED:
	case CA_UNINITIALIZED:
	case CA_AUTHORIZING:
		return WTV_ST_DISCONNECTED;
	case CA_CONNECTING:
	case CA_CHALLENGING:
	case CA_CONNECTED:
		return WTV_ST_CONNECTING;
	case CA_LOADING:
	case CA_PRIMED:
		return WTV_ST_LOADING;
	case CA_ACTIVE:
		return WTV_ST_ACTIVE;
	default:
		return WTV_ST_DISCONNECTED;
	}
}

static void WTV_CurrentMap(char *dest, size_t destSize)
{
	const char *info;
	const char *map;

	dest[0] = '\0';
	if (cls.state < CA_CONNECTED)
	{
		return;
	}
	info = cl.gameState.stringData + cl.gameState.stringOffsets[CS_SERVERINFO];
	map  = Info_ValueForKey(info, "mapname");
	if (map && map[0])
	{
		Q_strncpyz(dest, map, destSize);
	}
}

static void WTV_CurrentServer(char *dest, size_t destSize)
{
	dest[0] = '\0';
	if (cls.servername[0])
	{
		Q_strncpyz(dest, cls.servername, destSize);
	}
	else if (clc.serverAddress.type != NA_BAD && clc.serverAddress.type != NA_BOT)
	{
		Q_strncpyz(dest, NET_AdrToString(&clc.serverAddress), destSize);
	}
}

static int WTV_CurrentFps(void)
{
	int i, total = 0, count = wtv_fpsFill;

	if (count <= 0)
	{
		return 0;
	}
	for (i = 0; i < count; i++)
	{
		total += wtv_fpsSamples[i];
	}
	if (total <= 0)
	{
		return 0;
	}
	return (1000 * count) / total;
}

static int WTV_DownloadPercent(void)
{
	if (cls.download.downloadSize <= 0)
	{
		return 0;
	}
	return (int)(((double)cls.download.downloadCount * 100.0) / (double)cls.download.downloadSize);
}

static int WTV_FollowingSlot(void)
{
	if (cls.state != CA_ACTIVE || !cl.snap.valid)
	{
		return -1;
	}
	if (cl.snap.ps.pm_flags & PMF_FOLLOW)
	{
		return cl.snap.ps.clientNum;
	}
	return -1;
}

/**
 * @brief The teams the mod locks from spectators while the camera floats
 *        free (1 = axis, 2 = allies), 0 when none or when following. Free
 *        spectators get ps.powerups[PW_BLACKOUT] = the locked teams, and the
 *        cgame then blacks out the screen ("The %s team is speclocked!";
 *        enemy_territory_gpl src/game/g_active.c L1497-1603,
 *        src/cgame/cg_draw.c L2876-2980). PW_BLACKOUT is 14 in ET 2.60
 *        (enemy_territory_gpl src/game/bg_public.h L642-751), ET:Legacy (our
 *        bg_public.h) and N!tmod (nitmod_custom src_2.60/game/bg_public.h
 *        L748-853; nitmod_powerup_ids.h: the original cgame reads
 *        powerups[14]). ETPub ("etpub") and NoQuarter ("nq"): the cgame's own
 *        copy in the cvar "ui_blackout" (OSP block in CG_DrawFlashFade: etpub
 *        src/cgame/cg_draw.c L3902-3915, noquarter trunk/src/cgame/cg_draw.c
 *        L3674-3695; gamenames from their g_local.h GAMEVERSION). That copy
 *        is written only while it is 0, so a change from one locked team to
 *        both is not seen until the lock is lifted. Every other mod: no
 *        report (its powerups index or cgame block is not verified).
 */
static int WTV_SpecLock(void)
{
	const char *game;
	int        mask;

	if (cls.state != CA_ACTIVE || !cl.snap.valid || clc.demo.playing || (cl.snap.ps.pm_flags & PMF_FOLLOW))
	{
		return 0;
	}
	game = WTV_ServerGame();
	if (!Q_stricmp(game, "legacy"))
	{
		mask = cl.snap.ps.powerups[PW_BLACKOUT];
	}
	else if (!Q_stricmp(game, "etmain") || !Q_stricmp(game, "nitmod"))
	{
		mask = cl.snap.ps.powerups[14]; /* PW_BLACKOUT of their enum */
	}
	else if (!Q_stricmp(game, "etpub") || !Q_stricmp(game, "nq"))
	{
		mask = Cvar_VariableIntegerValue("ui_blackout");
	}
	else
	{
		mask = 0;
	}
	return mask & 3;
}

static void WTV_BuildStatusLine(char *out, size_t outSize)
{
	char server[MAX_STRING_CHARS];
	char map[MAX_QPATH];
	char serverEsc[MAX_STRING_CHARS];
	char mapEsc[MAX_QPATH];
	char followEsc[WTV_FOLLOW_LEN * 2 + 4];
	wtvClientState_t st = WTV_DeriveState();
	int  fps    = WTV_CurrentFps();
	int  followSlot = WTV_FollowingSlot();
	int  percent = 0;
	int  speclock = WTV_SpecLock();
	char extra[64];

	/* optional fields: locked teams in free cam, and the followed player
	 * waiting in limbo (the picture then shows the teammate he watches) */
	extra[0] = '\0';
	if (speclock > 0)
	{
		Q_strcat(extra, sizeof(extra), va(",\"speclock\":%d", speclock));
	}
	if (followSlot >= 0 && (cl.snap.ps.pm_flags & PMF_LIMBO))
	{
		Q_strcat(extra, sizeof(extra), ",\"limbo\":true");
	}

	WTV_CurrentServer(server, sizeof(server));
	WTV_CurrentMap(map, sizeof(map));

	serverEsc[0] = '\0';
	mapEsc[0]    = '\0';
	followEsc[0] = '\0';
	WTV_JsonEscape(serverEsc, sizeof(serverEsc), server);
	WTV_JsonEscape(mapEsc, sizeof(mapEsc), map);
	WTV_JsonEscape(followEsc, sizeof(followEsc), wtv_following);

	if (st == WTV_ST_DOWNLOADING)
	{
		char file[MAX_OSPATH];
		char fileEsc[MAX_OSPATH * 2 + 4];

		Q_strncpyz(file, Cvar_VariableString("cl_downloadName"), sizeof(file));
		fileEsc[0] = '\0';
		WTV_JsonEscape(fileEsc, sizeof(fileEsc), file);
		percent = WTV_DownloadPercent();
		Com_sprintf(out, outSize,
		            "{\"ev\":\"status\",\"state\":\"%s\",\"server\":\"%s\",\"map\":\"%s\","
		            "\"following\":\"%s\",\"following_slot\":%d,\"fps\":%d,\"percent\":%d,\"file\":\"%s\"%s}",
		            wtv_stateNames[st], serverEsc, mapEsc, followEsc, followSlot, fps, percent, fileEsc, extra);
	}
	else
	{
		Com_sprintf(out, outSize,
		            "{\"ev\":\"status\",\"state\":\"%s\",\"server\":\"%s\",\"map\":\"%s\","
		            "\"following\":\"%s\",\"following_slot\":%d,\"fps\":%d,\"percent\":%d%s}",
		            wtv_stateNames[st], serverEsc, mapEsc, followEsc, followSlot, fps, percent, extra);
	}
}

static void WTV_SendStatus(void)
{
	char line[1024];

	if (wtv_clientSock == INVALID_SOCKET)
	{
		return;
	}
	WTV_BuildStatusLine(line, sizeof(line));
	WTV_QueueLine(line);
	wtv_lastStatusMs      = Com_Milliseconds();
	wtv_lastReportedState = WTV_DeriveState();
	Q_strncpyz(wtv_lastReportedFile, Cvar_VariableString("cl_downloadName"), sizeof(wtv_lastReportedFile));
	wtv_lastReportedPercent = WTV_DownloadPercent();
}

/**
 * @brief Called from CL_ParseGamestate whenever a new gamestate lands.
 */
void CL_WtvControl_OnMapChange(const char *mapname)
{
	char line[256];
	char mapEsc[MAX_QPATH];

	/* clear per-map follow state - new gamestate means new session/player pool */
	wtv_following[0] = '\0';

	/* A new gamestate ends the current segment; recording resumes on the next
	 * active frame with the new map's server-time base. Re-arm round_start so
	 * the new round is announced when it goes active. */
	if (wtv_demoRecording)
	{
		WTV_DemoStop();
	}
	wtv_roundMap[0] = '\0';
	Com_Memset(wtv_obitFired, 0, sizeof(wtv_obitFired)); /* fresh event pool */

	if (wtv_clientSock == INVALID_SOCKET)
	{
		return;
	}
	mapEsc[0] = '\0';
	WTV_JsonEscape(mapEsc, sizeof(mapEsc), mapname ? mapname : "");
	Com_sprintf(line, sizeof(line), "{\"ev\":\"mapchange\",\"map\":\"%s\"}", mapEsc);
	WTV_QueueLine(line);
	WTV_SendStatus();
}

/**
 * @brief Called from CL_Disconnect and the server-disconnect path.
 */
void CL_WtvControl_OnDisconnect(const char *reason)
{
	char line[512];
	char reasonEsc[256];

	wtv_following[0] = '\0';

	/* the OSP cgames never clear their blackout copy on a server change, and
	 * the next mod's cgame may not have the block at all (WTV_SpecLock) */
	if (Cvar_VariableIntegerValue("ui_blackout"))
	{
		Cvar_Set("ui_blackout", "0");
	}

	/* Stop any active segment cleanly (independent of an agent being present). */
	if (wtv_demoRecording)
	{
		WTV_DemoStop();
	}
	wtv_roundMap[0] = '\0';
	Com_Memset(wtv_obitFired, 0, sizeof(wtv_obitFired));

	if (wtv_clientSock == INVALID_SOCKET)
	{
		return;
	}
	reasonEsc[0] = '\0';
	if (reason && reason[0])
	{
		WTV_JsonEscape(reasonEsc, sizeof(reasonEsc), reason);
		Com_sprintf(line, sizeof(line), "{\"ev\":\"disconnect\",\"reason\":\"%s\"}", reasonEsc);
	}
	else
	{
		Q_strncpyz(line, "{\"ev\":\"disconnect\",\"reason\":\"\"}", sizeof(line));
	}
	WTV_QueueLine(line);
	WTV_SendStatus();
}

/*
================================================================================
Query replies
================================================================================
*/

/**
 * @brief Whether a configstring looks like a player info string.
 *
 * Matched mod-independently by shape rather than by a hardcoded CS_PLAYERS
 * index: a player info string starts with "n\" and carries a "\t\" team field.
 */
static qboolean WTV_IsPlayerCs(const char *cs)
{
	return (qboolean)(cs[0] == 'n' && cs[1] == '\\' && strstr(cs, "\\t\\") != NULL);
}

static char wtv_baseNoteMap[MAX_QPATH]; /* map the base note below was printed for */

/**
 * @brief The configstring index of client 0's player info string, so that
 *        csIndex = base + clientNum (absolute client numbers). Used by the
 *        players reply and by the kill and chat names. Anchors, in order:
 *
 *  1. our own entry, found by name: exactly ONE player info string whose
 *     "n" value (colour codes stripped, case insensitive) equals the local
 *     "name" cvar -> base = its index - clc.clientNum, reliable;
 *  2. every player info string lies in [CS_PLAYERS, CS_PLAYERS + MAX_CLIENTS)
 *     -> base = CS_PLAYERS (689), reliable. Every mod in the Wolffiles
 *     knowledge base writes player N at 689 + N: ETPro 3.2.6, N!tmod 2.3.5
 *     and silEnT 0.9.0 call trap_SetConfigstring(clientNum + 0x2b1), NQ,
 *     Jaymod and ET:Legacy define CS_PLAYERS = CS_CHARACTERS + MAX_CHARACTERS.
 *     This covers ETLTV TV servers (tvgame never writes the viewer's own
 *     player info string: etlegacy src/tvgame/tvg_client.c L726-815), names
 *     the server renamed or censored, and a second client with our name;
 *  3. otherwise the first occupied player info string (block-relative
 *     numbering), not reliable.
 *
 * A name anchor that disagrees with CS_PLAYERS (a mod with another layout,
 * e.g. TC:E, which the knowledge base does not have) is printed once per map.
 * Returns -1 when no player block is present.
 */
static int WTV_PlayerBase(qboolean *reliable)
{
	int      i;
	int      blockStart = -1;
	int      ownIndex   = -1;
	int      matches    = 0;
	qboolean inRange    = qtrue;
	char     myName[256];

	/* our own name (colour codes stripped) is how we recognise our own
	 * configstring inside the block and thus anchor to clc.clientNum */
	Q_strncpyz(myName, Cvar_VariableString("name"), sizeof(myName));
	Q_CleanStr(myName);

	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		const char *cs = cl.gameState.stringData + cl.gameState.stringOffsets[i];

		if (!cs[0] || !WTV_IsPlayerCs(cs))
		{
			continue;
		}
		if (i < CS_PLAYERS || i >= CS_PLAYERS + MAX_CLIENTS)
		{
			inRange = qfalse;
		}
		if (blockStart < 0)
		{
			blockStart = i;
		}
		if (i - blockStart >= MAX_CLIENTS)
		{
			continue; /* past the player block: only the range check */
		}
		if (myName[0])
		{
			char cname[256];

			Q_strncpyz(cname, Info_ValueForKey(cs, "n"), sizeof(cname));
			Q_CleanStr(cname);
			if (!Q_stricmp(cname, myName))
			{
				ownIndex = i;
				matches++;
			}
		}
	}

	*reliable = qfalse;
	if (blockStart < 0)
	{
		return -1;
	}
	if (matches == 1)
	{
		int  base = ownIndex - clc.clientNum;
		char map[MAX_QPATH];

		WTV_CurrentMap(map, sizeof(map));
		if (base != CS_PLAYERS && Q_stricmp(map, wtv_baseNoteMap))
		{
			Q_strncpyz(wtv_baseNoteMap, map, sizeof(wtv_baseNoteMap));
			Com_Printf("wtv: player configstrings start at %d on this server (found by our name), not at %d\n",
			           base, CS_PLAYERS);
		}
		*reliable = qtrue;
		return base;
	}
	if (inRange)
	{
		*reliable = qtrue;
		return CS_PLAYERS;
	}
	return blockStart; /* fall back to block-relative offsets */
}

/**
 * @brief Answer a {"cmd":"query","what":"players"} by scanning the gamestate
 *        configstrings for player info strings and emitting a single reply
 *        line: {"ev":"reply","id":<id>,"slots_reliable":<bool>,
 *        "players":[{"slot":..,"name":..,"team":..[,"bot":true]},..]}.
 *
 * The reported "slot" must be the ABSOLUTE client number, not the offset
 * within the block of occupied configstrings. Those two only agree when no low
 * client slots are empty; when the first N slots are unoccupied, a naive
 * block-relative offset shifts every reported slot down by N (observed live:
 * real client 22 reported as 18, real 16 as 12, with the first 4 slots empty).
 * WTV_PlayerBase gives the base; when it has to fall back to block-relative
 * numbering, "slots_reliable":false tells the agent the slots may be shifted.
 * The team is the integer t\ value (1 = axis, 2 = allies, 3 = spectator).
 * "bot":true marks a bot: ET 2.60 and its derivatives write the key "skill"
 * only into a bot's player info string (enemy_territory_gpl
 * src/game/g_client.c L1379-1476, SVF_BOT branch); its value can be empty,
 * so the key is tested, not the value. Mods without it (ETPro, N!tmod,
 * ET:Legacy) never report bots. Empty strings are skipped and the result is
 * capped at MAX_CLIENTS entries.
 */
static void WTV_SendPlayers(int id)
{
	char     reply[WTV_SEND_BUF];
	int      i;
	int      blockStart = -1;
	int      base;
	int      count = 0;
	int      len;
	qboolean reliable;

	base = WTV_PlayerBase(&reliable);

	Com_sprintf(reply, sizeof(reply),
	            "{\"ev\":\"reply\",\"id\":%d,\"slots_reliable\":%s,\"players\":[",
	            id, reliable ? "true" : "false");
	len = (int)strlen(reply);

	/* pass 2: emit each player with its anchored slot number */
	blockStart = -1;
	for (i = 0; i < MAX_CONFIGSTRINGS && count < MAX_CLIENTS; i++)
	{
		const char *cs = cl.gameState.stringData + cl.gameState.stringOffsets[i];
		char        name[256];
		char        nameEsc[512];
		char        entry[640];
		int         slot;
		int         team;

		if (!cs[0] || !WTV_IsPlayerCs(cs))
		{
			continue;
		}
		if (blockStart < 0)
		{
			blockStart = i;
		}
		if (i - blockStart >= MAX_CLIENTS)
		{
			break; /* moved past the player block */
		}
		slot = i - base;

		Q_strncpyz(name, Info_ValueForKey(cs, "n"), sizeof(name));
		team = atoi(Info_ValueForKey(cs, "t"));

		nameEsc[0] = '\0';
		WTV_JsonEscape(nameEsc, sizeof(nameEsc), name);

		Com_sprintf(entry, sizeof(entry), "%s{\"slot\":%d,\"name\":\"%s\",\"team\":%d%s}",
		            count ? "," : "", slot, nameEsc, team,
		            strstr(cs, "\\skill\\") ? ",\"bot\":true" : "");

		if (len + (int)strlen(entry) + 2 >= (int)sizeof(reply))
		{
			break; /* keep room for the closing "]}" */
		}
		Q_strcat(reply, sizeof(reply), entry);
		len += (int)strlen(entry);
		count++;
	}

	Q_strcat(reply, sizeof(reply), "]}");
	WTV_QueueLine(reply);
}

/*
================================================================================
Action events (PART 1)

The engine cannot see cgame's obituary/objective formatting, so - exactly like
the server-side Tracker keys on "Kill:"/"ws " log lines - we sniff the reliable
server-command stream engine-side (via CL_GetServerCommand, see
CL_WtvControl_ServerCommand). The richest engine-visible notify channel is the
reliable "cp" (center print) / "cpm" (popup) commands: the game sends objective,
dynamite, construction, revive and "Killed by" text through them
(trap_SendServerCommand(..., "cp \"...\"")). We classify that text by keyword
into the action kinds and, when we cannot classify it, emit kind "other" with
the raw text so the agent can keyword-classify later.

Note on coverage: kill/spawn/death are delivered to cgame as *entity events*
(EV_OBITUARY etc.) inside snapshots, not as reliable commands, so they are not
present in this engine-visible stream. The "cp \"Killed by X\"" personal notify
is the only kill-flavoured signal on the wire and only reaches the client it is
addressed to. See docs/PATCHES-WTV.md for the full verb list keyed on.
================================================================================
*/

/**
 * @brief Emit one action event line. kind is required; up to two optional
 *        key/value string fields (escaped) and an optional raw "text" field are
 *        included. svtime is always appended. Fire-and-forget: WTV_QueueLine
 *        drops silently if no agent is connected.
 */
static void WTV_Action(const char *kind,
                       const char *k1, const char *v1,
                       const char *k2, const char *v2,
                       const char *rawText)
{
	char body[3400]; /* room for three escaped 1023-byte fields: the closing brace is never cut */
	char esc[1024];
	int  svt = WTV_ServerTime();

	Com_sprintf(body, sizeof(body), "{\"ev\":\"action\",\"kind\":\"%s\"", kind);
	if (k1 && v1 && v1[0])
	{
		esc[0] = '\0';
		WTV_JsonEscape(esc, sizeof(esc), v1);
		Q_strcat(body, sizeof(body), va(",\"%s\":\"%s\"", k1, esc));
	}
	if (k2 && v2 && v2[0])
	{
		esc[0] = '\0';
		WTV_JsonEscape(esc, sizeof(esc), v2);
		Q_strcat(body, sizeof(body), va(",\"%s\":\"%s\"", k2, esc));
	}
	if (rawText && rawText[0])
	{
		esc[0] = '\0';
		WTV_JsonEscape(esc, sizeof(esc), rawText);
		Q_strcat(body, sizeof(body), va(",\"text\":\"%s\"", esc));
	}
	Q_strcat(body, sizeof(body), va(",\"svtime\":%d}", svt));

	WTV_QueueLine(body);
	Com_DPrintf("wtv action: %s svtime %d\n", kind, svt);
}

/**
 * @brief Copy the substring of clean that follows the (case-insensitive) marker
 *        into out, trimming surrounding whitespace and trailing punctuation.
 *        Best-effort name extraction from freeform notify text (colour codes
 *        already stripped by the caller).
 */
static void WTV_ExtractAfter(const char *clean, const char *marker, char *out, size_t outSize)
{
	const char *p = Q_stristr(clean, marker);
	size_t      o = 0;

	out[0] = '\0';
	if (!p)
	{
		return;
	}
	p += strlen(marker);
	while (*p == ' ' || *p == '\t')
	{
		p++;
	}
	while (*p && o + 1 < outSize)
	{
		out[o++] = *p++;
	}
	out[o] = '\0';
	while (o > 0 && (out[o - 1] == '!' || out[o - 1] == '.' || out[o - 1] == ' '
	                 || out[o - 1] == '\t' || out[o - 1] == '"' || out[o - 1] == ':'
	                 || out[o - 1] == ')' || out[o - 1] == '\n' || out[o - 1] == '\r'))
	{
		out[--o] = '\0';
	}
}

/**
 * @brief Remove every occurrence of a fixed token from str in place.
 */
static void WTV_StripToken(char *str, const char *token)
{
	size_t tlen = strlen(token);
	char   *src = str, *dst = str;

	if (!tlen)
	{
		return;
	}
	while (*src)
	{
		if (!Q_strncmp(src, token, tlen))
		{
			src += tlen;
		}
		else
		{
			*dst++ = *src++;
		}
	}
	*dst = '\0';
}

/**
 * @brief Classify a reliable notify/print string (from "cp"/"cpm") into an
 *        action event. Names are extracted best-effort (colour-stripped) while
 *        the full raw text (with colour codes) always rides along in "text".
 */
static void WTV_ClassifyNotify(const char *raw)
{
	char clean[512];
	char name[128];

	if (!raw || !raw[0])
	{
		return;
	}
	Q_strncpyz(clean, raw, sizeof(clean));
	Q_CleanStr(clean); /* strip ^x colour codes for keyword matching */

	/* strip ET localization markers so keyword matches and extracted names are
	 * not polluted by "[lon]"/"[lof]"/"[lc]" wrappers */
	WTV_StripToken(clean, "[lon]");
	WTV_StripToken(clean, "[lof]");
	WTV_StripToken(clean, "[lc]");

	/* --- revive --- */
	if (Q_stristr(clean, "revived by"))
	{
		WTV_ExtractAfter(clean, "revived by", name, sizeof(name));
		WTV_Action("revive", "medic", name, NULL, NULL, raw);
		return;
	}
	if (Q_stristr(clean, "have revived") || Q_stristr(clean, "you revived"))
	{
		WTV_ExtractAfter(clean, "revived", name, sizeof(name));
		WTV_Action("revive", "target", name, NULL, NULL, raw);
		return;
	}

	/* NB: "Killed by X" cp text is intentionally NOT classified as a kill -
	 * kills are now sourced from snapshot obituary events (see
	 * CL_WtvControl_OnSnapshot), which are authoritative and carry both slots.
	 * Such text falls through to the "other" fallback below. */

	/* --- dynamite / landmine --- */
	if (Q_stristr(clean, "dynamite") || Q_stristr(clean, "landmine"))
	{
		if (Q_stristr(clean, "defused") || Q_stristr(clean, "disarmed"))
		{
			WTV_Action("dynamite_defuse", NULL, NULL, NULL, NULL, raw);
			return;
		}
		if (Q_stristr(clean, "explod") || Q_stristr(clean, "destroyed"))
		{
			WTV_Action("dynamite_explode", NULL, NULL, NULL, NULL, raw);
			return;
		}
		if (Q_stristr(clean, "armed") || Q_stristr(clean, "planted") || Q_stristr(clean, "is set"))
		{
			WTV_Action("dynamite_plant", NULL, NULL, NULL, NULL, raw);
			return;
		}
	}

	/* --- objective / flag / documents / gold --- */
	if (Q_stristr(clean, "objective") || Q_stristr(clean, "documents")
	    || Q_stristr(clean, "gold") || Q_stristr(clean, "flag"))
	{
		if (Q_stristr(clean, "returned"))
		{
			WTV_Action("objective_return", NULL, NULL, NULL, NULL, raw);
			return;
		}
		if (Q_stristr(clean, "secured"))
		{
			WTV_Action("objective_secured", NULL, NULL, NULL, NULL, raw);
			return;
		}
		if (Q_stristr(clean, "captured") || Q_stristr(clean, "checkpoint"))
		{
			WTV_Action("checkpoint", NULL, NULL, NULL, NULL, raw);
			return;
		}
		if (Q_stristr(clean, "stole") || Q_stristr(clean, "taken")
		    || Q_stristr(clean, "picked up") || Q_stristr(clean, "have the")
		    || Q_stristr(clean, "have taken") || Q_stristr(clean, "grabbed"))
		{
			WTV_Action("objective_taken", NULL, NULL, NULL, NULL, raw);
			return;
		}
		/* objective-flavoured but unclassified -> let the agent decide */
		WTV_Action("other", NULL, NULL, NULL, NULL, raw);
		return;
	}

	/* --- construction (MG nest / command post built or destroyed) --- */
	if (Q_stristr(clean, "constructed") || Q_stristr(clean, "command post")
	    || Q_stristr(clean, "has been built") || Q_stristr(clean, "has been destroyed")
	    || (Q_stristr(clean, "mg") && Q_stristr(clean, "nest")))
	{
		WTV_Action("construction", NULL, NULL, NULL, NULL, raw);
		return;
	}

	/* --- checkpoint / capture (non-flag wording) --- */
	if (Q_stristr(clean, "captured") || Q_stristr(clean, "checkpoint"))
	{
		WTV_Action("checkpoint", NULL, NULL, NULL, NULL, raw);
		return;
	}

	/* --- round end --- */
	if (Q_stristr(clean, "wins") || Q_stristr(clean, "win!")
	    || Q_stristr(clean, "timelimit") || Q_stristr(clean, "time limit")
	    || Q_stristr(clean, "round over") || Q_stristr(clean, "map is over"))
	{
		WTV_Action("round_end", NULL, NULL, NULL, NULL, raw);
		return;
	}

	/* --- anything else we could see but not classify --- */
	WTV_Action("other", NULL, NULL, NULL, NULL, raw);
}

static int WTV_PlayerCsBase(void);
static const char *WTV_PlayerCs(int clientNum, int base);
static void WTV_ResolveClientName(int clientNum, int base, char *out, size_t outSize);

/**
 * @brief Value of an uppercase hex digit, -1 for anything else.
 */
static int WTV_HexDigit(char c)
{
	if (c >= '0' && c <= '9')
	{
		return c - '0';
	}
	if (c >= 'A' && c <= 'F')
	{
		return c - 'A' + 10;
	}
	return -1;
}

/**
 * @brief Decode the "=XX" chat text encoding in place. N!tmod sends every
 *        chat/tchat text through it ('%', '=' and bytes >= 127 become "=XY";
 *        nitmod_custom src_2.60/game/nitmod_protocol.c NITMOD_EncodeText /
 *        NITMOD_DecodeText, cgame unescape_string: '=' + [2-9A-F][0-9A-F]),
 *        ETPro its c/tc text and private messages ("=%.02X", decoded by the
 *        cgame's FUN_000307f0 in re_etpro_326, which also takes 0/1 as the
 *        high digit and shows CR/LF/NUL as '.'). minHi is the lowest high
 *        digit taken (2 for N!tmod, 0 for ETPro).
 */
static void WTV_DecodeEqHex(char *s, int minHi)
{
	char *out = s;

	while (*s)
	{
		int hi = (s[0] == '=') ? WTV_HexDigit(s[1]) : -1;
		int lo = (hi >= minHi) ? WTV_HexDigit(s[2]) : -1;

		if (hi >= minHi && lo >= 0)
		{
			char c = (char)((hi << 4) | lo);

			*out++ = (c == '\0' || c == '\n' || c == '\r') ? '.' : c;
			s     += 3;
			continue;
		}
		*out++ = *s++;
	}
	*out = '\0';
}

/**
 * @brief Length of the well-formed multi-byte UTF-8 sequence at s (2..4,
 *        no overlongs or surrogates), 0 when s does not start one.
 */
static int WTV_Utf8SeqLen(const char *s)
{
	const unsigned char *u = (const unsigned char *)s;
	int                 n, k;
	unsigned char       lo = 0x80, hi = 0xBF;

	if (u[0] >= 0xC2 && u[0] <= 0xDF)
	{
		n = 2;
	}
	else if (u[0] >= 0xE0 && u[0] <= 0xEF)
	{
		n = 3;
		lo = (u[0] == 0xE0) ? 0xA0 : 0x80;
		hi = (u[0] == 0xED) ? 0x9F : 0xBF;
	}
	else if (u[0] >= 0xF0 && u[0] <= 0xF4)
	{
		n = 4;
		lo = (u[0] == 0xF0) ? 0x90 : 0x80;
		hi = (u[0] == 0xF4) ? 0x8F : 0xBF;
	}
	else
	{
		return 0;
	}
	if (u[1] < lo || u[1] > hi)
	{
		return 0;
	}
	for (k = 2; k < n; k++)
	{
		if ((u[k] & 0xC0) != 0x80)
		{
			return 0;
		}
	}
	return n;
}

/**
 * @brief Whether a whole argument is a non-negative decimal number.
 */
static qboolean WTV_IsNumber(const char *s)
{
	if (!*s)
	{
		return qfalse;
	}
	for (; *s; s++)
	{
		if (*s < '0' || *s > '9')
		{
			return qfalse;
		}
	}
	return qtrue;
}

/**
 * @brief Whether a chat line with the "^1TV^7: " prefix really comes from an
 *        ETLTV TV server. A player may call himself "^1TV", so the sender
 *        slot must not be a player of that name, and the camera's own player
 *        info string must be missing (tvgame never writes the viewer's own
 *        one: etlegacy src/tvgame/tvg_client.c L726-815; any player info
 *        string with our name counts, whatever the mod's layout).
 */
static qboolean WTV_IsTvLine(int clientNum)
{
	char mine[256];
	char his[256];
	int  i;

	if (clientNum >= 0)
	{
		const char *cs = WTV_PlayerCs(clientNum, WTV_PlayerCsBase());

		Q_strncpyz(his, cs[0] ? Info_ValueForKey(cs, "n") : "", sizeof(his));
		Q_CleanStr(his);
		if (!Q_stricmp(his, "TV"))
		{
			return qfalse;
		}
	}
	Q_strncpyz(mine, Cvar_VariableString("name"), sizeof(mine));
	Q_CleanStr(mine);
	if (!mine[0])
	{
		return qtrue;
	}
	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		const char *cs = cl.gameState.stringData + cl.gameState.stringOffsets[i];

		if (!cs[0] || !WTV_IsPlayerCs(cs))
		{
			continue;
		}
		Q_strncpyz(his, Info_ValueForKey(cs, "n"), sizeof(his));
		Q_CleanStr(his);
		if (!Q_stricmp(his, mine))
		{
			return qfalse;
		}
	}
	return qtrue;
}

/**
 * @brief Forward one chat line to the agent: {"ev":"chat","team":<bool>,
 *        "client":<slot|-1>,"name":"..","self":<bool>,"text":"..",
 *        ["private":true,]["tv":true,]"svtime":..}. text is the line as the
 *        mod sent it ("^7name^7: ^2message", colour codes kept), name is the
 *        sender's raw name from the configstrings so the agent can split name
 *        and message. client -1 = server console. self marks lines said by
 *        this client (the agent's own "say"), so they are not echoed back.
 *        Never during demo playback: a replay instance must not re-announce
 *        old chat.
 *
 * textArg/slotArg: chat/tchat carry the text in Argv(1) and the sender in
 * Argv(2); ETPro's c/tc/bc carry the slot first and the bare message second
 * (re_etpro_326 qagame/G_Say.c: "%s %d \"%s\"" and "%s %d \"%s\" %d %d %d").
 *
 * Mod text is cleaned first: N!tmod's and ETPro's "=XX" encoding (gamename
 * "nitmod": nitmod_custom src_2.60/game/g_local.h GAMEVERSION; "etpro":
 * re_etpro_326 qagame/G_RegisterCvars.c), ET:Legacy's "\u{N}" escapes for
 * non-ASCII and ';' '%' '"' (CG_MessageSend_f / Console_Key; the legacy
 * cgame unescapes chat the same way), then control bytes are dropped.
 * Localisation markers ("[lof]", "[lon]", legacy's leading "^<c>[nol]") are
 * removed, and a team line's "(name^7) (location): " prefix is cut to the
 * bare message (the name rides in "name").
 *
 * "private":true marks a private message (ETPub/silEnT "<from> -> <to>:
 * (<n> recipients): <msg>", etpub src/game/g_cmds.c L321-429; ETPro
 * "(private to '<pattern>')", re_etpro_326 qagame/FUN_0001df10.c; N!tmod's
 * header line with sender -2, nitmod_custom src_2.60/game/g_cmds.c
 * L4390-4450): the agent must never show it. "tv":true marks a viewer of an
 * ETLTV TV server: "^1TV^7: ^7<name>^7: ^2<msg>" with the TV server's own
 * client index (etlegacy src/tvgame/tvg_cmds.c L844-953, TVG_SayTo/TVG_Say),
 * so client is -1, the name comes from the text and self from our name;
 * only when WTV_IsTvLine agrees (not a player named "^1TV").
 */
static void WTV_EmitChat(qboolean team, int textArg, int slotArg)
{
	char       raw[MAX_STRING_CHARS];
	char       text[MAX_SAY_TEXT + 64];
	char       clean[MAX_SAY_TEXT + 64];
	char       name[MAX_NAME_LENGTH + 8];
	char       escText[(MAX_SAY_TEXT + 64) * 2];
	char       escName[(MAX_NAME_LENGTH + 8) * 6];
	char       line[1024];
	const char *a2;
	const char *game = WTV_ServerGame();
	int        clientNum = -1;
	int        i, j;
	qboolean   priv = qfalse;
	qboolean   tv   = qfalse;
	qboolean   self = qfalse;

	if (clc.demo.playing)
	{
		return;
	}
	Q_strncpyz(raw, Cmd_Argv(textArg), sizeof(raw));
	if (!Q_stricmp(game, "nitmod"))
	{
		WTV_DecodeEqHex(raw, 2);
	}
	else if (!Q_stricmp(game, "etpro"))
	{
		WTV_DecodeEqHex(raw, 0);
	}
	if (strstr(raw, "\\u{"))
	{
		Q_UnescapeUnicodeInPlace(raw, sizeof(raw));
	}
	/* control bytes dropped; the result is valid UTF-8 for the agent's JSON:
	 * a whole UTF-8 sequence is kept (never cut at the end of the buffer),
	 * any other byte >= 0x80 is Latin-1 (what 2.60 clients type, e.g. an
	 * N!tmod/ETPro "=E4") and becomes its 2-byte UTF-8 form */
	for (i = 0, j = 0; raw[i]; )
	{
		unsigned char c = (unsigned char)raw[i];
		int           w = WTV_Utf8SeqLen(raw + i);

		if (c < 0x20) /* 0x19 chat escape, CR/LF, ... */
		{
			i++;
			continue;
		}
		if (w > 1)
		{
			if (j + w > (int)sizeof(text) - 1)
			{
				break;
			}
			Com_Memcpy(text + j, raw + i, w);
			j += w;
			i += w;
			continue;
		}
		if (c >= 0x80)
		{
			if (j + 2 > (int)sizeof(text) - 1)
			{
				break;
			}
			text[j++] = (char)(0xC0 | (c >> 6));
			text[j++] = (char)(0x80 | (c & 0x3F));
			i++;
			continue;
		}
		if (j + 1 > (int)sizeof(text) - 1)
		{
			break;
		}
		text[j++] = raw[i++];
	}
	text[j] = '\0';

	/* localisation markers the cgame removes when it shows the line */
	if (text[0] == Q_COLOR_ESCAPE && text[1] && !Q_strncmp(text + 2, "[nol]", 5))
	{
		memmove(text, text + 7, strlen(text + 7) + 1);
	}
	WTV_StripToken(text, "[lof]");
	WTV_StripToken(text, "[lon]");
	if (!text[0])
	{
		return;
	}

	a2 = Cmd_Argv(slotArg);
	if (WTV_IsNumber(a2))
	{
		clientNum = Q_atoi(a2);
		if (clientNum < 0 || clientNum >= MAX_CLIENTS)
		{
			clientNum = -1;
		}
	}
	else if (!strcmp(a2, "-2") && !Q_stricmp(game, "nitmod"))
	{
		priv = qtrue; /* N!tmod private message header */
	}

	Q_strncpyz(clean, text, sizeof(clean));
	Q_CleanStr(clean);
	if ((strstr(clean, " -> ") && strstr(clean, "recipients):")) || strstr(clean, "(private to '"))
	{
		priv = qtrue;
	}

	name[0] = '\0';
	if (!Q_strncmp(text, "^1TV^7: ", 8) && WTV_IsTvLine(clientNum))
	{
		const char *p = text + 8;
		const char *e;
		char       mine[MAX_NAME_LENGTH + 8];
		char       his[MAX_NAME_LENGTH + 8];

		tv        = qtrue;
		clientNum = -1;
		if (!Q_strncmp(p, "^7", 2))
		{
			p += 2;
		}
		e = strstr(p, "^7: ");
		if (e && e - p < (int)sizeof(name))
		{
			Q_strncpyz(name, p, (int)(e - p) + 1);
		}
		Q_strncpyz(his, name, sizeof(his));
		Q_CleanStr(his);
		Q_strncpyz(mine, Cvar_VariableString("name"), sizeof(mine));
		Q_CleanStr(mine);
		self = (qboolean)(his[0] && !Q_stricmp(his, mine));
	}
	else if (clientNum >= 0)
	{
		WTV_ResolveClientName(clientNum, WTV_PlayerCsBase(), name, sizeof(name));
		self = (qboolean)(clientNum == clc.clientNum);
	}

	/* team chat: "(name^7) (location): msg" or "(name^7): msg" -> msg */
	if (name[0] && !tv && text[0] == '(')
	{
		size_t nl = strlen(name);

		if (!Q_strncmp(text + 1, name, nl) && !Q_strncmp(text + 1 + nl, "^7)", 3))
		{
			const char *p = text + 1 + nl + 3;

			if (!Q_strncmp(p, " (", 2))
			{
				p = strstr(p + 2, "): ");
				p = p ? p + 1 : NULL;
			}
			if (p && !Q_strncmp(p, ": ", 2) && p[2])
			{
				memmove(text, p + 2, strlen(p + 2) + 1);
			}
		}
	}

	escText[0] = escName[0] = '\0';
	WTV_JsonEscape(escText, sizeof(escText), text);
	WTV_JsonEscape(escName, sizeof(escName), name);
	Com_sprintf(line, sizeof(line),
	            "{\"ev\":\"chat\",\"team\":%s,\"client\":%d,\"name\":\"%s\",\"self\":%s,\"text\":\"%s\"%s%s,\"svtime\":%d}",
	            team ? "true" : "false", clientNum, escName, self ? "true" : "false",
	            escText, priv ? ",\"private\":true" : "", tv ? ",\"tv\":true" : "", WTV_ServerTime());
	WTV_QueueLine(line);
}

/**
 * @brief Called from CL_GetServerCommand for every reliable server command,
 *        after Cmd_TokenizeString. Reads Cmd_Argv only (never mutates the
 *        tokenizer). Enabled-gated so cl_wtvPort 0 is a strict no-op.
 */
void CL_WtvControl_ServerCommand(void)
{
	const char *verb;

	if (!CL_WtvControl_Enabled())
	{
		return;
	}
	verb = Cmd_Argv(0);
	if (!verb[0])
	{
		return;
	}

	/* "cp" = center print, "cpm" = popup message: the notify/announce channel
	 * that carries objective, dynamite, construction, revive and death text. */
	if (!Q_stricmp(verb, "cp") || !Q_stricmp(verb, "cpm"))
	{
		WTV_ClassifyNotify(Cmd_Argv(1));
	}
	else if (!Q_stricmp(verb, "chat") || !Q_stricmp(verb, "tchat"))
	{
		WTV_EmitChat(!Q_stricmp(verb, "tchat"), 1, 2);
	}
	else if ((!Q_stricmp(verb, "c") || !Q_stricmp(verb, "tc") || !Q_stricmp(verb, "bc"))
	         && Cmd_Argc() >= 3 && WTV_IsNumber(Cmd_Argv(1)))
	{
		/* ETPro player chat: c = public, tc = team, bc = fireteam (the verbs
		 * hash to ETPRO_CHAT_HASH / ETPRO_TCHAT_HASH in etlegacy
		 * src/tvgame/tvg_cmds.c L1497-1605); the numeric slot guards against
		 * other mods' commands of the same name */
		WTV_EmitChat(Q_stricmp(verb, "c") != 0, 2, 1);
	}
}

/*
================================================================================
Kill events from snapshot entity events (PART 1b)

Kills are not in the reliable command stream on the client - they arrive as
EV_OBITUARY *entity events* inside snapshots, which cgame reads in CG_Obituary.
We read the same snapshot entities engine-side (cl.snap / cl.parseEntities) when
a new valid snapshot is parsed and emit an authoritative "kill"/"selfkill"
action per obituary, carrying both absolute client slots.

Field mapping mirrors CG_Obituary exactly:
  victim   = es->otherEntityNum   (client num, i.e. absolute slot)
  attacker = es->otherEntityNum2  (client num; out-of-range => world)
  mod      = es->eventParm        (meansOfDeath_t)
Obituaries are temp entities (eType == ET_EVENTS + EV_OBITUARY). De-dup mirrors
cgame's centity_t.previousEvent: fire once per continuous presence of the event
entity, re-arm when it leaves the snapshot.
================================================================================
*/

static int WTV_ObituaryType(void);
static const char *WTV_ServerGame(void);

/**
 * @brief Map a meansOfDeath_t to a short weapon/cause name. Enum-name based so
 *        it is robust against MOD_* reordering. Returns NULL if unmapped.
 */
static const char *WTV_ModName(int mod)
{
	switch (mod)
	{
	case MOD_MACHINEGUN:        return "mg";
	case MOD_BROWNING:          return "browning";
	case MOD_MG42:              return "mg42";
	case MOD_GRENADE:           return "grenade";
	case MOD_KNIFE:             return "knife";
	case MOD_LUGER:             return "luger";
	case MOD_COLT:              return "colt";
	case MOD_MP40:              return "mp40";
	case MOD_THOMPSON:          return "thompson";
	case MOD_STEN:              return "sten";
	case MOD_GARAND:            return "garand";
	case MOD_SILENCER:          return "luger_silenced";
	case MOD_FG42:              return "fg42";
	case MOD_FG42SCOPE:         return "fg42_scope";
	case MOD_PANZERFAUST:       return "panzerfaust";
	case MOD_GRENADE_LAUNCHER:  return "grenade";
	case MOD_FLAMETHROWER:      return "flamethrower";
	case MOD_GRENADE_PINEAPPLE: return "grenade";
	case MOD_MAPMORTAR:         return "mapmortar";
	case MOD_MAPMORTAR_SPLASH:  return "mapmortar_splash";
	case MOD_KICKED:            return "kicked";
	case MOD_DYNAMITE:          return "dynamite";
	case MOD_AIRSTRIKE:         return "airstrike";
	case MOD_SYRINGE:           return "syringe";
	case MOD_AMMO:              return "ammo";
	case MOD_ARTY:              return "artillery";
	case MOD_WATER:             return "water";
	case MOD_SLIME:             return "slime";
	case MOD_LAVA:              return "lava";
	case MOD_CRUSH:             return "crush";
	case MOD_TELEFRAG:          return "telefrag";
	case MOD_FALLING:           return "falling";
	case MOD_SUICIDE:           return "suicide";
	case MOD_TARGET_LASER:      return "target_laser";
	case MOD_TRIGGER_HURT:      return "trigger_hurt";
	case MOD_EXPLOSIVE:         return "explosive";
	case MOD_CARBINE:           return "carbine";
	case MOD_KAR98:             return "kar98";
	case MOD_GPG40:             return "gpg40";
	case MOD_M7:                return "m7";
	case MOD_LANDMINE:          return "landmine";
	case MOD_SATCHEL:           return "satchel";
	case MOD_SMOKEBOMB:         return "smokebomb";
	case MOD_MOBILE_MG42:       return "mobile_mg42";
	case MOD_SILENCED_COLT:     return "colt_silenced";
	case MOD_GARAND_SCOPE:      return "garand_scope";
	case MOD_CRUSH_CONSTRUCTION:                 return "crush_construction";
	case MOD_CRUSH_CONSTRUCTIONDEATH:            return "crush_construction";
	case MOD_CRUSH_CONSTRUCTIONDEATH_NOATTACKER: return "crush_construction";
	case MOD_K43:               return "k43";
	case MOD_K43_SCOPE:         return "k43_scope";
	case MOD_MORTAR:            return "mortar";
	case MOD_AKIMBO_COLT:       return "akimbo_colt";
	case MOD_AKIMBO_LUGER:      return "akimbo_luger";
	case MOD_AKIMBO_SILENCEDCOLT:  return "akimbo_colt_silenced";
	case MOD_AKIMBO_SILENCEDLUGER: return "akimbo_luger_silenced";
	case MOD_SMOKEGRENADE:      return "smokegrenade";
	case MOD_SWAP_PLACES:       return "swap_places";
	case MOD_SWITCHTEAM:        return "switchteam";
	case MOD_SHOVE:             return "shove";
	case MOD_KNIFE_KABAR:       return "knife_kabar";
	case MOD_MOBILE_BROWNING:   return "mobile_browning";
	case MOD_MORTAR2:           return "mortar2";
	case MOD_BAZOOKA:           return "bazooka";
	case MOD_BACKSTAB:          return "backstab";
	case MOD_MP34:              return "mp34";
	default:                    return NULL;
	}
}

/*
 * meansOfDeath_t of ET 2.60 as a name table, literally from its modNames[]
 * (enemy_territory_gpl src/game/g_combat.c L262-357, the same order as
 * bg_public.h L1389-1490). It is NOT the ET:Legacy enum: legacy dropped
 * ROCKET, SNOOPERSCOPE, CROSS, GRABBER and TRIPMINE, so the numbers differ
 * from 5 on. Used for gamename "etmain" (enemy_territory_gpl
 * src/game/g_local.h GAMEVERSION) and "etpub" (etpub src/game/g_local.h),
 * whose enum is the same plus the tail below (etpub src/game/bg_public.h
 * L1494-1650). Other mods (ETPro, N!tmod, Jaymod, NoQuarter, silEnT, TC:E)
 * keep the numeric "mod" only.
 */
static const char *const wtv_modNames260[] =
{
	NULL,                 /* MOD_UNKNOWN */
	"mg",                 /* MOD_MACHINEGUN */
	"browning",
	"mg42",
	"grenade",
	"rocket",
	"knife",
	"luger",
	"colt",
	"mp40",
	"thompson",           /* 10 */
	"sten",
	"garand",
	"snooperscope",
	"luger_silenced",     /* MOD_SILENCER */
	"fg42",
	"fg42_scope",
	"panzerfaust",
	"grenade",            /* MOD_GRENADE_LAUNCHER */
	"flamethrower",
	"grenade",            /* 20 MOD_GRENADE_PINEAPPLE */
	"cross",
	"mapmortar",
	"mapmortar_splash",
	"kicked",
	"grabber",
	"dynamite",
	"airstrike",
	"syringe",
	"ammo",
	"artillery",          /* 30 MOD_ARTY */
	"water",
	"slime",
	"lava",
	"crush",
	"telefrag",
	"falling",
	"suicide",
	"target_laser",
	"trigger_hurt",
	"explosive",          /* 40 */
	"carbine",
	"kar98",
	"gpg40",
	"m7",
	"landmine",
	"satchel",
	"tripmine",
	"smokebomb",
	"mobile_mg42",
	"colt_silenced",      /* 50 */
	"garand_scope",
	"crush_construction",
	"crush_construction", /* MOD_CRUSH_CONSTRUCTIONDEATH */
	"crush_construction", /* MOD_CRUSH_CONSTRUCTIONDEATH_NOATTACKER */
	"k43",
	"k43_scope",
	"mortar",
	"akimbo_colt",
	"akimbo_luger",
	"akimbo_colt_silenced",  /* 60 */
	"akimbo_luger_silenced",
	"smokegrenade",
	"swap_places",
	"switchteam"          /* 64 MOD_SWITCHTEAM */
};

/* ETPub's additions after MOD_SWITCHTEAM (etpub src/game/bg_public.h L1596-1650) */
static const char *const wtv_modNamesEtpub[] =
{
	"goomba",             /* 65 */
	"poison",
	"fear",
	"thrown_knife",
	"reflected_ff"
};

/**
 * @brief Weapon/cause name of an obituary's meansOfDeath on this server's
 *        mod, NULL when the mod's enum is not verified (numeric "mod" only).
 */
static const char *WTV_KillWeapon(int mod)
{
	const char *game = WTV_ServerGame();
	int        n260  = (int)ARRAY_LEN(wtv_modNames260);

	if (!Q_stricmp(game, "legacy"))
	{
		return (WTV_ObituaryType() == ET_EVENTS + EV_OBITUARY) ? WTV_ModName(mod) : NULL;
	}
	if (mod < 0)
	{
		return NULL;
	}
	if (!Q_stricmp(game, "etmain") || !Q_stricmp(game, "etpub"))
	{
		if (mod < n260)
		{
			return wtv_modNames260[mod];
		}
		if (!Q_stricmp(game, "etpub") && mod - n260 < (int)ARRAY_LEN(wtv_modNamesEtpub))
		{
			return wtv_modNamesEtpub[mod - n260];
		}
	}
	return NULL;
}

/**
 * @brief WTV_PlayerBase without the reliability flag: csIndex = base +
 *        clientNum, -1 if no player block is present.
 */
static int WTV_PlayerCsBase(void)
{
	qboolean reliable;

	return WTV_PlayerBase(&reliable);
}

/**
 * @brief A client's player info string from the gamestate ("" on a miss).
 */
static const char *WTV_PlayerCs(int clientNum, int base)
{
	int idx;

	if (clientNum < 0 || clientNum >= MAX_CLIENTS || base < 0)
	{
		return "";
	}
	idx = base + clientNum;
	if (idx < 0 || idx >= MAX_CONFIGSTRINGS)
	{
		return "";
	}
	return cl.gameState.stringData + cl.gameState.stringOffsets[idx];
}

/**
 * @brief Resolve a client number to its raw name (colour codes kept) from the
 *        gamestate configstrings, using the absolute-slot base. Empty on miss.
 */
static void WTV_ResolveClientName(int clientNum, int base, char *out, size_t outSize)
{
	const char *cs = WTV_PlayerCs(clientNum, base);

	out[0] = '\0';
	if (!cs[0])
	{
		return;
	}
	Q_strncpyz(out, Info_ValueForKey(cs, "n"), outSize);
}

/**
 * @brief Emit a single kill/selfkill action for one obituary event.
 *        "team_kill":true when both are players of the same team (the server
 *        sends a teamkill as an ordinary obituary; only the cgame compares
 *        teams, enemy_territory_gpl src/cgame/cg_event.c L383-400). A team
 *        switch kills the player with MOD_SWITCHTEAM, which the cgame never
 *        shows (cg_event.c L157-170: "case MOD_SWITCHTEAM: return;"); where
 *        the mod's table names it, nothing is sent.
 */
static void WTV_EmitKill(int victim, int attacker, int mod, int base)
{
	char        line[1024];
	char        vName[MAX_NAME_LENGTH];
	char        aName[MAX_NAME_LENGTH];
	char        vEsc[MAX_NAME_LENGTH * 2 + 4];
	char        aEsc[MAX_NAME_LENGTH * 2 + 4];
	const char *weap = WTV_KillWeapon(mod);
	int         svt  = WTV_ServerTime();
	qboolean    world = (qboolean)(attacker < 0 || attacker >= MAX_CLIENTS || attacker == ENTITYNUM_WORLD);
	qboolean    self  = (qboolean)(!world && attacker == victim);

	if (weap && !strcmp(weap, "switchteam"))
	{
		Com_DPrintf("wtv kill: %d switched teams (not sent)\n", victim);
		return;
	}

	WTV_ResolveClientName(victim, base, vName, sizeof(vName));
	vEsc[0] = '\0';
	WTV_JsonEscape(vEsc, sizeof(vEsc), vName);

	if (world || self)
	{
		/* world death or suicide -> selfkill, attacker fields omitted */
		Com_sprintf(line, sizeof(line),
		            "{\"ev\":\"action\",\"kind\":\"selfkill\",\"svtime\":%d,"
		            "\"victim\":\"%s\",\"victim_slot\":%d,\"mod\":%d",
		            svt, vEsc, victim, mod);
	}
	else
	{
		char vTeam[8];
		char aTeam[8];

		WTV_ResolveClientName(attacker, base, aName, sizeof(aName));
		aEsc[0] = '\0';
		WTV_JsonEscape(aEsc, sizeof(aEsc), aName);
		Com_sprintf(line, sizeof(line),
		            "{\"ev\":\"action\",\"kind\":\"kill\",\"svtime\":%d,"
		            "\"attacker\":\"%s\",\"attacker_slot\":%d,"
		            "\"victim\":\"%s\",\"victim_slot\":%d,\"mod\":%d",
		            svt, aEsc, attacker, vEsc, victim, mod);

		vTeam[0] = aTeam[0] = '\0';
		if (WTV_IsPlayerCs(WTV_PlayerCs(victim, base)) && WTV_IsPlayerCs(WTV_PlayerCs(attacker, base)))
		{
			Q_strncpyz(vTeam, Info_ValueForKey(WTV_PlayerCs(victim, base), "t"), sizeof(vTeam));
			Q_strncpyz(aTeam, Info_ValueForKey(WTV_PlayerCs(attacker, base), "t"), sizeof(aTeam));
		}
		if (vTeam[0] && !strcmp(vTeam, aTeam))
		{
			Q_strcat(line, sizeof(line), ",\"team_kill\":true");
		}
	}
	if (weap)
	{
		Q_strcat(line, sizeof(line), va(",\"weapon\":\"%s\"", weap));
	}
	Q_strcat(line, sizeof(line), "}");

	WTV_QueueLine(line);
	Com_DPrintf("wtv kill: %d -> %d (mod %d) svtime %d\n", attacker, victim, mod, svt);
}

/*
 * The obituary's eType is the mod's ET_EVENTS + EV_OBITUARY, and mods number
 * both lists differently (checked in their sources / decompiled modules):
 *   ET:Legacy mod  62 + 68 = 130
 *   ETPro 3.2.6    ET_EVENTS 61 (G_TempEntity adds 0x3d)
 *   silEnT 0.9.0   EV_OBITUARY 63 (EV_PAIN..EV_DEATH3 removed)
 *   TC:E 0.49      62 + 75 = 137 (found with a TC:E server)
 * So legacy and TC:E servers get their known value; on every other mod the
 * client learns it: an obituary is a new event entity whose victim
 * (otherEntityNum) has just died - the victim's player entity gets EF_DEAD, or
 * the followed player's playerState turns PM_DEAD, or the cgame prints a line
 * with the victim's name (every SDK cgame prints its obituary text to the
 * console) right after it. A type is taken after WTV_OBIT_LEARN_HITS such
 * deaths with few misses (victim seen alive after the event, or nothing at all
 * within WTV_OBIT_WINDOW_MS) and at least one victim outside slot 0 (many
 * events leave otherEntityNum at 0), and only with a lead of at least one net
 * hit over every other type; a learned type that keeps missing is dropped and
 * learned again. cl_wtvObitType > 0 forces a type, -1 always
 * learns (also on legacy/TC:E).
 */
#define WTV_OBIT_TCE        137
#define WTV_OBIT_LEARN_HITS 3
#define WTV_OBIT_TYPE_MIN   32   /* freestanding events start at ET_EVENTS (61/62 in SDK mods) */
#define WTV_OBIT_TYPE_MAX   255  /* eType travels in 8 bits */
#define WTV_OBIT_MAX_CANDS  32
#define WTV_OBIT_WINDOW_MS  1500 /* the cgame prints once it renders a frame */
#define WTV_BASE_UNSET      (-2) /* player base not computed yet this snapshot */

typedef struct
{
	int      type;
	int      victim;
	int      seq;
	int      time;                    /* cls.realtime when seen */
	qboolean named;                   /* the victim's name was printed since */
	char     name[MAX_NAME_LENGTH];   /* victim's name, colour codes removed */
} wtvObitCand_t;

static char          wtv_obitGame[64];                   /* gamename the learning belongs to */
static int           wtv_obitLearned;                    /* learned eType, 0 = none yet */
static int           wtv_obitHits[WTV_OBIT_TYPE_MAX + 1];
static int           wtv_obitMiss[WTV_OBIT_TYPE_MAX + 1];
static qboolean      wtv_obitOther[WTV_OBIT_TYPE_MAX + 1]; /* a hit with a victim other than slot 0 */
static wtvObitCand_t wtv_obitCands[WTV_OBIT_MAX_CANDS];
static int           wtv_obitNumCands;
static int           wtv_obitSeq;                        /* snapshots seen */
static signed char   wtv_obitDead[MAX_CLIENTS];          /* last snapshot: -1 unseen, 0 alive, 1 dead */
static int           wtv_obitDiedAt[MAX_CLIENTS];        /* seq of the last alive -> dead change */
static int           wtv_obitEvType[MAX_GENTITIES];      /* eType of each event entity last snapshot, 0 = none */

/**
 * @brief The server's mod (serverinfo gamename), "" when not connected.
 */
static const char *WTV_ServerGame(void)
{
	const char *info;

	if (cls.state < CA_CONNECTED)
	{
		return "";
	}
	info = cl.gameState.stringData + cl.gameState.stringOffsets[CS_SERVERINFO];
	return Info_ValueForKey(info, "gamename");
}

/**
 * @brief A gamename as a cl_wtvObitLearned key: spaces and ':' become '_'
 *        (RtcwPro's is "RtcwPro 1.4").
 */
static void WTV_ObitCacheKey(const char *game, char *out, size_t outSize)
{
	char *c;

	Q_strncpyz(out, game, outSize);
	for (c = out; *c; c++)
	{
		if (*c == ' ' || *c == ':')
		{
			*c = '_';
		}
	}
}

/**
 * @brief The eType remembered for a mod in cl_wtvObitLearned, 0 if none.
 */
static int WTV_ObitCacheGet(const char *gamename)
{
	char        tok[96];
	char        game[64];
	const char *p;
	size_t      gl;

	WTV_ObitCacheKey(gamename, game, sizeof(game));
	gl = strlen(game);
	if (!cl_wtvObitLearned || !game[0])
	{
		return 0;
	}
	p = cl_wtvObitLearned->string;
	while (*p)
	{
		size_t n = strcspn(p, " ");

		if (n < sizeof(tok))
		{
			Com_Memcpy(tok, p, n);
			tok[n] = '\0';
			if (n > gl + 1 && tok[gl] == ':' && !Q_stricmpn(tok, game, (int)gl))
			{
				int t = atoi(tok + gl + 1);

				return (t >= WTV_OBIT_TYPE_MIN && t <= WTV_OBIT_TYPE_MAX) ? t : 0;
			}
		}
		p += n;
		while (*p == ' ')
		{
			p++;
		}
	}
	return 0;
}

/**
 * @brief Remember (type > 0) or forget (0) a mod's eType in cl_wtvObitLearned.
 */
static void WTV_ObitCacheSet(const char *gamename, int type)
{
	char        out[MAX_CVAR_VALUE_STRING];
	char        tok[96];
	char        game[64];
	const char *p;
	size_t      gl;

	WTV_ObitCacheKey(gamename, game, sizeof(game));
	gl = strlen(game);
	if (!cl_wtvObitLearned || !game[0])
	{
		return;
	}
	out[0] = '\0';
	if (type > 0)
	{
		Com_sprintf(out, sizeof(out), "%s:%d", game, type);
	}
	p = cl_wtvObitLearned->string;
	while (*p)
	{
		size_t n = strcspn(p, " ");

		if (n < sizeof(tok))
		{
			Com_Memcpy(tok, p, n);
			tok[n] = '\0';
			if (!(n > gl && tok[gl] == ':' && !Q_stricmpn(tok, game, (int)gl))
			    && strlen(out) + n + 2 < sizeof(out))
			{
				if (out[0])
				{
					Q_strcat(out, sizeof(out), " ");
				}
				Q_strcat(out, sizeof(out), tok);
			}
		}
		p += n;
		while (*p == ' ')
		{
			p++;
		}
	}
	Cvar_Set("cl_wtvObitLearned", out);
}

/**
 * @brief Forget everything learned about obituaries (other mod, or a bad lock).
 */
static void WTV_ObitResetLearning(void)
{
	wtv_obitLearned  = 0;
	wtv_obitNumCands = 0;
	Com_Memset(wtv_obitHits, 0, sizeof(wtv_obitHits));
	Com_Memset(wtv_obitMiss, 0, sizeof(wtv_obitMiss));
	Com_Memset(wtv_obitOther, 0, sizeof(wtv_obitOther));
}

/**
 * @brief Known obituary eType of the server's mod, 0 when it must be learned.
 */
static int WTV_ObitKnownType(void)
{
	const char *game = WTV_ServerGame();

	if (cl_wtvObitType && cl_wtvObitType->integer > 0)
	{
		return cl_wtvObitType->integer;
	}
	if (cl_wtvObitType && cl_wtvObitType->integer < 0)
	{
		return 0;
	}
	if (!Q_stricmpn(game, "tce", 3))
	{
		return WTV_OBIT_TCE;
	}
	if (!Q_stricmp(game, "legacy"))
	{
		return ET_EVENTS + EV_OBITUARY;
	}
	return 0;
}

/**
 * @brief The eType of an obituary event entity on this server: forced, known
 *        or learned; 0 while it is still being learned.
 */
static int WTV_ObituaryType(void)
{
	int known = WTV_ObitKnownType();

	return known ? known : wtv_obitLearned;
}

/**
 * @brief One snapshot of learning: note who just died, match earlier
 *        candidates, take new event entities as candidates, lock a type.
 */
static void WTV_ObitLearn(const qboolean *isNewEvent, int *base)
{
	signed char cur[MAX_CLIENTS];
	int         i, j;
	const char *game = WTV_ServerGame();

	if (Q_stricmp(game, wtv_obitGame))
	{
		Q_strncpyz(wtv_obitGame, game, sizeof(wtv_obitGame));
		WTV_ObitResetLearning();
		wtv_obitLearned = WTV_ObitCacheGet(game); /* checked like a fresh lock */
	}

	/* who is dead in this snapshot (visible players and the followed one) */
	Com_Memset(cur, -1, sizeof(cur));
	for (i = 0; i < cl.snap.numEntities; i++)
	{
		const entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + i) & (MAX_PARSE_ENTITIES - 1)];

		if (es->eType == ET_PLAYER && es->number >= 0 && es->number < MAX_CLIENTS)
		{
			cur[es->number] = (es->eFlags & EF_DEAD) ? 1 : 0;
		}
	}
	if (cl.snap.ps.pm_type != PM_SPECTATOR && cl.snap.ps.clientNum >= 0 && cl.snap.ps.clientNum < MAX_CLIENTS)
	{
		cur[cl.snap.ps.clientNum] = (cl.snap.ps.pm_type == PM_DEAD || cl.snap.ps.stats[STAT_HEALTH] <= 0) ? 1 : 0;
	}
	for (i = 0; i < MAX_CLIENTS; i++)
	{
		if (cur[i] == 1 && wtv_obitDead[i] == 0)
		{
			wtv_obitDiedAt[i] = wtv_obitSeq;
		}
		wtv_obitDead[i] = cur[i];
	}

	/* earlier candidates: seen alive a snapshot later -> miss (checked
	 * first: a real obituary's victim is never alive right after it, but
	 * EV_BULLET_HIT_FLESH of the killing shot carries the SHOOTER in
	 * otherEntityNum, enemy_territory_gpl src/game/g_weapon.c L3346-3398,
	 * and the shooter's name is in the obituary line); the victim died
	 * around the event or its name was printed -> hit; nothing within the
	 * window -> miss */
	for (i = 0, j = 0; i < wtv_obitNumCands; i++)
	{
		wtvObitCand_t *c    = &wtv_obitCands[i];
		int           died  = wtv_obitDiedAt[c->victim];

		if (cur[c->victim] == 0 && wtv_obitSeq > c->seq)
		{
			wtv_obitMiss[c->type]++;
		}
		else if (c->named || (cur[c->victim] == 1 && died >= c->seq - 1 && died <= wtv_obitSeq))
		{
			wtv_obitHits[c->type]++;
			if (c->victim != 0)
			{
				wtv_obitOther[c->type] = qtrue;
			}
		}
		else if (cls.realtime - c->time > WTV_OBIT_WINDOW_MS)
		{
			wtv_obitMiss[c->type]++;
		}
		else
		{
			wtv_obitCands[j++] = *c;
		}
	}
	wtv_obitNumCands = j;

	/* new event entities that look like an obituary become candidates */
	for (i = 0; i < cl.snap.numEntities; i++)
	{
		const entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + i) & (MAX_PARSE_ENTITIES - 1)];

		if (es->eType < WTV_OBIT_TYPE_MIN || es->eType > WTV_OBIT_TYPE_MAX || !isNewEvent[i])
		{
			continue;
		}
		if (es->otherEntityNum < 0 || es->otherEntityNum >= MAX_CLIENTS)
		{
			continue;
		}
		if (!(es->otherEntityNum2 >= 0 && es->otherEntityNum2 < MAX_CLIENTS) && es->otherEntityNum2 != ENTITYNUM_WORLD)
		{
			/* attacker is a client or the world: player_die turns every
			 * other killer into ENTITYNUM_WORLD (enemy_territory_gpl
			 * src/game/g_combat.c L479-510); EV_BULLET_HIT_WALL leaves
			 * ENTITYNUM_NONE there (g_weapon.c L3394-3398) */
			continue;
		}
		if (es->eventParm < 0 || es->eventParm > 255 || wtv_obitNumCands >= WTV_OBIT_MAX_CANDS)
		{
			continue;
		}
		{
			wtvObitCand_t *c = &wtv_obitCands[wtv_obitNumCands];

			if (*base == WTV_BASE_UNSET)
			{
				*base = WTV_PlayerCsBase(); /* only once a candidate exists */
			}
			WTV_ResolveClientName(es->otherEntityNum, *base, c->name, sizeof(c->name));
			Q_CleanStr(c->name);
			if (!c->name[0])
			{
				continue; /* no such player */
			}
			c->type  = es->eType;
			c->victim = es->otherEntityNum;
			c->seq   = wtv_obitSeq;
			c->time  = cls.realtime;
			c->named = qfalse;
			wtv_obitNumCands++;
		}
	}

	if (wtv_obitLearned)
	{
		int t = wtv_obitLearned;

		if (wtv_obitMiss[t] >= 3 && wtv_obitMiss[t] * 2 > wtv_obitHits[t])
		{
			Com_Printf("wtv: obituary eType %d dropped for %s (%d deaths matched, %d misses), learning again\n",
			           t, wtv_obitGame[0] ? wtv_obitGame : "?", wtv_obitHits[t], wtv_obitMiss[t]);
			WTV_ObitCacheSet(wtv_obitGame, 0);
			WTV_ObitResetLearning();
		}
		return;
	}
	{
		int best = 0, bestNet = 0, runnerNet = 0;

		for (i = WTV_OBIT_TYPE_MIN; i <= WTV_OBIT_TYPE_MAX; i++)
		{
			int net = wtv_obitHits[i] - wtv_obitMiss[i];

			/* a hit on another slot than 0 is needed: many events leave
			 * otherEntityNum at 0, which looks like a victim in slot 0 */
			if (!wtv_obitHits[i] || wtv_obitMiss[i] * 3 >= wtv_obitHits[i] || !wtv_obitOther[i])
			{
				continue;
			}
			if (!best || net > bestNet)
			{
				runnerNet = best ? bestNet : runnerNet;
				best      = i;
				bestNet   = net;
			}
			else if (net > runnerNet)
			{
				runnerNet = net;
			}
		}
		/* never on a tie: one-shot kills give the killing bullet's
		 * HIT_FLESH as many hits as the obituary while the shooter is out
		 * of view; keep learning until one type leads */
		if (best && (wtv_obitHits[best] < WTV_OBIT_LEARN_HITS || bestNet - runnerNet < 1))
		{
			best = 0;
		}
		if (best)
		{
			wtv_obitLearned = best;
			WTV_ObitCacheSet(wtv_obitGame, best);
			Com_Printf("wtv: obituary eType %d learned for %s (%d deaths matched)\n",
			           best, wtv_obitGame[0] ? wtv_obitGame : "?", wtv_obitHits[best]);
		}
	}
}

/**
 * @brief Called from CL_ConsolePrint: a printed line with the name of a
 *        pending obituary candidate's victim marks it as an obituary (the
 *        cgame prints "X was killed by Y" when it handles the event).
 */
void CL_WtvControl_OnConsoleText(const char *txt)
{
	char clean[512];
	int  i;

	if (!wtv_obitNumCands || !txt || !txt[0])
	{
		return;
	}
	Q_strncpyz(clean, txt, sizeof(clean));
	Q_CleanStr(clean);
	for (i = 0; i < wtv_obitNumCands; i++)
	{
		if (!wtv_obitCands[i].named && strlen(wtv_obitCands[i].name) >= 3 && Q_stristr(clean, wtv_obitCands[i].name))
		{
			wtv_obitCands[i].named = qtrue;
		}
	}
}

/**
 * @brief Called from CL_ParseSnapshot after cl.snap becomes current. Scans the
 *        snapshot's entity events for obituaries and emits one kill/selfkill
 *        action each, de-duplicated across the event entity's lifetime.
 */
void CL_WtvControl_OnSnapshot(void)
{
	static qboolean seen[MAX_GENTITIES];
	static qboolean isNew[MAX_PARSE_ENTITIES];
	static int      evType[MAX_GENTITIES];
	int             i;
	int             base;
	int             obitType;

	if (!CL_WtvControl_Enabled() || !cl.snap.valid)
	{
		return;
	}

	/* event entities new in this snapshot (not there with the same eType before) */
	Com_Memset(evType, 0, sizeof(evType));
	for (i = 0; i < cl.snap.numEntities && i < MAX_PARSE_ENTITIES; i++)
	{
		const entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + i) & (MAX_PARSE_ENTITIES - 1)];

		isNew[i] = qfalse;
		if (es->number < 0 || es->number >= MAX_GENTITIES || es->eType < WTV_OBIT_TYPE_MIN)
		{
			continue;
		}
		isNew[i]            = (qboolean)(wtv_obitEvType[es->number] != es->eType);
		evType[es->number]  = es->eType;
	}
	Com_Memcpy(wtv_obitEvType, evType, sizeof(wtv_obitEvType));

	wtv_obitSeq++;
	base = WTV_BASE_UNSET; /* computed only once an obituary needs a name */
	if (!WTV_ObitKnownType() || wtv_obitLearned)
	{
		WTV_ObitLearn(isNew, &base);
	}

	Com_Memset(seen, 0, sizeof(seen));
	obitType = WTV_ObituaryType();
	if (!obitType)
	{
		return; /* still learning */
	}

	for (i = 0; i < cl.snap.numEntities; i++)
	{
		const entityState_t *es = &cl.parseEntities[(cl.snap.parseEntitiesNum + i) & (MAX_PARSE_ENTITIES - 1)];
		int                 num = es->number;

		if (es->eType != obitType)
		{
			continue;
		}
		if (num < 0 || num >= MAX_GENTITIES)
		{
			continue;
		}
		if (es->otherEntityNum < 0 || es->otherEntityNum >= MAX_CLIENTS)
		{
			continue; /* malformed victim - skip (cgame would CG_Error) */
		}

		seen[num] = qtrue;
		if (!wtv_obitFired[num])
		{
			wtv_obitFired[num] = qtrue;
			if (base == WTV_BASE_UNSET)
			{
				base = WTV_PlayerCsBase();
			}
			WTV_EmitKill(es->otherEntityNum, es->otherEntityNum2, es->eventParm, base);
		}
	}

	/* re-arm entities whose obituary event has left the snapshot, so a temp
	 * entity slot reused for a later kill fires again (mirrors cgame's
	 * previousEvent reset on the entity leaving) */
	for (i = 0; i < MAX_GENTITIES; i++)
	{
		if (wtv_obitFired[i] && !seen[i])
		{
			wtv_obitFired[i] = qfalse;
		}
	}
}

/*
================================================================================
Continuous demo recording (PART 2)

While cl_wtvDemo is set and the client is CA_ACTIVE we record the game into
fixed-length demo segments with no gaps: every cl_wtvDemoSecs the current demo
is stopped and the next started within the SAME frame (WTV_DemoRoll), driving
CL_Record/CL_StopRecord_f directly so the rollover is synchronous. Each segment
is named wtv_<map>_<segStartSvTime>.<demoext> so the agent can seek by server
time, and a ring of the newest cl_wtvDemoKeep segments is kept on disk.
================================================================================
*/

/**
 * @brief Real demo extension for this protocol, e.g. "dm_84". Detected from
 *        DEMOEXT + PROTOCOL_VERSION rather than hardcoded.
 */
static const char *WTV_DemoExt(void)
{
	static char ext[16];
	Com_sprintf(ext, sizeof(ext), "%s%d", DEMOEXT, PROTOCOL_VERSION);
	return ext;
}

/**
 * @brief Sanitise a map name for use in a filename (keep alnum, '_' and '-').
 */
static void WTV_SanitizeMap(const char *src, char *dest, size_t destSize)
{
	size_t o = 0;

	while (src && *src && o + 1 < destSize)
	{
		char c = *src++;
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
		    || (c >= '0' && c <= '9') || c == '_' || c == '-')
		{
			dest[o++] = c;
		}
	}
	if (o == 0 && destSize > 1)
	{
		dest[o++] = 'x';
	}
	dest[o] = '\0';
}

/**
 * @brief Parse the trailing <svtime> encoded in a segment basename
 *        wtv_<map>_<svtime>.<ext>. Returns -1 if it does not match.
 */
static int WTV_DemoNameSvTime(const char *name)
{
	const char *dot;
	const char *us;
	const char *p;

	if (Q_strncmp(name, "wtv_", 4) != 0)
	{
		return -1;
	}
	dot = strrchr(name, '.');
	if (!dot)
	{
		return -1;
	}
	/* last '_' before the extension delimits the svtime field */
	us = NULL;
	for (p = name; p < dot; p++)
	{
		if (*p == '_')
		{
			us = p;
		}
	}
	if (!us || us + 1 >= dot)
	{
		return -1;
	}
	for (p = us + 1; p < dot; p++)
	{
		if (*p < '0' || *p > '9')
		{
			return -1;
		}
	}
	return atoi(us + 1);
}

/**
 * @brief One component of a demo path: non-empty, [A-Za-z0-9._-] only, never
 *        "." or "..". Mirrors the agent's validPathSegment.
 */
static qboolean WTV_ValidPathSegment(const char *s, size_t len)
{
	size_t i;

	if (len == 0 || (len == 1 && s[0] == '.') || (len == 2 && s[0] == '.' && s[1] == '.'))
	{
		return qfalse;
	}
	for (i = 0; i < len; i++)
	{
		char c = s[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
		      || c == '.' || c == '_' || c == '-'))
		{
			return qfalse;
		}
	}
	return qtrue;
}

/**
 * @brief Argument of `wtvdemo`: "<mod>/<file>" (exactly one directory level) or
 *        a bare "<file>", each segment WTV_ValidPathSegment, at most 128 chars.
 *        Mirrors the agent's validDemoPath: the value arrives over the pipeline
 *        and becomes a file path, so it is never trusted.
 */
static qboolean WTV_ValidDemoRelPath(const char *p)
{
	const char *slash;
	size_t     len;

	if (!p || !p[0])
	{
		return qfalse;
	}
	len = strlen(p);
	if (len > 128)
	{
		return qfalse;
	}
	slash = strchr(p, '/');
	if (!slash)
	{
		return WTV_ValidPathSegment(p, len);
	}
	if (strchr(slash + 1, '/'))
	{
		return qfalse; /* more than one directory level */
	}
	return WTV_ValidPathSegment(p, (size_t)(slash - p))
	       && WTV_ValidPathSegment(slash + 1, strlen(slash + 1));
}

/**
 * @brief The demo root, relative to fs_homepath: cl_wtvDemoPath, else the
 *        pre-1.3.0 cl_wtvDemoDir, else "wtvdemos". One or more
 *        WTV_ValidPathSegment components separated by '/'; anything else
 *        (absolute paths, "..", drive letters, backslashes) falls back to
 *        "wtvdemos".
 */
static const char *WTV_DemoRoot(void)
{
	const char *root = (cl_wtvDemoPath && cl_wtvDemoPath->string[0]) ? cl_wtvDemoPath->string
	                   : (cl_wtvDemoDir && cl_wtvDemoDir->string[0]) ? cl_wtvDemoDir->string : "wtvdemos";
	const char *seg = root;
	const char *end;

	if (strlen(root) > 64)
	{
		return "wtvdemos";
	}
	for (;;)
	{
		end = strchr(seg, '/');
		if (!WTV_ValidPathSegment(seg, end ? (size_t)(end - seg) : strlen(seg)))
		{
			Com_DPrintf("wtv demo: invalid demo root '%s', using wtvdemos\n", root);
			return "wtvdemos";
		}
		if (!end)
		{
			return root;
		}
		seg = end + 1;
	}
}

/**
 * @brief The mod (fs_game) that records: its directory under the demo root and
 *        the "mod" the agent launches the replay instance with. "etmain" when
 *        fs_game is empty; characters outside [A-Za-z0-9._-] are dropped.
 */
static void WTV_DemoModName(char *dest, size_t destSize)
{
	const char *game = Cvar_VariableString("fs_game");
	size_t     o     = 0;

	while (game && *game && o + 1 < destSize)
	{
		char c = *game++;
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
		    || c == '.' || c == '_' || c == '-')
		{
			dest[o++] = c;
		}
	}
	dest[o] = '\0';
	if (!WTV_ValidPathSegment(dest, o))
	{
		Q_strncpyz(dest, BASEGAME, destSize);
	}
}

/**
 * @brief Enforce the segment ring: keep only the cl_wtvDemoKeep newest segments
 *        (by the svtime encoded in the name) in the current mod's directory
 *        under the demo root (fs_homepath/<root>/<mod>), delete the rest.
 */
static void WTV_DemoRing(void)
{
	char        dir[MAX_OSPATH];
	char        ext[16];
	char        **files;
	int         numFiles = 0;
	int         keep;
	int         i, j;

	keep = cl_wtvDemoKeep ? cl_wtvDemoKeep->integer : 10;
	if (keep < 1)
	{
		keep = 1;
	}

	if (!wtv_demoMod[0])
	{
		return;
	}
	Q_strncpyz(dir, FS_BuildOSPath(Cvar_VariableString("fs_homepath"), WTV_DemoRoot(), wtv_demoMod), sizeof(dir));
	Com_sprintf(ext, sizeof(ext), ".%s", WTV_DemoExt());

	files = Sys_ListFiles(dir, ext, NULL, &numFiles, qfalse);
	if (!files || numFiles <= keep)
	{
		if (files)
		{
			Sys_FreeFileList(files);
		}
		return;
	}

	/* newest first by the file's modification time: the server time in the
	 * name restarts with every server (rotation to a freshly started one would
	 * otherwise make the new segments look oldest and delete them at once) */
	{
		time_t *mt = (time_t *)Z_Malloc(sizeof(time_t) * numFiles);

		for (i = 0; i < numFiles; i++)
		{
			char       path[MAX_OSPATH];
			sys_stat_t sb;

			Com_sprintf(path, sizeof(path), "%s%c%s", dir, PATH_SEP, files[i]);
			mt[i] = Sys_Stat(path, &sb) == 0 ? sb.st_mtime : 0;
		}
		for (i = 0; i < numFiles - 1; i++)
		{
			int best = i;
			for (j = i + 1; j < numFiles; j++)
			{
				if (mt[j] > mt[best] || (mt[j] == mt[best] && WTV_DemoNameSvTime(files[j]) > WTV_DemoNameSvTime(files[best])))
				{
					best = j;
				}
			}
			if (best != i)
			{
				char   *tmp = files[i];
				time_t  tm  = mt[i];
				files[i]    = files[best];
				files[best] = tmp;
				mt[i]       = mt[best];
				mt[best]    = tm;
			}
		}
		Z_Free(mt);
	}

	/* delete everything past the newest `keep` (only our own wtv_* segments,
	 * never the one being recorded) */
	for (i = keep; i < numFiles; i++)
	{
		char path[MAX_OSPATH];

		if (WTV_DemoNameSvTime(files[i]) < 0 || (wtv_demoRecording && !Q_stricmp(files[i], wtv_demoFile)))
		{
			continue;
		}
		Com_sprintf(path, sizeof(path), "%s%c%s", dir, PATH_SEP, files[i]);
		Com_DPrintf("wtv demo: ring deleting %s\n", path);
		if (Sys_Remove(path) != 0)
		{
			Com_DPrintf("wtv demo: cannot delete %s\n", path);
		}
	}

	Sys_FreeFileList(files);
}

/**
 * @brief Announce a segment start/stop on the pipeline so the agent has a
 *        timeline: the basename ("file"), the path relative to the demo root
 *        ("path" = "<mod>/<file>", the argument of `wtvdemo`) and the mod that
 *        records it ("mod" - only that mod can play the demo back).
 */
static void WTV_DemoAnnounce(qboolean start, int segEndSvTime)
{
	char line[512];
	char fileEsc[MAX_QPATH * 2 + 4];
	char pathEsc[MAX_OSPATH * 2 + 4];
	char mapEsc[MAX_QPATH * 2 + 4];
	char modEsc[MAX_QPATH * 2 + 4];

	modEsc[0]  = '\0';
	fileEsc[0] = '\0';
	pathEsc[0] = '\0';
	mapEsc[0]  = '\0';
	WTV_JsonEscape(fileEsc, sizeof(fileEsc), wtv_demoFile);
	WTV_JsonEscape(pathEsc, sizeof(pathEsc), wtv_demoPath);
	WTV_JsonEscape(mapEsc, sizeof(mapEsc), wtv_demoMap);
	WTV_JsonEscape(modEsc, sizeof(modEsc), wtv_demoMod);

	if (start)
	{
		Com_sprintf(line, sizeof(line),
		            "{\"ev\":\"demo\",\"state\":\"start\",\"file\":\"%s\",\"path\":\"%s\","
		            "\"mod\":\"%s\",\"map\":\"%s\",\"seg_start_svtime\":%d}",
		            fileEsc, pathEsc, modEsc, mapEsc, wtv_demoSegStartSvTime);
	}
	else
	{
		Com_sprintf(line, sizeof(line),
		            "{\"ev\":\"demo\",\"state\":\"stop\",\"file\":\"%s\",\"path\":\"%s\","
		            "\"mod\":\"%s\",\"seg_start_svtime\":%d,\"seg_end_svtime\":%d}",
		            fileEsc, pathEsc, modEsc, wtv_demoSegStartSvTime, segEndSvTime);
	}
	WTV_QueueLine(line);
}

/**
 * @brief Stop the current segment (if any) and announce the stop. Safe to call
 *        when not recording.
 */
static void WTV_DemoStop(void)
{
	int endSvTime;

	if (!wtv_demoRecording)
	{
		return;
	}
	endSvTime = WTV_ServerTime();

	if (clc.demo.recording)
	{
		CL_StopRecord_f();
	}
	wtv_demoRecording = qfalse;

	Com_DPrintf("wtv demo: stop %s (svtime %d..%d)\n",
	            wtv_demoFile, wtv_demoSegStartSvTime, endSvTime);
	WTV_DemoAnnounce(qfalse, endSvTime);
	WTV_DemoRing();
}

/**
 * @brief Start a new segment for the current map at the current server time.
 *        Drives CL_Record directly. No-op if not CA_ACTIVE.
 */
static void WTV_DemoStartSegment(void)
{
	char        map[MAX_QPATH];
	char        safeMap[MAX_QPATH];
	char        qpath[MAX_OSPATH];
	int         svt;

	if (cls.state != CA_ACTIVE || !cl.snap.valid)
	{
		return;
	}

	/* never stack two engine recordings */
	if (clc.demo.recording)
	{
		CL_StopRecord_f();
	}

	svt = WTV_ServerTime();
	WTV_CurrentMap(map, sizeof(map));
	WTV_SanitizeMap(map, safeMap, sizeof(safeMap));

	/* fs_homepath/<root>/<mod>/wtv_<map>_<svtime>.<ext>: one root for all
	 * mods so a replay instance of any mod finds it (see `wtvdemo`) */
	WTV_DemoModName(wtv_demoMod, sizeof(wtv_demoMod));
	Com_sprintf(wtv_demoFile, sizeof(wtv_demoFile), "wtv_%s_%d.%s", safeMap, svt, WTV_DemoExt());
	Com_sprintf(wtv_demoPath, sizeof(wtv_demoPath), "%s/%s", wtv_demoMod, wtv_demoFile);
	Com_sprintf(qpath, sizeof(qpath), "%s/%s", WTV_DemoRoot(), wtv_demoPath);
	Q_strncpyz(wtv_demoMap, map, sizeof(wtv_demoMap));
	wtv_demoSegStartSvTime = svt;
	wtv_demoSegStartMs     = Com_Milliseconds();

	CL_RecordEx(qpath, qtrue);
	if (!clc.demo.recording)
	{
		Com_DPrintf("wtv demo: CL_Record failed for %s\n", qpath);
		return;
	}
	/*
	 * Continuous recording runs in the background: do not announce it to the
	 * mod. cgame draws a "RECORDING demo <file>: <n>k" line from
	 * cl_demorecording/cl_demofilename (2.60b-style mods show it on screen,
	 * i.e. on the stream). A mod that issues its own "record" meanwhile only
	 * gets "Already recording". Manual "record" is unaffected.
	 */
	Cvar_Set("cl_demorecording", "0");
	Cvar_Set("cl_demofilename", "");

	wtv_demoRecording = qtrue;
	Com_DPrintf("wtv demo: start %s (svtime %d)\n", wtv_demoPath, svt);
	WTV_DemoAnnounce(qtrue, 0);
	WTV_DemoRing();
}

static qboolean wtv_cmdsAdded = qfalse;

/**
 * @brief `wtvdemo <mod>/<file>` (or a bare `<file>` = current fs_game): play a
 *        segment from the WolfTV demo root fs_homepath/<cl_wtvDemoPath>, which
 *        the plain `demo` command (fs_game/demos/ only) cannot reach. Used by
 *        the agent's replay instance, which runs with the recording mod as
 *        fs_game. The path is validated (WTV_ValidDemoRelPath) and handed to
 *        the stock `demo` command as an absolute path.
 */
static void WTV_PlayDemo_f(void)
{
	char       rel[MAX_OSPATH];
	char       mod[MAX_QPATH];
	char       ospath[MAX_OSPATH];
	const char *arg;
	char       *c;

	if (Cmd_Argc() != 2)
	{
		Com_Printf("usage: wtvdemo <mod>/<file>  (from fs_homepath/%s)\n", WTV_DemoRoot());
		return;
	}
	arg = Cmd_Argv(1);
	if (!WTV_ValidDemoRelPath(arg))
	{
		Com_Printf(S_COLOR_YELLOW "wtvdemo: invalid demo path '%s' (expected <mod>/<file>)\n", arg);
		return;
	}
	if (strchr(arg, '/'))
	{
		Q_strncpyz(rel, arg, sizeof(rel));
	}
	else
	{
		WTV_DemoModName(mod, sizeof(mod));
		Com_sprintf(rel, sizeof(rel), "%s/%s", mod, arg);
	}

	Q_strncpyz(ospath, FS_BuildOSPath(Cvar_VariableString("fs_homepath"), WTV_DemoRoot(), rel), sizeof(ospath));
	/* forward slashes on every platform: `demo` takes the name after the last '/' */
	for (c = ospath; *c; c++)
	{
		if (*c == '\\')
		{
			*c = '/';
		}
	}
	if (!Sys_PathAbsolute(ospath))
	{
		Com_Printf(S_COLOR_YELLOW "wtvdemo: fs_homepath must be an absolute path (%s)\n", ospath);
		return;
	}
	if (!FS_FileInPathExists(ospath))
	{
		Com_Printf(S_COLOR_YELLOW "wtvdemo: %s not found\n", ospath);
		return;
	}

	Com_DPrintf("wtvdemo: playing %s\n", ospath);
	Cmd_TokenizeString(va("demo \"%s\"", ospath));
	CL_PlayDemo_f();
}

/**
 * @brief Atomic rollover within one frame: stop the current segment, start the
 *        next one immediately so there is no lost-frame gap.
 */
static void WTV_DemoRoll(void)
{
	WTV_DemoStop();
	WTV_DemoStartSegment();
}

/**
 * @brief Per-frame demo driver. Starts recording on entering a map, rolls over
 *        every cl_wtvDemoSecs, and stops cleanly when disabled/inactive. Also
 *        emits the round_start action on the first active frame of a new map.
 */
static void WTV_DemoFrame(void)
{
	int secs;

	/* round_start edge: first valid active frame on a new map */
	if (cls.state == CA_ACTIVE && cl.snap.valid)
	{
		char map[MAX_QPATH];
		WTV_CurrentMap(map, sizeof(map));
		if (map[0] && Q_stricmp(map, wtv_roundMap) != 0)
		{
			Q_strncpyz(wtv_roundMap, map, sizeof(wtv_roundMap));
			WTV_Action("round_start", "map", map, NULL, NULL, NULL);
		}
	}

	/* recording gate */
	if (!cl_wtvDemo || !cl_wtvDemo->integer
	    || cls.state != CA_ACTIVE || !cl.snap.valid)
	{
		if (wtv_demoRecording)
		{
			WTV_DemoStop();
		}
		return;
	}

	if (!wtv_demoRecording)
	{
		WTV_DemoStartSegment();
		return;
	}

	/* stopped from outside: a mod with cg_autoAction & AA_DEMORECORD sends
	 * "stoprecord" 5 s into intermission without asking who records
	 * (etlegacy src/cgame/cg_draw.c CG_DrawIntermission L4150-4200, the same
	 * in the 2.60 SDK mods and RtcwPro) -> announce the stop now and go on
	 * with the next segment */
	if (!clc.demo.recording)
	{
		Com_DPrintf("wtv demo: %s was stopped from outside, starting the next segment\n", wtv_demoFile);
		WTV_DemoRoll();
		return;
	}

	secs = cl_wtvDemoSecs ? cl_wtvDemoSecs->integer : 120;
	if (secs < 5)
	{
		secs = 5; /* guard against pathologically short segments */
	}
	if (Com_Milliseconds() - wtv_demoSegStartMs >= secs * 1000)
	{
		WTV_DemoRoll();
	}
}

/*
================================================================================
Command dispatch
================================================================================
*/

static void WTV_HandleCommand(const char *json)
{
	char cmd[32];

	if (!WTV_ExtractKey(json, "cmd", cmd, sizeof(cmd)))
	{
		return; /* unknown / malformed - ignore silently */
	}

	Com_DPrintf("WTV: dispatch cmd: %s\n", cmd);

	if (!Q_stricmp(cmd, "hello"))
	{
		const char *want = WTV_Token();

		if (want)
		{
			char token[128];
			if (WTV_ExtractKey(json, "token", token, sizeof(token)) && WTV_TokenEqual(token, want))
			{
				if (!wtv_authorized)
				{
					wtv_authorized = qtrue;
					WTV_SendHello(); /* held back until the token was shown */
				}
			}
			else
			{
				Com_DPrintf("WTV: agent hello without valid token, closing\n");
				WTV_CloseClient();
			}
		}
		else
		{
			wtv_authorized = qtrue;
		}
		return; /* per protocol: no reply beyond the initial server hello */
	}

	if (!Q_stricmp(cmd, "exec"))
	{
		char   line[WTV_MAX_LINE + 1]; /* +1 guarantees room for a trailing '\n' */
		size_t len;

		if (!wtv_authorized)
		{
			Com_DPrintf("WTV: exec rejected - agent not authorized\n");
			return;
		}
		if (!WTV_ExtractKey(json, "line", line, WTV_MAX_LINE))
		{
			return;
		}
		if (line[0] == '\0')
		{
			return;
		}

		/* The command buffer only runs complete, newline-terminated lines: a
		 * console keystroke supplies that newline when you press Enter, so the
		 * pipeline must too. Without it the text sits unexecuted and the next
		 * exec concatenates onto it (e.g. "follow X" + "team s" -> one garbage
		 * token) - which is why a hand-typed /follow worked but the piped one
		 * did not. Terminate with exactly one '\n' (append only if the agent
		 * did not already). This feeds Cbuf_AddText the same bytes the console
		 * would; nothing here gates on cls.state, so exec is not tied to the
		 * client being fully active. */
		len = strlen(line);
		if (len == 0 || line[len - 1] != '\n')
		{
			line[len++] = '\n';
			line[len]   = '\0';
		}

		Com_DPrintf("WTV: exec -> Cbuf_AddText %d bytes: %s", (int)len, line); /* includes trailing \n */
		CL_WtvControl_NoteFollow(line);
		Cbuf_AddText(line);
		return;
	}

	if (!Q_stricmp(cmd, "query"))
	{
		char what[32];
		int  id = 0;

		if (!wtv_authorized)
		{
			Com_DPrintf("WTV: query rejected - agent not authorized\n");
			return;
		}
		WTV_ExtractInt(json, "id", &id); /* optional; defaults to 0 */
		if (!WTV_ExtractKey(json, "what", what, sizeof(what)))
		{
			return;
		}
		Com_DPrintf("WTV: query id=%d what=%s\n", id, what);
		if (!Q_stricmp(what, "players"))
		{
			WTV_SendPlayers(id);
		}
		return;
	}

	/* unknown cmd: ignore silently for forward compat */
}

/*
================================================================================
Receive path - line buffered, drops oversize lines
================================================================================
*/

static void WTV_ProcessRecvBuffer(void)
{
	int start = 0;
	int i;

	for (i = 0; i < wtv_recvLen; i++)
	{
		if (wtv_recvBuf[i] == '\n')
		{
			int   lineLen = i - start;
			char *line;

			if (lineLen > 0 && wtv_recvBuf[i - 1] == '\r')
			{
				lineLen--;
			}
			line               = wtv_recvBuf + start;
			line[lineLen]      = '\0';
			if (wtv_recvDiscard)
			{
				wtv_recvDiscard = qfalse; /* the tail of an oversize line */
			}
			else if (lineLen > 0 && lineLen < WTV_MAX_LINE)
			{
				Com_DPrintf("WTV: recv line: %s\n", line);
				WTV_HandleCommand(line);
				if (wtv_clientSock == INVALID_SOCKET)
				{
					return; /* the command closed the connection (bad token): buffers are reset */
				}
			}
			else if (lineLen >= WTV_MAX_LINE)
			{
				Com_DPrintf("WTV: dropping oversize line (%d bytes)\n", lineLen);
			}
			start = i + 1;
		}
	}
	if (start > 0)
	{
		if (start < wtv_recvLen)
		{
			memmove(wtv_recvBuf, wtv_recvBuf + start, wtv_recvLen - start);
		}
		wtv_recvLen -= start;
	}
	if (wtv_recvLen >= WTV_RECV_BUF - 1)
	{
		/* runaway garbage without newline - drop the buffer and the rest of
		 * that line, so its tail is never read as a command */
		Com_DPrintf("WTV: receive buffer overflow, resetting\n");
		wtv_recvLen     = 0;
		wtv_recvDiscard = qtrue;
	}
}

static void WTV_TryRecv(void)
{
	int r;

	if (wtv_clientSock == INVALID_SOCKET)
	{
		return;
	}
	r = (int)recv(wtv_clientSock, wtv_recvBuf + wtv_recvLen, WTV_RECV_BUF - 1 - wtv_recvLen, 0);
	if (r > 0)
	{
		wtv_recvLen += r;
		WTV_ProcessRecvBuffer();
	}
	else if (r == 0)
	{
		/* peer closed */
		WTV_CloseClient();
	}
	else
	{
		int err = WTV_SOCKERR;
		if (err != WTV_EWOULDBLOCK && err != WTV_EAGAIN && err != WTV_EINTR)
		{
			Com_DPrintf("WTV: recv error %d, closing client\n", err);
			WTV_CloseClient();
		}
	}
}

/*
================================================================================
Accept
================================================================================
*/

static void WTV_TryAccept(void)
{
	struct sockaddr_in from;
	socklen_t          fromLen = sizeof(from);
	SOCKET             s;

	if (wtv_listenSock == INVALID_SOCKET)
	{
		return;
	}
	s = accept(wtv_listenSock, (struct sockaddr *)&from, &fromLen);
	if (s == INVALID_SOCKET)
	{
		return;
	}

	/* localhost-only extra defence in depth (listen socket is already bound to
	 * 127.0.0.1; this catches any exotic IP alias trickery). */
	if (from.sin_family == AF_INET
	    && from.sin_addr.s_addr != htonl(INADDR_LOOPBACK))
	{
		Com_DPrintf("WTV: refusing non-localhost connection\n");
		closesocket(s);
		return;
	}

	WTV_SetNonBlocking(s);

	if (WTV_Token())
	{
		/* a token is set: every newcomer waits in the pending slot and becomes
		 * the agent (replacing the old one) only after a valid hello */
		WTV_ClosePending();
		wtv_pendSock    = s;
		wtv_pendLen     = 0;
		wtv_pendSinceMs = Com_Milliseconds();
		return;
	}
	WTV_AdoptClient(s);
}

/** Make s the agent connection (replacing the old one). */
static void WTV_AdoptClient(SOCKET s)
{
	if (wtv_clientSock != INVALID_SOCKET)
	{
		/* replace prior agent */
		WTV_CloseClient();
	}
	wtv_clientSock        = s;
	wtv_recvLen           = 0;
	wtv_recvDiscard       = qfalse;
	wtv_sendLen           = 0;
	wtv_helloSent         = qfalse;
	wtv_authorized        = (qboolean)(WTV_Token() == NULL);
	wtv_lastConnectMs     = Com_Milliseconds();
	wtv_lastReportedState = WTV_ST_DISCONNECTED;

	if (wtv_authorized)
	{
		WTV_SendHello(); /* with a token: after the agent's valid hello */
	}
	Com_Printf("WTV: agent connected\n");
}

/**
 * @brief The pending connection (token mode): its first line must be a hello
 *        with the token, within 3 s; then it becomes the agent connection.
 */
static void WTV_TryPending(void)
{
	int   r;
	char *nl;

	if (wtv_pendSock == INVALID_SOCKET)
	{
		return;
	}
	r = (int)recv(wtv_pendSock, wtv_pendBuf + wtv_pendLen, WTV_MAX_LINE - wtv_pendLen, 0);
	if (r == 0 || (r < 0 && WTV_SOCKERR != WTV_EWOULDBLOCK && WTV_SOCKERR != WTV_EAGAIN && WTV_SOCKERR != WTV_EINTR))
	{
		WTV_ClosePending();
		return;
	}
	if (r < 0)
	{
		r = 0; /* nothing new this frame */
	}
	wtv_pendLen += r;
	wtv_pendBuf[wtv_pendLen] = '\0';
	nl = strchr(wtv_pendBuf, '\n');
	if (!nl)
	{
		/* the time limit only applies while no complete line is there (a long
		 * frame -- map load -- must not drop a hello that arrived in time) */
		if (wtv_pendLen >= WTV_MAX_LINE || Com_Milliseconds() - wtv_pendSinceMs > 3000)
		{
			WTV_ClosePending();
		}
		return;
	}
	*nl = '\0';
	{
		char        cmd[32], token[128];
		const char *want = WTV_Token();

		if (want && WTV_ExtractKey(wtv_pendBuf, "cmd", cmd, sizeof(cmd)) && !Q_stricmp(cmd, "hello")
		    && WTV_ExtractKey(wtv_pendBuf, "token", token, sizeof(token)) && WTV_TokenEqual(token, want))
		{
			int    rest = wtv_pendLen - (int)(nl + 1 - wtv_pendBuf);
			SOCKET s    = wtv_pendSock;

			wtv_pendSock = INVALID_SOCKET;
			WTV_AdoptClient(s);
			wtv_authorized = qtrue;
			WTV_SendHello();
			if (rest > 0 && rest < WTV_RECV_BUF)
			{
				/* lines that came right after the hello */
				Com_Memcpy(wtv_recvBuf, nl + 1, rest);
				wtv_recvLen = rest;
				WTV_ProcessRecvBuffer();
			}
			wtv_pendLen = 0;
			return;
		}
	}
	Com_DPrintf("WTV: pending connection without a valid hello, closed\n");
	WTV_ClosePending();
}

/*
================================================================================
Init / shutdown / frame
================================================================================
*/

static qboolean WTV_OpenListener(int port)
{
	struct sockaddr_in addr;
	int                one = 1;

	wtv_listenSock = socket(AF_INET, SOCK_STREAM, 0);
	if (wtv_listenSock == INVALID_SOCKET)
	{
		Com_Printf(S_COLOR_YELLOW "WTV: socket() failed: %d\n", WTV_SOCKERR);
		return qfalse;
	}

#ifdef _WIN32
	/* SO_REUSEADDR on Windows would let another process bind the same port
	 * and take over connections: exclusive instead */
	setsockopt(wtv_listenSock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof(one));
#else
	setsockopt(wtv_listenSock, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
#endif

	Com_Memset(&addr, 0, sizeof(addr));
	addr.sin_family      = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* strictly 127.0.0.1 */
	addr.sin_port        = htons((unsigned short)port);

	if (bind(wtv_listenSock, (struct sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR)
	{
		Com_Printf(S_COLOR_YELLOW "WTV: bind(127.0.0.1:%d) failed: %d\n", port, WTV_SOCKERR);
		WTV_CloseListener();
		return qfalse;
	}
	if (listen(wtv_listenSock, 1) == SOCKET_ERROR)
	{
		Com_Printf(S_COLOR_YELLOW "WTV: listen() failed: %d\n", WTV_SOCKERR);
		WTV_CloseListener();
		return qfalse;
	}
	WTV_SetNonBlocking(wtv_listenSock);
	Com_Printf("WTV: control channel listening on 127.0.0.1:%d\n", port);
	return qtrue;
}

/**
 * @brief Register cvars and, if a port is configured, open the listener.
 *        Must be called once during CL_Init, before CL_InitRef so that
 *        cl_wtvTitle is available to the window-title path.
 */
void CL_WtvControl_Init(void)
{
	if (wtv_initialized)
	{
		return;
	}
	wtv_initialized = qtrue;

	cl_wtvPort  = Cvar_Get("cl_wtvPort",  "0",  CVAR_INIT);
	cl_wtvToken = Cvar_Get("cl_wtvToken", "",   CVAR_INIT);
	{
		const char *env = getenv("WOLFTV_PIPE_TOKEN");

		if (env && env[0] != '\0')
		{
			if (strlen(env) >= sizeof(wtv_envToken))
			{
				Com_Printf(S_COLOR_YELLOW "WTV: WOLFTV_PIPE_TOKEN longer than %d characters - ignored\n", (int)sizeof(wtv_envToken) - 1);
			}
			else
			{
				Q_strncpyz(wtv_envToken, env, sizeof(wtv_envToken));
			}
		}
	}
	if (cl_wtvToken->string[0] != '\0' && strlen(cl_wtvToken->string) >= 128)
	{
		Com_Printf(S_COLOR_YELLOW "WTV: cl_wtvToken longer than 127 characters can never match\n");
	}
	Cvar_Get("cl_wtvTitle", "", CVAR_INIT); /* consumed by sdl_glimp.c */

	/* Continuous demo recording cvars (PART 2). Registered unconditionally so
	 * they archive, but every demo code path is gated behind
	 * CL_WtvControl_Enabled(), so cl_wtvPort 0 remains a strict no-op. */
	cl_wtvDemo     = Cvar_Get("cl_wtvDemo",     "0",        CVAR_ARCHIVE);
	cl_wtvDemoSecs = Cvar_Get("cl_wtvDemoSecs", "120",      CVAR_ARCHIVE);
	cl_wtvDemoPath = Cvar_Get("cl_wtvDemoPath", "wtvdemos", CVAR_ARCHIVE);
	cl_wtvDemoDir  = Cvar_Get("cl_wtvDemoDir",  "",         CVAR_ARCHIVE); /* pre-1.3.0 name */
	cl_wtvDemoKeep = Cvar_Get("cl_wtvDemoKeep", "10",       CVAR_ARCHIVE);
	cl_wtvObitType = Cvar_Get("cl_wtvObitType", "0",        CVAR_ARCHIVE);
	cl_wtvObitLearned = Cvar_Get("cl_wtvObitLearned", "",   CVAR_ARCHIVE);

	if (cl_wtvPort->integer <= 0 || cl_wtvPort->integer > 65535)
	{
		return; /* feature disabled, strict no-op for normal players */
	}

#ifdef _WIN32
	if (!wtv_wsaStarted)
	{
		WSADATA wsa;
		if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0)
		{
			wtv_wsaStarted = qtrue;
		}
		else
		{
			Com_Printf(S_COLOR_YELLOW "WTV: WSAStartup failed\n");
			return;
		}
	}
#endif

	if (!wtv_cmdsAdded)
	{
		Cmd_AddCommand("wtvdemo", WTV_PlayDemo_f, "WolfTV: play a demo from the WolfTV demo root: wtvdemo <mod>/<file>");
		wtv_cmdsAdded = qtrue;
	}

	WTV_OpenListener(cl_wtvPort->integer);
}

/**
 * @brief Close socket(s), free winsock. Idempotent.
 */
void CL_WtvControl_Shutdown(void)
{
	if (!wtv_initialized)
	{
		return;
	}
	WTV_CloseClientEx(qtrue); /* ET exits: free the port at once */
	WTV_ClosePending();
	WTV_CloseListener();
#ifdef _WIN32
	if (wtv_wsaStarted)
	{
		WSACleanup();
		wtv_wsaStarted = qfalse;
	}
#endif
	wtv_initialized = qfalse;
}

static void WTV_SampleFps(void)
{
	int msec = cls.realFrametime > 0 ? cls.realFrametime : 1;

	wtv_fpsSamples[wtv_fpsIdx] = msec;
	wtv_fpsIdx = (wtv_fpsIdx + 1) % WTV_FPS_SAMPLES;
	if (wtv_fpsFill < WTV_FPS_SAMPLES)
	{
		wtv_fpsFill++;
	}
}

/**
 * @brief Per-frame pump - accept, recv, dispatch, send, periodic status.
 */
void CL_WtvControl_Frame(void)
{
	if (!wtv_initialized || wtv_listenSock == INVALID_SOCKET)
	{
		return;
	}

	WTV_SampleFps();

	WTV_TryAccept();
	WTV_TryPending();

	/* Continuous demo recording runs independently of any connected agent;
	 * pipeline announcements are simply dropped when nobody is listening. */
	WTV_DemoFrame();

	if (wtv_clientSock != INVALID_SOCKET)
	{
		int now = Com_Milliseconds();

		WTV_TryRecv();

		/* first status right after hello */
		if (wtv_helloSent && wtv_lastStatusMs == 0)
		{
			WTV_SendStatus();
		}
		else
		{
			wtvClientState_t curState = WTV_DeriveState();
			int              percent  = WTV_DownloadPercent();
			const char      *curFile  = Cvar_VariableString("cl_downloadName");
			qboolean         changed  = qfalse;

			if (curState != wtv_lastReportedState)
			{
				changed = qtrue;
			}
			else if (curState == WTV_ST_DOWNLOADING)
			{
				if (strcmp(curFile ? curFile : "", wtv_lastReportedFile) != 0
				    || percent != wtv_lastReportedPercent)
				{
					changed = qtrue;
				}
			}

			if (changed || (now - wtv_lastStatusMs) >= WTV_STATUS_MS)
			{
				WTV_SendStatus();
			}
		}

		WTV_TryFlush();
	}
}
