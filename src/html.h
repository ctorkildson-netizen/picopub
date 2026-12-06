/* html.h -- reading HTML (and the XHTML in an EPUB) a character at a time,
 * and keeping its text with the writer (book.h).  Only what a reader needs:
 * paragraphs, headings, italic and bold, line breaks, rules; pictures
 * become "[illustration]".  The page's own styles are left out. */
#ifndef PICOPUB_HTML_H
#define PICOPUB_HTML_H

#include "book.h"

typedef struct html html_t;

/* on_id (may be NULL) is told every id="..." (and <a name="...">) met,
   just before the element's text */
html_t *html_new(writer_t *w, void (*on_id)(void *ctx, const char *id), void *ctx);
void html_cp(void *h, unsigned cp);	/* fits cp_out_t (text.h) */
void html_end(html_t *h);		/* the file has ended: frees h */

/* Some conversions make each line of a printed page a paragraph of its own
   (<p>...</p> about 60 characters long, over and over).  Given the typical
   line's length (from html_line_length), a paragraph that long is joined
   to the next one, and only a shorter one ends a real paragraph. */
void html_unwrap(html_t *h, int line_len);

/* Finding that typical length: feed a file's bytes to a counter, then ask.
   0 if the file isn't like that. */
typedef struct {
	int state, len, n;
	char name[4];
	int nn;
	bool in_p, space;
	uint16_t hist[128];
} html_lines_t;
void html_lines_start(html_lines_t *c);
void html_lines_feed(html_lines_t *c, const uint8_t *p, int n);
int html_line_length(const html_lines_t *c);

/* the character an entity's name stands for (amp, eacute, #160, #x2014),
   or 0 if it isn't one */
unsigned html_entity(const char *name);

#endif
