/* epub.c -- keeping an EPUB as a book.
 *
 * An EPUB is a zip file (read with miniz): META-INF/container.xml names the
 * package file (.opf), which lists the book's files and their order (the
 * spine), and names its table of contents -- an NCX file (EPUB 2) or a nav
 * page (EPUB 3).  Each file in the spine is XHTML, kept in turn by html.c;
 * each starts a new page. */
#include <stdlib.h>
#include <string.h>
#include "book.h"
#include "html.h"
#include "text.h"
#include "miniz.h"

#define ITEMS_MAX 2000

typedef struct {
	char *id, *href, *type, *props;
} item_t;

typedef struct {
	writer_t *w;
	mz_zip_archive zip;
	pf_t *src;
	item_t *items;
	int nitems;
	int *spine;		/* items, in reading order */
	int nspine;
	char **spine_path;	/* each one's path in the zip */
	/* the contents' targets: a spine number (or -1) and a fragment (or NULL) */
	int *toc_file;
	char **toc_frag;
	int ntoc;		/* entries added (the writer's numbers 0..ntoc-1) */
	int cur;		/* the spine file being kept */
} epub_t;

static size_t zip_read(void *opaque, mz_uint64 ofs, void *buf, size_t n)
{
	epub_t *e = opaque;
	if (!pf_seek(e->src, (uint32_t)ofs)) return 0;
	int got = pf_read(e->src, buf, (int)n);
	return got < 0 ? 0 : (size_t)got;
}

/* a file from the zip, with a 0 after it; NULL if it isn't there */
static char *load(epub_t *e, const char *path, size_t *len)
{
	int i = mz_zip_reader_locate_file(&e->zip, path, NULL, 0);
	if (i < 0) return NULL;
	size_t n;
	char *p = mz_zip_reader_extract_to_heap(&e->zip, (mz_uint)i, &n, 0);
	if (!p) return NULL;
	char *q = realloc(p, n + 1);
	if (!q) { free(p); return NULL; }
	q[n] = 0;
	if (len) *len = n;
	return q;
}

/* ---- a little XML ---- */

/* the next tag at or after *p: its inside (between < and >) copied to tag,
   with *p left after it; the text before it is from *text to the '<' */
static bool next_tag(const char **p, char *tag, int cap, const char **text, const char **text_end)
{
	const char *s = *p;
	for (;;) {
		const char *lt = strchr(s, '<');
		if (!lt) return false;
		if (text) { *text = s; *text_end = lt; }
		if (!strncmp(lt, "<!--", 4)) {
			const char *end = strstr(lt + 4, "-->");
			if (!end) return false;
			s = end + 3;
			if (text) continue;	/* text either side of a comment: keep only the later part */
			continue;
		}
		const char *q = lt + 1;
		char quote = 0;
		int n = 0;
		while (*q && (quote || *q != '>')) {
			if (quote) { if (*q == quote) quote = 0; }
			else if (*q == '"' || *q == '\'') quote = *q;
			if (n < cap - 1) tag[n++] = *q;
			q++;
		}
		if (!*q) return false;
		tag[n] = 0;
		*p = q + 1;
		return true;
	}
}

/* the tag's name without a namespace, lower-case; true if it's name, and
   *close says whether it's </name> */
static bool tag_is(const char *tag, const char *name, bool *close)
{
	bool c = tag[0] == '/';
	const char *t = tag + c;
	const char *end = t;
	while (*end && *end != ' ' && *end != '\t' && *end != '\n' && *end != '\r' && *end != '/') end++;
	const char *colon = memchr(t, ':', (size_t)(end - t));
	if (colon) t = colon + 1;
	size_t k = strlen(name);
	if ((size_t)(end - t) != k || strncasecmp(t, name, k)) return false;
	if (close) *close = c;
	return true;
}

