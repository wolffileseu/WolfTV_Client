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
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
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
 * @file cl_wtvnoserver.c
 * @brief Wolffiles TV - pure client: stand-ins for the built-in server
 *
 * With WOLFTV_CLIENT_ONLY (default) the client executable is built without
 * src/server (no listen server: map, devmap, ... do not exist). The engine
 * still calls a few server entry points; they are no-ops here.
 *
 * The botlib stays in the build: its precompiler (PC_*) parses the menu and
 * HUD scripts of the ui and cgame modules (trap_PC_*). Upstream initialises
 * it from SV_Init (SV_BotInitBotLib); SV_Init below does the same with only
 * the imports the precompiler needs.
 */

#include "client.h"
#include "../server/server.h"
#include "../botlib/botlib.h"

botlib_export_t *botlib_export;

// referenced by the server side of auth.c, which is unreachable without a server
serverStatic_t svs;
vm_t           *gvm;

// read by NET_SendPacket (net_chan.c) for every packet, also on the client
cvar_t *sv_packetloss;
cvar_t *sv_packetdelay;

/**
 * @brief Botlib print import
 * @param[in] type
 * @param[in] fmt
 */
static _attribute((format(printf, 2, 3))) void QDECL WtvBot_Print(int type, char *fmt, ...)
{
	char    str[2048];
	va_list ap;

	va_start(ap, fmt);
	Q_vsnprintf(str, sizeof(str), fmt, ap);
	va_end(ap);

	switch (type)
	{
	case PRT_WARNING:
		Com_Printf(S_COLOR_YELLOW "WARNING: %s", str);
		break;
	case PRT_ERROR:
		Com_Printf(S_COLOR_RED "ERROR: %s", str);
		break;
	case PRT_FATAL:
		Com_Printf(S_COLOR_RED "Fatal: %s", str);
		break;
	case PRT_EXIT:
		Com_Error(ERR_DROP, S_COLOR_RED "Exit: %s", str);
		break;
	default:
		Com_Printf("%s", str);
		break;
	}
}

static void *WtvBot_GetMemory(int size)
{
	return Z_TagMalloc(size, TAG_BOTLIB);
}

static void WtvBot_FreeMemory(void *ptr)
{
	Z_Free(ptr);
}

static void WtvBot_FreeZoneMemory(void)
{
	Z_FreeTags(TAG_BOTLIB);
}

static void *WtvBot_HunkAlloc(int size)
{
	if (Hunk_CheckMark())
	{
		Com_Error(ERR_DROP, "WtvBot_HunkAlloc: Alloc with marks already set");
	}

	return Hunk_Alloc(size, h_high);
}

/**
 * @brief Set up the botlib for the ui/cgame script precompiler
 */
static void WtvBot_InitBotLib(void)
{
	botlib_import_t botlib_import;

	// only the precompiler is used: no world, AAS or debug drawing imports
	Com_Memset(&botlib_import, 0, sizeof(botlib_import));

	botlib_import.Print = WtvBot_Print;

	botlib_import.GetMemory      = WtvBot_GetMemory;
	botlib_import.FreeMemory     = WtvBot_FreeMemory;
	botlib_import.FreeZoneMemory = WtvBot_FreeZoneMemory;
	botlib_import.HunkAlloc      = WtvBot_HunkAlloc;

	botlib_import.FS_FOpenFile  = FS_FOpenFileByMode;
	botlib_import.FS_Read       = FS_Read;
	botlib_import.FS_Write      = FS_Write;
	botlib_import.FS_FCloseFile = FS_FCloseFile;
	botlib_import.FS_Seek       = FS_Seek;

	botlib_export = GetBotLibAPI(BOTLIB_API_VERSION, &botlib_import);
}

/**
 * @brief No server: only the botlib precompiler and the cvars the client reads
 */
