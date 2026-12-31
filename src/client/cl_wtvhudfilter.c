/*
 * Wolffiles TV - spectator text filter (cl_wtvhudfilter.c)
 *
 * The camera's picture carries the mod's spectator lines: "Following <rank>
 * <name>" and "Press L to open Limbo Menu / Press MOUSE1 to follow next
 * player". The stream overlay names the player on air, so these lines only
 * clutter the picture. They are drawn by the server's cgame (any mod), not by
 * the engine, and few mods have a switch for them, so the engine filters them
 * on the way to the renderer:
 *
 *  - the 2D calls of one cgame frame (SetColor + DrawStretchPic) are held back
 *    until the next other draw call (a scene, a rotated pic, polys) or the end
 *    of the frame, then sent on in the same order;
 *  - glyphs are recognised from the shader + texture coordinates: the 16x16
 *    grid of a "gfx/2d/...chars" charset (old mods) or the glyph table of a
 *    font the cgame registered (ET:Legacy and newer mods);
 *  - glyphs drawn one after another on one line form a text run; a run that
 *    starts with "Following" or "Press " is dropped, together with the icons
 *    and text drawn right before/after it on the same line (team flag, class
 *    and rank icons, the name).
 *
 * cl_wtvHideSpecText 0 turns it off; nothing else of the HUD is touched.
 */

#include "client.h"



#define WTVH_MAX_DRAWS  4096
#define WTVH_FONT_SLOTS 8192    // power of two
#define WTVH_MAX_CHARSETS 8
#define WTVH_MAX_SEGS   8       // segment starts remembered per run

typedef struct
{
	qboolean isColor;
	qboolean colorNull;
	float color[4];
	float x, y, w, h, s1, t1, s2, t2;
	qhandle_t shader;
	int ch;          // recognised character, -1 = not a glyph
	qboolean charset;   // a glyph of a 16x16 charset grid (one size per string)
	qboolean drop;
} wtvhDraw_t;

typedef struct
{
	qhandle_t shader;   // 0 = free
	int s, t;           // texture coords * 4096
	int ch;
} wtvhGlyph_t;

static wtvhDraw_t  wtvhDraws[WTVH_MAX_DRAWS];
static int         wtvhCount;
static wtvhGlyph_t wtvhGlyphs[WTVH_FONT_SLOTS];
static qhandle_t   wtvhCharsets[WTVH_MAX_CHARSETS];
static int         wtvhNumCharsets;
static qhandle_t   wtvhFontShaders[WTVH_MAX_CHARSETS * 4];   // glyph pages of the fonts
static int         wtvhNumFontShaders;

static ID_INLINE int WtvHud_Q(float f)
{
	return (int)(f * 4096.0f + (f >= 0 ? 0.5f : -0.5f));
}

static unsigned WtvHud_Hash(qhandle_t sh, int s, int t)
{
	return ((unsigned)sh * 2654435761u) ^ ((unsigned)s * 40503u) ^ ((unsigned)t * 9973u);
}

/** Forget every handle (the cgame or the renderer was restarted). */
void CL_WtvHud_Reset(void)
{
	wtvhCount       = 0;
	wtvhNumCharsets = 0;
	wtvhNumFontShaders = 0;
	Com_Memset(wtvhGlyphs, 0, sizeof(wtvhGlyphs));
}

/** Note a shader the cgame registered: "gfx/2d/<x>chars" is a 16x16 charset. */
void CL_WtvHud_NoteShader(const char *name, qhandle_t h)
{
	const char *b;
	int        i;

	if (!h || !name || Q_stricmpn(name, "gfx/2d/", 7))
	{
		return;
	}
	b = name + 7;
	if (Q_stristr(b, "prop") || !Q_stristr(b, "chars"))
	{
		return;     // proportional fonts are no grid
	}
	for (i = 0; i < wtvhNumCharsets; i++)
	{
		if (wtvhCharsets[i] == h)
		{
			return;
		}
	}
	if (wtvhNumCharsets < WTVH_MAX_CHARSETS)
	{
		wtvhCharsets[wtvhNumCharsets++] = h;
	}
}

