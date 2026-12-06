/* pf_host.c -- pf.h on a PC: the card is a folder (PP_CARD, or ./card),
 * and "/books/x" is card/books/x. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "pf.h"

struct pf { FILE *f; bool err; };

static const char *real(const char *path, char *out)
{
	const char *card = getenv("PP_CARD");
	snprintf(out, 1024, "%s%s", card ? card : "card", path);
	return out;
}

pf_t *pf_open(const char *path, bool write)
{
	char r[1024];
	FILE *f = fopen(real(path, r), write ? "w+b" : "rb");
	if (!f) return NULL;
	pf_t *p = calloc(1, sizeof *p);
	p->f = f;
	return p;
}

int pf_read(pf_t *f, void *buf, int n)
{
	size_t got = fread(buf, 1, (size_t)n, f->f);
	return ferror(f->f) ? -1 : (int)got;
}

bool pf_write(pf_t *f, const void *buf, int n)
{
	if (fwrite(buf, 1, (size_t)n, f->f) != (size_t)n) f->err = true;
	return !f->err;
}

bool pf_seek(pf_t *f, uint32_t pos) { return fseek(f->f, (long)pos, SEEK_SET) == 0; }

uint32_t pf_size(pf_t *f)
{
	long at = ftell(f->f);
	fseek(f->f, 0, SEEK_END);
	long n = ftell(f->f);
	fseek(f->f, at, SEEK_SET);
	return (uint32_t)n;
}

bool pf_close(pf_t *f)
{
	bool ok = fclose(f->f) == 0 && !f->err;
	free(f);
	return ok;
}

bool pf_rename(const char *from, const char *to)
{
	char a[1024], b[1024];
	return rename(real(from, a), real(to, b)) == 0;
}

bool pf_remove(const char *path) { char r[1024]; return remove(real(path, r)) == 0; }

bool pf_mkdir(const char *path)
{
	char r[1024];
	struct stat st;
	mkdir(real(path, r), 0755);
	return stat(r, &st) == 0 && S_ISDIR(st.st_mode);
}

bool pf_stat(const char *path, uint32_t *size, uint32_t *stamp)
{
	char r[1024];
	struct stat st;
	if (stat(real(path, r), &st) != 0) return false;
	*size = (uint32_t)st.st_size;
	*stamp = (uint32_t)st.st_mtime;
	return true;
}
