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
 * @file cl_wtvbranding.c
 * @brief Wolffiles TV - branding: built-in images and the connect/loading overlay
 *
 * The PNGs in wolftv/branding/ are compiled into the client
 * (cmake/WolfTVBranding.cmake) and served to the renderer under
 * gfx/wolftv/<name>.png: the client hands the renderer wrapped FS_FOpenFileRead,
 * FS_ReadFile and FS_FreeFile that answer those paths from memory. The images
 * are part of the client like its code; the file system and its pure-server
 * checks are not involved and no other path is affected. The legacy menu
 * overrides (legacy/ui/*.menu) and the overlay below use them.
 *
 * Overlay (cl_wtvBranding 1, default): while connecting and loading a map the
 * engine draws the WolfTV badge and "Powered by Wolffiles.eu" on top of what
 * the mod's ui/cgame draws, for every mod.
 */

#include "client.h"
#include "cl_wtvbranding.h"

cvar_t *cl_wtvBranding;

static qhandle_t wtvBadgeShader;
static qhandle_t wtvPoweredShader;

#define WTV_MAX_OPEN_BUFFERS 16
static void *wtvOpenBuffers[WTV_MAX_OPEN_BUFFERS];

/**
 * @brief Find a compiled-in branding file
 * @param[in] qpath e.g. "gfx/wolftv/logo.png"
 * @return the entry or NULL
 */
const wtvEmbeddedFile_t *CL_WtvBranding_File(const char *qpath)
{
	const wtvEmbeddedFile_t *f;

	if (!qpath || Q_stricmpn(qpath, "gfx/wolftv/", 11))
	{
		return NULL;
	}

	for (f = wtv_embedded_files; f->name; f++)
	{
		if (!Q_stricmp(qpath, f->name))
		{
			return f;
		}
	}

	return NULL;
}

/**
 * @brief Renderer FS_FOpenFileRead: existence checks for branding files
 */
long CL_WtvBranding_FOpenFileRead(const char *filename, fileHandle_t *file, qboolean uniqueFILE)
{
	const wtvEmbeddedFile_t *f;

	// the renderer only probes for existence (file == NULL) before FS_ReadFile
	if (!file && (f = CL_WtvBranding_File(filename)) != NULL)
	{
		return (long)f->size;
	}

	return FS_FOpenFileRead(filename, file, uniqueFILE);
}

/**
 * @brief Renderer FS_ReadFile: branding files from memory, everything else from the file system
 */
int CL_WtvBranding_ReadFile(const char *qpath, void **buffer)
{
	const wtvEmbeddedFile_t *f = CL_WtvBranding_File(qpath);
	byte                    *buf;
	int                     i;

	if (!f)
	{
		return FS_ReadFile(qpath, buffer);
	}

	if (!buffer)
	{
		return (int)f->size;
	}

	for (i = 0; i < WTV_MAX_OPEN_BUFFERS; i++)
	{
		if (!wtvOpenBuffers[i])
		{
			break;
		}
	}
	if (i == WTV_MAX_OPEN_BUFFERS)
	{
		Com_Printf(S_COLOR_YELLOW "WARNING: WolfTV branding: too many open files, %s not loaded\n", qpath);
		*buffer = NULL;
		return -1;
	}

	buf = Z_Malloc(f->size + 1);
	Com_Memcpy(buf, f->data, f->size);
	buf[f->size]      = 0;
	wtvOpenBuffers[i] = buf;
	*buffer           = buf;
	return (int)f->size;
}

/**
 * @brief Renderer FS_FreeFile: frees branding buffers, passes the rest on
 */
void CL_WtvBranding_FreeFile(void *buffer)
{
	int i;

	for (i = 0; i < WTV_MAX_OPEN_BUFFERS; i++)
	{
		if (buffer && wtvOpenBuffers[i] == buffer)
		{
			Z_Free(buffer);
			wtvOpenBuffers[i] = NULL;
			return;
		}
	}

	FS_FreeFile(buffer);
}

/**
 * @brief Splash screen image: the WolfTV icon (square, as the splash is drawn square)
 * @param[out] size
 * @return PNG data or NULL
 */
const unsigned char *CL_WtvBranding_SplashPNG(unsigned int *size)
{
	const wtvEmbeddedFile_t *f = CL_WtvBranding_File("gfx/wolftv/icon.png");

	if (!f)
	{
		*size = 0;
		return NULL;
	}

	*size = f->size;
	return f->data;
}

/**
 * @brief Register the overlay shaders (after every renderer start)
 */
void CL_WtvBranding_Register(void)
{
	if (!cl_wtvBranding)
	{
		cl_wtvBranding = Cvar_Get("cl_wtvBranding", "1", CVAR_ARCHIVE);
		Cvar_SetDescription(cl_wtvBranding, "WolfTV: draw the WolfTV badge and \"Powered by Wolffiles.eu\" while connecting and loading");
	}

	wtvBadgeShader   = re.RegisterShaderNoMip("gfx/wolftv/badge");
	wtvPoweredShader = re.RegisterShaderNoMip("gfx/wolftv/powered");
}

/**
 * @brief Draw the overlay while connecting / loading (called from SCR_DrawScreenField)
 */
void CL_WtvBranding_DrawOverlay(void)
{
	float scale, margin;

	if (!cl_wtvBranding || !cl_wtvBranding->integer)
	{
		return;
	}

	if (cls.state < CA_CONNECTING || cls.state > CA_PRIMED || clc.demo.playing)
	{
		return;
	}

	// keep the aspect ratio of the images: scale by height (480 virtual lines)
	scale  = cls.glconfig.vidHeight / 480.0f;
	margin = 12.0f * scale;

	re.SetColor(NULL);

	// badge 512x128 (4:1), top left
	if (wtvBadgeShader)
	{
		re.DrawStretchPic(margin, margin, 160.0f * scale, 40.0f * scale, 0, 0, 1, 1, wtvBadgeShader);
	}

	// "Powered by Wolffiles.eu" 512x64 (8:1), bottom right
	if (wtvPoweredShader)
	{
		float w = 192.0f * scale, h = 24.0f * scale;

		re.DrawStretchPic(cls.glconfig.vidWidth - w - margin, cls.glconfig.vidHeight - h - margin, w, h, 0, 0, 1, 1, wtvPoweredShader);
	}
}