/** Note the printable ASCII glyphs of a font the cgame registered. */
void CL_WtvHud_NoteFont(const void *fontPtr)
{
	const fontInfo_t *font = (const fontInfo_t *)fontPtr;
	int              c;

	if (!font)
	{
		return;
	}
	for (c = 32; c < 127; c++)     // the space first: a real letter at the same spot wins
	{
		const glyphInfo_t *g = &font->glyphs[c];
		int               s, t, n;
		unsigned          i;

		if (!g->glyph)
		{
			continue;
		}
		for (n = 0; n < wtvhNumFontShaders && wtvhFontShaders[n] != g->glyph; n++)
		{
		}
		if (n == wtvhNumFontShaders && n < (int)ARRAY_LEN(wtvhFontShaders))
		{
			wtvhFontShaders[wtvhNumFontShaders++] = g->glyph;
		}
		s = WtvHud_Q(g->s);
		t = WtvHud_Q(g->t);
		i = WtvHud_Hash(g->glyph, s, t) & (WTVH_FONT_SLOTS - 1);
		for (n = 0; n < WTVH_FONT_SLOTS; n++, i = (i + 1) & (WTVH_FONT_SLOTS - 1))
		{
			wtvhGlyph_t *e = &wtvhGlyphs[i];

			if (!e->shader || (e->shader == g->glyph && e->s == s && e->t == t))
			{
				e->shader = g->glyph;
				e->s      = s;
				e->t      = t;
				e->ch     = c;
				break;
			}
		}
	}
}

/** Whether a shader is one of the 16x16 charsets. */
static qboolean WtvHud_IsCharset(qhandle_t shader)
{
	int i;

	for (i = 0; i < wtvhNumCharsets; i++)
	{
		if (wtvhCharsets[i] == shader)
		{
			return qtrue;
		}
	}
	return qfalse;
}

/** The character a stretch pic draws, or -1. */
static int WtvHud_Glyph(const wtvhDraw_t *d)
{
	int      i, n, s, t;
	unsigned k;

	for (i = 0; i < wtvhNumCharsets; i++)
	{
		if (wtvhCharsets[i] == d->shader)
		{
			// CG_DrawChar: s1 = col/16, t1 = row/16
			int col = (int)(d->s1 * 16.0f + 0.01f);
			int row = (int)(d->t1 * 16.0f + 0.01f);

			if (col < 0 || col > 15 || row < 0 || row > 15)
			{
				return -1;
			}
			return row * 16 + col;
		}
	}
	s = WtvHud_Q(d->s1);
	t = WtvHud_Q(d->t1);
	k = WtvHud_Hash(d->shader, s, t) & (WTVH_FONT_SLOTS - 1);
	for (n = 0; n < WTVH_FONT_SLOTS; n++, k = (k + 1) & (WTVH_FONT_SLOTS - 1))
	{
		const wtvhGlyph_t *e = &wtvhGlyphs[k];

		if (!e->shader)
		{
			break;
		}
		if (e->shader == d->shader && e->s == s && e->t == t)
		{
			return e->ch;
		}
	}
	// another spot of a font's glyph page: a blank (ET:Legacy draws spaces)
	for (i = 0; i < wtvhNumFontShaders; i++)
	{
		if (wtvhFontShaders[i] == d->shader)
		{
			return ' ';
		}
	}
	return -1;
}

static ID_INLINE float WtvHud_Mid(const wtvhDraw_t *d)
{
	return d->y + d->h * 0.5f;
}

/*
 * Is a text run a spectator line? WTVH_LINE: drop it with what is drawn
 * next to it on its line (flag, rank/class icons, the name); WTVH_RUN: drop
 * only the run (a label or hint on its own -- the scoreboard writes
 * "SPECTATOR" in a spectator's row, whose name and ping must stay).
 * The texts were checked in the mods' cgames with the Wolffiles knowledge
 * base (vanilla, ET:Legacy, ETPub, ETPro, silEnT, N!tmod, Jaymod, NoQuarter;
 * RTCW 1.4, OSP, RtcwPro).
 */
#define WTVH_NO   0
#define WTVH_LINE 1
#define WTVH_RUN  2

