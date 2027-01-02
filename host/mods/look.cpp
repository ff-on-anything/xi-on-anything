/* The touch UI's look. See look.hpp. */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../addons/modwin.h"
extern "C" {
#include "../svc/config.h"
}
#include "../svc/draw.h"
#include "../svc/look.h"
#include "host.h"
#include "imgui_internal.h"
#include "look.hpp"
#include "mods.h"
#include "ui.hpp"

namespace
{

const ImU32 RIM = IM_COL32(0, 0, 0, 255);

ImU32 mix(ImU32 a, ImU32 b, float t)
{
	ImU32 out = 0;

	for (int s = 0; s < 32; s += 8) {
		float x = (float)(a >> s & 0xff), y = (float)(b >> s & 0xff);

		out |= (ImU32)(x + (y - x) * t + 0.5f) << s;
	}
	return out;
}

ImU32 with_alpha(ImU32 col, float k)
{
	float a = (float)(col >> IM_COL32_A_SHIFT & 0xff) * k;

	return (col & ~IM_COL32_A_MASK) | (ImU32)a << IM_COL32_A_SHIFT;
}

float P(float points)
{
	return points * mod_unit();
}

void down(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 top, ImU32 foot)
{
	dl->AddRectFilledMultiColor(a, b, top, top, foot, foot);
}

void across(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 left, ImU32 right)
{
	dl->AddRectFilledMultiColor(a, b, left, right, right, left);
}

/* A line over a-b that fades out over this part of each end. */
void faded(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 col, float part)
{
	float w = (b.x - a.x) * part;
	ImU32 none = col & ~IM_COL32_A_MASK;

	across(dl, a, ImVec2(a.x + w, b.y), none, col);
	dl->AddRectFilled(ImVec2(a.x + w, a.y), ImVec2(b.x - w, b.y), col);
	across(dl, ImVec2(b.x - w, a.y), b, col, none);
}

/* A rounded box shaded from the top down. */
void rounded(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 top, ImU32 foot, float r)
{
	int from = dl->VtxBuffer.Size;

	dl->AddRectFilled(a, b, IM_COL32_WHITE, r);
	ImGui::ShadeVertsLinearColorGradientKeepAlpha(
		dl, from, dl->VtxBuffer.Size, a, ImVec2(a.x, b.y), top, foot);
}

/* The two lines' colours for each window type. */
struct Lines {
	ImU32 top, foot;
};
const Lines LINES[8] = {
	{ IM_COL32(244, 244, 255, 255), IM_COL32(180, 176, 240, 255) },
	{ IM_COL32(240, 240, 250, 255), IM_COL32(184, 188, 216, 255) },
	{ IM_COL32(244, 244, 255, 255), IM_COL32(180, 176, 240, 255) },
	{ IM_COL32(240, 240, 250, 255), IM_COL32(184, 188, 216, 255) },
	{ IM_COL32(244, 244, 244, 255), IM_COL32(196, 196, 196, 255) },
	{ IM_COL32(220, 174, 74, 255), IM_COL32(181, 138, 49, 255) },
	{ IM_COL32(240, 220, 160, 255), IM_COL32(181, 158, 107, 255) },
	{ IM_COL32(143, 208, 220, 255), IM_COL32(82, 130, 140, 255) },
};

/* The window type's picture in a-b, darker and clearer at the top. */
void wallpaper(ImDrawList *dl, const ModwinArt *art, ImVec2 a, ImVec2 b,
	       float top, float foot)
{
	float h = b.y - a.y, tw = P((float)art->w), th = P((float)art->h);
	auto shade = [&](float y) {
		float t = (y - a.y) / h;
		int c = (int)(255 * (0.5f + 0.5f * t));

		return IM_COL32(c, c, c, (int)(255 * (top + (foot - top) * t)));
	};

	dl->PushTexture((ImTextureID)(uintptr_t)art->id);
	for (float y = a.y; y < b.y; y += th) {
		float ey = SDL_min(y + th, b.y);
		ImU32 ct = shade(y), cb = shade(ey);

		for (float x = a.x; x < b.x; x += tw) {
			float ex = SDL_min(x + tw, b.x);
			ImDrawVert *v;

			dl->PrimReserve(6, 4);
			v = dl->_VtxWritePtr;
			dl->PrimRectUV(ImVec2(x, y), ImVec2(ex, ey),
				       ImVec2(0, 0),
				       ImVec2((ex - x) / tw, (ey - y) / th),
				       ct);
			v[2].col = v[3].col = cb;
		}
	}
	dl->PopTexture();
}

/* Buttons round or square, as HD UI's Button Shape has them. */
float key_radius(float h)
{
	return config_get_int("hdui", "square", 0) ? P(4) : h / 2;
}

/* What a key looks like inside the box that takes its taps. */
void key_box(ImVec2 *a, ImVec2 *b)
{
	float h = mod_key_h(), cy = (a->y + b->y) / 2;

	if (b->y - a->y <= h)
		return;
	a->y = cy - h / 2;
	b->y = cy + h / 2;
}

} // namespace

