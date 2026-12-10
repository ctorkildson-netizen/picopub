/* reader.c -- see reader.h.
 *
 * Keys while reading:
 *   Space, Right, Down, PgDn   the next page      Left, Up, PgUp   the one before
 *   Home, End    the first page, the last         C   contents
 *   G   go to a page          I   light on dark, or dark on light
 *   + and -   bigger and smaller text             Esc   back to the list
 *   ? or F1   these keys
 *   < and >   ten pages back or on                 /   find words (/ again: the next place)
 */
#include "version.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "book.h"
#include "layout.h"
#include "pf.h"
#include "pp.h"
#include "reader.h"

#define RGB(r, g, b) ((uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | ((b) >> 3)))
#define SETTINGS_PATH BOOK_DIR "/settings"
#define SAVE_AFTER 2000		/* ms after turning a page, the place is kept */
#define IDLE_OFF (10 * 60 * 1000)	/* ms with no key before switching off */

static const colours_t dark = { RGB(12, 12, 12), RGB(225, 225, 225), RGB(120, 120, 120) };
static const colours_t light = { RGB(245, 244, 238), RGB(24, 24, 24), RGB(110, 110, 110) };

static int size = SIZE_NORMAL;
static bool inverted = false;	/* dark text on light */

/* A key pressed while a message is showing isn't lost: it's the next one
   read. */
static int held_key = K_NONE;

static void pause_for(int ms)
{
	int k = pp_key(ms);
	if (k != K_NONE) held_key = k;
}

static int next_key(int ms)
{
	if (held_key != K_NONE) { int k = held_key; held_key = K_NONE; return k; }
	return pp_key(ms);
}

/* ---- little files ---- */

static bool read_small(const char *path, char *buf, int cap)
{
	pf_t *f = pf_open(path, false);
	if (!f) return false;
	int n = pf_read(f, buf, cap - 1);
	pf_close(f);
	if (n < 0) return false;
	buf[n] = 0;
	return true;
}

/* written whole, then put in place: a power cut leaves the old one or the new */
static void write_small(const char *path, const char *text)
{
	char tmp[300];
	snprintf(tmp, sizeof tmp, "%s.new", path);
	pf_t *f = pf_open(tmp, true);
	if (!f) return;
	bool ok = pf_write(f, text, (int)strlen(text));
	if (pf_close(f) && ok) pf_rename(tmp, path);
	else pf_remove(tmp);
}

static void load_settings(void)
{
	char b[64];
	if (!read_small(SETTINGS_PATH, b, sizeof b)) return;
	int s = 0, i = 0;
	if (sscanf(b, "text=%d invert=%d", &s, &i) == 2) { size = s >= 0 && s < SIZES ? s : SIZE_NORMAL; inverted = i == 1; }
	else if (sscanf(b, "size=%d invert=%d", &s, &i) == 2) { size = s == 1 ? 2 : 1; inverted = i == 1; }	/* the first test build's */
}

static void save_settings(void)
{
	char b[64];
	snprintf(b, sizeof b, "text=%d invert=%d\n", size, inverted);
	write_small(SETTINGS_PATH, b);
}

bool reader_last(char *path, int cap)
{
	if (!read_small(LAST_PATH, path, cap)) return false;
	path[strcspn(path, "\r\n")] = 0;
	uint32_t sz, st;
	return path[0] && pf_stat(path, &sz, &st);
}

/* ---- the screen ---- */

static colours_t col(void) { return inverted ? light : dark; }

/* a message in the middle of the screen, with a bar if permille >= 0 */
static void message(const char *line1, const char *line2, int permille)
{
	colours_t c = col();
	int h = body_height(SIZE_NORMAL);
	fill_rect(0, 0, SCR, SCR, c.bg);
	int y = SCR / 2 - h - 6;
	int w = text_width(line1, (int)strlen(line1), true, SIZE_NORMAL);
	draw_text(w < SCR - 16 ? (SCR - w) / 2 : 8, y, h, SCR - 16, line1, true, SIZE_NORMAL, c.fg, c.bg);
	if (line2) {
		w = text_width(line2, (int)strlen(line2), true, SIZE_NORMAL);
		draw_text(w < SCR - 16 ? (SCR - w) / 2 : 8, y + h + 4, h, SCR - 16, line2, true, SIZE_NORMAL, c.dim, c.bg);
	}
	if (permille >= 0) {
		int bw = 200, x = (SCR - bw) / 2, by = y + 2 * h + 16;
		fill_rect(x, by, bw, 4, c.dim == dark.dim ? RGB(50, 50, 50) : RGB(215, 215, 210));
		fill_rect(x, by, bw * permille / 1000, 4, c.fg);
	}
}

