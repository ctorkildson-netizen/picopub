/* book.c -- keeping a book (the writer the converters use), and opening it.
 * See book.h. */
#include <stdlib.h>
#include <string.h>
#include "book.h"
#include "text.h"

#define UNPLACED 0xFFFFFFFFu
#define HEADS_MAX 500
#define HOLD 100		/* an ordinary paragraph is held this long, in case it's a heading */

struct writer {
	pf_t *f;
	bool err;
	uint8_t buf[4096];
	int n;
	uint32_t len;		/* text kept so far */
	bool in_para;		/* a paragraph has text, and hasn't ended */
	int kind;		/* of the paragraph in hand, or the next */
	bool space;		/* a space is owed before the next character */
	bool page;		/* the next paragraph starts a page */
	bool last_gap;		/* the last paragraph was a blank line */
	bool blank;		/* this paragraph had only non-breaking spaces so far */
	int ital, bold;		/* how deep in each */
	bool ital_on, bold_on;	/* as the text says, in this paragraph */
	toc_t *toc;
	int ntoc;
	int pend[64];		/* entries waiting for the next paragraph */
	int npend;
	toc_t *heads;		/* the headings, in case the book has no contents */
	int nheads;
	char hbuf[TITLE_MAX + 1];
	int hn;
	uint32_t hstart;	/* where the paragraph in hand began */
	char title[TITLE_MAX + 1];
	uint32_t unknown, letters, bold_letters, ital_letters;
	bool last_letter;	/* the last character kept was a letter */
	bool guess;		/* ordinary paragraphs may be headings: see w_guess_headings */
	bool holding;		/* the paragraph in hand is in hold[], not yet kept */
	uint8_t hold[HOLD];
	int nhold;
	void (*progress)(int);
};

static void raw_put(writer_t *w, uint8_t b)
{
	w->buf[w->n++] = b;
	if (w->n == sizeof w->buf) {
		if (!pf_write(w->f, w->buf, w->n)) w->err = true;
		w->n = 0;
	}
}

static void let_go(writer_t *w)
{
	for (int i = 0; i < w->nhold; i++) raw_put(w, w->hold[i]);
	w->holding = false;
	w->nhold = 0;
}

static void put(writer_t *w, uint8_t b)
{
	w->len++;
	if (!w->holding) { raw_put(w, b); return; }
	w->hold[w->nhold++] = b;
	if (w->nhold == HOLD) let_go(w);
}

void w_guess_headings(writer_t *w, bool on) { w->guess = on; }

/* Is an ordinary paragraph (its kept bytes) a heading, by its words:
   "Chapter 3", "PART ONE. CHIBA CITY BLUES", "Book Two", "Appendix A",
   "Prologue"?  K_H1 for a part or book, K_H2 for the rest, 0 for no. */
