/* layout.c -- see layout.h. */
#include <stdlib.h>
#include <string.h>
#include "layout.h"
#include "rfonts.h"
#include "text.h"

#define MARGIN 8
#define WIDTH (SCR - 2 * MARGIN)
#define MAXL 220		/* characters on a line, at most */
#define LAYOUT_VERSION 3

/* ---- faces ---- */

static const rfont_t *body_face(int size, int st)
{
	static const rfont_t *const f[SIZES][4] = {
		{ &rfont_r12, &rfont_i12, &rfont_b12, &rfont_bi12 },
		{ &rfont_r14, &rfont_i14, &rfont_b14, &rfont_bi14 },
		{ &rfont_r17, &rfont_i17, &rfont_b17, &rfont_bi17 },
	};
	return f[size][st & 3];
}

static const rfont_t *head_face(int size) { return size == 2 ? &rfont_h20 : size == 1 ? &rfont_b17 : &rfont_b14; }

int body_height(int size) { return body_face(size, 0)->height + 2; }
int small_height(void) { return rfont_ui11.height; }
static int head_height(int size) { return head_face(size)->height + 4; }

static const rglyph_t *glyph(const rfont_t *f, uint8_t b)
{
	const rglyph_t *g = rfont_glyph(f, kept_cp(b));
	if (!g || !g->adv4) g = rfont_glyph(f, '?');
	return g;
}

/* ---- drawing ---- */

static uint16_t px[SCR * 32];

static uint16_t blend(uint16_t fg, uint16_t bg, int a)
{
	if (a == 0) return bg;
	if (a == 3) return fg;
	int w = a == 1 ? 85 : 170;
	int r = ((fg >> 11) * w + (bg >> 11) * (255 - w)) / 255;
	int g = (((fg >> 5) & 63) * w + ((bg >> 5) & 63) * (255 - w)) / 255;
	int b = ((fg & 31) * w + (bg & 31) * (255 - w)) / 255;
	return (uint16_t)(r << 11 | g << 5 | b);
}

/* into px (w wide, h high): the glyph for b with its pen at x4 (quarter
   pixels), the line's top at row top */
static void draw_glyph(const rfont_t *f, uint8_t b, int x4, int top, int w, int h, uint16_t fg, uint16_t bg)
{
	const rglyph_t *g = glyph(f, b);
	int x0 = x4 / 4 + g->x, y0 = top + g->y;
	const uint8_t *bits = f->bits + g->off;
	for (int j = 0; j < g->h; j++)
		for (int i = 0; i < g->w; i++) {
			int k = j * g->w + i;
			int a = bits[k >> 2] >> (6 - 2 * (k & 3)) & 3;
			int X = x0 + i, Y = y0 + j;
			if (a && X >= 0 && X < w && Y >= 0 && Y < h) px[Y * w + X] = blend(fg, bg, a);
		}
}

void fill_rect(int x, int y, int w, int h, uint16_t c)
{
	if (w <= 0 || h <= 0) return;
	int rows = (int)(sizeof px / sizeof px[0]) / w;
	for (int i = 0; i < w * rows && i < (int)(sizeof px / sizeof px[0]); i++) px[i] = c;
	while (h > 0) {
		int n = h < rows ? h : rows;
		pp_blit(x, y, w, n, px);
		y += n;
		h -= n;
	}
}

static const rfont_t *ui_face(bool big, int size) { return big ? body_face(size, 0) : &rfont_ui11; }

int text_width(const char *s, int n, bool big, int size)
{
	const rfont_t *f = ui_face(big, size);
	int x4 = 0;
	for (int i = 0; i < n; i++) x4 += glyph(f, (uint8_t)s[i])->adv4;
	return (x4 + 3) / 4;
}