static const char *progress_what;
static uint32_t progress_last;
static void progress(int permille)
{
	uint32_t now = pp_ms();
	if (permille < 1000 && now - progress_last < 150) return;	/* the screen's slower than the card */
	progress_last = now;
	message(progress_what, NULL, permille);
}

typedef struct {
	book_t b;
	layout_t l;
	int page;
	uint32_t turned;	/* when the page was last turned (for keeping the place) */
	bool unsaved;
} rd_t;

/* the header is quieter than the text, and ruled off from it, so the eye
   doesn't take it for a first line */
static void header(rd_t *r)
{
	colours_t c = col();
	uint16_t quiet = inverted ? RGB(150, 150, 145) : RGB(90, 90, 90);
	uint16_t rule = inverted ? RGB(215, 215, 210) : RGB(42, 42, 42);
	int sh = small_height();
	int i = book_toc_at(&r->b, SPOT_POS(r->l.pages[r->page]));
	const char *t = i >= 0 ? r->b.toc[i].title : r->b.title;
	fill_rect(0, 0, SCR, 3, c.bg);
	fill_rect(0, 3, 8, sh + 2, c.bg);
	draw_text(8, 3, sh + 2, SCR - 8, t, false, 0, quiet, c.bg);
	int y = 3 + sh + 2;
	fill_rect(0, y, SCR, TEXT_TOP - 3 - y, c.bg);
	fill_rect(0, TEXT_TOP - 3, 8, 1, c.bg);
	fill_rect(8, TEXT_TOP - 3, SCR - 16, 1, rule);
	fill_rect(SCR - 8, TEXT_TOP - 3, 8, 1, c.bg);
	fill_rect(0, TEXT_TOP - 2, SCR, 2, c.bg);
}

static void footer(rd_t *r, const char *prompt)
{
	colours_t c = col();
	int sh = small_height();
	int y = TEXT_BOTTOM + 4;
	/* how far through: a thin line across */
	int done = r->l.npages > 1 ? (SCR - 16) * (r->page + 1) / r->l.npages : SCR - 16;
	fill_rect(0, TEXT_BOTTOM, SCR, 2, c.bg);
	fill_rect(0, TEXT_BOTTOM + 2, 8, 2, c.bg);
	fill_rect(8, TEXT_BOTTOM + 2, done, 2, c.dim);
	fill_rect(8 + done, TEXT_BOTTOM + 2, SCR - 16 - done, 2, inverted ? RGB(220, 220, 214) : RGB(40, 40, 40));
	fill_rect(SCR - 8, TEXT_BOTTOM + 2, 8, 2, c.bg);
	char left[48], clock[8];
	if (prompt) snprintf(left, sizeof left, "%s", prompt);
	else snprintf(left, sizeof left, "Page %d of %d", r->page + 1, r->l.npages);
	int w = draw_text(0, y, sh + 2, 8, "", false, 0, c.dim, c.bg);
	(void)w;
	draw_text(8, y, sh + 2, 200, left, false, 0, prompt ? c.fg : c.dim, c.bg);
	/* on the right: the battery, then the time */
	fill_rect(208, y, SCR - 208, sh + 2, c.bg);
	int x = SCR - 8;
	if (pp_clock(clock)) {
		int cw = text_width(clock, (int)strlen(clock), false, 0);
		x -= cw;
		draw_text(x, y, sh + 2, cw, clock, false, 0, c.dim, c.bg);
		x -= 10;
	}
	int pct;
	bool charging;
	if (pp_battery(&pct, &charging)) {
		char b[8];
		snprintf(b, sizeof b, charging ? "%d%%+" : "%d%%", pct);
		int bw = text_width(b, (int)strlen(b), false, 0);
		x -= bw;
		draw_text(x, y, sh + 2, bw, b, false, 0, c.dim, c.bg);
		/* a little battery: 14 x 8, its tip on the right, filled as far as it's charged */
		x -= 4 + 16;
		int by = y + (sh + 2 - 8) / 2;
		uint16_t low = inverted ? RGB(200, 60, 40) : RGB(220, 90, 60);
		uint16_t ink = pct <= 15 && !charging ? low : c.dim;
		fill_rect(x, by, 14, 1, ink);
		fill_rect(x, by + 7, 14, 1, ink);
		fill_rect(x, by, 1, 8, ink);
		fill_rect(x + 13, by, 1, 8, ink);
		fill_rect(x + 14, by + 2, 2, 4, ink);
		int f = (12 * pct + 50) / 100;
		if (f > 0) fill_rect(x + 1, by + 1, f, 6, ink);
	}
	int bottom = y + sh + 2;
	if (bottom < SCR) fill_rect(0, bottom, SCR, SCR - bottom, c.bg);
}

