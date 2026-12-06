/* pphost.c -- run PicoPub's reader on a PC with scripted keys:
 *
 *   pphost /books/NAME 'keys...'
 *
 * In the keys: {RIGHT} {LEFT} {UP} {DOWN} {PGUP} {PGDN} {HOME} {END} {ESC}
 * {ENTER} {BS} are those keys, {WAIT} lets two seconds pass, and {PIC}
 * writes the screen to pic-N.png.  The screen is written again when the
 * keys run out, and the program stops. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include "layout.h"
#include "pp.h"
#include "reader.h"

static uint16_t fb[SCR * SCR];
static const char *keys;
static jmp_buf done;
static uint32_t now;
static int pics;

void pp_blit(int x, int y, int w, int h, const uint16_t *px)
{
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++)
			if (x + i >= 0 && x + i < SCR && y + j >= 0 && y + j < SCR) fb[(y + j) * SCR + x + i] = px[j * w + i];
}

static void write_pic(void)
{
	char name[32], cmd[160];
	snprintf(name, sizeof name, "pic-%d.ppm", ++pics);
	FILE *f = fopen(name, "wb");
	if (!f) return;
	fprintf(f, "P6\n%d %d\n255\n", SCR, SCR);
	for (int i = 0; i < SCR * SCR; i++) {
		uint16_t c = fb[i];
		fputc((c >> 11) << 3 | (c >> 13), f);
		fputc(((c >> 5) & 63) << 2 | ((c >> 9) & 3), f);
		fputc((c & 31) << 3 | ((c >> 2) & 7), f);
	}
	fclose(f);
	snprintf(cmd, sizeof cmd, "convert %s pic-%d.png 2>/dev/null && rm %s", name, pics, name);
	if (system(cmd)) {}
	printf("pic-%d\n", pics);
}

const char *pp_screenshot(void) { write_pic(); return "host-pic"; }
uint32_t pp_ms(void) { return now; }
bool pp_clock(char out[8]) { strcpy(out, "14:05"); return true; }
bool pp_battery(int *percent, bool *charging) { *percent = 62; *charging = false; return true; }
bool pp_date(char out[16]) { strcpy(out, "5 Dec 2026"); return true; }
bool pp_power_off(void) { printf("power off\n"); write_pic(); longjmp(done, 1); }

int pp_key(int ms)
{
	now += 50;
	for (;;) {
		if (!*keys) { write_pic(); longjmp(done, 1); }
		if (*keys == '{') {
			const char *e = strchr(keys, '}');
			char name[16] = "";
			int n = (int)(e - keys - 1);
			if (e && n < 15) { memcpy(name, keys + 1, (size_t)n); name[n] = 0; keys = e + 1; }
			else { keys++; return '{'; }
			static const struct { const char *n; int k; } names[] = {
				{ "RIGHT", K_RIGHT }, { "LEFT", K_LEFT }, { "UP", K_UP }, { "DOWN", K_DOWN },
				{ "PGUP", K_PGUP }, { "PGDN", K_PGDN }, { "HOME", K_HOME }, { "END", K_END },
				{ "ESC", K_ESC }, { "ENTER", K_ENTER }, { "BS", K_BS },
			};
			if (!strcmp(name, "PIC")) { write_pic(); continue; }
			if (!strcmp(name, "WAIT")) { if (ms >= 0) now += (uint32_t)ms; else now += 2000; return K_NONE; }
			for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++)
				if (!strcmp(name, names[i].n)) return names[i].k;
			continue;
		}
		return (unsigned char)*keys++;
	}
}

int main(int argc, char **argv)
{
	if (argc < 3) { fprintf(stderr, "pphost /books/NAME 'keys'\n"); return 2; }
	keys = argv[2];
	if (setjmp(done)) return 0;
	reader_run(argv[1]);
	write_pic();
	return 0;
}
