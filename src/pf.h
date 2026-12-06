/* pf.h -- the few file calls PicoPub needs, so the same code runs on the
 * PicoCalc (FatFs, pf_fatfs.c) and on a PC (stdio, host/pf_host.c). */
#ifndef PICOPUB_PF_H
#define PICOPUB_PF_H

#include <stdbool.h>
#include <stdint.h>

typedef struct pf pf_t;

pf_t *pf_open(const char *path, bool write);	/* write: made new, empty */
int pf_read(pf_t *f, void *buf, int n);		/* bytes read; 0 at the end, -1 on error */
bool pf_write(pf_t *f, const void *buf, int n);
bool pf_seek(pf_t *f, uint32_t pos);
uint32_t pf_size(pf_t *f);
bool pf_close(pf_t *f);				/* false if writing failed */

bool pf_rename(const char *from, const char *to);	/* replaces to */
bool pf_remove(const char *path);
bool pf_mkdir(const char *path);		/* true if it's there afterwards */
/* the file's size and when it was last changed (any number that changes
   when the file does); false if there's no such file */
bool pf_stat(const char *path, uint32_t *size, uint32_t *stamp);

#endif
