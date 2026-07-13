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
#define WTV_VERSION_STR    "WolfTV 1.0.0"    /* product version reported in the hello (proto stays 1) */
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

static int  wtv_lastStatusMs  = 0;
static int  wtv_lastConnectMs = 0; /* used by director fallback */
static wtvClientState_t wtv_lastReportedState = WTV_ST_DISCONNECTED;
static char wtv_lastReportedFile[MAX_QPATH] = { 0 };
static int  wtv_lastReportedPercent = -1;

static char wtv_following[WTV_FOLLOW_LEN] = { 0 };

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
	return (qboolean)(wtv_clientSock != INVALID_SOCKET);
}

/**
 * @brief Whether the feature is enabled at all (cvar port > 0).
 */
qboolean CL_WtvControl_Enabled(void)
{
	return (qboolean)(wtv_initialized && cl_wtvPort && cl_wtvPort->integer > 0);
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

static void WTV_CloseClient(void)
{
	if (wtv_clientSock != INVALID_SOCKET)
	{
		closesocket(wtv_clientSock);
		wtv_clientSock = INVALID_SOCKET;
	}
	wtv_recvLen        = 0;
	wtv_sendLen        = 0;
	wtv_helloSent      = qfalse;
	wtv_authorized     = qfalse;
	wtv_lastReportedState = WTV_ST_DISCONNECTED;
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
	            "{\"ev\":\"hello\",\"proto\":%d,\"version\":\"%s\",\"caps\":[\"exec\",\"status\",\"query\"]}",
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
						val = val * 10 + (*q - '0');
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
		            "\"following\":\"%s\",\"following_slot\":%d,\"fps\":%d,\"percent\":%d,\"file\":\"%s\"}",
		            wtv_stateNames[st], serverEsc, mapEsc, followEsc, followSlot, fps, percent, fileEsc);
	}
	else
	{
		Com_sprintf(out, outSize,
		            "{\"ev\":\"status\",\"state\":\"%s\",\"server\":\"%s\",\"map\":\"%s\","
		            "\"following\":\"%s\",\"following_slot\":%d,\"fps\":%d,\"percent\":%d}",
		            wtv_stateNames[st], serverEsc, mapEsc, followEsc, followSlot, fps, percent);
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

/**
 * @brief Answer a {"cmd":"query","what":"players"} by scanning the gamestate
 *        configstrings for player info strings and emitting a single reply
 *        line: {"ev":"reply","id":<id>,"slots_reliable":<bool>,
 *        "players":[{"slot":..,"name":..,"team":..},..]}.
 *
 * The reported "slot" must be the ABSOLUTE client number, not the offset
 * within the block of occupied configstrings. Those two only agree when no low
 * client slots are empty; when the first N slots are unoccupied, a naive
 * block-relative offset shifts every reported slot down by N (observed live:
 * real client 22 reported as 18, real 16 as 12, with the first 4 slots empty).
 *
 * To number absolutely we anchor to a known reference - our own client number,
 * which the engine carries in clc.clientNum. We locate our own player
 * configstring within the block by matching its "n\" name value against the
 * local "name" cvar (colour codes stripped, case insensitive), then
 *   base = ownConfigstringIndex - clc.clientNum
 * so every reported slot = csIndex - base yields the true client number.
 *
 * If our own entry cannot be located (e.g. name mismatch) we fall back to the
 * old block-relative numbering and set "slots_reliable":false so the agent
 * knows the slot numbers may be shifted. The team is the integer t\ value
 * (1 = axis, 2 = allies, 3 = spectator). Empty strings are skipped and the
 * result is capped at MAX_CLIENTS entries.
 */
static void WTV_SendPlayers(int id)
{
	char     reply[WTV_SEND_BUF];
	int      i;
	int      blockStart = -1;
	int      ownIndex   = -1;
	int      base;
	int      count = 0;
	int      len;
	qboolean reliable;
	char     myName[256];

	/* our own name (colour codes stripped) is how we recognise our own
	 * configstring inside the block and thus anchor to clc.clientNum */
	Q_strncpyz(myName, Cvar_VariableString("name"), sizeof(myName));
	Q_CleanStr(myName);

	/* pass 1: find the player block and our own entry within it */
	for (i = 0; i < MAX_CONFIGSTRINGS; i++)
	{
		const char *cs = cl.gameState.stringData + cl.gameState.stringOffsets[i];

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
		if (ownIndex < 0 && myName[0])
		{
			char cname[256];

			Q_strncpyz(cname, Info_ValueForKey(cs, "n"), sizeof(cname));
			Q_CleanStr(cname);
			if (!Q_stricmp(cname, myName))
			{
				ownIndex = i;
			}
		}
	}

	if (ownIndex >= 0)
	{
		base     = ownIndex - clc.clientNum; /* absolute: slot = csIndex - base = client number */
		reliable = qtrue;
	}
	else
	{
		base     = blockStart;               /* fall back to block-relative offsets */
		reliable = qfalse;
	}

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

		Com_sprintf(entry, sizeof(entry), "%s{\"slot\":%d,\"name\":\"%s\",\"team\":%d}",
		            count ? "," : "", slot, nameEsc, team);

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
		if (cl_wtvToken && cl_wtvToken->string[0] != '\0')
		{
			char token[128];
			if (WTV_ExtractKey(json, "token", token, sizeof(token))
			    && !strcmp(token, cl_wtvToken->string))
			{
				wtv_authorized = qtrue;
			}
			else
			{
				wtv_authorized = qfalse;
				Com_DPrintf("WTV: agent hello without valid token\n");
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
			if (lineLen > 0 && lineLen < WTV_MAX_LINE)
			{
				Com_DPrintf("WTV: recv line: %s\n", line);
				WTV_HandleCommand(line);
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
		/* runaway garbage without newline - drop the buffer to recover */
		Com_DPrintf("WTV: receive buffer overflow, resetting\n");
		wtv_recvLen = 0;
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

	if (wtv_clientSock != INVALID_SOCKET)
	{
		/* replace prior agent */
		WTV_CloseClient();
	}
	wtv_clientSock       = s;
	wtv_recvLen          = 0;
	wtv_sendLen          = 0;
	wtv_helloSent        = qfalse;
	wtv_authorized       = (qboolean)(!cl_wtvToken || cl_wtvToken->string[0] == '\0');
	wtv_lastConnectMs    = Com_Milliseconds();
	wtv_lastReportedState = WTV_ST_DISCONNECTED;

	WTV_SendHello();
	Com_Printf("WTV: agent connected\n");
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

	setsockopt(wtv_listenSock, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));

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
	Cvar_Get("cl_wtvTitle", "", CVAR_INIT); /* consumed by sdl_glimp.c */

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
	WTV_CloseClient();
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