int draw_text(int x, int y, int h, int maxw, const char *s, bool big, int size, uint16_t fg, uint16_t bg)
{
	const rfont_t *f = ui_face(big, size);
	if (maxw > SCR - x) maxw = SCR - x;
	if (maxw <= 0 || h > 32 || maxw * h > (int)(sizeof px / sizeof px[0])) return 0;
	for (int i = 0; i < maxw * h; i++) px[i] = bg;
	int n = (int)strlen(s);
	int full = text_width(s, n, big, size);
	int dots = full > maxw ? text_width("\x85", 1, big, size) : 0;	/* ... */
	int top = (h - f->height) / 2;
	int x4 = 0;
	for (int i = 0; i < n; i++) {
		int a = glyph(f, (uint8_t)s[i])->adv4;
		if (dots && (x4 + a) / 4 > maxw - dots) { draw_glyph(f, 0x85, x4, top, maxw, h, fg, bg); x4 += glyph(f, 0x85)->adv4; break; }
		draw_glyph(f, (uint8_t)s[i], x4, top, maxw, h, fg, bg);
		x4 += a;
	}
	pp_blit(x, y, maxw, h, px);
	return (x4 + 3) / 4;
}

/* ---- reading the kept text ---- */

typedef struct {
	pf_t *f;
	uint32_t len;
	uint32_t base;		/* the text position of buf[0] */
	uint8_t buf[2048];
	int n;
} src_t;

static int at(src_t *s, uint32_t pos)
{
	if (pos >= s->len) return -1;
	if (pos < s->base || pos >= s->base + (uint32_t)s->n) {
		s->base = pos;
		s->n = 0;
		if (pf_seek(s->f, BOOK_HEADER + pos)) {
			int got = pf_read(s->f, s->buf, sizeof s->buf);
			s->n = got > 0 ? got : 0;
		}
		if (s->n == 0) return -1;
	}
	return s->buf[pos - s->base];
}

/* ---- laying out ---- */

typedef struct {
	uint8_t ch[MAXL], st[MAXL];
	uint32_t at[MAXL];	/* where each character is in the text */
	int n;
	int width;		/* in pixels */
} line_t;

typedef struct {
	layout_t *l;
	src_t src;
	uint8_t flags;		/* the book's BOOK_NO_BOLD, BOOK_FLIP_ITALIC */
} lay_t;

/* the style a character is shown in */
static int shown(const lay_t *L, int st)
{
	if (L->flags & BOOK_NO_BOLD) st &= ~ST_BOLD;
	if (L->flags & BOOK_FLIP_ITALIC) st ^= ST_ITAL;
	return st & 3;
}

/* Lay out one line from pos, with style *st, for a paragraph of kind
   (0, or K_H1..K_H3), the first indent pixels in.  Returns where the next
   line starts; *st is the style there, and *end says the paragraph ended. */
static uint32_t lay_line(lay_t *L, uint32_t pos, int *st, int kind, int indent, line_t *ln, bool *end)
{
	int size = L->l->size;
	const rfont_t *hf = kind ? head_face(size) : NULL;
	int x4 = indent * 4, limit4 = WIDTH * 4;
	int brk = -1;			/* the last space on the line */
	uint32_t brk_pos = 0;
	int brk_st = 0, brk_x4 = 0;
	*end = false;
	ln->n = 0;
	int s = *st;
	for (;;) {
		int c = at(&L->src, pos);
		if (c < 0) { *end = true; break; }
		if (c == '\n') { pos++; *end = true; break; }
		if (c == K_BR) { pos++; break; }
		if (c == K_ION) { s |= ST_ITAL; pos++; continue; }
		if (c == K_IOFF) { s &= ~ST_ITAL; pos++; continue; }
		if (c == K_BON) { s |= ST_BOLD; pos++; continue; }
		if (c == K_BOFF) { s &= ~ST_BOLD; pos++; continue; }
		if (c < 32) { pos++; continue; }
		const rfont_t *f = hf ? hf : body_face(size, shown(L, s));
		int a = glyph(f, (uint8_t)c)->adv4;
		if (c == ' ') {
			if (ln->n == 0) { pos++; continue; }	/* no space at a line's start */
			brk = ln->n;
			brk_pos = pos + 1;
			brk_st = s;
			brk_x4 = x4;
		} else if (x4 + a > limit4 || ln->n == MAXL) {
			if (brk >= 0) {			/* back to the last space */
				ln->n = brk;
				x4 = brk_x4;
				pos = brk_pos;
				s = brk_st;
			} else if (ln->n == 0) {	/* one character wider than the line */
				ln->ch[0] = (uint8_t)c;
				ln->st[0] = (uint8_t)s;
				ln->at[0] = pos;
				ln->n = 1;
				x4 += a;
				pos++;
			}
			break;
		}
		ln->ch[ln->n] = (uint8_t)c;
		ln->st[ln->n] = (uint8_t)s;
		ln->at[ln->n] = pos;
		ln->n++;
		x4 += a;
		pos++;
	}
	while (ln->n && ln->ch[ln->n - 1] == ' ') {	/* no space at its end either */
		ln->n--;
		x4 = 0;
		for (int i = 0; i < ln->n; i++) {
			const rfont_t *f = hf ? hf : body_face(size, shown(L, ln->st[i]));
			x4 += glyph(f, ln->ch[i])->adv4;
		}
		x4 += indent * 4;
	}
	ln->width = (x4 + 3) / 4;
	*st = s;
	return pos;
}

