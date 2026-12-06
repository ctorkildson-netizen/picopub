/* main.c -- PicoPub on the PicoCalc: the keyboard, the screen, the clock,
 * and the list of books.  Reading is in reader.c.
 *
 * Started on its own, PicoPub opens the last book read, where you left off;
 * "picopub /books/name.epub" from the shell opens that one.  Esc goes from
 * the book to the list of books (/books), and Esc there to the shell. */
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "pico/stdlib.h"
#include "drivers/lcd.h"
#include "drivers/font.h"
#include "drivers/keyboard.h"
#include "drivers/southbridge.h"
#include "drivers/filesystem.h"
#include "ff.h"
#include "picocalc_shell.h"
#include "picker.h"
#include "lcdshot.h"
#include "layout.h"
#include "pp.h"
#include "reader.h"

PICOCALC_SHELL_TAKES_ARGS("picopub");

volatile bool user_interrupt;	/* the keyboard driver sets it on Brk */

void pp_blit(int x, int y, int w, int h, const uint16_t *px)
{
	lcd_blit((uint16_t *)px, (uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h);
}

uint32_t pp_ms(void) { return to_ms_since_boot(get_absolute_time()); }

static int translate(int c)
{
	switch (c) {
	case KEY_ENTER: case KEY_RETURN: return K_ENTER;
	case KEY_BACKSPACE: return K_BS;
	case KEY_ESC: return K_ESC;
	case KEY_UP: return K_UP;
	case KEY_DOWN: return K_DOWN;
	case KEY_LEFT: return K_LEFT;
	case KEY_RIGHT: return K_RIGHT;
	case KEY_HOME: return K_HOME;
	case KEY_END: return K_END;
	case KEY_PAGE_UP: return K_PGUP;
	case KEY_PAGE_DOWN: return K_PGDN;
	case KEY_F10: return K_SHOT;	/* Shift+F5 */
	case KEY_F1: return K_HELP;
	}
	if (c >= 0x20 && c < 0x7F) return c;
	return K_NONE;
}

int pp_key(int ms)
{
	absolute_time_t until = ms >= 0 ? make_timeout_time_ms((uint32_t)ms) : at_the_end_of_time;
	for (;;) {
		while (keyboard_key_available()) {
			int k = translate((uint8_t)keyboard_get_key());
			if (k != K_NONE) return k;
		}
		if (time_reached(until)) return K_NONE;
		sleep_ms(10);
	}
}

bool pp_clock(char out[8])
{
	int64_t utc_ms;
	int offset;
	if (!picocalc_shell_time(&utc_ms, &offset)) return false;
	time_t t = (time_t)(utc_ms / 1000) + (time_t)offset * 60;
	struct tm tm;
	gmtime_r(&t, &tm);
	snprintf(out, 8, "%d:%02d", tm.tm_hour, tm.tm_min);
	return true;
}

bool pp_date(char out[16])
{
	int64_t utc_ms;
	int offset;
	if (!picocalc_shell_time(&utc_ms, &offset)) return false;
	time_t t = (time_t)(utc_ms / 1000) + (time_t)offset * 60;
	struct tm tm;
	gmtime_r(&t, &tm);
	static const char *const mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	snprintf(out, 16, "%d %s %d", tm.tm_mday, mon[tm.tm_mon], tm.tm_year + 1900);
	return true;
}

bool pp_battery(int *percent, bool *charging)
{
	uint8_t b = sb_read_battery();	/* the charge, with the top bit set while charging */
	if (b == 0) return false;	/* no answer from the keyboard chip */
	*percent = b & 0x7F;
	if (*percent > 100) *percent = 100;
	*charging = b & 0x80;
	return true;
}

bool pp_power_off(void)
{
	if (!sb_is_power_off_supported()) return false;
	return sb_write_power_off_delay(1);
}

const char *pp_screenshot(void)
{
	static char saved[64];
	if (!lcd_screenshot("picopub", saved, sizeof saved)) return NULL;
	const char *s = strrchr(saved, '/');
	return s ? s + 1 : saved;
}

static void to_shell(void)
{
	lcd_clear_screen();
	if (!picocalc_shell_exit()) {
		lcd_set_font(&font_8x10);
		lcd_set_foreground(0xC618);
		const char *m = !picocalc_shell_card_present() ? "No SD card: switch off to leave."
			: "No shell on the card: switch off.";
		for (int i = 0; m[i]; i++) lcd_putc((uint8_t)(i + 4), 15, (uint8_t)m[i]);
		for (;;) tight_loop_contents();
	}
}

static bool is_book(const char *name)
{
	const char *dot = strrchr(name, '.');
	if (!dot) return false;
	return !strcasecmp(dot, ".epub") || !strcasecmp(dot, ".txt") || !strcasecmp(dot, ".htm") ||
		!strcasecmp(dot, ".html") || !strcasecmp(dot, ".xhtml");
}

/* the book named after "picopub" in the shell, if any */
static bool book_from_shell(char *path, int cap)
{
	static char text[PICOCALC_SHELL_ARGS_SIZE];
	FIL f;
	if (f_open(&f, PICOCALC_SHELL_ARGS_FILE, FA_READ) != FR_OK) return false;
	UINT n = 0;
	FRESULT r = f_read(&f, text, sizeof text, &n);
	f_close(&f);
	f_unlink(PICOCALC_SHELL_ARGS_FILE);
	picocalc_shell_args_t args;
	if (r != FR_OK || !picocalc_shell_args_parse(text, n, "picopub", &args) || args.argc < 1) return false;
	return picocalc_shell_args_path(&args, args.words, path, (size_t)cap);
}

int main(void)
{
	sb_init();
	lcd_init();
	lcd_set_font(&font_8x10);
	lcd_enable_cursor(false);
	lcd_clear_screen();
	fs_init();
	keyboard_init();
	keyboard_set_background_poll(true);

	static const picker_style_t style = {
		.title = "PicoPub", .filter = is_book, .noun = "book", .nouns = "books",
		.preview = reader_describe,
	};
	char dir[PICKER_PATH] = "/books", path[PICKER_PATH], start[PICKER_PATH] = "";
	FILINFO fi;
	if (f_stat(dir, &fi) != FR_OK) strcpy(dir, "/");

	bool have = book_from_shell(path, sizeof path) || reader_last(path, sizeof path);
	for (;;) {
		if (have) {
			reader_run(path);
			/* back in the list, on that book, in its folder */
			char *slash = strrchr(path, '/');
			if (slash) {
				snprintf(start, sizeof start, "%s", slash + 1);
				*slash = 0;
				snprintf(dir, sizeof dir, "%s", path[0] ? path : "/");
			}
		}
		int got = picker_run(&style, dir, start[0] ? start : NULL, path);
		have = got == PICKER_CHOSEN;
		if (!got) to_shell();
	}
}