/* an attribute's value (entities decoded), or NULL; malloc'd */
static char *attr_dup(const char *tag, const char *name)
{
	size_t k = strlen(name);
	const char *p = tag;
	while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;
	while (*p) {
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
		const char *n = p;
		while (*p && *p != '=' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' && *p != '/') p++;
		size_t nl = (size_t)(p - n);
		const char *colon = memchr(n, ':', nl);
		bool match = (nl == k && !strncasecmp(n, name, k)) ||
			(colon && (size_t)(n + nl - colon - 1) == k && !strncasecmp(colon + 1, name, k));
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
		if (*p != '=') { if (*p) p++; continue; }
		p++;
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
		char q = (*p == '"' || *p == '\'') ? *p++ : 0;
		const char *v = p;
		while (*p && (q ? *p != q : (*p != ' ' && *p != '\t' && *p != '\n'))) p++;
		if (match) {
			char *out = malloc((size_t)(p - v) + 1);
			if (!out) return NULL;
			int o = 0;
			for (const char *s = v; s < p; s++) {
				if (*s == '&') {
					const char *semi = memchr(s, ';', (size_t)(p - s));
					char ent[12];
					if (semi && semi - s - 1 < (int)sizeof ent) {
						memcpy(ent, s + 1, (size_t)(semi - s - 1));
						ent[semi - s - 1] = 0;
						unsigned cp = html_entity(ent);
						if (cp && cp < 128) { out[o++] = (char)cp; s = semi; continue; }
					}
				}
				out[o++] = *s;
			}
			out[o] = 0;
			return out;
		}
		if (q && *p) p++;
	}
	return NULL;
}

/* text between tags as UTF-8, entities decoded, tags inside left out */
static void text_utf8(const char *s, const char *end, char *out, int cap)
{
	int n = 0;
	while (s < end && n < cap - 4) {
		if (*s == '<') { while (s < end && *s != '>') s++; s++; continue; }
		if (*s == '&') {
			const char *semi = memchr(s, ';', (size_t)(end - s));
			char ent[12];
			if (semi && semi - s - 1 < (int)sizeof ent) {
				memcpy(ent, s + 1, (size_t)(semi - s - 1));
				ent[semi - s - 1] = 0;
				unsigned cp = html_entity(ent);
				if (cp) {
					if (cp < 0x80) out[n++] = (char)cp;
					else if (cp < 0x800) { out[n++] = (char)(0xC0 | cp >> 6); out[n++] = (char)(0x80 | (cp & 0x3F)); }
					else if (cp < 0x10000) { out[n++] = (char)(0xE0 | cp >> 12); out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[n++] = (char)(0x80 | (cp & 0x3F)); }
					s = semi + 1;
					continue;
				}
			}
		}
		out[n++] = *s++;
	}
	out[n] = 0;
}

/* ---- paths ---- */

/* href (relative to the folder of base) as a path in the zip, %xx
   decoded; any #fragment is cut off and returned in *frag (malloc'd) */
static char *resolve(const char *base, const char *href, char **frag)
{
	if (frag) *frag = NULL;
	size_t bl = 0;
	const char *slash = strrchr(base, '/');
	if (slash) bl = (size_t)(slash - base + 1);
	size_t hl = strlen(href);
	char *out = malloc(bl + hl + 1);
	if (!out) return NULL;
	memcpy(out, base, bl);
	size_t n = bl;
	for (size_t i = 0; i < hl; i++) {
		char c = href[i];
		if (c == '#') {
			if (frag && href[i + 1]) {
				*frag = malloc(hl - i);
				if (*frag) strcpy(*frag, href + i + 1);
			}
			break;
		}
		if (c == '%' && i + 2 < hl) {
			int v = 0;
			for (int k = 1; k <= 2; k++) {
				char h = href[i + k];
				v = v * 16 + (h >= '0' && h <= '9' ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : 0);
			}
			c = (char)v;
			i += 2;
		}
		out[n++] = c;
	}
	out[n] = 0;
	/* take out "./" and "dir/../" */
	char *r = out, *wp = out;
	while (*r) {
		if (!strncmp(r, "./", 2) && (r == out || r[-1] == '/')) { r += 2; continue; }
		if (!strncmp(r, "../", 3) && (r == out || r[-1] == '/')) {
			r += 3;
			if (wp > out) {
				wp--;			/* the '/' before */
				while (wp > out && wp[-1] != '/') wp--;
			}
			continue;
		}
		*wp++ = *r++;
	}
	*wp = 0;
	return out;
}

static int spine_index(epub_t *e, const char *path)
{
	for (int i = 0; i < e->nspine; i++)
		if (!strcmp(e->spine_path[i], path)) return i;
	return -1;
}

static void add_entry(epub_t *e, int level, const char *title, const char *base, const char *src)
{
	int i = w_toc_add(e->w, level, title);
	if (i < 0) return;
	char *frag;
	char *path = resolve(base, src, &frag);
	e->toc_file[i] = path ? spine_index(e, path) : -1;
	e->toc_frag[i] = frag;
	free(path);
	e->ntoc = i + 1;
}

/* ---- the table of contents ---- */

static void read_ncx(epub_t *e, const char *path)
{
	char *x = load(e, path, NULL);
	if (!x) return;
	const char *p = x, *text, *text_end;
	char tag[512];
	int depth = 0;
	char title[256] = "";
	bool in_label = false;
	while (next_tag(&p, tag, sizeof tag, &text, &text_end)) {
		bool close;
		if (tag_is(tag, "navPoint", &close)) {
			depth += close ? -1 : 1;
			title[0] = 0;
		} else if (tag_is(tag, "navLabel", &close)) {
			in_label = !close;
		} else if (tag_is(tag, "text", &close) && close && in_label) {
			text_utf8(text, text_end, title, sizeof title);
		} else if (tag_is(tag, "content", &close) && !close && depth > 0) {
			char *src = attr_dup(tag, "src");
			if (src && title[0]) add_entry(e, depth - 1, title, path, src);
			free(src);
			title[0] = 0;
		} else if (tag_is(tag, "pageList", &close) || tag_is(tag, "navList", &close)) {
			if (!close) break;	/* page numbers of the printed book: not contents */
		}
	}
	free(x);
}

static void read_nav(epub_t *e, const char *path)
{
	char *x = load(e, path, NULL);
	if (!x) return;
	const char *p = x, *text, *text_end;
	char tag[512];
	int depth = 0;
	bool in_toc = false;
	char *href = NULL;
	const char *a_start = NULL;
	while (next_tag(&p, tag, sizeof tag, &text, &text_end)) {
		bool close;
		if (tag_is(tag, "nav", &close)) {
			if (close) { if (in_toc) break; continue; }
			char *type = attr_dup(tag, "type");
			in_toc = type && strstr(type, "toc");
			free(type);
		} else if (!in_toc) {
			continue;
		} else if (tag_is(tag, "ol", &close)) {
			depth += close ? -1 : 1;
		} else if (tag_is(tag, "a", &close)) {
			if (!close) { free(href); href = attr_dup(tag, "href"); a_start = p; }
			else if (href && a_start) {
				char title[256];
				text_utf8(a_start, p - 4, title, sizeof title);	/* back over "</a>" */
				add_entry(e, depth > 0 ? depth - 1 : 0, title, path, href);
				free(href);
				href = NULL;
			}
		}
	}
	free(href);
	free(x);
}

/* ---- the book's files ---- */

static void on_id(void *ctx, const char *id)
{
	epub_t *e = ctx;
	for (int i = 0; i < e->ntoc; i++)
		if (e->toc_file[i] == e->cur && e->toc_frag[i] && !strcmp(e->toc_frag[i], id))
			w_mark(e->w, i);
}

static bool locked(epub_t *e)
{
	if (mz_zip_reader_locate_file(&e->zip, "META-INF/rights.xml", NULL, 0) >= 0) return true;
	char *x = load(e, "META-INF/encryption.xml", NULL);
	if (!x) return false;
	/* fonts are often scrambled, which doesn't matter here; anything else does */
	bool lock = false;
	const char *p = x;
	char tag[512];
	while (next_tag(&p, tag, sizeof tag, NULL, NULL)) {
		bool close;
		if (tag_is(tag, "CipherReference", &close) && !close) {
			char *uri = attr_dup(tag, "URI");
			if (uri) {
				size_t n = strlen(uri);
				const char *dot = strrchr(uri, '.');
				bool font = dot && (!strcasecmp(dot, ".ttf") || !strcasecmp(dot, ".otf") ||
					!strcasecmp(dot, ".woff") || !strcasecmp(dot, ".woff2"));
				if (n && !font) lock = true;
				free(uri);
			}
		}
	}
	free(x);
	return lock;
}

static void tidy(epub_t *e)
{
	for (int i = 0; i < e->nitems; i++) {
		free(e->items[i].id); free(e->items[i].href); free(e->items[i].type); free(e->items[i].props);
	}
	free(e->items);
	if (e->spine_path) for (int i = 0; i < e->nspine; i++) free(e->spine_path[i]);
	free(e->spine_path);
	free(e->spine);
	if (e->toc_frag) for (int i = 0; i < e->ntoc; i++) free(e->toc_frag[i]);
	free(e->toc_frag);
	free(e->toc_file);
	mz_zip_reader_end(&e->zip);
	free(e);
}

const char *conv_epub(writer_t *w, pf_t *src)
{
	epub_t *e = calloc(1, sizeof *e);
	if (!e) return "There isn't enough memory.";
	e->w = w;
	e->src = src;
	e->zip.m_pRead = zip_read;
	e->zip.m_pIO_opaque = e;
	if (!mz_zip_reader_init(&e->zip, pf_size(src), 0)) { free(e); return "This EPUB is damaged (it isn't a zip file)."; }
	const char *err = NULL;
	char *opf_path = NULL, *x = NULL;
	if (locked(e)) { err = "This book is locked (DRM), so it can't be read here."; goto out; }

	x = load(e, "META-INF/container.xml", NULL);
	if (!x) { err = "This EPUB is damaged (no container.xml)."; goto out; }
	const char *p = x;
	char tag[1024];
	while (!opf_path && next_tag(&p, tag, sizeof tag, NULL, NULL)) {
		bool close;
		if (tag_is(tag, "rootfile", &close) && !close) opf_path = attr_dup(tag, "full-path");
	}
	free(x);
	x = opf_path ? load(e, opf_path, NULL) : NULL;
	if (!x) { err = "This EPUB is damaged (no package file)."; goto out; }

	/* the package file: title, items, spine */
	e->items = calloc(ITEMS_MAX, sizeof *e->items);
	e->spine = calloc(ITEMS_MAX, sizeof *e->spine);
	if (!e->items || !e->spine) { err = "There isn't enough memory."; goto out; }
	char *toc_id = NULL;
	const char *text, *text_end;
	p = x;
	while (next_tag(&p, tag, sizeof tag, &text, &text_end)) {
		bool close;
		if (tag_is(tag, "title", &close) && close) {
			char t[256];
			text_utf8(text, text_end, t, sizeof t);
			w_title(w, t);
		} else if (tag_is(tag, "item", &close) && !close && e->nitems < ITEMS_MAX) {
			item_t *it = &e->items[e->nitems];
			it->id = attr_dup(tag, "id");
			it->href = attr_dup(tag, "href");
			it->type = attr_dup(tag, "media-type");
			it->props = attr_dup(tag, "properties");
			if (it->id && it->href) e->nitems++;
			else { free(it->id); free(it->href); free(it->type); free(it->props); }
		} else if (tag_is(tag, "spine", &close) && !close) {
			free(toc_id);
			toc_id = attr_dup(tag, "toc");
		} else if (tag_is(tag, "itemref", &close) && !close && e->nspine < ITEMS_MAX) {
			char *idref = attr_dup(tag, "idref");
			for (int i = 0; idref && i < e->nitems; i++)
				if (!strcmp(e->items[i].id, idref)) { e->spine[e->nspine++] = i; break; }
			free(idref);
		}
	}
	free(x);
	x = NULL;
	if (!e->nspine) { free(toc_id); err = "This EPUB has nothing in it to read."; goto out; }
	e->spine_path = calloc((size_t)e->nspine, sizeof *e->spine_path);
	e->toc_file = calloc(TOC_MAX, sizeof *e->toc_file);
	e->toc_frag = calloc(TOC_MAX, sizeof *e->toc_frag);
	if (!e->spine_path || !e->toc_file || !e->toc_frag) { free(toc_id); err = "There isn't enough memory."; goto out; }
	for (int i = 0; i < e->nspine; i++) {
		e->spine_path[i] = resolve(opf_path, e->items[e->spine[i]].href, NULL);
		if (!e->spine_path[i]) { free(toc_id); err = "There isn't enough memory."; goto out; }
	}

	/* the contents: the NCX if there is one, else the nav page */
	int ncx = -1, nav = -1;
	for (int i = 0; i < e->nitems; i++) {
		item_t *it = &e->items[i];
		if ((toc_id && !strcmp(it->id, toc_id)) || (ncx < 0 && it->type && !strcmp(it->type, "application/x-dtbncx+xml"))) ncx = i;
		if (it->props && strstr(it->props, "nav")) nav = i;
	}
	free(toc_id);
	if (ncx >= 0) {
		char *path = resolve(opf_path, e->items[ncx].href, NULL);
		if (path) { read_ncx(e, path); free(path); }
	}
	if (e->ntoc == 0 && nav >= 0) {
		char *path = resolve(opf_path, e->items[nav].href, NULL);
		if (path) { read_nav(e, path); free(path); }
	}

	/* the text, file by file */
	uint64_t total = 0, done = 0;
	int *index = calloc((size_t)e->nspine, sizeof *index);
	if (!index) { err = "There isn't enough memory."; goto out; }
	for (int i = 0; i < e->nspine; i++) {
		index[i] = mz_zip_reader_locate_file(&e->zip, e->spine_path[i], NULL, 0);
		mz_zip_archive_file_stat st;
		if (index[i] >= 0 && mz_zip_reader_file_stat(&e->zip, (mz_uint)index[i], &st)) total += st.m_uncomp_size;
	}
	uint8_t buf[2048];
	w_guess_headings(w, true);
	for (int i = 0; i < e->nspine && !err; i++) {
		if (index[i] < 0) continue;
		e->cur = i;
		w_page(w);
		w_plain(w);
		uint32_t start = w_text_len(w);
		for (int k = 0; k < e->ntoc; k++)
			if (e->toc_file[k] == i && !e->toc_frag[k]) w_mark(w, k);
		/* first, are its paragraphs really printed lines? */
		int line_len = 0;
		mz_zip_reader_extract_iter_state *it = mz_zip_reader_extract_iter_new(&e->zip, (mz_uint)index[i], 0);
		if (!it) continue;
		html_lines_t *lc = malloc(sizeof *lc);
		if (lc) {
			html_lines_start(lc);
			size_t k;
			while ((k = mz_zip_reader_extract_iter_read(it, buf, sizeof buf)) > 0) html_lines_feed(lc, buf, (int)k);
			line_len = html_line_length(lc);
			free(lc);
		}
		mz_zip_reader_extract_iter_free(it);
		it = mz_zip_reader_extract_iter_new(&e->zip, (mz_uint)index[i], 0);
		if (!it) continue;
		html_t *h = html_new(w, on_id, e);
		if (!h) { mz_zip_reader_extract_iter_free(it); err = "There isn't enough memory."; break; }
		html_unwrap(h, line_len);
		dec_t d;
		dec_start(&d, DEC_GUESS);
		size_t n;
		while ((n = mz_zip_reader_extract_iter_read(it, buf, sizeof buf)) > 0) {
			dec_bytes(&d, buf, (int)n, html_cp, h);
			done += n;
			w_progress(w, total ? (int)(done * 1000 / total) : 0);
		}
		html_end(h);
		mz_zip_reader_extract_iter_free(it);
		/* entries whose place in this file wasn't found: its start will do */
		for (int k = 0; k < e->ntoc; k++)
			if (e->toc_file[k] == i && e->toc_frag[k]) w_mark_at(w, k, start);
	}
	free(index);
out:
	free(x);
	free(opf_path);
	tidy(e);
	return err;
}
