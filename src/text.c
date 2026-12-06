/* text.c -- see text.h. */
#include "text.h"

const uint16_t cp1252_hi[32] = {
	0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
	0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD,
	0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
	0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178,
};

void dec_start(dec_t *d, int mode)
{
	d->mode = mode;
	d->need = 0;
	d->nheld = 0;
	d->half = -1;
	d->high = 0;
	d->started = mode != DEC_GUESS;
}

static unsigned cp1252(uint8_t b)
{
	return b >= 0x80 && b < 0xA0 ? cp1252_hi[b - 0x80] : b;
}

static void utf16_unit(dec_t *d, unsigned u, cp_out_t out, void *ctx)
{
	if (u >= 0xD800 && u < 0xDC00) { d->high = u; return; }
	if (u >= 0xDC00 && u < 0xE000) {
		if (d->high) out(ctx, 0x10000 + ((d->high - 0xD800) << 10) + (u - 0xDC00));
		d->high = 0;
		return;
	}
	d->high = 0;
	out(ctx, u);
}

/* UTF-8 that isn't: from here on the file is Windows-1252, and the bytes
   held so far are characters of that */
static void give_up_utf8(dec_t *d, cp_out_t out, void *ctx)
{
	d->mode = DEC_CP1252;
	for (int i = 0; i < d->nheld; i++) out(ctx, cp1252(d->held[i]));
	d->nheld = 0;
	d->need = 0;
}

void dec_bytes(dec_t *d, const uint8_t *p, int n, cp_out_t out, void *ctx)
{
	for (int i = 0; i < n; i++) {
		uint8_t b = p[i];
		if (!d->started) {
			/* a byte-order mark says which; held[] gathers its first bytes */
			d->held[d->nheld++] = b;
			const uint8_t *h = d->held;
			if (d->nheld == 2 && h[0] == 0xFF && h[1] == 0xFE) { d->mode = DEC_UTF16LE; d->nheld = 0; d->started = true; continue; }
			if (d->nheld == 2 && h[0] == 0xFE && h[1] == 0xFF) { d->mode = DEC_UTF16BE; d->nheld = 0; d->started = true; continue; }
			if (d->nheld == 3 && h[0] == 0xEF && h[1] == 0xBB && h[2] == 0xBF) { d->mode = DEC_UTF8; d->nheld = 0; d->started = true; continue; }
			bool maybe = d->nheld == 1 ? (h[0] == 0xFF || h[0] == 0xFE || h[0] == 0xEF)
				: d->nheld == 2 && h[0] == 0xEF && h[1] == 0xBB;
			if (maybe) continue;
			/* no mark: what's held is the start of the text */
			d->started = true;
			uint8_t again[4];
			int k = d->nheld;
			for (int j = 0; j < k; j++) again[j] = d->held[j];
			d->nheld = 0;
			dec_bytes(d, again, k, out, ctx);
			continue;
		}
		switch (d->mode) {
		case DEC_CP1252:
			out(ctx, cp1252(b));
			break;
		case DEC_UTF16LE:
		case DEC_UTF16BE:
			if (d->half < 0) { d->half = b; break; }
			utf16_unit(d, d->mode == DEC_UTF16LE ? (unsigned)(d->half | b << 8) : (unsigned)(d->half << 8 | b), out, ctx);
			d->half = -1;
			break;
		default:	/* UTF-8, sure or guessed */
			if (d->need) {
				if ((b & 0xC0) != 0x80) {
					if (d->mode == DEC_GUESS) { give_up_utf8(d, out, ctx); out(ctx, cp1252(b)); break; }
					out(ctx, 0xFFFD);
					d->need = 0;
					d->nheld = 0;
					i--;		/* this byte starts something new */
					break;
				}
				d->held[d->nheld++] = b;
				d->cp = d->cp << 6 | (b & 0x3F);
				if (--d->need == 0) {
					unsigned cp = d->cp;
					bool bad = (d->nheld == 2 && cp < 0x80) || (d->nheld == 3 && cp < 0x800) ||
						cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000);
					if (bad && d->mode == DEC_GUESS) { give_up_utf8(d, out, ctx); break; }
					d->nheld = 0;
					out(ctx, bad ? 0xFFFD : cp);
				}
				break;
			}
			if (b < 0x80) { out(ctx, b); break; }
			d->nheld = 0;
			d->held[d->nheld++] = b;
			if ((b & 0xE0) == 0xC0) { d->cp = b & 0x1F; d->need = 1; }
			else if ((b & 0xF0) == 0xE0) { d->cp = b & 0x0F; d->need = 2; }
			else if ((b & 0xF8) == 0xF0) { d->cp = b & 0x07; d->need = 3; }
			else if (d->mode == DEC_GUESS) give_up_utf8(d, out, ctx);
			else { out(ctx, 0xFFFD); d->nheld = 0; }
			break;
		}
	}
}

extern const uint8_t fold_tab[][5];
extern const int fold_count;

int fold(unsigned cp, uint8_t out[3])
{
	if ((cp >= 32 && cp < 127) || (cp >= 160 && cp < 256)) { out[0] = (uint8_t)cp; return 1; }
	switch (cp) {
	case 0x2018: out[0] = 0x91; return 1;
	case 0x2019: out[0] = 0x92; return 1;
	case 0x201C: out[0] = 0x93; return 1;
	case 0x201D: out[0] = 0x94; return 1;
	case 0x2013: out[0] = 0x96; return 1;
	case 0x2014: out[0] = 0x97; return 1;
	case 0x2026: out[0] = 0x85; return 1;
	case 0x2022: out[0] = 0x95; return 1;
	}
	if (cp > 0xFFFF) return -1;
	int lo = 0, hi = fold_count - 1;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		unsigned c = (unsigned)fold_tab[mid][0] << 8 | fold_tab[mid][1];
		if (c == cp) {
			int n = 0;
			while (n < 3 && fold_tab[mid][2 + n]) { out[n] = fold_tab[mid][2 + n]; n++; }
			return n;
		}
		if (c < cp) lo = mid + 1; else hi = mid - 1;
	}
	return -1;
}

unsigned kept_cp(uint8_t b)
{
	return b >= 0x80 && b < 0xA0 ? cp1252_hi[b - 0x80] : b;
}
