/*
 * The chat keyboard (kb.h). A key is a column, a row and how many columns
 * it spans in its layout's grid, and what it types: a flick key's letters
 * go tap, left, up, right, down. Letters and numbers are each a page,
 * changed by the mode key.
 */
#include <math.h>
#include <string.h>

#include "kb.h"
#include "ui.h"

#define TEXT_MOST 100
/* a stroke shorter than this is a tap */
#define FLICK_MIN 10.0f
#define KEY_SHADE 0x10182890u
#define KEY_LIT 0xFFD87070u
#define KEY_EDGE 0xFFFFFF30u
#define KEY_POP 0x283C64F8u
#define KEY_PICK 0x8C6A30F8u

enum { K_CHARS, K_SHIFT, K_BACK, K_SPACE, K_MODE, K_SEND };

struct key {
	unsigned char col, row, span, kind;
	const char *chars;
};

struct layout {
	int cols, rows, n;
	const struct key *key;
};

static const struct key FLICK_ABC[] = {
	{ 0, 0, 1, K_CHARS, "abc" },   { 1, 0, 1, K_CHARS, "def" },
	{ 2, 0, 1, K_CHARS, "ghi" },   { 0, 1, 1, K_CHARS, "jkl" },
	{ 1, 1, 1, K_CHARS, "mno" },   { 2, 1, 1, K_CHARS, "pqrs" },
	{ 0, 2, 1, K_CHARS, "tuv" },   { 1, 2, 1, K_CHARS, "wxyz" },
	{ 2, 2, 1, K_CHARS, ".,?!'" }, { 0, 3, 1, K_SHIFT, "Aa" },
	{ 1, 3, 1, K_SPACE, "space" }, { 2, 3, 1, K_BACK, "Del" },
	{ 0, 4, 1, K_MODE, "123" },    { 1, 4, 1, K_CHARS, "-/:;@" },
	{ 2, 4, 1, K_SEND, "Send" },
};

static const struct key FLICK_123[] = {
	{ 0, 0, 1, K_CHARS, "1!" },    { 1, 0, 1, K_CHARS, "2@" },
	{ 2, 0, 1, K_CHARS, "3#" },    { 0, 1, 1, K_CHARS, "4$" },
	{ 1, 1, 1, K_CHARS, "5%" },    { 2, 1, 1, K_CHARS, "6&" },
	{ 0, 2, 1, K_CHARS, "7*" },    { 1, 2, 1, K_CHARS, "8(" },
	{ 2, 2, 1, K_CHARS, "9)" },    { 0, 3, 1, K_CHARS, "-_=+" },
	{ 1, 3, 1, K_SPACE, "space" }, { 2, 3, 1, K_BACK, "Del" },
	{ 0, 4, 1, K_MODE, "abc" },    { 1, 4, 1, K_CHARS, "0" },
	{ 2, 4, 1, K_SEND, "Send" },
};

/* a full keyboard's rows of single characters, then its own keys */
/*
 * A full keyboard's pages, made from their rows when first shown: two of
 * ten characters, then shift, eight and delete, then the mode, space, one
 * more and send
 */
#define FULL_KEYS 36
static const char *const FULL_ROWS[2][4] = {
	{ "qwertyuiop", "asdfghjkl'", "zxcvbnm,", "." },
	{ "1234567890", "-/:;()&@\"?", "#%*+=_!,", "." },
};
static struct key g_full_key[2][FULL_KEYS];
static char g_full_char[2][FULL_KEYS][2];

static void key_set(struct key *k, int col, int row, int span, int kind,
		    const char *chars)
{
	k->col = (unsigned char)col;
	k->row = (unsigned char)row;
	k->span = (unsigned char)span;
	k->kind = (unsigned char)kind;
	k->chars = chars;
}

