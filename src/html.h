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

/* the character an entity's name stands for (amp, eacute, #160, #x2014),
   or 0 if it isn't one */
unsigned html_entity(const char *name);

#endif
