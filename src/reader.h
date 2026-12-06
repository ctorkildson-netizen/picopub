/* reader.h -- reading a book: the pages, the contents, and the keys. */
#ifndef PICOPUB_READER_H
#define PICOPUB_READER_H

#include <stdbool.h>

#define LAST_PATH "/books/.picopub/last"

/* Read the book at path until Esc.  Returns 0 (Esc: back to the list).
   The place reached is kept, and the book is remembered as the last one
   read. */
int reader_run(const char *path);

/* the last book read, or false */
bool reader_last(char *path, int cap);

#endif