static int WtvHud_IsSpecLine(const char *text)
{
	const char *p = text;

	while (*p == ' ' || *p == '(' || *p == '[' || *p == '-' || *p == '>')
	{
		p++;
	}
	if (!Q_stricmpn(p, "following", 9))
	{
		return WTVH_LINE;
	}
	// the followed player in limbo (CG_DrawFollow): "Deploying in 12 seconds",
	// "Bonus Life! Deploying in ...", "No more deployments this round"
	if (!Q_stricmpn(p, "deploying in ", 13) || !Q_stricmpn(p, "bonus life! deploying in", 24)
	    || !Q_stricmp(p, "no more deployments this round"))
	{
		return WTVH_LINE;
	}
	// the free camera's label: "SPECTATOR", TrueCombat:Elite "Spectating",
	// ETPub/ETPro "SHOUTCASTER", ETPro "SCRIPTED CAM"
	if (!Q_stricmp(p, "spectator") || !Q_stricmp(p, "spectating") || !Q_stricmp(p, "shoutcaster")
	    || !Q_stricmp(p, "scripted cam"))
	{
		return WTVH_RUN;
	}
	// the vote box's second line for a spectator (legacy classic style: "Can't")
	if (!Q_stricmp(p, "cannot vote as spectator") || !Q_stricmp(p, "can't vote as spectator"))
	{
		return WTVH_RUN;
	}
	// warmup ready hint, shown while the followed player is in limbo
	if (!Q_stricmpn(p, "type \\ready", 11) || !Q_stricmpn(p, "type \\notready", 14))
	{
		return WTVH_RUN;
	}
	// server centerprint to an idle spectator (silEnT and others)
	if (!Q_stricmpn(p, "10 seconds until inactivity drop", 32))
	{
		return WTVH_RUN;
	}
	if (!Q_stricmpn(p, "press ", 6) || !Q_stricmpn(p, "click ", 6))
	{
		if (Q_stristr(p, "limbo") || Q_stristr(p, "follow") || Q_stristr(p, "multiview")
		    || Q_stristr(p, "spectat") || Q_stristr(p, "free") || Q_stristr(p, "join")
		    || Q_stristr(p, "deploy")       // TrueCombat:Elite: "Press L to open Deploy Menu"
		    || Q_stristr(p, "to hide"))     // TrueCombat:Elite: "Press (key) to hide" (objective panel)
		{
			return WTVH_LINE;
		}
		if (Q_stristr(p, "to start") || Q_stristr(p, "to unready"))
		{
			return WTVH_RUN;                // warmup: "Press F3 to start"
		}
	}
	return WTVH_NO;
}

/**
 * Drop the glyph run starting at draw index `start` if it is a spectator
 * line, plus what belongs to its line. Returns the index after the run.
 */