static void show(rd_t *r)
{
	r->l.c = col();
	header(r);
	lay_draw(&r->l, r->page);
	footer(r, NULL);
}

/* ---- the place in the book ---- */

static void place_path(rd_t *r, char *out, int cap) { book_kept_path(r->b.path, ".pos", out, cap); }

/* the .pos file: the place, then "page pages", the day, and the title */
static void save_place(rd_t *r)
{
	char path[300], b[200], day[16] = "";
	place_path(r, path, sizeof path);
	pp_date(day);
	snprintf(b, sizeof b, "%lu\n%d %d\n%s\n%s\n", (unsigned long)SPOT_POS(r->l.pages[r->page]),
		r->page + 1, r->l.npages, day, r->b.title);
	write_small(path, b);
	r->unsaved = false;
}

void reader_describe(const char *path, int x, int y, int size)
{
	uint16_t bg = 0x10A2, fg = RGB(230, 230, 230), dim = RGB(140, 140, 140);
	int h = small_height() + 2, w = size - 8, line = 0, rows = size / h;
	char kept[300], b[200], title[TITLE_MAX + 1] = "", day[16] = "";
	int page = 0, pages = 0;
	book_kept_path(path, ".pos", kept, sizeof kept);
	bool opened = read_small(kept, b, sizeof b);
	if (opened) {
		char *l2 = strchr(b, '\n'), *l3 = l2 ? strchr(l2 + 1, '\n') : NULL, *l4 = l3 ? strchr(l3 + 1, '\n') : NULL;
		if (l2) sscanf(l2 + 1, "%d %d", &page, &pages);
		if (l3 && l4) { int n = (int)(l4 - l3 - 1); if (n > 15) n = 15; memcpy(day, l3 + 1, (size_t)n); day[n] = 0; }
		if (l4) { snprintf(title, sizeof title, "%s", l4 + 1); title[strcspn(title, "\n")] = 0; }
	}
	if (!title[0]) {			/* the file's name, without its ending */
		const char *n = strrchr(path, '/');
		snprintf(title, sizeof title, "%s", n ? n + 1 : path);
		char *dot = strrchr(title, '.');
		if (dot && dot != title) *dot = 0;
	}
	fill_rect(x, y, size, size, bg);
	/* the title, word-wrapped, at most rows - 3 lines */
	const char *t = title;
	while (*t && line < rows - 3) {
		int n = (int)strlen(t), fit = n;
		while (fit > 0 && text_width(t, fit, false, 0) > w) {
			int sp = fit - 1;
			while (sp > 0 && t[sp] != ' ') sp--;
			fit = sp > 0 ? sp : fit - 1;
		}
		if (fit <= 0) fit = 1;
		char one[TITLE_MAX + 1];
		if (line == rows - 4 && fit < n) fit = n;	/* the last line: draw_text adds "..." */
		memcpy(one, t, (size_t)fit);
		one[fit] = 0;
		draw_text(x + 4, y + 4 + line * h, h, w, one, false, 0, fg, bg);
		line++;
		t += fit;
		while (*t == ' ') t++;
	}
	char s1[40] = "Not opened yet", s2[40] = "";
	if (opened) {
		snprintf(s1, sizeof s1, day[0] ? "Read %s" : "Opened before", day);
		if (pages) snprintf(s2, sizeof s2, "Page %d of %d", page, pages);
	}
	int yy = y + size - 4 - 2 * h;
	draw_text(x + 4, yy, h, w, s1, false, 0, dim, bg);
	if (s2[0]) draw_text(x + 4, yy + h, h, w, s2, false, 0, dim, bg);
}