static void draw_line(lay_t *L, const line_t *ln, int kind, int indent, int y, int lh)
{
	layout_t *l = L->l;
	int size = l->size;
	const rfont_t *hf = kind ? head_face(size) : NULL;
	for (int i = 0; i < SCR * lh; i++) px[i] = l->c.bg;
	int fh = hf ? hf->height : body_face(size, 0)->height;
	int top = hf ? lh - fh - 1 : (lh - fh) / 2;
	int x4 = (MARGIN + (kind ? (WIDTH - ln->width) / 2 : indent)) * 4;
	for (int i = 0; i < ln->n; i++) {
		const rfont_t *f = hf ? hf : body_face(size, shown(L, ln->st[i]));
		int adv4 = glyph(f, ln->ch[i])->adv4;
		uint16_t bg = l->c.bg;
		if (ln->at[i] >= l->mark && ln->at[i] < l->mark_end) {	/* a word found */
			bg = l->mark_bg;
			int x0 = x4 / 4, x1 = (x4 + adv4 + 3) / 4;
			for (int yy = 0; yy < lh; yy++)
				for (int xx = x0; xx < x1 && xx < SCR; xx++) px[yy * SCR + xx] = bg;
		}
		if (ln->ch[i] != ' ') draw_glyph(f, ln->ch[i], x4, top, SCR, lh, l->c.fg, bg);
		x4 += adv4;
	}
	pp_blit(0, y, SCR, lh, px);
}

/* Lay out the page starting at spot; returns the spot where the next page
   starts (or the text's end).  If stop isn't NO_STOP, the page is drawn,
   up to stop (where the next page starts, found when the pages were
   counted). */
