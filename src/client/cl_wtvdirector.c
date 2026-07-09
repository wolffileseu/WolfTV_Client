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
 * @file cl_wtvdirector.c
 * @brief Wolffiles TV fallback director. Keeps the spectator stream alive
 *        when no agent is attached: joins spectator team once per map and
 *        rotates through players via "follownext" on a jittered interval.
 *
 * Only active when cl_wtvFallback is 1 AND no agent has been seen for at
 * least 60 seconds.
 */

#include "client.h"

/* Wolffiles TV */

#define WTV_DIRECTOR_IDLE_MS  60000     /* wait 60s of no agent before we take over */
#define WTV_DIRECTOR_TEAM_MS  5000      /* wait 5s after entering the map before "team s" */
#define WTV_DIRECTOR_MIN_S    120       /* default follownext cadence lower bound */
#define WTV_DIRECTOR_MAX_S    300       /* default follownext cadence upper bound */

static cvar_t *cl_wtvFallback = NULL;
static cvar_t *cl_wtvFbMin    = NULL;
static cvar_t *cl_wtvFbMax    = NULL;

static qboolean wtvDir_initialized = qfalse;

static int      wtvDir_mapEnteredMs = 0; /* timestamp of the most recent CA_ACTIVE entry */
static qboolean wtvDir_teamSent     = qfalse;
static int      wtvDir_nextFollowMs = 0;
static qboolean wtvDir_wasActive    = qfalse;

static void WTV_DirectorReset(void)
{
	wtvDir_mapEnteredMs = 0;
	wtvDir_teamSent     = qfalse;
	wtvDir_nextFollowMs = 0;
	wtvDir_wasActive    = qfalse;
}

static int WTV_DirectorNextCadenceMs(void)
{
	int minS = cl_wtvFbMin ? cl_wtvFbMin->integer : WTV_DIRECTOR_MIN_S;
	int maxS = cl_wtvFbMax ? cl_wtvFbMax->integer : WTV_DIRECTOR_MAX_S;
	int span;

	if (minS < 5)
	{
		minS = 5;
	}
	if (maxS < minS)
	{
		maxS = minS;
	}
	span = (maxS - minS) + 1;
	return (minS + (rand() % span)) * 1000;
}

/**
 * @brief Whether the director is allowed to act right now.
 */
static qboolean WTV_DirectorAllowed(void)
{
	int now;

	/* The whole WTV feature (and therefore the director) is opt-in via
	 * cl_wtvPort > 0. Without that, this must be a strict no-op so normal
	 * players are not auto-spectated. */
	if (!CL_WtvControl_Enabled())
	{
		return qfalse;
	}
	if (!cl_wtvFallback || cl_wtvFallback->integer == 0)
	{
		return qfalse;
	}
	if (CL_WtvControl_AgentConnected())
	{
		return qfalse;
	}
	now = Com_Milliseconds();
	if (CL_WtvControl_LastAgentMs() > 0
	    && (now - CL_WtvControl_LastAgentMs()) < WTV_DIRECTOR_IDLE_MS)
	{
		return qfalse;
	}
	return qtrue;
}

void CL_WtvDirector_Frame(void)
{
	int now;

	if (!wtvDir_initialized)
	{
		cl_wtvFallback = Cvar_Get("cl_wtvFallback", "1", CVAR_INIT);
		cl_wtvFbMin    = Cvar_Get("cl_wtvFbMin",    "120", CVAR_INIT);
		cl_wtvFbMax    = Cvar_Get("cl_wtvFbMax",    "300", CVAR_INIT);
		wtvDir_initialized = qtrue;
	}

	if (cls.state != CA_ACTIVE)
	{
		if (wtvDir_wasActive)
		{
			WTV_DirectorReset();
		}
		return;
	}

	now = Com_Milliseconds();

	if (!wtvDir_wasActive)
	{
		wtvDir_wasActive    = qtrue;
		wtvDir_mapEnteredMs = now;
		wtvDir_teamSent     = qfalse;
		wtvDir_nextFollowMs = 0;
	}

	if (!WTV_DirectorAllowed())
	{
		return;
	}

	if (!wtvDir_teamSent && (now - wtvDir_mapEnteredMs) >= WTV_DIRECTOR_TEAM_MS)
	{
		CL_AddReliableCommand("team s");
		wtvDir_teamSent     = qtrue;
		wtvDir_nextFollowMs = now + WTV_DirectorNextCadenceMs();
		Com_DPrintf("WTV: fallback director spectating\n");
		return;
	}

	if (wtvDir_teamSent && now >= wtvDir_nextFollowMs)
	{
		CL_AddReliableCommand("follownext");
		wtvDir_nextFollowMs = now + WTV_DirectorNextCadenceMs();
		Com_DPrintf("WTV: fallback director follownext\n");
	}
}