/* --- text ----------------------------------------------------------------- */

ImFont *mod_font(int font)
{
	static const char *const FILES[MOD_FONT_COUNT] = {
		"font/Inter-Bold",
		"font/XIOALabel-BoldItalic",
		"font/XIOAButton-SemiBoldItalic",
		"font/Arvo-BoldItalic",
		"font/fa-solid-900",
	};
	static ImFont *fonts[MOD_FONT_COUNT];
	ImFont **f = &fonts[font];

	if (!*f) {
		size_t n = 0;
		const char *ttf = xi_embedded(FILES[font], &n);
		ImFontConfig cfg;

		cfg.FontDataOwnedByAtlas = false;
		*f = ttf ? ImGui::GetIO().Fonts->AddFontFromMemoryTTF(
				   (void *)ttf, (int)n, 16.0f, &cfg) :
			   ImGui::GetFont();
	}
	return *f;
}

float mod_unit(void)
{
	static int frame = -1;
	static float unit = 1;

	if (frame != ImGui::GetFrameCount()) {
		frame = ImGui::GetFrameCount();
		unit = draw_points((uint32_t)ImGui::GetIO().DisplaySize.x);
	}
	return unit;
}

bool mod_phone(void)
{
	return ImGui::GetIO().DisplaySize.y < P(600);
}

void mod_put(ImDrawList *dl, ImFont *f, float size, ImVec2 at, ImU32 col,
	     const char *t, const char *end, float wrap, const ImVec4 *clip)
{
	static const float ROUND[8][2] = {
		{ 1, 0 },  { 0.7f, 0.7f },   { 0, 1 },	{ -0.7f, 0.7f },
		{ -1, 0 }, { -0.7f, -0.7f }, { 0, -1 }, { 0.7f, -0.7f },
	};
	float r = SDL_min(P(1.5f), size * 0.11f);
	float seen = (float)(col >> IM_COL32_A_SHIFT & 0xff) / 255;
	/* the rim's copies overlap, so it fades faster than the letters */
	ImU32 rim = with_alpha(RIM, seen * seen);

	dl->AddText(f, size, ImVec2(at.x + P(1), at.y + P(2)),
		    with_alpha(RIM, seen * 0.4f), t, end, wrap, clip);
	for (const auto &d : ROUND)
		dl->AddText(f, size, ImVec2(at.x + d[0] * r, at.y + d[1] * r),
			    rim, t, end, wrap, clip);
	dl->AddText(f, size, at, col, t, end, wrap, clip);
}

static float spaced(ImDrawList *dl, float size, ImVec2 at, ImU32 col,
		    const char *t, float end)
{
	ImFont *f = mod_font(MOD_FONT_LABEL);
	float x = at.x, gap = size * 0.05f;

	/* the last letter drawn goes under none of the next one's rim */
	for (const char *s = t, *e; *s; s = e) {
		unsigned int c;
		float w;

		e = s + ImTextCharFromUtf8(&c, s, NULL);
		w = f->CalcTextSizeA(size, FLT_MAX, 0, s, e).x;
		if (end > 0 && x + w > end)
			break;
		if (dl)
			mod_put(dl, f, size, ImVec2(x, at.y), col, s, e);
		x += w + gap;
	}
	return x - at.x - (x > at.x ? gap : 0);
}

