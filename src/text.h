/* text.h -- characters: reading them from a file's bytes, and turning them
 * into what PicoPub keeps and shows. */
#ifndef PICOPUB_TEXT_H
#define PICOPUB_TEXT_H

#include <stdbool.h>
#include <stdint.h>

/* How a file's bytes are characters.  DEC_GUESS reads UTF-8 until a byte
   can't be, and from then on Windows-1252 (which covers ISO-8859-1). */
enum { DEC_GUESS, DEC_UTF8, DEC_CP1252, DEC_UTF16LE, DEC_UTF16BE };

typedef void (*cp_out_t)(void *ctx, unsigned cp);

typedef struct {
	int mode;
	unsigned cp;		/* a character being put together */
	int need;		/* UTF-8: continuation bytes still to come */
	uint8_t held[4];	/* UTF-8: the bytes so far, in case they aren't */
	int nheld;
	int half;		/* UTF-16: the first byte of a pair, or -1 */
	unsigned high;		/* UTF-16: a high surrogate waiting for its low */
	bool started;		/* past a byte-order mark, if any */
} dec_t;

/* mode DEC_GUESS also looks for a byte-order mark first */
void dec_start(dec_t *d, int mode);
void dec_bytes(dec_t *d, const uint8_t *p, int n, cp_out_t out, void *ctx);

/* What PicoPub keeps for a character: ASCII and Latin-1 as themselves, the
   curly quotes, dashes, ellipsis and bullet as their Windows-1252 bytes
   (0x91-0x97, 0x85), and anything else from a Latin alphabet folded to the
   nearest of those.  Returns how many bytes (0..3) it put in out, or -1 if
   the fonts can't show it at all. */
int fold(unsigned cp, uint8_t out[3]);

/* the character a kept byte stands for (the reverse of the above) */
unsigned kept_cp(uint8_t b);

/* Windows-1252's 0x80-0x9F as characters */
extern const uint16_t cp1252_hi[32];

#endif