static int full_page(int page)
{
	struct key *k = g_full_key[page];
	int n = 0;

	for (int row = 0; row < 4; ++row) {
		const char *s = FULL_ROWS[page][row];
		int col = row == 2 ? 1 : row == 3 ? 7 : 0;

		if (row == 2)
			key_set(&k[n++], 0, 2, 1, K_SHIFT, "Aa");
		if (row == 3) {
			key_set(&k[n++], 0, 3, 2, K_MODE, page ? "abc" : "123");
			key_set(&k[n++], 2, 3, 5, K_SPACE, "space");
		}
		for (; *s; ++s, ++col) {
			g_full_char[page][n][0] = *s;
			key_set(&k[n], col, row, 1, K_CHARS,
				g_full_char[page][n]);
			++n;
		}
		if (row == 2)
			key_set(&k[n++], 9, 2, 1, K_BACK, "Del");
		if (row == 3)
			key_set(&k[n++], 8, 3, 2, K_SEND, "Send");
	}
	return n;
}

static struct layout g_flick[2] = {
	{ 3, 5, (int)(sizeof(FLICK_ABC) / sizeof(*FLICK_ABC)), FLICK_ABC },
	{ 3, 5, (int)(sizeof(FLICK_123) / sizeof(*FLICK_123)), FLICK_123 },
};
static struct layout g_full_layout[2];

static int g_open, g_full, g_numbers, g_shift;
static char g_text[TEXT_MOST + 1];
static float g_x, g_y, g_w, g_h; /* where the keys were drawn */
static int g_press = -1;
static float g_from[2], g_at[2];

static const struct layout *layout(void)
{
	struct layout *l = &g_full_layout[g_numbers];

	if (!g_full)
		return &g_flick[g_numbers];
	if (!l->n) {
		l->cols = 10;
		l->rows = 4;
		l->n = full_page(g_numbers);
		l->key = g_full_key[g_numbers];
	}
	return l;
}

void kb_open(int full)
{
	g_open = 1;
	g_full = !!full;
	g_numbers = g_shift = 0;
	g_text[0] = 0;
	g_press = -1;
}

void kb_close(void)
{
	g_open = 0;
	g_press = -1;
}

int kb_is_open(void)
{
	return g_open;
}

int kb_is_full(void)
{
	return g_full;
}

const char *kb_text(void)
{
	return g_text;
}

static void key_box(const struct key *k, float box[4])
{
	const struct layout *l = layout();
	float kw = g_w / l->cols, kh = g_h / l->rows;

	box[0] = g_x + k->col * kw;
	box[1] = g_y + k->row * kh;
	box[2] = box[0] + k->span * kw;
	box[3] = box[1] + kh;
}

/* which of a flick key's letters the stroke so far picks, or -1 */
static int flicked(const struct key *k)
{
	float dx = g_at[0] - g_from[0], dy = g_at[1] - g_from[1];
	int which;

	if (dx * dx + dy * dy < FLICK_MIN * FLICK_MIN)
		which = 0;
	else if (fabsf(dx) > fabsf(dy))
		which = dx < 0 ? 1 : 3;
	else
		which = dy < 0 ? 2 : 4;
	return which < (int)strlen(k->chars) ? which : -1;
}