void mod_label(ImDrawList *dl, float size, ImVec2 at, ImU32 col, const char *t,
	       float room)
{
	spaced(dl, size, at, col, t, room > 0 ? at.x + room : 0);
}

float mod_label_w(float size, const char *t)
{
	return spaced(NULL, size, ImVec2(0, 0), 0, t, 0);
}

/* --- windows -------------------------------------------------------------- */

void mod_window(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *title,
		int flags)
{
	bool dense = flags & MOD_WIN_DENSE;
	float top = dense ? 0.9f : 0.45f, foot = dense ? 1.0f : 0.85f;
	float line = P(2), x0, x1, size, tw;
	const ModwinArt *art = modwin_wallpaper();
	const Lines *l = &LINES[art->type];
	ImFont *f = mod_font(MOD_FONT_TITLE);

	if (art->id)
		wallpaper(dl, art, a, b, top, foot);
	else
		down(dl, a, b, IM_COL32(20, 18, 41, (int)(255 * top)),
		     IM_COL32(41, 36, 82, (int)(255 * foot)));
	faded(dl, ImVec2(a.x, b.y - line), b, l->foot, 0.08f);
	if (!title || !title[0]) {
		faded(dl, a, ImVec2(b.x, a.y + line), l->top, 0.18f);
		return;
	}
	size = P(10);
	tw = f->CalcTextSizeA(size, FLT_MAX, 0, title).x;
	x0 = flags & MOD_WIN_TITLE_END ? b.x - P(54) - tw :
					 (a.x + b.x - tw) / 2;
	x0 = SDL_max(x0, a.x);
	x1 = x0 + tw;
	if (x0 - P(6) > a.x)
		faded(dl, a, ImVec2(x0 - P(6), a.y + line), l->top, 0.18f);
	if (x1 + P(6) < b.x)
		faded(dl, ImVec2(x1 + P(6), a.y), ImVec2(b.x, a.y + line),
		      l->top, 0.18f);
	mod_put(dl, f, size, ImVec2(x0, a.y + line / 2 - size / 2), MOD_TEXT,
		title);
}

void mod_row(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	across(dl, a, b, IM_COL32(255, 200, 150, 102),
	       IM_COL32(255, 200, 150, 26));
}

void mod_head(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	across(dl, a, b, IM_COL32(140, 150, 200, 128),
	       IM_COL32(130, 70, 110, 90));
}

void mod_rule(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	float t = P(1);
	ImU32 none = MOD_RULE & ~IM_COL32_A_MASK;

	if (b.y - a.y > b.x - a.x) {
		float h = (b.y - a.y) * 0.08f;

		b.x = a.x + t;
		down(dl, a, ImVec2(b.x, a.y + h), none, MOD_RULE);
		dl->AddRectFilled(ImVec2(a.x, a.y + h), ImVec2(b.x, b.y - h),
				  MOD_RULE);
		down(dl, ImVec2(a.x, b.y - h), b, MOD_RULE, none);
		return;
	}
	faded(dl, a, ImVec2(b.x, a.y + t), MOD_RULE, 0.08f);
}

void mod_field(ImDrawList *dl, ImVec2 a, ImVec2 b)
{
	dl->AddRectFilled(a, b, IM_COL32(8, 6, 26, 150));
	dl->AddRect(a, b, MOD_RULE, 0, 0, P(1));
}

/* --- keys ----------------------------------------------------------------- */

float mod_key_h(void)
{
	return P(mod_phone() ? 24 : 28);
}

static float key_text(void)
{
	return P(mod_phone() ? 12 : 14);
}

float mod_key_w(const char *t)
{
	return mod_font(MOD_FONT_BUTTON)
		       ->CalcTextSizeA(key_text(), FLT_MAX, 0, t)
		       .x +
	       P(20);
}