void SV_Init(void)
{
	sv_packetloss  = Cvar_Get("sv_packetloss", "0", CVAR_CHEAT);
	sv_packetdelay = Cvar_Get("sv_packetdelay", "0", CVAR_CHEAT);

	// The server info / system info cvars upstream SV_Init registers. Old mods
	// read them from their ui/cgame: NoQuarter's ui checks "protocol" > 83 in
	// UI_Init and the load panel and raises an empty error otherwise (an
	// unregistered cvar reads 0) -> "recursive error" exit right after
	// connecting. Same names, defaults and flags as upstream, so the
	// systeminfo a server sends is applied exactly as in ET:Legacy.
	Cvar_Get("timelimit", "0", CVAR_SERVERINFO);
	Cvar_Get("g_gametype", "4", CVAR_SERVERINFO | CVAR_LATCH);
	Cvar_Get("sv_keywords", "", CVAR_SERVERINFO);
	Cvar_Get("protocol", va("%i", PROTOCOL_VERSION), CVAR_SERVERINFO | CVAR_ROM);
	Cvar_Get("mapname", "nomap", CVAR_SERVERINFO | CVAR_ROM);
	Cvar_Get("sv_privateClients", "0", CVAR_SERVERINFO);
	Cvar_Get("sv_hostname", "ETLHost", CVAR_SERVERINFO | CVAR_ARCHIVE);
	Cvar_Get("sv_minRate", "0", CVAR_ARCHIVE_ND | CVAR_SERVERINFO);
	Cvar_Get("sv_maxclients", "20", CVAR_SERVERINFO | CVAR_LATCH);
	Cvar_Get("sv_maxRate", "0", CVAR_ARCHIVE_ND | CVAR_SERVERINFO);
	Cvar_Get("sv_dlRate", "100", CVAR_ARCHIVE_ND | CVAR_SERVERINFO);
	Cvar_Get("sv_minPing", "0", CVAR_ARCHIVE_ND | CVAR_SERVERINFO);
	Cvar_Get("sv_maxPing", "0", CVAR_ARCHIVE_ND | CVAR_SERVERINFO);
	Cvar_Get("g_friendlyFire", "1", CVAR_SERVERINFO | CVAR_ARCHIVE);
	Cvar_Get("g_maxlives", "0", CVAR_ARCHIVE | CVAR_LATCH | CVAR_SERVERINFO);
	Cvar_Get("g_needpass", "0", CVAR_SERVERINFO | CVAR_ROM);
	Cvar_Get("sv_cheats", "1", CVAR_SYSTEMINFO | CVAR_ROM);
	Cvar_Get("sv_serverid", "0", CVAR_SYSTEMINFO | CVAR_ROM);
	Cvar_Get("sv_pure", "1", CVAR_SYSTEMINFO);
	Cvar_Get("sv_fps", DEFAULT_SV_FPS_STR, CVAR_SYSTEMINFO);
	Cvar_Get("sv_paks", "", CVAR_SYSTEMINFO | CVAR_ROM);
	Cvar_Get("sv_pakNames", "", CVAR_SYSTEMINFO | CVAR_ROM);
	Cvar_Get("sv_referencedPaks", "", CVAR_SYSTEMINFO | CVAR_ROM);
	Cvar_Get("sv_referencedPakNames", "", CVAR_SYSTEMINFO | CVAR_ROM);
	Cvar_Get("g_userTimeLimit", "0", 0);
	Cvar_Get("g_userAlliedRespawnTime", "0", 0);
	Cvar_Get("g_userAxisRespawnTime", "0", 0);

	WtvBot_InitBotLib();
}

void SV_Shutdown(const char *finalmsg)
{
	(void)finalmsg;
}

void SV_Frame(int msec)
{
	(void)msec;
}

void SV_PacketEvent(const netadr_t *from, msg_t *msg)
{
	(void)from;
	(void)msg;
}

qboolean SV_GameCommand(void)
{
	return qfalse;
}

int64_t SV_FrameMsec()
{
	return 1;
}

int SV_SendQueuedPackets()
{
	return INT_MAX;
}

void SV_ShutdownGameProgs(void)
{
}

void QDECL SV_SendServerCommand(client_t *cl, const char *fmt, ...)
{
	(void)cl;
	(void)fmt;
}
