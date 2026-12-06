/* conv.c -- keeping a plain text file, or an HTML file, as a book. */
#include <stdlib.h>
#include <string.h>
#include "book.h"
#include "html.h"
#include "text.h"

/* ---- HTML ---- */

const char *conv_htm(writer_t *w, pf_t *src)
{
	uint8_t buf[2048];
	int n;
	/* first, are its paragraphs really printed lines? (see html_unwrap) */
	html_lines_t *lc = malloc(sizeof *lc);
	int line_len = 0;
	if (lc) {
		html_lines_start(lc);
		while ((n = pf_read(src, buf, sizeof buf)) > 0) html_lines_feed(lc, buf, n);
		line_len = html_line_length(lc);
		free(lc);
		pf_seek(src, 0);
	}
	html_t *h = html_new(w, NULL, NULL);
	if (!h) return "There isn't enough memory.";
	html_unwrap(h, line_len);
	w_guess_headings(w, true);
	dec_t d;
	dec_start(&d, DEC_GUESS);
	uint32_t size = pf_size(src), done = 0;
	while ((n = pf_read(src, buf, sizeof buf)) > 0) {
		dec_bytes(&d, buf, n, html_cp, h);
		done += (uint32_t)n;
		w_progress(w, size ? (int)((uint64_t)done * 1000 / size) : 0);
	}
	html_end(h);
	return n < 0 ? "The book can't be read." : NULL;
}

/* ---- plain text ----
 *
 * Two kinds of text file are common: one paragraph to a line (as a word
 * processor saves it), and lines broken at 60 to 80 characters with a blank
 * line between paragraphs (as Project Gutenberg's are, and scans).  Which
 * one is decided from the first 64 KB.  In the second kind, a word broken
 * with a hyphen at a line's end is put back together.
 *
 * A short line starting "Chapter", "Part", "Prologue" and so on, or that's
 * only a number, is a heading, and starts a page. */

#define LINE_MAX 1024
#define SHORT_MAX 40
#define SHORTS 256

typedef struct {
	writer_t *w;
	bool wrapped;		/* the second kind */
	uint16_t line[LINE_MAX];
	int n;
	bool long_line;		/* the line was longer than line[]: its start has gone */
	int blanks;		/* blank lines just before this one */
	bool hyphen;		/* the last line ended in a broken word */
	bool para;		/* (wrapped) a paragraph is under way */
	/* for deciding which kind */
	uint32_t lines, blank_lines, chars;
	/* A scanned book keeps its printed page numbers and running heads as
	   lines of their own.  Short lines seen four times or more in the
	   first 64 KB are running heads, and if lines that are only a number
	   are common, they're page numbers: both are left out. */
	struct { uint16_t s[SHORT_MAX]; uint8_t n, count; } shorts[SHORTS];
	int nshorts;
	uint32_t numbers;
	bool page_numbers;
	unsigned last_page;	/* the last page number left out */
	bool sampling;		/* counting: still in the first 64 KB */
	bool titled;		/* a "Title:" line was found */
	bool ital;		/* inside _italics_ */
	bool indented;		/* (wrapped) the last line was indented */
} txt_t;

static bool letter(unsigned c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c < 0x250 && c != 0xD7 && c != 0xF7); }
static bool lower(unsigned c) { return (c >= 'a' && c <= 'z') || (c >= 0xDF && c < 0x100 && c != 0xF7); }

