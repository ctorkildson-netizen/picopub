/* pf_fatfs.c -- pf.h on the PicoCalc: the SD card through FatFs. */
#include <stdlib.h>
#include "ff.h"
#include "pf.h"

struct pf { FIL f; bool err; };

pf_t *pf_open(const char *path, bool write)
{
	pf_t *p = calloc(1, sizeof *p);
	if (!p) return NULL;
	if (f_open(&p->f, path, write ? (FA_READ | FA_WRITE | FA_CREATE_ALWAYS) : FA_READ) != FR_OK) {
		free(p);
		return NULL;
	}
	return p;
}

int pf_read(pf_t *f, void *buf, int n)
{
	UINT got = 0;
	return f_read(&f->f, buf, (UINT)n, &got) == FR_OK ? (int)got : -1;
}

bool pf_write(pf_t *f, const void *buf, int n)
{
	UINT done = 0;
	if (f_write(&f->f, buf, (UINT)n, &done) != FR_OK || done != (UINT)n) f->err = true;
	return !f->err;
}

bool pf_seek(pf_t *f, uint32_t pos) { return f_lseek(&f->f, pos) == FR_OK; }
uint32_t pf_size(pf_t *f) { return (uint32_t)f_size(&f->f); }

bool pf_close(pf_t *f)
{
	bool ok = f_close(&f->f) == FR_OK && !f->err;
	free(f);
	return ok;
}

bool pf_rename(const char *from, const char *to)
{
	f_unlink(to);
	return f_rename(from, to) == FR_OK;
}

bool pf_remove(const char *path) { return f_unlink(path) == FR_OK; }

bool pf_mkdir(const char *path)
{
	FRESULT r = f_mkdir(path);
	return r == FR_OK || r == FR_EXIST;
}

bool pf_stat(const char *path, uint32_t *size, uint32_t *stamp)
{
	FILINFO fi;
	if (f_stat(path, &fi) != FR_OK) return false;
	*size = (uint32_t)fi.fsize;
	*stamp = (uint32_t)fi.fdate << 16 | fi.ftime;
	return true;
}