#define NO_STOP 0xFFFFFFFFu
static spot_t lay_page(lay_t *L, spot_t spot, uint32_t stop)
{
	layout_t *l = L->l;
	bool draw = stop != NO_STOP;
	int size = l->size;
	int blh = body_height(size), hlh = head_height(size);
	int indent = size == 2 ? 20 : size == 1 ? 16 : 14;
	uint32_t pos = SPOT_POS(spot), len = L->src.len;
	int st = SPOT_ST(spot);
	bool mid = st & ST_MID;
	int kind = mid ? (st & ST_KIND) >> 4 : 0;
	bool noind = !mid && (st & ST_NOIND);
	int s = st & 3;
	int y = TEXT_TOP, drawn = TEXT_TOP;
	bool first = true;		/* nothing on the page yet */
	bool first_line = !mid;		/* the next line is its paragraph's first */
	spot_t para_start = spot;	/* where the paragraph in hand began */
	line_t ln;

	while (pos < len && !(draw && pos >= stop)) {
		if (!mid) {
			int c = at(&L->src, pos);
			spot_t here = SPOT(pos, noind ? ST_NOIND : 0);
			if (c == K_PAGE) {
				if (!first) { spot = here; goto done; }
				pos++;
				continue;
			}
			if (c == K_GAP) {
				pos++;
				if (at(&L->src, pos) == '\n') pos++;
				noind = true;
				if (!first) {
					if (y + 2 * blh > TEXT_BOTTOM) { spot = SPOT(pos, ST_NOIND); goto done; }
					y += blh;
				}
				continue;
			}
			kind = c >= K_H1 && c <= K_H3 ? c : 0;
			para_start = here;
			if (kind) {
				pos++;
				if (!first) y += hlh / 2;
			}
			mid = true;
			first_line = true;
			s = 0;
		}
		int lh = kind ? hlh : blh;
		int ind = !kind && first_line && !noind ? indent : 0;
		bool end;
		int s0 = s;
		uint32_t line_pos = pos;
		uint32_t next = lay_line(L, pos, &s, kind, ind, &ln, &end);
		if (y + lh > TEXT_BOTTOM && !first) {
			spot = first_line ? para_start : SPOT(line_pos, ST_MID | (kind << 4) | s0);
			goto done;
		}
		if (draw) {
			if (y > drawn) fill_rect(0, drawn, SCR, y - drawn, l->c.bg);
			draw_line(L, &ln, kind, ind, y, lh);
			drawn = y + lh;
		}
		y += lh;
		first = false;
		first_line = false;
		pos = next;
		if (end) {
			mid = false;
			noind = kind != 0;
			if (kind) {
				y += hlh / 4;
				/* a heading at the foot of a page goes over with its text */
				if (!draw && y + blh > TEXT_BOTTOM && SPOT_POS(para_start) != SPOT_POS(spot) && pos < len) {
					spot = para_start;
					goto done;
				}
			}
		}
	}
	spot = draw && pos >= stop ? stop : SPOT(len, 0);
done:
	if (draw && drawn < TEXT_BOTTOM) fill_rect(0, drawn, SCR, TEXT_BOTTOM - drawn, l->c.bg);
	return spot;
}

/* ---- pages ---- */

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void pages_path(layout_t *l, char *out, int cap)
{
	char end[8] = ".p0";
	end[2] = (char)('0' + l->size);
	book_kept_path(l->b->path, end, out, cap);
}

static bool load_pages(layout_t *l)
{
	char path[300];
	pages_path(l, path, sizeof path);
	pf_t *f = pf_open(path, false);
	if (!f) return false;
	uint8_t h[16];
	bool ok = false;
	if (pf_read(f, h, 16) == 16 && !memcmp(h, "PPPG", 4) && h[4] == LAYOUT_VERSION &&
	    get32(h + 8) == l->b->len) {
		int n = (int)get32(h + 12);
		l->pages = malloc((size_t)(n ? n : 1) * 4);
		if (l->pages) {
			ok = true;
			for (int i = 0; i < n && ok; i += 256) {
				uint8_t buf[1024];
				int k = n - i < 256 ? n - i : 256;
				ok = pf_read(f, buf, k * 4) == k * 4;
				for (int j = 0; j < k && ok; j++) l->pages[i + j] = get32(buf + 4 * j);
			}
			l->npages = n;
			if (!ok) { free(l->pages); l->pages = NULL; l->npages = 0; }
		}
	}
	pf_close(f);
	return ok;
}

static void save_pages(layout_t *l)
{
	char path[300], tmp[300];
	pages_path(l, path, sizeof path);
	book_kept_path(l->b->path, ".pgt", tmp, sizeof tmp);
	pf_t *f = pf_open(tmp, true);
	if (!f) return;
	uint8_t h[16] = "PPPG";
	h[4] = LAYOUT_VERSION;
	put32(h + 8, l->b->len);
	put32(h + 12, (uint32_t)l->npages);
	bool ok = pf_write(f, h, 16);
	for (int i = 0; i < l->npages && ok; i += 256) {
		uint8_t buf[1024];
		int k = l->npages - i < 256 ? l->npages - i : 256;
		for (int j = 0; j < k; j++) put32(buf + 4 * j, l->pages[i + j]);
		ok = pf_write(f, buf, k * 4);
	}
	if (pf_close(f) && ok) pf_rename(tmp, path);
	else pf_remove(tmp);
}