static int WtvHud_Run(int start)
{
	char  text[160];
	int   len = 0, i, last = start, end;
	float y0  = WtvHud_Mid(&wtvhDraws[start]);
	float h0  = wtvhDraws[start].h;
	float px  = 0, pw = 0;
	int   pch = -1;
	float minX, maxX, minY, maxY, gap;
	qboolean runOnly = qfalse;
	float segX[WTVH_MAX_SEGS];  // where the run's segments start (the run, each gap)
	int   numSegs = 1;

	segX[0] = wtvhDraws[start].x;

	for (i = start; i < wtvhCount; i++)
	{
		wtvhDraw_t *d = &wtvhDraws[i];

		if (d->isColor)
		{
			continue;
		}
		if (d->ch == ' ')
		{
			if (len && text[len - 1] != ' ' && len < (int)sizeof(text) - 1)
			{
				text[len++] = ' ';          // a drawn blank: its spot says nothing
			}
			last = i;
			continue;
		}
		if (d->ch < 0 || fabsf(WtvHud_Mid(d) - y0) > h0 * 0.5f + 1.0f)
		{
			break;
		}
		// one charset string has one glyph size: another size is another
		// string at about the same height (ET 2.60/ETPro draw the 12x18 warmup
		// countdown at y 120 right after the 8x16 follow line at y 118,
		// enemy_territory_gpl src/cgame/cg_draw.c CG_Draw2D L4377-4482).
		// Font glyphs differ in height per letter, so they are not checked.
		if (d->charset && wtvhDraws[start].charset && fabsf(d->h - h0) > h0 * 0.1f)
		{
			break;
		}
		if (len && pch >= 0)
		{
			if (d->ch == pch && fabsf(d->x - px) < pw * 0.5f)
			{
				last = i;   // the same glyph again (its shadow): no new letter
				continue;
			}
			if (d->x < px - pw * 0.5f)
			{
				// a second pass over the line (text after its shadow) starts
				// where a segment of the first pass started; a jump back to
				// anywhere else is another string
				float tol = MAX(pw * 1.5f, h0);
				int   k;

				for (k = 0; k < numSegs && fabsf(d->x - segX[k]) > tol; k++)
				{
				}
				if (k == numSegs)
				{
					break;
				}
				if (len < (int)sizeof(text) - 1)
				{
					text[len++] = '\n';
				}
			}
			else if (d->x - (px + pw) > pw * 0.45f)
			{
				if (numSegs < WTVH_MAX_SEGS)
				{
					segX[numSegs++] = d->x;
				}
				if (text[len - 1] != ' ' && len < (int)sizeof(text) - 1)
				{
					text[len++] = ' ';      // spaces are not drawn
				}
			}
		}
		if (len < (int)sizeof(text) - 1)
		{
			text[len++] = (char)(d->ch >= 32 && d->ch < 127 ? d->ch : '?');
		}
		px   = d->x;
		pw   = d->w;
		pch  = d->ch;
		last = i;
	}
	text[len] = '\0';
	end       = last + 1;
	if (cl_wtvHideSpecText->integer == 2)
	{
		Com_Printf("wtvhud: run %d-%d y=%.0f '%s'\n", start, end, y0, text);   // diagnosis
	}

	{
		char     joined[sizeof(text)];
		char     *line = text, *p;
		int      hit;

		// as one line (a blank drawn out of place may look like a new pass)
		Q_strncpyz(joined, text, sizeof(joined));
		for (p = joined; *p; p++)
		{
			if (*p == '\n')
			{
				*p = ' ';
			}
		}
		hit = WtvHud_IsSpecLine(joined);
		// each pass on its own (a shadow pass first, then the text)
		while (line && *line && !hit)
		{
			char *nl = strchr(line, '\n');

			if (nl)
			{
				*nl = '\0';
			}
			hit  = WtvHud_IsSpecLine(line);
			line = nl ? nl + 1 : NULL;
		}
		if (!hit)
		{
			return end;
		}
		runOnly = (qboolean)(hit == WTVH_RUN);
	}

	// the run itself
	minX = minY = 1e9f;
	maxX = maxY = -1e9f;
	for (i = start; i < end; i++)
	{
		wtvhDraw_t *d = &wtvhDraws[i];

		if (d->isColor)
		{
			continue;
		}
		d->drop = qtrue;
		if (d->ch == ' ')
		{
			continue;       // a blank's spot says nothing
		}
		minX    = MIN(minX, d->x);
		maxX    = MAX(maxX, d->x + d->w);
		minY    = MIN(minY, d->y);
		maxY    = MAX(maxY, d->y + d->h);
	}

	if (runOnly)
	{
		return end;
	}

	// what is drawn right before/after it on the same line: flag, class and
	// rank icons, the name -- not something far away at the same height
	gap = (maxY - minY) * 3.0f;
	for (i = start - 1; i >= 0; i--)
	{
		wtvhDraw_t *d = &wtvhDraws[i];
		float      m;

		if (d->isColor)
		{
			continue;
		}
		m = WtvHud_Mid(d);
		if (d->drop || m < minY - 2 || m > maxY + 2 || d->h > (maxY - minY) * 2.5f
		    || d->x > maxX + gap || d->x + d->w < minX - gap)
		{
			break;
		}
		d->drop = qtrue;
		minX    = MIN(minX, d->x);
	}
	// the icons drawn just before it right above the line's start: ET:Legacy
	// puts the followed player's team flag (with a frame) there
	{
		float lh = maxY - minY;

		for (; i >= 0; i--)
		{
			wtvhDraw_t *d = &wtvhDraws[i];

			if (d->isColor)
			{
				continue;
			}
			if (d->drop || d->ch >= 0 || d->y + d->h > minY + 2 || d->y < minY - lh * 2.5f
			    || d->x + d->w > minX + lh * 4 || d->x < minX - lh)
			{
				break;
			}
			d->drop = qtrue;
		}
	}
	for (i = end; i < wtvhCount; i++)
	{
		wtvhDraw_t *d = &wtvhDraws[i];
		float      m;

		if (d->isColor)
		{
			continue;
		}
		m = WtvHud_Mid(d);
		if (m < minY - 2 || m > maxY + 2 || d->h > (maxY - minY) * 2.5f
		    || d->x > maxX + gap || d->x + d->w < minX - gap)
		{
			break;
		}
		// text that starts back inside the line's span, or a charset string
		// of another size, is another string (the warmup countdown); the
		// half width spare lets a per-glyph shadow (ET:Legacy fonts) through
		if (d->ch >= 0 && (d->x < maxX - pw * 1.5f
		                   || (d->charset && wtvhDraws[start].charset && fabsf(d->h - h0) > h0 * 0.1f)))
		{
			break;
		}
		d->drop = qtrue;
		maxX    = MAX(maxX, d->x + d->w);
		end     = i + 1;
	}
	// the icons drawn just after it right above the line's start: ETPro
	// draws the followed player's team flag at (8,102,18x11) after the
	// "Following" text at y 118 (re_etpro_326 cgame/CG_DrawFollow.c
	// L111-126) -- the same box as above, stop at the first draw outside
	{
		float lh = maxY - minY;

		for (i = end; i < wtvhCount; i++)
		{
			wtvhDraw_t *d = &wtvhDraws[i];

			if (d->isColor)
			{
				continue;
			}
			if (d->ch >= 0 || d->y + d->h > minY + 2 || d->y < minY - lh * 2.5f
			    || d->x + d->w > minX + lh * 4 || d->x < minX - lh)
			{
				break;
			}
			d->drop = qtrue;
			end     = i + 1;
		}
	}
	return end;
}