ImU32 mod_key_ink(int flags)
{
	return flags & MOD_KEY_OFF ? MOD_TEXT_OFF :
	       flags & MOD_KEY_ON  ? MOD_TEXT_GOLD :
				     MOD_TEXT;
}

ImU32 mod_key_ground(ImDrawList *dl, ImVec2 a, ImVec2 b, int flags)
{
	ImU32 top = IM_COL32(117, 119, 188, 255);
	ImU32 foot = IM_COL32(80, 82, 152, 255);
	ImU32 ring = IM_COL32(52, 54, 106, 255);
	float r, px = P(1);

	key_box(&a, &b);
	r = key_radius(b.y - a.y);
	if (flags & MOD_KEY_OFF) {
		const ImU32 dull = IM_COL32(28, 28, 48, 255);

		top = mix(dull, top, 0.55f);
		foot = mix(dull, foot, 0.55f);
	} else if (flags & MOD_KEY_ON) {
		top = IM_COL32(153, 97, 47, 255);
		foot = IM_COL32(92, 54, 22, 255);
		ring = IM_COL32(58, 32, 12, 255);
	}
	if (flags & MOD_KEY_DOWN) {
		top = mix(RIM, top, 0.85f);
		foot = mix(RIM, foot, 0.85f);
	}
	dl->AddRectFilled(ImVec2(a.x - px, a.y), ImVec2(b.x + px, b.y + 2 * px),
			  IM_COL32(0, 0, 0, 77), r + px);
	dl->AddRectFilled(ImVec2(a.x - px, a.y - px),
			  ImVec2(b.x + px, b.y + px), ring, r + px);
	rounded(dl, a, b, top, foot, r);
	if (flags & MOD_KEY_SET)
		dl->AddRectFilled(ImVec2(a.x + P(10), b.y + P(3)),
				  ImVec2(b.x - P(10), b.y + P(5)), MOD_RED);
	return mod_key_ink(flags);
}

void mod_key(ImDrawList *dl, ImVec2 a, ImVec2 b, const char *t, int flags,
	     float size)
{
	ImFont *f = mod_font(flags & MOD_KEY_NAME ? MOD_FONT_READ :
						    MOD_FONT_BUTTON);
	ImU32 ink = mod_key_ground(dl, a, b, flags);
	float room = b.x - a.x - P(8);
	ImVec2 sz, at;

	if (size <= 0)
		size = key_text();
	sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);
	if (sz.x > room && sz.x > 0) {
		size = SDL_max(size * room / sz.x, size * 0.7f);
		sz = f->CalcTextSizeA(size, FLT_MAX, 0, t);
	}
	at = ImVec2(SDL_max((a.x + b.x - sz.x) / 2, a.x + P(4)),
		    (a.y + b.y - sz.y) / 2);
	ImVec4 clip(a.x, a.y, b.x, b.y);
	dl->AddText(f, size, ImVec2(at.x, at.y + P(1)), IM_COL32(0, 0, 0, 140),
		    t, NULL, 0, &clip);
	dl->AddText(f, size, at, ink, t, NULL, 0, &clip);
}