/* is the line a heading? 1 = a part or book, 2 = a chapter, 0 = no */
static int heading(const uint16_t *s, int n)
{
	while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
	int i = 0;
	while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
	if (n - i == 0 || n - i > 60) return 0;
	char word[16];
	int k = 0;
	for (int j = i; j < n && letter(s[j]) && k < 15; j++) word[k++] = (char)(s[j] | 32);
	word[k] = 0;
	static const char *const parts[] = { "part", "book", "volume", NULL };
	static const char *const chapters[] = { "chapter", "prologue", "epilogue", "interlude", "appendix",
		"afterword", "foreword", "introduction", "preface", "contents", NULL };
	int words = 1;
	for (int j = i; j < n; j++) if (s[j] == ' ') words++;
	if (words <= 8) {
		for (const char *const *p = parts; *p; p++) if (!strcmp(word, *p)) return 1;
		for (const char *const *p = chapters; *p; p++) if (!strcmp(word, *p)) return 2;
	}
	/* a number alone, or a Roman one: 12, 12., XIV */
	bool digits = true, roman = true;
	int m = 0;
	for (int j = i; j < n; j++) {
		unsigned c = s[j];
		if (c == '.' && j == n - 1) break;
		if (!(c >= '0' && c <= '9')) digits = false;
		if (c >= 128 || !c || !strchr("IVXLC", (int)c)) roman = false;
		m++;
	}
	if (m && ((digits && m <= 2) || (roman && m <= 6))) return 2;
	return 0;
}

static bool number_only(const uint16_t *s, int n)
{
	if (n == 0 || n > 4) return false;
	for (int i = 0; i < n; i++) if (s[i] < '0' || s[i] > '9') return false;
	return true;
}

/* A running head: a line in capitals (at least six letters, none small),
   perhaps with the page number before or after it.  *k and *kn: the line
   without the number. */
