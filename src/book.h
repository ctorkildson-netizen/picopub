/* book.h -- a book as PicoPub keeps it.
 *
 * The first time a book is opened it is turned into a file of its own (the
 * "kept" file, /books/.picopub/NAME.ppb): its text, one byte to a
 * character (see text.h), with a few control bytes for the formatting, and
 * its table of contents.  Pages are then counted and shown straight from
 * that file, a few kilobytes at a time, so a book can be any size.
 *
 * Control bytes in the text:
 *   '\n'    the end of a paragraph
 *   K_H1..K_H3   (a paragraph's first byte) a heading
 *   K_GAP   (a paragraph's first byte, and all of it) a blank line
 *   K_PAGE  (before a paragraph) start a new page
 *   K_BR    a line break inside a paragraph
 *   K_ION, K_IOFF, K_BON, K_BOFF   italic and bold on and off; every
 *           paragraph starts plain
 */
#ifndef PICOPUB_BOOK_H
#define PICOPUB_BOOK_H

#include <stdbool.h>
#include <stdint.h>
#include "pf.h"

enum {
	K_H1 = 1, K_H2 = 2, K_H3 = 3, K_GAP = 4, K_BR = 0x0B, K_PAGE = 0x0C,
	K_ION = 0x0E, K_IOFF = 0x0F, K_BON = 0x10, K_BOFF = 0x11
};

#define BOOK_DIR "/books/.picopub"
#define BOOK_HEADER 64
#define BOOK_VERSION 3
#define BOOK_NO_BOLD 1		/* (flags) leave bold out when showing it */
#define BOOK_FLIP_ITALIC 2	/* (flags) nearly all italic: show it upright, and the rest italic */
#define TOC_MAX 1000
#define TITLE_MAX 80

typedef struct {
	uint32_t pos;		/* where in the text */
	uint8_t level;		/* 0 = top */
	char *title;		/* kept bytes, as in the text */
} toc_t;

/* the book once it's kept */
typedef struct {
	pf_t *f;
	uint32_t len;		/* bytes of text */
	uint8_t flags;		/* BOOK_NO_BOLD */
	int ntoc;
	toc_t *toc;		/* ntoc of them, in order of pos */
	char title[TITLE_MAX + 1];
	char path[260];		/* the book's own file */
} book_t;

/* ---- writing the kept text (the converters use these) ---- */

typedef struct writer writer_t;

/* a character of the text; spaces and line ends run together into one
   space, and none is kept at a paragraph's start or end */
void w_char(writer_t *w, unsigned cp);
/* the paragraph ends; the next one (if any text comes) is of kind (0 for
   ordinary, K_H1..K_H3 for a heading) */
void w_para(writer_t *w, int kind);
void w_gap(writer_t *w);		/* a blank line (a scene break) */
void w_br(writer_t *w);			/* a line break */
void w_page(writer_t *w);		/* the next paragraph starts a page */
void w_italic(writer_t *w, bool on);	/* these nest */
void w_bold(writer_t *w, bool on);
/* toc entry i starts with the next paragraph that has text */
void w_mark(writer_t *w, int i);
/* toc entry i, if not yet placed, is at pos (an earlier w_text_len()) */
void w_mark_at(writer_t *w, int i, uint32_t pos);
void w_plain(writer_t *w);
/* from now on, a short ordinary paragraph whose words say it's a heading
   ("Chapter 3", "Part One", "Prologue") is kept as one */
void w_guess_headings(writer_t *w, bool on);		/* no more italic or bold, however deep */
/* add an entry to the table of contents, at no place yet (w_mark places
   it); returns its number, or -1 if the table is full */
int w_toc_add(writer_t *w, int level, const char *title);
void w_title(writer_t *w, const char *title);
uint32_t w_text_len(writer_t *w);	/* bytes kept so far */
/* the converter gives progress as 0..1000 */
void w_progress(writer_t *w, int permille);

/* ---- the converters ---- */
/* each returns NULL, or what's wrong in a few words */
const char *conv_txt(writer_t *w, pf_t *src);
const char *conv_htm(writer_t *w, pf_t *src);
const char *conv_epub(writer_t *w, pf_t *src);

/* ---- books ---- */

/* the kept file's name for a book */
void book_kept_path(const char *book, const char *ending, char *out, int cap);
/* Open a book, making its kept file first if it isn't there or the book
   has changed (progress(permille) is called while that happens).  NULL, or
   a message for the reader. */
const char *book_open(book_t *b, const char *path, void (*progress)(int permille));
void book_close(book_t *b);
/* the entry whose part of the book holds pos, or -1 if pos comes before the first */
int book_toc_at(const book_t *b, uint32_t pos);

#endif