static uint32_t load_place(rd_t *r)
{
	char path[300], b[32];
	place_path(r, path, sizeof path);
	if (!read_small(path, b, sizeof b)) return 0;
	return (uint32_t)strtoul(b, NULL, 10);
}

static void turn_to(rd_t *r, int p)
{
	if (p < 0) p = 0;
	if (p >= r->l.npages) p = r->l.npages - 1;
	if (p == r->page) return;
	r->l.mark = r->l.mark_end = 0;		/* a word found is shown on its page only */
	r->page = p;
	r->turned = pp_ms();
	r->unsaved = true;
	show(r);
}

static bool count_pages(rd_t *r)
{
	char what[64];
	snprintf(what, sizeof what, "Counting pages");
	progress_what = what;
	progress_last = 0;
	return lay_count(&r->l, progress);
}

/* ---- contents ---- */

static void contents(rd_t *r)
{
	if (r->b.ntoc == 0) {
		footer(r, "This book has no contents list.");
		pause_for(1500);
		footer(r, NULL);
		return;
	}
	colours_t c = col();
	int h = body_height(SIZE_NORMAL), top = TEXT_TOP + 4, rows = (TEXT_BOTTOM - top) / h;
	int here = book_toc_at(&r->b, SPOT_POS(r->l.pages[r->page]));
	int cur = here < 0 ? 0 : here, first = cur - rows / 2;
	uint16_t hi = inverted ? RGB(210, 220, 235) : RGB(45, 60, 85);
	for (;;) {
		if (first > r->b.ntoc - rows) first = r->b.ntoc - rows;
		if (first < 0) first = 0;
		if (cur < first) first = cur;
		if (cur >= first + rows) first = cur - rows + 1;
		int sh = small_height();
		fill_rect(0, 0, SCR, 3, c.bg);
		draw_text(8, 3, sh + 2, SCR - 8, "Contents", false, 0, c.dim, c.bg);
		fill_rect(0, 3, 8, sh + 2, c.bg);
		fill_rect(0, 3 + sh + 2, SCR, top - 3 - sh - 2, c.bg);
		for (int i = 0; i < rows; i++) {
			int e = first + i, y = top + i * h;
			if (e >= r->b.ntoc) { fill_rect(0, y, SCR, h, c.bg); continue; }
			uint16_t bg = e == cur ? hi : c.bg;
			uint16_t fg = e == here ? c.fg : c.fg;
			char num[12];
			snprintf(num, sizeof num, "%d", lay_page_of(&r->l, r->b.toc[e].pos) + 1);
			int nw = text_width(num, (int)strlen(num), false, 0);
			int ind = 8 + 14 * r->b.toc[e].level;
			if (ind > 120) ind = 120;
			fill_rect(0, y, ind, h, bg);
			int tw = draw_text(ind, y, h, SCR - ind - nw - 20, r->b.toc[e].title, true, SIZE_NORMAL, fg, bg);
			(void)tw;
			draw_text(SCR - nw - 20, y, h, nw + 20, "", false, 0, c.dim, bg);
			draw_text(SCR - nw - 8, y, h, nw + 8, num, false, 0, e == here ? c.fg : c.dim, bg);
			if (e == here) fill_rect(2, y + 3, 3, h - 6, c.fg);	/* the chapter you're in */
		}
		int y = top + rows * h;
		if (y < TEXT_BOTTOM) fill_rect(0, y, SCR, TEXT_BOTTOM - y, c.bg);
		footer(r, "Enter: go there    Esc: back");
		int k = pp_key(-1);
		switch (k) {
		case K_UP: if (cur > 0) cur--; break;
		case K_DOWN: if (cur < r->b.ntoc - 1) cur++; break;
		case K_PGUP: case K_LEFT: cur -= rows; if (cur < 0) cur = 0; break;
		case K_PGDN: case K_RIGHT: case ' ': cur += rows; if (cur >= r->b.ntoc) cur = r->b.ntoc - 1; break;
		case K_HOME: cur = 0; break;
		case K_END: cur = r->b.ntoc - 1; break;
		case K_ENTER: {
			int p = lay_page_of(&r->l, r->b.toc[cur].pos);
			/* the page holding the entry's start, unless that start is a page's own start */
			r->page = -1;
			turn_to(r, p);
			return;
		}
		case K_ESC: case 'c': case 'C': show(r); return;
		}
	}
}