static bool head_like(const uint16_t *s, int n, const uint16_t **k, int *kn)
{
	while (n && ((s[n - 1] >= '0' && s[n - 1] <= '9') || s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
	int i = 0;
	while (i < n && ((s[i] >= '0' && s[i] <= '9') || s[i] == ' ' || s[i] == '\t')) i++;
	if (n - i < 6 || n - i > SHORT_MAX) return false;
	int caps = 0;
	for (int j = i; j < n; j++) {
		if (lower(s[j])) return false;
		if (letter(s[j])) caps++;
	}
	if (caps < 6) return false;
	*k = s + i;
	*kn = n - i;
	return true;
}

static int short_find(txt_t *t, const uint16_t *s, int n)
{
	for (int i = 0; i < t->nshorts; i++)
		if (t->shorts[i].n == n && !memcmp(t->shorts[i].s, s, (size_t)n * 2)) return i;
	return -1;
}

/* a running head or a page number, to be left out */
static bool furniture(txt_t *t, const uint16_t *s, int n)
{
	if (t->page_numbers && number_only(s, n)) {
		/* Page numbers go up, a page or two at a time; chapter numbers
		   are smaller.  (Single digits are chapters: the first pages of a
		   book don't have a printed number.) */
		unsigned v = 0;
		for (int i = 0; i < n; i++) v = v * 10 + (s[i] - '0');
		if (v >= 10 && v > t->last_page && (t->last_page < 10 || v <= t->last_page + 20)) {
			t->last_page = v;
			return true;
		}
		return false;
	}
	const uint16_t *k;
	int kn;
	if (!head_like(s, n, &k, &kn)) return false;
	int i = short_find(t, k, kn);
	return i >= 0 && t->shorts[i].count >= 4;
}

/* Project Gutenberg's plain text marks italics _like this_ and writes a
   dash as --: shown as italics and a dash. */
static void emit(txt_t *t, const uint16_t *s, int n)
{
	for (int i = 0; i < n; i++) {
		unsigned c = s[i];
		bool before = i > 0 && (letter(s[i - 1]) || (s[i - 1] >= '0' && s[i - 1] <= '9') || strchr(".,;:!?'\")", s[i - 1] < 128 ? (int)s[i - 1] : 1));
		bool after = i + 1 < n && (letter(s[i + 1]) || (s[i + 1] >= '0' && s[i + 1] <= '9') || s[i + 1] == '"' || s[i + 1] == '\'');
		if (c == '_' && !before && after && !t->ital) { w_italic(t->w, true); t->ital = true; continue; }
		if (c == '_' && before && !after && t->ital) { w_italic(t->w, false); t->ital = false; continue; }
		if (c == '-' && i + 1 < n && s[i + 1] == '-' && !(i + 2 < n && s[i + 2] == '-') && !(i > 0 && s[i - 1] == '-')) {
			w_char(t->w, 0x2014);
			i++;
			continue;
		}
		w_char(t->w, c);
	}
}

static void end_line(txt_t *t)
{
	writer_t *w = t->w;
	if (t->ital && !t->wrapped) { w_italic(w, false); t->ital = false; }
	int n = t->n;
	while (n && (t->line[n - 1] == ' ' || t->line[n - 1] == '\t' || t->line[n - 1] == '\r')) n--;
	int i = 0;
	while (i < n && (t->line[i] == ' ' || t->line[i] == '\t')) i++;
	bool blank = i == n && !t->long_line;
	t->n = 0;
	bool was_long = t->long_line;
	t->long_line = false;
	if (blank) {
		t->blanks++;
		t->indented = false;
		if (t->wrapped) {
			if (t->para) { w_para(w, 0); t->para = false; }
			if (t->ital) { w_italic(w, false); t->ital = false; }
			if (t->blanks == 3) w_gap(w);
		} else if (t->blanks == 1) w_gap(w);
		t->hyphen = false;
		return;
	}
	if (was_long) {		/* the rest of a very long line */
		emit(t, t->line, n);
		if (!t->wrapped) w_para(w, 0);
		t->blanks = 0;
		t->hyphen = false;
		return;
	}
	if (furniture(t, t->line + i, n - i)) return;
	int lv = heading(t->line + i, n - i);
	if (lv && (!t->wrapped || t->blanks || !t->para)) {
		if (t->para) w_para(w, 0);
		w_page(w);
		w_para(w, lv == 1 ? K_H1 : K_H2);
		emit(t, t->line + i, n - i);
		w_para(w, 0);
		t->para = false;
		t->blanks = 0;
		t->hyphen = false;
		return;
	}
	t->blanks = 0;
	if (!t->wrapped) {
		emit(t, t->line + i, n - i);
		w_para(w, 0);
		return;
	}
	/* wrapped: this line carries on the paragraph */
	/* indented after a line that wasn't: a new paragraph (a block of
	   indented lines, like a quotation, is one paragraph) */
	if (t->para && i > 0 && !t->indented) w_para(w, 0);
	t->indented = i > 0;
	if (t->hyphen) {
		if (lower(t->line[i])) ;		/* "dis-" + "tinction" */
		else { w_char(w, '-'); w_char(w, ' '); }
	} else if (t->para) w_char(w, ' ');
	t->hyphen = n - i >= 3 && t->line[n - 1] == '-' && lower(t->line[n - 2]);
	emit(t, t->line + i, n - i - (t->hyphen ? 1 : 0));
	t->para = true;
}

static void txt_cp(void *ctx, unsigned cp)
{
	txt_t *t = ctx;
	if (cp == '\r') return;
	if (cp == '\n') { end_line(t); return; }
	if (cp > 0xFFFF) cp = 0xFFFD;
	if (t->n == LINE_MAX) {
		/* a very long line: it must be a paragraph; out with what's here */
		if (!t->long_line) {
			int i = 0;
			while (i < t->n && (t->line[i] == ' ' || t->line[i] == '\t')) i++;
			if (t->wrapped && t->para) w_char(t->w, ' ');
			emit(t, t->line + i, t->n - i);
		} else emit(t, t->line, t->n);
		t->n = 0;
		t->long_line = true;
		t->blanks = 0;
		t->para = true;
	}
	t->line[t->n++] = (uint16_t)cp;
}

/* counting lines, to decide */
static void count_line(txt_t *t)
{
	int n = t->n, i = 0;
	while (n && (t->line[n - 1] == ' ' || t->line[n - 1] == '\t')) n--;
	while (i < n && (t->line[i] == ' ' || t->line[i] == '\t')) i++;
	/* a Project Gutenberg text says its title near the top */
	static const uint16_t tag[] = { 'T', 'i', 't', 'l', 'e', ':' };
	if (!t->titled && t->lines < 300 && n - i > 7 && !memcmp(t->line + i, tag, sizeof tag)) {
		char u[TITLE_MAX * 3 + 1];
		int k = 0;
		for (int j = i + 6; j < n && k < TITLE_MAX * 3 - 3; j++) {
			unsigned c = t->line[j];
			if (c < 0x80) u[k++] = (char)c;
			else if (c < 0x800) { u[k++] = (char)(0xC0 | c >> 6); u[k++] = (char)(0x80 | (c & 0x3F)); }
			else { u[k++] = (char)(0xE0 | c >> 12); u[k++] = (char)(0x80 | ((c >> 6) & 0x3F)); u[k++] = (char)(0x80 | (c & 0x3F)); }
		}
		u[k] = 0;
		w_title(t->w, u);
		t->titled = true;
	}
	if (t->sampling) {			/* the first 64 KB decide the kind */
		t->lines++;
		if (i == n) t->blank_lines++;
		if (number_only(t->line + i, n - i)) t->numbers++;
	}
	const uint16_t *hk;
	int hn;
	if (head_like(t->line + i, n - i, &hk, &hn)) {	/* running heads: all through */
		int k = short_find(t, hk, hn);
		if (k >= 0) { if (t->shorts[k].count < 255) t->shorts[k].count++; }
		else if (t->nshorts < SHORTS) {
			memcpy(t->shorts[t->nshorts].s, hk, (size_t)hn * 2);
			t->shorts[t->nshorts].n = (uint8_t)hn;
			t->shorts[t->nshorts].count = 1;
			t->nshorts++;
		}
	}
	t->n = 0;
}

static void count_cp(void *ctx, unsigned cp)
{
	txt_t *t = ctx;
	if (cp == '\r') return;
	if (cp == '\n') { count_line(t); return; }
	if (cp != ' ' && cp != '\t' && t->sampling) t->chars++;
	if (t->n < LINE_MAX) t->line[t->n++] = (uint16_t)(cp > 0xFFFF ? 0xFFFD : cp);
}

const char *conv_txt(writer_t *w, pf_t *src)
{
	txt_t *t = calloc(1, sizeof *t);
	if (!t) return "There isn't enough memory.";
	t->w = w;
	uint8_t buf[2048];
	dec_t d;
	dec_start(&d, DEC_GUESS);
	int n;
	uint32_t got = 0;
	t->sampling = true;
	uint32_t size0 = pf_size(src);
	while ((n = pf_read(src, buf, sizeof buf)) > 0) {
		dec_bytes(&d, buf, n, count_cp, t);
		got += (uint32_t)n;
		if (got >= 65536) t->sampling = false;
		w_progress(w, size0 ? (int)((uint64_t)got * 300 / size0) : 0);	/* the first 30% */
	}
	uint32_t full = t->lines - t->blank_lines;
	/* short lines, and blank ones between: the second kind */
	t->wrapped = full > 20 && t->chars / full < 100 && t->blank_lines * 20 > t->lines;
	t->page_numbers = t->numbers >= 4;
	/* a short line that's a heading isn't a running head, however often */
	for (int i = 0; i < t->nshorts; i++)
		if (heading(t->shorts[i].s, t->shorts[i].n)) t->shorts[i].count = 0;
	t->n = 0;
	pf_seek(src, 0);
	dec_start(&d, DEC_GUESS);
	uint32_t size = pf_size(src), done = 0;
	while ((n = pf_read(src, buf, sizeof buf)) > 0) {
		dec_bytes(&d, buf, n, txt_cp, t);
		done += (uint32_t)n;
		w_progress(w, size ? 300 + (int)((uint64_t)done * 700 / size) : 0);
	}
	if (t->n || t->long_line) end_line(t);
	w_para(w, 0);
	free(t);
	return n < 0 ? "The book can't be read." : NULL;
}