void mod_tile(ImDrawList *dl, ImVec2 a, ImVec2 b, int flags)
{
	enum { N = 4 };
	bool on = flags & MOD_KEY_ON;
	float w = b.x - a.x, h = b.y - a.y, t = P(1.5f), dim = 1;
	ImU32 tl, mid, br;

	/* the colour at u, v of the tile, lit from its top left */
	auto glass = [&](int i, int k) {
		float u = (float)i / N, v = (float)k / N;
		ImU32 c;
		float r;

		if (on) {
			r = hypotf(u - 0.55f, v - 0.5f) / 0.75f;
			c = mix(IM_COL32(66, 36, 14, 235),
				IM_COL32(176, 100, 44, 235), SDL_min(r, 1.0f));
		} else {
			c = mix(IM_COL32(116, 118, 184, 209),
				IM_COL32(70, 68, 122, 219), (u + v) / 2);
			r = SDL_min(hypotf(u, v) / (0.9f * 0.6f), 1.0f);
			c = mix(IM_COL32(175, 178, 227, 220), c, r);
		}
		if (flags & MOD_KEY_DOWN)
			c = mix(c & IM_COL32_A_MASK, c, 0.8f);
		return with_alpha(c, dim);
	};

	if (flags & MOD_KEY_OFF)
		dim = 0.6f;
	dl->AddRectFilled(ImVec2(a.x + P(2), b.y),
			  ImVec2(b.x + P(2), b.y + P(2)),
			  IM_COL32(0, 0, 10, 190));
	dl->AddRectFilled(ImVec2(b.x, a.y + P(2)), ImVec2(b.x + P(2), b.y),
			  IM_COL32(0, 0, 10, 190));
	for (int k = 0; k < N; ++k)
		for (int i = 0; i < N; ++i)
			dl->AddRectFilledMultiColor(
				ImVec2(a.x + w * (float)i / N,
				       a.y + h * (float)k / N),
				ImVec2(a.x + w * (float)(i + 1) / N,
				       a.y + h * (float)(k + 1) / N),
				glass(i, k), glass(i + 1, k),
				glass(i + 1, k + 1), glass(i, k + 1));
	tl = on ? IM_COL32(255, 196, 138, 255) : IM_COL32(255, 255, 255, 255);
	mid = on ? IM_COL32(196, 116, 58, 255) : IM_COL32(180, 182, 228, 175);
	br = on ? IM_COL32(255, 174, 102, 255) : IM_COL32(230, 232, 255, 255);
	tl = with_alpha(tl, dim);
	mid = with_alpha(mid, dim);
	br = with_alpha(br, dim);
	across(dl, a, ImVec2(b.x, a.y + t), tl, mid);
	across(dl, ImVec2(a.x, b.y - t), b, mid, br);
	down(dl, ImVec2(a.x, a.y + t), ImVec2(a.x + t, b.y - t), tl, mid);
	down(dl, ImVec2(b.x - t, a.y + t), ImVec2(b.x, b.y - t), mid, br);
}

/* --- gauges and marks ----------------------------------------------------- */

void mod_gauge(ImDrawList *dl, ImVec2 a, ImVec2 b, float full, int kind)
{
	static const ImU32 HUE[][2] = {
		{ IM_COL32(255, 196, 192, 255), IM_COL32(255, 152, 152, 255) },
		{ IM_COL32(230, 250, 184, 255), IM_COL32(196, 228, 140, 255) },
		{ IM_COL32(200, 208, 255, 255), IM_COL32(150, 180, 250, 255) },
		{ IM_COL32(244, 244, 255, 255), IM_COL32(180, 176, 240, 255) },
	};
	const ModwinArt *art = modwin_gauge();
	float cap = SDL_min(P(5), (b.x - a.x) / 4), h = b.y - a.y, px = P(1);
	ImVec2 ta(a.x + cap, a.y), tb(b.x - cap, b.y);
	float end = ta.x + (tb.x - ta.x) * SDL_clamp(full, 0.0f, 1.0f);
	float knee = a.y + h * 0.45f;

	dl->AddRectFilled(ImVec2(a.x, a.y - px), ImVec2(b.x, b.y + px),
			  IM_COL32(0, 0, 0, 140));
	dl->AddRectFilled(ta, tb, IM_COL32(74, 76, 102, 255));
	if (end > ta.x) {
		down(dl, ta, ImVec2(end, knee), HUE[kind][0], HUE[kind][1]);
		dl->AddRectFilled(ImVec2(ta.x, knee), ImVec2(end, b.y),
				  HUE[kind][1]);
	}
	if (art->id) {
		/* the brass ends are two 4 x 8 pieces under the bar's own art */
		float u = 4.0f / (float)art->w, v = 8.0f / (float)art->h;
		ImTextureRef tex((ImTextureID)(uintptr_t)art->id);

		dl->AddImage(tex, a, ImVec2(ta.x, b.y), ImVec2(0, v),
			     ImVec2(u, 2 * v));
		dl->AddImage(tex, ImVec2(tb.x, a.y), b, ImVec2(u, v),
			     ImVec2(2 * u, 2 * v));
		return;
	}
	down(dl, a, ImVec2(ta.x, b.y), IM_COL32(224, 230, 160, 255),
	     IM_COL32(90, 68, 32, 255));
	down(dl, ImVec2(tb.x, a.y), b, IM_COL32(224, 230, 160, 255),
	     IM_COL32(90, 68, 32, 255));
}