/* ---- go to a page ---- */

static void go_to(rd_t *r)
{
	char digits[8] = "";
	int n = 0;
	for (;;) {
		char prompt[64];
		snprintf(prompt, sizeof prompt, "Go to page: %s_  (of %d)", digits, r->l.npages);
		footer(r, prompt);
		int k = pp_key(-1);
		if (k >= '0' && k <= '9' && n < 6) { digits[n++] = (char)k; digits[n] = 0; }
		else if (k == K_BS && n) digits[--n] = 0;
		else if (k == K_ENTER) {
			if (n) turn_to(r, atoi(digits) - 1);
			footer(r, NULL);
			return;
		} else if (k == K_ESC || k == 'g' || k == 'G') { footer(r, NULL); return; }
	}
}

/* ---- finding words ---- */

static char last_find[40];

static void find(rd_t *r)
{
	char t[40];
	snprintf(t, sizeof t, "%s", last_find);
	int n = (int)strlen(t);
	bool fresh = true;		/* typing replaces the last words; Enter keeps them */
	for (;;) {
		char prompt[64];
		snprintf(prompt, sizeof prompt, "Find: %s_", t);
		footer(r, prompt);
		int k = pp_key(-1);
		if (k == K_ESC) { footer(r, NULL); return; }
		if (k == K_BS) { fresh = false; if (n) t[--n] = 0; continue; }
		if (k == K_ENTER) break;
		if (k >= 32 && k < 127) {
			if (fresh) { n = 0; t[0] = 0; fresh = false; }
			if (n < (int)sizeof t - 1) { t[n++] = (char)k; t[n] = 0; }
		}
	}
	if (n == 0) { footer(r, NULL); return; }
	/* the same words again: the next place after the one shown */
	bool again = !strcmp(t, last_find) && r->l.mark != r->l.mark_end;
	uint32_t from = again ? r->l.mark + 1 : SPOT_POS(r->l.pages[r->page]);
	snprintf(last_find, sizeof last_find, "%s", t);
	footer(r, "Finding...");
	uint32_t end;
	int32_t at = lay_find(&r->l, from, t, &end);
	bool round = false;
	if (at < 0 && from > 0) { at = lay_find(&r->l, 0, t, &end); round = at >= 0; }
	if (at < 0 || (round && (uint32_t)at >= from)) {
		char m[64];
		snprintf(m, sizeof m, "Not found: %s", t);
		footer(r, m);
		pause_for(2000);
		footer(r, NULL);
		return;
	}
	int p = lay_page_of(&r->l, (uint32_t)at);
	r->page = p;
	r->turned = pp_ms();
	r->unsaved = true;
	r->l.mark = (uint32_t)at;
	r->l.mark_end = end;
	r->l.mark_bg = inverted ? RGB(250, 220, 120) : RGB(110, 85, 20);
	show(r);
	if (round) { footer(r, "Not found after here: back at the start."); pause_for(2000); footer(r, NULL); }
}

/* ---- help ---- */

static void help(rd_t *r)
{
	static const char *const keys[][2] = {
		{ "Space, Right", "next page" },
		{ "Left, Up", "page before" },
		{ "Home, End", "first page, last page" },
		{ "C", "contents" },
		{ "<  >", "10 pages back, forward" },
		{ "G", "go to a page" },
		{ "/", "find words (again: next)" },
		{ "+ and -", "text size" },
		{ "I", "light or dark page" },
		{ "Shift+F5", "screenshot" },
		{ "Esc", "the list of books" },
		{ "? or F1", "these keys" },
	};
	colours_t c = col();
	int h = body_height(SIZE_NORMAL), sh = small_height();
	int n = (int)(sizeof keys / sizeof keys[0]);
	int top = TEXT_TOP + 4;
	fill_rect(0, 0, SCR, 3, c.bg);
	draw_text(8, 3, sh + 2, SCR - 8, "Keys  (PicoPub " PICOPUB_VERSION ")", false, 0, c.dim, c.bg);
	fill_rect(0, 3, 8, sh + 2, c.bg);
	fill_rect(0, 3 + sh + 2, SCR, top - 3 - sh - 2, c.bg);
	for (int i = 0; i < n; i++) {
		int y = top + i * h;
		draw_text(0, y, h, 8, "", false, 0, c.fg, c.bg);
		draw_text(8, y, h, 124, keys[i][0], true, SIZE_NORMAL, c.fg, c.bg);
		draw_text(132, y, h, SCR - 132, keys[i][1], true, SIZE_NORMAL, c.dim, c.bg);
	}
	int y = top + n * h;
	if (y < TEXT_BOTTOM) fill_rect(0, y, SCR, TEXT_BOTTOM - y, c.bg);
	footer(r, "Press any key to go back.");
	pp_key(-1);
	show(r);
}

