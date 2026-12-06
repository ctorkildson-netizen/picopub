/* pp.h -- what the platform (the PicoCalc's main.c, or host/pphost.c)
 * gives the reader, beyond the files (pf.h) and pp_blit (layout.h). */
#ifndef PICOPUB_PP_H
#define PICOPUB_PP_H

#include <stdbool.h>
#include <stdint.h>

/* keys: printable ASCII as itself, and these */
enum {
	K_BS = 8, K_ENTER = 13, K_ESC = 27,
	K_UP = 0x100, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_PGUP, K_PGDN,
	K_SHOT,			/* Shift+F5: a screenshot */
	K_HELP,			/* F1 */
	K_NONE = -1		/* pp_key() timed out */
};

/* the next key, or K_NONE if none comes within ms (ms < 0: wait forever) */
int pp_key(int ms);
uint32_t pp_ms(void);		/* milliseconds since starting */
/* the time of day as "14:05" (or however the PicoCalc's set), or false
   if the time isn't known */
bool pp_clock(char out[8]);
/* today as "5 Dec 2026", or false if the date isn't known */
bool pp_date(char out[16]);
/* switch the PicoCalc off (after a second or two); false if its keyboard
   chip's firmware can't */
bool pp_power_off(void);
/* how charged the batteries are (0-100), and whether they're charging;
   false if that isn't known */
bool pp_battery(int *percent, bool *charging);
/* save the screen as a picture; its name, or NULL */
const char *pp_screenshot(void);

#endif