static char shown(char c)
{
	return g_shift && c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static void label(float cx, float cy, const char *s, u32 rgba)
{
	ui_print(cx - ui_print_width(s) / 2, cy - 8, s, rgba);
}

/* a flick key's letters across it, in the small letters */
static void group(float cx, float cy, const char *chars)
{
	char s[8];
	size_t n = strlen(chars);

	for (size_t i = 0; i < n && i < sizeof(s) - 1; ++i)
		s[i] = shown(chars[i]);
	s[n < sizeof(s) - 1 ? n : sizeof(s) - 1] = 0;
	ui_print_small(cx - ui_small_width(s) / 2, cy - 6, s, UI_WHITE);
}

/*
 * The pressed flick key's letters in a cross over its neighbours: the
 * first in the middle, the others where their strokes go, the stroke's
 * choice lit
 */
static void popup(const struct key *k)
{
	static const float dir[5][2] = {
		{ 0, 0 }, { -1, 0 }, { 0, -1 }, { 1, 0 }, { 0, 1 }
	};
	float b[4], w, h, cx, cy;
	int pick = flicked(k);

	key_box(k, b);
	w = b[2] - b[0];
	h = b[3] - b[1];
	cx = (b[0] + b[2]) / 2;
	cy = (b[1] + b[3]) / 2;
	/* kept on the screen: a right-hand key's cross moves left */
	if (cx + w * 1.5f > UI_W)
		cx = UI_W - w * 1.5f;
	for (int d = 0; d < (int)strlen(k->chars) && d < 5; ++d) {
		float x = cx + dir[d][0] * w, y = cy + dir[d][1] * h;
		char one[2] = { shown(k->chars[d]), 0 };

		ui_fill(x - w / 2, y - h / 2, x + w / 2, y + h / 2,
			d == pick ? KEY_PICK : KEY_POP);
		label(x, y, one, d == pick ? UI_GOLD : UI_WHITE);
	}
}

void kb_draw(float x, float y, float w, float h)
{
	const struct layout *l = layout();

	g_x = x;
	g_y = y;
	g_w = w;
	g_h = h;
	for (int i = 0; i < l->n; ++i) {
		const struct key *k = &l->key[i];
		int lit = i == g_press ||
			  (k->kind == K_SHIFT && g_shift && !g_numbers);
		float b[4], cx, cy;
		char one[2] = { 0, 0 };

		key_box(k, b);
		cx = (b[0] + b[2]) / 2;
		cy = (b[1] + b[3]) / 2;
		ui_fill(b[0] + 1, b[1] + 1, b[2] - 1, b[3] - 1,
			lit ? KEY_LIT : KEY_SHADE);
		ui_fill(b[0] + 1, b[1] + 1, b[2] - 1, b[1] + 2, KEY_EDGE);
		if (k->kind != K_CHARS && g_full) {
			label(cx, cy, k->chars, UI_GOLD);
			continue;
		}
		if (k->kind != K_CHARS) {
			ui_print_small(cx - ui_small_width(k->chars) / 2,
				       cy - 6, k->chars, UI_GOLD);
			continue;
		}
		if (g_full) {
			one[0] = shown(k->chars[0]);
			label(cx, cy, one, UI_WHITE);
			continue;
		}
		/* a flick key: its letters, the pressed one's in the pop-up */
		group(cx, cy, k->chars);
	}
	if (!g_full && g_press >= 0 && l->key[g_press].kind == K_CHARS)
		popup(&l->key[g_press]);
}

static void type(char c)
{
	size_t n = strlen(g_text);

	if (n < TEXT_MOST) {
		g_text[n] = shown(c);
		g_text[n + 1] = 0;
	}
	g_shift = 0;
}

static int key_at(int px, int py)
{
	const struct layout *l = layout();

	for (int i = 0; i < l->n; ++i) {
		float b[4];

		key_box(&l->key[i], b);
		if (px >= b[0] && px < b[2] && py >= b[1] && py < b[3])
			return i;
	}
	return -1;
}

int kb_touch(int phase, int px, int py)
{
	const struct key *k;
	size_t n;

	if (!g_open)
		return 0;
	if (phase == KB_DOWN) {
		g_press = key_at(px, py);
		g_from[0] = g_at[0] = (float)px;
		g_from[1] = g_at[1] = (float)py;
		return 0;
	}
	if (g_press < 0)
		return 0;
	if (phase == KB_MOVE) {
		g_at[0] = (float)px;
		g_at[1] = (float)py;
		return 0;
	}
	k = &layout()->key[g_press];
	g_press = -1;
	switch (k->kind) {
	case K_CHARS:
		if (!g_full && flicked(k) >= 0)
			type(k->chars[flicked(k)]);
		else if (g_full)
			type(k->chars[0]);
		break;
	case K_SHIFT:
		g_shift = !g_shift;
		break;
	case K_BACK:
		n = strlen(g_text);
		if (n)
			g_text[n - 1] = 0;
		break;
	case K_SPACE:
		type(' ');
		break;
	case K_MODE:
		g_numbers = !g_numbers;
		break;
	default:
		return g_text[0] != 0;
	}
	return 0;
}