bool lay_count(layout_t *l, void (*progress)(int))
{
	free(l->pages);
	l->pages = NULL;
	l->npages = 0;
	if (load_pages(l)) return true;
	int cap = 256;
	l->pages = malloc((size_t)cap * 4);
	if (!l->pages) return false;
	lay_t L = { .l = l, .src = { .f = l->b->f, .len = l->b->len }, .flags = l->b->flags };
	spot_t s = SPOT(0, ST_NOIND);	/* a book's first paragraph isn't indented */
	int last = -1;
	do {
		if (l->npages == cap) {
			spot_t *p = realloc(l->pages, (size_t)cap * 2 * 4);
			if (!p) { free(l->pages); l->pages = NULL; l->npages = 0; return false; }
			l->pages = p;
			cap *= 2;
		}
		l->pages[l->npages++] = s;
		spot_t next = lay_page(&L, s, NO_STOP);
		if (SPOT_POS(next) <= SPOT_POS(s) && next != SPOT(l->b->len, 0)) next = SPOT(SPOT_POS(s) + 1, 0);	/* never stuck */
		s = next;
		int pm = (int)((uint64_t)SPOT_POS(s) * 1000 / (l->b->len ? l->b->len : 1));
		if (progress && pm / 10 != last) { last = pm / 10; progress(pm); }
	} while (SPOT_POS(s) < l->b->len);
	save_pages(l);
	return true;
}

void lay_free(layout_t *l)
{
	free(l->pages);
	l->pages = NULL;
	l->npages = 0;
}

int lay_page_of(const layout_t *l, uint32_t pos)
{
	int lo = 0, hi = l->npages - 1, found = 0;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		if (SPOT_POS(l->pages[mid]) <= pos) { found = mid; lo = mid + 1; } else hi = mid - 1;
	}
	return found;
}

void lay_draw(layout_t *l, int p)
{
	if (p < 0 || p >= l->npages) return;
	lay_t L = { .l = l, .src = { .f = l->b->f, .len = l->b->len }, .flags = l->b->flags };
	uint32_t stop = p + 1 < l->npages ? SPOT_POS(l->pages[p + 1]) : l->b->len;
	lay_page(&L, l->pages[p], stop);
}

/* ---- finding words ---- */

/* a kept byte as it's compared: lower case, without its accent */
static uint8_t plain(uint8_t b)
{
	static const char lat[] =	/* 0xC0..0xFF */
		"aaaaaaaceeeeiiiidnooooo*ouuuuyts"
		"aaaaaaaceeeeiiiidnooooo/ouuuuyty";
	if (b >= 'A' && b <= 'Z') return (uint8_t)(b + 32);
	if (b >= 0xC0) return (uint8_t)lat[b - 0xC0];
	if (b == 0x91 || b == 0x92) return '\'';
	if (b == 0x93 || b == 0x94) return '"';
	if (b == 0x96 || b == 0x97) return '-';
	if (b == 0xA0 || b == '\n' || b == K_BR) return ' ';
	return b;
}

int32_t lay_find(layout_t *l, uint32_t from, const char *needle, uint32_t *end)
{
	lay_t L = { .l = l, .src = { .f = l->b->f, .len = l->b->len } };
	int n = (int)strlen(needle);
	if (n == 0) return -1;
	uint8_t first = plain((uint8_t)needle[0]);
	for (uint32_t pos = from; pos < l->b->len; pos++) {
		int c = at(&L.src, pos);
		if (c < 0) break;
		if (plain((uint8_t)c) != first) continue;
		/* the rest, passing over italic and bold codes, and the codes
		   that start a paragraph */
		uint32_t p = pos + 1;
		int i = 1;
		while (i < n) {
			int d = at(&L.src, p);
			if (d < 0) break;
			if (d < 32 && d != '\n' && d != K_BR) { p++; continue; }
			uint8_t pd = plain((uint8_t)d);
			if (pd != plain((uint8_t)needle[i])) break;
			p++;
			i++;
			if (pd == ' ') while ((d = at(&L.src, p)) >= 0 && (d < 32 || plain((uint8_t)d) == ' ')) p++;
		}
		if (i == n) { *end = p; return (int32_t)pos; }
	}
	return -1;
}
