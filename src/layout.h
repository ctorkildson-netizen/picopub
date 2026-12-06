/* layout.h -- laying the kept text out in pages, and drawing a page.
 *
 * A page starts at a "spot": a place in the text and what's in force there
 * (italic, bold, part-way through a paragraph...).  Pages are counted once
 * for each text size by laying the whole book out without drawing it; the
 * spots where pages start are kept on the card, so it's done only once. */
#ifndef PICOPUB_LAYOUT_H
#define PICOPUB_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>
#include "book.h"

#define SCR 320			/* the screen: 320 x 320 */
#define TEXT_TOP 23		/* the text, between the header and footer */
#define TEXT_BOTTOM 298
#define SIZES 3			/* text sizes: 12, 14 and 17 pixels */
#define SIZE_NORMAL 1		/* 14: also for the contents and messages */

/* a spot, packed: the place in the low 24 bits, the state in the top 8 */
typedef uint32_t spot_t;
#define SPOT_POS(s) ((s) & 0xFFFFFF)
#define SPOT_ST(s) ((s) >> 24)
#define SPOT(pos, st) ((uint32_t)(pos) | (uint32_t)(st) << 24)
enum {
	ST_ITAL = 1, ST_BOLD = 2,
	ST_MID = 4,		/* part-way through a paragraph (the next bits say what kind) */
	ST_NOIND = 8,		/* not part-way: the next paragraph isn't indented */
	ST_KIND = 0x70		/* (with ST_MID) the paragraph's kind, << 4 */
};

typedef struct {
	uint16_t bg, fg, dim;	/* paper, ink, and the header's quieter ink */
} colours_t;

typedef struct {
	book_t *b;
	int size;		/* 0 (small) to SIZES - 1 */
	colours_t c;
	spot_t *pages;		/* where each page starts */
	int npages;
	uint32_t mark, mark_end;	/* text to highlight (a word found), or mark == mark_end */
	uint16_t mark_bg;
} layout_t;

/* the platform draws: w x h RGB565 pixels, row by row */
void pp_blit(int x, int y, int w, int h, const uint16_t *px);

/* Count the pages for l->size (or load the count kept from last time).
   progress(permille) is called while counting.  False if out of memory. */
bool lay_count(layout_t *l, void (*progress)(int permille));
void lay_free(layout_t *l);
/* the page a place in the text is on */
int lay_page_of(const layout_t *l, uint32_t pos);
/* draw page p's text (between TEXT_TOP and TEXT_BOTTOM) */
void lay_draw(layout_t *l, int p);

/* The next place at or after from where the words are, or -1; letters'
   case and accents don't matter, nor line breaks and italics.  (needle:
   kept bytes) */
int32_t lay_find(layout_t *l, uint32_t from, const char *needle, uint32_t *end);

/* drawing words elsewhere (the header, footer, contents, messages), in the
   small face (big = false) or the reading face of size; kept bytes */
int text_width(const char *s, int n, bool big, int size);
/* draw s into a strip h pixels high at x (clipped to x + maxw: "..." if it
   doesn't fit); returns the width drawn */
int draw_text(int x, int y, int h, int maxw, const char *s, bool big, int size, uint16_t fg, uint16_t bg);
void fill_rect(int x, int y, int w, int h, uint16_t c);
/* how tall a line of each face is */
int small_height(void);
int body_height(int size);

#endif