static int heading_words(const uint8_t *s, int n, char *title, int *tn)
{
	char t[HOLD + 1];
	int k = 0;
	for (int i = 0; i < n; i++) {
		if (s[i] == 0xA0 || s[i] == '\t') { if (k && t[k - 1] != ' ') t[k++] = ' '; }	/* no-break spaces too */
		else if (s[i] >= ' ') t[k++] = (char)s[i];
	}
	t[k] = 0;
	*tn = k;
	memcpy(title, t, (size_t)k);
	if (k == 0 || k > 60) return 0;
	char w1[16], w2[16];
	int words = 0;
	w1[0] = w2[0] = 0;
	for (const char *p = t; *p; ) {
		while (*p == ' ') p++;
		if (!*p) break;
		char *dst = words == 0 ? w1 : words == 1 ? w2 : NULL;
		int m = 0;
		while (*p && *p != ' ') {
			char c = *p++;
			if (dst && m < 15 && c != '.' && c != ':' && c != ',') dst[m++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
		}
		if (dst) dst[m] = 0;
		words++;
	}
	if (words > 8) return 0;
	static const char *const numbered[] = { "chapter", "part", "book", "appendix", "volume", NULL };
	static const char *const alone[] = { "prologue", "epilogue", "interlude", "afterword", "foreword",
		"introduction", "preface", NULL };
	static const char *const nums[] = { "one", "two", "three", "four", "five", "six", "seven", "eight",
		"nine", "ten", "eleven", "twelve", "first", "second", "third", "fourth", "fifth", "last", NULL };
	for (int i = 0; numbered[i]; i++) {
		if (strcmp(w1, numbered[i])) continue;
		bool num = w2[0] && (strspn(w2, "0123456789") == strlen(w2) || strspn(w2, "ivxlc") == strlen(w2) || !w2[1]);
		for (int j = 0; !num && nums[j]; j++) if (!strcmp(w2, nums[j])) num = true;
		if (!num) return 0;
		return i == 1 || i == 2 || i == 4 ? K_H1 : K_H2;
	}
	for (int i = 0; alone[i]; i++) if (!strcmp(w1, alone[i]) && words <= 3) return K_H2;
	return 0;
}

static char *keep_str(const char *s, int n)
{
	char *p = malloc((size_t)n + 1);
	if (p) { memcpy(p, s, (size_t)n); p[n] = 0; }
	return p;
}

/* start a paragraph, if one isn't started: the codes it begins with */
static void start_para(writer_t *w)
{
	if (w->in_para) return;
	for (int i = 0; i < w->npend; i++) w->toc[w->pend[i]].pos = w->len;
	w->npend = 0;
	w->hstart = w->len;
	w->holding = w->guess && !w->kind;
	w->nhold = 0;
	if (w->page && w->len) put(w, K_PAGE);
	w->page = false;
	if (w->kind) put(w, (uint8_t)w->kind);
	w->in_para = true;
	w->last_gap = false;
	w->space = false;
	w->ital_on = w->bold_on = false;
	w->last_letter = false;
	w->hn = 0;
}

void w_char(writer_t *w, unsigned cp)
{
	if (cp == ' ' || cp == '\n' || cp == '\r' || cp == '\t' || cp == '\f' || cp == '\v') {
		if (w->in_para) w->space = true;
		return;
	}
	if (cp < 32 || (cp >= 0x7F && cp < 0xA0)) return;
	uint8_t b[3];
	int n = fold(cp, b);
	if (n == 0) return;
	if (cp == 0xA0 && !w->in_para) { w->blank = true; return; }
	if (n < 0) { b[0] = '?'; n = 1; w->unknown++; }
	start_para(w);
	if (cp >= 'A') { w->letters++; if (w->bold > 0) w->bold_letters++; if (w->ital > 0) w->ital_letters++; }
	/* Some conversions (Baen's HTML, for one) move the space before an
	   italic word to after it: "but<i>which one</i> ?".  Put it back. */
	bool letter_now = (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || (cp >= 0xC0 && cp < 0x250 && cp != 0xD7 && cp != 0xF7);
	if (w->space && w->ital_on && w->ital == 0 && strchr(".,;:!?", (int)(cp < 128 ? cp : 1)))
		w->space = false;			/* "one</i> ?" */
	if (!w->space && !w->ital_on && w->ital > 0 && letter_now && w->last_letter)
		w->space = true;			/* "but<i>which" */
	if (w->space) {
		put(w, ' ');
		if (w->kind && w->hn < TITLE_MAX) w->hbuf[w->hn++] = ' ';
		w->space = false;
	}
	if ((w->ital > 0) != w->ital_on) { w->ital_on = !w->ital_on; put(w, w->ital_on ? K_ION : K_IOFF); }
	if ((w->bold > 0) != w->bold_on) { w->bold_on = !w->bold_on; put(w, w->bold_on ? K_BON : K_BOFF); }
	w->last_letter = letter_now;
	for (int i = 0; i < n; i++) {
		put(w, b[i]);
		if (w->kind && w->hn < TITLE_MAX) w->hbuf[w->hn++] = (char)b[i];
	}
}

void w_para(writer_t *w, int kind)
{
	if (w->in_para && w->holding) {
		/* short enough to be a heading: is it one? */
		char t[HOLD + 1];
		int tn, at = w->nhold && w->hold[0] == K_PAGE;
		int kind = heading_words(w->hold + at, w->nhold - at, t, &tn);
		if (kind) {
			if (at) raw_put(w, K_PAGE);
			raw_put(w, (uint8_t)kind);
			w->len++;
			for (int i = at; i < w->nhold; i++) raw_put(w, w->hold[i]);
			w->holding = false;
			w->nhold = 0;
			w->kind = kind;
			w->hn = tn > TITLE_MAX ? TITLE_MAX : tn;
			memcpy(w->hbuf, t, (size_t)w->hn);
		} else let_go(w);
	}
	if (w->in_para) {
		put(w, '\n');
		if (w->kind && w->hn && w->nheads < HEADS_MAX) {
			toc_t *h = &w->heads[w->nheads];
			h->pos = w->hstart;
			h->level = (uint8_t)(w->kind - K_H1);
			h->title = keep_str(w->hbuf, w->hn);
			if (h->title) w->nheads++;
		}
		w->in_para = false;
	} else if (w->blank) {
		w->blank = false;
		w_gap(w);
	}
	w->blank = false;
	w->space = false;
	w->kind = kind;
}

void w_gap(writer_t *w)
{
	int kind = w->kind;
	w_para(w, 0);
	w->kind = kind;
	if (w->last_gap || w->len == 0 || w->page) return;
	for (int i = 0; i < w->npend; i++) w->toc[w->pend[i]].pos = w->len;
	w->npend = 0;
	put(w, K_GAP);
	put(w, '\n');
	w->last_gap = true;
}

void w_br(writer_t *w)
{
	if (!w->in_para) return;
	put(w, K_BR);
	w->space = false;
}

void w_page(writer_t *w)
{
	w_para(w, 0);
	if (w->len) w->page = true;
}

void w_italic(writer_t *w, bool on) { w->ital += on ? 1 : (w->ital > 0 ? -1 : 0); }
void w_bold(writer_t *w, bool on) { w->bold += on ? 1 : (w->bold > 0 ? -1 : 0); }

void w_mark(writer_t *w, int i)
{
	if (i < 0 || i >= w->ntoc || w->toc[i].pos != UNPLACED) return;
	if (w->in_para) { w->toc[i].pos = w->len; return; }	/* mid-paragraph: here will do */
	if (w->npend < (int)(sizeof w->pend / sizeof w->pend[0])) w->pend[w->npend++] = i;
}

void w_mark_at(writer_t *w, int i, uint32_t pos)
{
	if (i >= 0 && i < w->ntoc && w->toc[i].pos == UNPLACED) w->toc[i].pos = pos;
}

void w_plain(writer_t *w) { w->ital = w->bold = 0; }

/* UTF-8 to kept bytes, at most cap of them, spaces run together */
static int keep_utf8(const char *s, char *out, int cap)
{
	int n = 0;
	bool sp = false;
	const uint8_t *p = (const uint8_t *)s;
	while (*p) {
		unsigned cp = *p++;
		if (cp >= 0xC0) {
			int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1;
			cp &= 0x3F >> more;
			while (more-- && (*p & 0xC0) == 0x80) cp = cp << 6 | (*p++ & 0x3F);
		}
		if (cp <= ' ' || cp == 0xA0) { sp = n > 0; continue; }
		uint8_t b[3];
		int k = fold(cp, b);
		if (k < 0) { b[0] = '?'; k = 1; }
		if (sp && n < cap) out[n++] = ' ';
		sp = false;
		for (int i = 0; i < k && n < cap; i++) out[n++] = (char)b[i];
	}
	return n;
}

int w_toc_add(writer_t *w, int level, const char *title)
{
	if (w->ntoc >= TOC_MAX) return -1;
	char t[TITLE_MAX];
	int n = keep_utf8(title, t, TITLE_MAX);
	if (n == 0) return -1;
	toc_t *e = &w->toc[w->ntoc];
	e->pos = UNPLACED;
	e->level = (uint8_t)(level > 3 ? 3 : level);
	e->title = keep_str(t, n);
	if (!e->title) return -1;
	return w->ntoc++;
}

void w_title(writer_t *w, const char *title)
{
	int n = keep_utf8(title, w->title, TITLE_MAX);
	w->title[n] = 0;
}

uint32_t w_text_len(writer_t *w) { return w->len; }

void w_progress(writer_t *w, int permille)
{
	if (w->progress) w->progress(permille);
}

/* ---- the kept file ---- */

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static const char *base_name(const char *path)
{
	const char *s = strrchr(path, '/');
	return s ? s + 1 : path;
}

void book_kept_path(const char *book, const char *ending, char *out, int cap)
{
	const char *b = base_name(book);
	int n = (int)strlen(b), e = (int)strlen(ending);
	int room = cap - (int)sizeof BOOK_DIR - 1 - e;
	if (n > room) n = room;
	memcpy(out, BOOK_DIR "/", sizeof BOOK_DIR);
	memcpy(out + sizeof BOOK_DIR, b, (size_t)n);
	strcpy(out + sizeof BOOK_DIR + n, ending);
}

static bool ends(const char *s, const char *e)
{
	size_t n = strlen(s), k = strlen(e);
	if (n < k) return false;
	for (size_t i = 0; i < k; i++) {
		char c = s[n - k + i];
		if (c >= 'A' && c <= 'Z') c += 32;
		if (c != e[i]) return false;
	}
	return true;
}

static void free_toc(toc_t *t, int n)
{
	if (!t) return;
	for (int i = 0; i < n; i++) free(t[i].title);
	free(t);
}

static int by_pos(const void *a, const void *b)
{
	const toc_t *x = a, *y = b;
	return x->pos < y->pos ? -1 : x->pos > y->pos;
}

/* make the kept file for path, as tmp */
static const char *convert(const char *path, const char *tmp, uint32_t size, uint32_t stamp, void (*progress)(int))
{
	pf_t *src = pf_open(path, false);
	if (!src) return "The book can't be opened.";
	pf_t *out = pf_open(tmp, true);
	if (!out) { pf_close(src); return "The card can't be written."; }
	writer_t *w = calloc(1, sizeof *w);
	if (w) { w->toc = calloc(TOC_MAX, sizeof *w->toc); w->heads = calloc(HEADS_MAX, sizeof *w->heads); }
	if (!w || !w->toc || !w->heads) {
		if (w) { free(w->toc); free(w->heads); free(w); }
		pf_close(src); pf_close(out); pf_remove(tmp);
		return "There isn't enough memory.";
	}
	w->f = out;
	w->progress = progress;
	uint8_t head[BOOK_HEADER] = { 0 };
	pf_write(out, head, BOOK_HEADER);

	const char *err;
	if (ends(path, ".epub")) err = conv_epub(w, src);
	else if (ends(path, ".htm") || ends(path, ".html") || ends(path, ".xhtml")) err = conv_htm(w, src);
	else err = conv_txt(w, src);
	pf_close(src);
	w_para(w, 0);
	if (!w->title[0]) {		/* the file's name, then */
		char t[TITLE_MAX + 1];
		const char *b = base_name(path), *dot = strrchr(b, '.');
		int n = (int)(dot && dot > b ? dot - b : (long)strlen(b));
		if (n > TITLE_MAX) n = TITLE_MAX;
		memcpy(t, b, (size_t)n);
		t[n] = 0;
		w_title(w, t);
	}
	if (w->n && !pf_write(out, w->buf, w->n)) w->err = true;

	if (!err && w->letters > 500 && w->unknown * 3 > w->letters)
		err = "This book is in an alphabet PicoPub can't show.";
	if (!err && w->letters < 200)
		err = "There's almost no text in this book: it may be all pictures.";

	/* the contents: the book's own, if it has more than one entry, or else its headings */
	int ntoc = 0;
	for (int i = 0; i < w->ntoc; i++) {
		if (w->toc[i].pos == UNPLACED) { free(w->toc[i].title); continue; }
		w->toc[ntoc++] = w->toc[i];
	}
	toc_t *toc = w->toc;
	bool use_heads = (ntoc < 2 && w->nheads >= 2) || (w->nheads >= 4 && w->nheads > ntoc * 3);
	if (use_heads) { free_toc(w->toc, ntoc); w->toc = NULL; toc = w->heads; ntoc = w->nheads; }

	uint32_t toc_off = BOOK_HEADER + w->len;
	if (!err && !w->err) {
		qsort(toc, (size_t)ntoc, sizeof *toc, by_pos);
		uint8_t rec[6];
		for (int i = 0; i < ntoc && !w->err; i++) {
			int n = (int)strlen(toc[i].title);
			put32(rec, toc[i].pos);
			rec[4] = toc[i].level;
			rec[5] = (uint8_t)n;
			if (!pf_write(out, rec, 6) || !pf_write(out, toc[i].title, n)) w->err = true;
		}
		int tn = (int)strlen(w->title);
		uint8_t l = (uint8_t)tn;
		if (!pf_write(out, &l, 1) || !pf_write(out, w->title, tn)) w->err = true;
		memcpy(head, "PPUB", 4);
		head[4] = BOOK_VERSION;
		/* bold all through (a careless conversion) isn't worth showing */
		head[5] = w->bold_letters * 2 > w->letters ? BOOK_NO_BOLD : 0;
		/* nor italic: a printer sets emphasis in italic text upright */
		if (w->ital_letters * 10 > w->letters * 7) head[5] |= BOOK_FLIP_ITALIC;
		put32(head + 8, w->len);
		put32(head + 12, toc_off);
		put32(head + 16, (uint32_t)ntoc);
		put32(head + 20, size);
		put32(head + 24, stamp);
		if (!pf_seek(out, 0) || !pf_write(out, head, BOOK_HEADER)) w->err = true;
	}
	if (!pf_close(out)) w->err = true;
	if (!err && w->err) err = "The card is full, or can't be written.";
	free_toc(w->toc, ntoc);
	free_toc(w->heads, w->nheads);
	free(w);
	if (err) pf_remove(tmp);
	return err;
}

const char *book_open(book_t *b, const char *path, void (*progress)(int))
{
	memset(b, 0, sizeof *b);
	uint32_t size, stamp;
	if (!pf_stat(path, &size, &stamp)) return "The book isn't there.";
	char kept[300], tmp[300];
	book_kept_path(path, ".ppb", kept, sizeof kept);
	for (int tries = 0; tries < 2; tries++) {
		pf_t *f = pf_open(kept, false);
		uint8_t h[BOOK_HEADER];
		if (f && pf_read(f, h, BOOK_HEADER) == BOOK_HEADER && !memcmp(h, "PPUB", 4) &&
		    h[4] == BOOK_VERSION && get32(h + 20) == size && get32(h + 24) == stamp) {
			b->f = f;
			strncpy(b->path, path, sizeof b->path - 1);
			b->len = get32(h + 8);
			b->flags = h[5];
			uint32_t toc_off = get32(h + 12);
			int n = (int)get32(h + 16);
			if (n > TOC_MAX) n = TOC_MAX;
			b->toc = calloc((size_t)(n ? n : 1), sizeof *b->toc);
			if (!b->toc || !pf_seek(f, toc_off)) { book_close(b); return "There isn't enough memory."; }
			for (int i = 0; i < n; i++) {
				uint8_t rec[6];
				char t[256];
				if (pf_read(f, rec, 6) != 6 || pf_read(f, t, rec[5]) != rec[5]) break;
				b->toc[i].pos = get32(rec);
				b->toc[i].level = rec[4];
				b->toc[i].title = keep_str(t, rec[5]);
				if (!b->toc[i].title) break;
				b->ntoc = i + 1;
			}
			uint8_t l = 0;
			if (pf_read(f, &l, 1) == 1 && pf_read(f, b->title, l) == l) b->title[l] = 0;
			return NULL;
		}
		if (f) pf_close(f);
		if (tries) break;
		if (!pf_mkdir(BOOK_DIR)) return "The card can't be written.";
		book_kept_path(path, ".tmp", tmp, sizeof tmp);
		const char *err = convert(path, tmp, size, stamp, progress);
		if (err) return err;
		if (!pf_rename(tmp, kept)) { pf_remove(tmp); return "The card can't be written."; }
	}
	return "The book couldn't be prepared.";
}

void book_close(book_t *b)
{
	if (b->f) pf_close(b->f);
	free_toc(b->toc, b->ntoc);
	memset(b, 0, sizeof *b);
}

int book_toc_at(const book_t *b, uint32_t pos)
{
	int lo = 0, hi = b->ntoc - 1, found = -1;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		if (b->toc[mid].pos <= pos) { found = mid; lo = mid + 1; } else hi = mid - 1;
	}
	return found;
}