/** Send the held-back 2D calls on, without the spectator lines. */
void CL_WtvHud_Flush(void)
{
	int i;

	if (!wtvhCount)
	{
		return;
	}
	for (i = 0; i < wtvhCount; )
	{
		// a run starts at a letter (a blank's spot says nothing about the line)
		if (!wtvhDraws[i].isColor && wtvhDraws[i].ch > ' ' && !wtvhDraws[i].drop)
		{
			i = WtvHud_Run(i);
		}
		else
		{
			i++;
		}
	}
	for (i = 0; i < wtvhCount; i++)
	{
		const wtvhDraw_t *d = &wtvhDraws[i];

		if (d->isColor)
		{
			re.SetColor(d->colorNull ? NULL : d->color);
		}
		else if (!d->drop)
		{
			re.DrawStretchPic(d->x, d->y, d->w, d->h, d->s1, d->t1, d->s2, d->t2, d->shader);
		}
	}
	wtvhCount = 0;
}

static ID_INLINE qboolean WtvHud_On(void)
{
	return cl_wtvHideSpecText && cl_wtvHideSpecText->integer && cls.state == CA_ACTIVE;
}

void CL_WtvHud_SetColor(const float *rgba)
{
	wtvhDraw_t *d;

	if (!WtvHud_On())
	{
		CL_WtvHud_Flush();
		re.SetColor(rgba);
		return;
	}
	if (wtvhCount >= WTVH_MAX_DRAWS)
	{
		CL_WtvHud_Flush();
	}
	d            = &wtvhDraws[wtvhCount++];
	d->isColor   = qtrue;
	d->colorNull = rgba == NULL;
	if (rgba)
	{
		Vector4Copy(rgba, d->color);
	}
	d->drop    = qfalse;
	d->ch      = -1;
	d->charset = qfalse;
}

void CL_WtvHud_StretchPic(float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t shader)
{
	wtvhDraw_t *d;

	if (!WtvHud_On())
	{
		CL_WtvHud_Flush();
		re.DrawStretchPic(x, y, w, h, s1, t1, s2, t2, shader);
		return;
	}
	if (wtvhCount >= WTVH_MAX_DRAWS)
	{
		CL_WtvHud_Flush();
	}
	d          = &wtvhDraws[wtvhCount++];
	d->isColor = qfalse;
	d->x       = x;
	d->y       = y;
	d->w       = w;
	d->h       = h;
	d->s1      = s1;
	d->t1      = t1;
	d->s2      = s2;
	d->t2      = t2;
	d->shader  = shader;
	d->drop    = qfalse;
	d->ch      = WtvHud_Glyph(d);
	d->charset = (qboolean)(d->ch >= 0 && WtvHud_IsCharset(shader));
}