/* ---- reading ---- */

int reader_run(const char *path)
{
	static rd_t rd;
	rd_t *r = &rd;
	memset(r, 0, sizeof *r);
	load_settings();
	r->l.c = col();
	const char *name = strrchr(path, '/');
	char what[80];
	snprintf(what, sizeof what, "Preparing %s", name ? name + 1 : path);
	progress_what = what;
	progress_last = 0;
	message("Opening the book", NULL, -1);
	const char *err = book_open(&r->b, path, progress);
	if (err) {
		message(err, "Press any key.", -1);
		pp_key(-1);
		return 0;
	}
	write_small(LAST_PATH, path);
	r->l.b = &r->b;
	r->l.size = size;
	if (!count_pages(r)) {
		message("There isn't enough memory for this book.", "Press any key.", -1);
		pp_key(-1);
		book_close(&r->b);
		return 0;
	}
	r->page = lay_page_of(&r->l, load_place(r));
	show(r);
	uint32_t clock_shown = pp_ms(), last_key = pp_ms();
	for (;;) {
		int wait = 1000;
		if (pp_ms() - last_key >= IDLE_OFF) {
			/* left on: keep the place and switch off, as a Kindle would */
			save_place(r);
			message("Switching off to save the battery.", "Press a key to keep reading.", -1);
			if (pp_key(3000) == K_NONE) {
				/* a dark screen first: one switched off with a page on it
				   can show a faint ghost of the page for a while */
				fill_rect(0, 0, SCR, SCR, 0);
				if (pp_power_off()) for (;;) pp_key(-1);
			}
			last_key = pp_ms();	/* a key, or it can't switch off: carry on */
			show(r);
		}
		if (r->unsaved) {
			int left = (int)(SAVE_AFTER - (pp_ms() - r->turned));
			if (left <= 0) { save_place(r); continue; }
			if (left < wait) wait = left;
		}
		int k = next_key(wait);
		if (k != K_NONE) last_key = pp_ms();
		if (k == K_NONE) {
			if (pp_ms() - clock_shown >= 30000) { footer(r, NULL); clock_shown = pp_ms(); }
			continue;
		}
		switch (k) {
		case ' ': case K_RIGHT: case K_DOWN: case K_PGDN: case K_ENTER: turn_to(r, r->page + 1); break;
		case K_LEFT: case K_UP: case K_PGUP: case K_BS: turn_to(r, r->page - 1); break;
		case K_HOME: turn_to(r, 0); break;
		case K_END: turn_to(r, r->l.npages - 1); break;
		case 'c': case 'C': contents(r); break;
		case 'g': case 'G': go_to(r); break;
		case '?': case K_HELP: help(r); break;
		case '/': find(r); break;
		case '<': case ',': turn_to(r, r->page - 10); break;
		case '>': case '.': turn_to(r, r->page + 10); break;
		case 'i': case 'I': inverted = !inverted; save_settings(); show(r); break;
		case '+': case '=': case '-': case '_': {
			int want = size + (k == '+' || k == '=' ? 1 : -1);
			if (want < 0 || want >= SIZES) break;
			int was = size;
			uint32_t pos = SPOT_POS(r->l.pages[r->page]);
			size = want;
			r->l.size = size;
			save_settings();
			if (!count_pages(r)) {
				size = was;
				r->l.size = size;
				count_pages(r);
			}
			r->page = lay_page_of(&r->l, pos);
			show(r);
			break;
		}
		case K_SHOT: {
			const char *n = pp_screenshot();
			char m[64];
			snprintf(m, sizeof m, n ? "Saved %s" : "The screenshot wasn't saved.", n);
			footer(r, m);
			pause_for(1500);
			footer(r, NULL);
			break;
		}
		case K_ESC:
			save_place(r);
			lay_free(&r->l);
			book_close(&r->b);
			return 0;
		}
	}
}