ImU32 mod_hp_ink(int percent)
{
	return percent > 75 ? IM_COL32(254, 254, 254, 255) :
	       percent > 50 ? IM_COL32(254, 254, 128, 255) :
	       percent > 25 ? IM_COL32(254, 192, 128, 255) :
			      MOD_TEXT_BAD;
}

/* One half of the pointer, the top (-1) or the bottom (1). */
static void arrow_half(ImDrawList *dl, ImVec2 tip, float side)
{
	bool top = side < 0;
	ImU32 pale = top ? IM_COL32(255, 244, 230, 255) :
			   IM_COL32(138, 79, 38, 255);
	ImU32 deep = top ? IM_COL32(226, 165, 108, 255) :
			   IM_COL32(200, 133, 76, 255);
	float s = P(1),
	      slide = P(1.5f) * (sinf((float)ImGui::GetTime() * 7) - 1);
	ImVec2 notch(tip.x - 11.5f * s, tip.y);
	ImVec2 barb(tip.x - 15.5f * s, tip.y + side * 7 * s);
	ImVec2 tail(tip.x - 14 * s + slide, tip.y);
	ImVec2 wing(tail.x - 6.5f * s, tail.y + side * 3.5f * s);
	ImVec2 back(tail.x - 10.5f * s, tail.y);

	dl->AddTriangleFilled(tip, notch, barb, deep);
	dl->AddTriangleFilled(
		notch, barb, ImVec2((barb.x + tip.x) / 2, (barb.y + tip.y) / 2),
		pale);
	dl->AddLine(barb, tip, IM_COL32(28, 15, 7, 255), s);
	dl->AddLine(barb, notch, IM_COL32(28, 15, 7, 255), s);
	dl->AddTriangleFilled(tail, back, wing, deep);
	dl->AddLine(back, wing, IM_COL32(28, 15, 7, 255), s);
	dl->AddLine(wing, tail, IM_COL32(28, 15, 7, 255), s);
}

void mod_arrow(ImDrawList *dl, ImVec2 tip)
{
	arrow_half(dl, tip, -1);
	arrow_half(dl, tip, 1);
}

/* --- for mods in C (svc/look.h) ------------------------------------------- */

void look_window(float x0, float y0, float x1, float y1, const char *title)
{
	ImDrawList *dl = xi_gui_step_list();

	if (dl)
		mod_window(dl, ImVec2(x0, y0), ImVec2(x1, y1), title);
}

void look_gauge(float x0, float y0, float x1, float y1, float full)
{
	ImDrawList *dl = xi_gui_step_list();

	if (dl)
		mod_gauge(dl, ImVec2(x0, y0), ImVec2(x1, y1), full,
			  MOD_GAUGE_TP);
}

void look_label(float x, float y, float size, uint32_t argb, const char *utf8,
		float room)
{
	ImDrawList *dl = xi_gui_step_list();
	ImU32 col = IM_COL32(argb >> 16 & 0xff, argb >> 8 & 0xff, argb & 0xff,
			     argb >> 24);

	if (dl)
		mod_label(dl, size, ImVec2(x, y), col, utf8, room);
}

float look_label_width(float size, const char *utf8)
{
	return mod_label_w(size, utf8);
}

int look_phone(void)
{
	return mod_phone();
}

int look_list_spot(float *x, float *top, float *bottom)
{
	float h = ImGui::GetIO().DisplaySize.y;

	if (!mods_blocks(MOD_BLOCK_CHAT_LOG))
		return 0;
	*x = mods_margin() + mod_margin();
	*top = P(mod_phone() ? 78 : 142);
	*bottom = h - P(mod_phone() ? 150 : 260);
	return 1;
}
