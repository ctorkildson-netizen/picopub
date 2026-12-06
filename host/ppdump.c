/* ppdump.c -- keep a book as PicoPub would, and print what it kept:
 *
 *   ppdump /books/NAME [chars]
 *
 * The text is printed as UTF-8, with the codes shown as {H1} {GAP} {PAGE}
 * {BR} and _italic_ / *bold*; then the contents. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "book.h"
#include "text.h"

static void progress(int pm) { (void)pm; }

static void put_cp(unsigned cp)
{
	if (cp < 0x80) putchar((int)cp);
	else if (cp < 0x800) { putchar(0xC0 | cp >> 6); putchar(0x80 | (cp & 0x3F)); }
	else { putchar(0xE0 | cp >> 12); putchar(0x80 | ((cp >> 6) & 0x3F)); putchar(0x80 | (cp & 0x3F)); }
}

static void put_kept(const char *s)
{
	for (; *s; s++) put_cp(kept_cp((uint8_t)*s));
}

int main(int argc, char **argv)
{
	if (argc < 2) { fprintf(stderr, "ppdump /books/NAME [chars]\n"); return 2; }
	long limit = argc > 2 ? atol(argv[2]) : 3000;
	book_t b;
	const char *err = book_open(&b, argv[1], progress);
	if (err) { printf("ERROR: %s\n", err); return 1; }
	printf("title: ");
	put_kept(b.title);
	printf("\ntext: %u bytes, contents: %d entries\n----\n", b.len, b.ntoc);
	pf_seek(b.f, BOOK_HEADER);
	long n = 0;
	int c;
	uint8_t buf[1];
	while (n < limit && n < (long)b.len && pf_read(b.f, buf, 1) == 1) {
		c = buf[0];
		n++;
		switch (c) {
		case '\n': printf("\n"); break;
		case K_H1: printf("{H1}"); break;
		case K_H2: printf("{H2}"); break;
		case K_H3: printf("{H3}"); break;
		case K_GAP: printf("{GAP}"); break;
		case K_PAGE: printf("{PAGE}\n"); break;
		case K_BR: printf("{BR}"); break;
		case K_ION: case K_IOFF: printf("_"); break;
		case K_BON: case K_BOFF: printf("*"); break;
		default: put_cp(kept_cp((uint8_t)c));
		}
	}
	printf("\n---- contents\n");
	for (int i = 0; i < b.ntoc; i++) {
		printf("%8u %*s", b.toc[i].pos, b.toc[i].level * 2, "");
		put_kept(b.toc[i].title);
		printf("\n");
	}
	book_close(&b);
	return 0;
}
