/* html.c -- see html.h. */
#include <stdlib.h>
#include <string.h>
#include "html.h"

enum { S_TEXT, S_TAG, S_ENTITY, S_COMMENT };

struct html {
	writer_t *w;
	void (*on_id)(void *, const char *);
	void *ctx;
	int state;
	char tag[1024];
	int nt;
	char quote;		/* inside a quoted attribute in a tag */
	char ent[12];
	int ne;
	int dashes;		/* a comment's closing "--" so far */
	int skip;		/* inside <head>: nothing shown */
	char raw[8];		/* inside <style> or <script>: the name that ends it */
	int pre;		/* inside <pre> */
	uint32_t last_pic;	/* the text's length after the last [illustration] */
	int unwrap;		/* a printed line's length, or 0: see html_unwrap */
	int p_len;		/* characters in the <p> in hand */
	bool joined;		/* the last <p> was a full line: carry on with this one */
};

void html_unwrap(html_t *h, int line_len) { h->unwrap = line_len; }

html_t *html_new(writer_t *w, void (*on_id)(void *, const char *), void *ctx)
{
	html_t *h = calloc(1, sizeof *h);
	if (!h) return NULL;
	h->w = w;
	h->on_id = on_id;
	h->ctx = ctx;
	h->last_pic = 0xFFFFFFFFu;
	return h;
}

/* ---- entities ---- */

/* Latin-1's names, 160 to 255 in order */
static const char *const latin1[96] = {
	"nbsp", "iexcl", "cent", "pound", "curren", "yen", "brvbar", "sect", "uml", "copy", "ordf",
	"laquo", "not", "shy", "reg", "macr", "deg", "plusmn", "sup2", "sup3", "acute", "micro",
	"para", "middot", "cedil", "sup1", "ordm", "raquo", "frac14", "frac12", "frac34", "iquest",
	"Agrave", "Aacute", "Acirc", "Atilde", "Auml", "Aring", "AElig", "Ccedil", "Egrave", "Eacute",
	"Ecirc", "Euml", "Igrave", "Iacute", "Icirc", "Iuml", "ETH", "Ntilde", "Ograve", "Oacute",
	"Ocirc", "Otilde", "Ouml", "times", "Oslash", "Ugrave", "Uacute", "Ucirc", "Uuml", "Yacute",
	"THORN", "szlig", "agrave", "aacute", "acirc", "atilde", "auml", "aring", "aelig", "ccedil",
	"egrave", "eacute", "ecirc", "euml", "igrave", "iacute", "icirc", "iuml", "eth", "ntilde",
	"ograve", "oacute", "ocirc", "otilde", "ouml", "divide", "oslash", "ugrave", "uacute",
	"ucirc", "uuml", "yacute", "thorn", "yuml",
};

static const struct { const char *name; uint16_t cp; } others[] = {
	{ "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
	{ "mdash", 0x2014 }, { "ndash", 0x2013 }, { "hellip", 0x2026 }, { "lsquo", 0x2018 },
	{ "rsquo", 0x2019 }, { "ldquo", 0x201C }, { "rdquo", 0x201D }, { "sbquo", 0x201A },
	{ "bdquo", 0x201E }, { "bull", 0x2022 }, { "dagger", 0x2020 }, { "Dagger", 0x2021 },
	{ "permil", 0x2030 }, { "lsaquo", 0x2039 }, { "rsaquo", 0x203A }, { "euro", 0x20AC },
	{ "trade", 0x2122 }, { "oelig", 0x0153 }, { "OElig", 0x0152 }, { "scaron", 0x0161 },
	{ "Scaron", 0x0160 }, { "Yuml", 0x0178 }, { "fnof", 0x0192 }, { "circ", 0x02C6 },
	{ "tilde", 0x02DC }, { "ensp", 0x2002 }, { "emsp", 0x2003 }, { "thinsp", 0x2009 },
	{ "zwnj", 0x200C }, { "zwj", 0x200D }, { "lrm", 0x200E }, { "rlm", 0x200F },
	{ "prime", 0x2032 }, { "Prime", 0x2033 }, { "minus", 0x2212 }, { "larr", 0x2190 },
	{ "rarr", 0x2192 }, { "le", 0x2264 }, { "ge", 0x2265 }, { "ne", 0x2260 }, { "infin", 0x221E },
};

unsigned html_entity(const char *name)
{
	if (name[0] == '#') {
		unsigned v = 0;
		bool hex = name[1] == 'x' || name[1] == 'X';
		const char *p = name + (hex ? 2 : 1);
		if (!*p) return 0;
		for (; *p; p++) {
			int d = *p >= '0' && *p <= '9' ? *p - '0' : hex && (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1;
			if (d < 0 || v > 0x10FFFF) return 0;
			v = v * (hex ? 16 : 10) + (unsigned)d;
		}
		if (v >= 0x80 && v < 0xA0) {		/* old pages mean Windows-1252 by these */
			extern const uint16_t cp1252_hi[32];
			v = cp1252_hi[v - 0x80];
		}
		return v;
	}
	for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++)
		if (!strcmp(name, others[i].name)) return others[i].cp;
	for (unsigned i = 0; i < 96; i++)
		if (!strcmp(name, latin1[i])) return 160 + i;
	return 0;
}

/* ---- tags ---- */

static bool is(const char *name, const char *const *list)
{
	for (; *list; list++) if (!strcmp(name, *list)) return true;
	return false;
}

static const char *const blocks[] = {
	"p", "div", "li", "dd", "dt", "blockquote", "section", "article", "tr", "td", "th",
	"caption", "figcaption", "center", "address", "aside", "header", "footer", "table",
	"ul", "ol", "dl", "figure", "body", "main", "hgroup", "nav", "form", NULL
};
static const char *const italics[] = { "i", "em", "cite", "dfn", "var", NULL };
static const char *const bolds[] = { "b", "strong", NULL };

/* the value of attribute name in a tag (lower-case name), copied to out */
static bool attr(const char *tag, const char *name, char *out, int cap)
{
	size_t k = strlen(name);
	const char *p = tag;
	while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') p++;	/* past the tag's name */
	while (*p) {
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
		const char *n = p;
		while (*p && *p != '=' && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' && *p != '/') p++;
		size_t nl = (size_t)(p - n);
		const char *colon = memchr(n, ':', nl);		/* epub:type, xml:id */
		bool match = (nl == k && !strncasecmp(n, name, k)) ||
			(colon && (size_t)(n + nl - colon - 1) == k && !strncasecmp(colon + 1, name, k));
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
		if (*p != '=') { if (*p) p++; continue; }
		p++;
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
		char q = (*p == '"' || *p == '\'') ? *p++ : 0;
		const char *v = p;
		while (*p && (q ? *p != q : (*p != ' ' && *p != '\t' && *p != '\n' && *p != '>'))) p++;
		if (match) {
			int n2 = (int)(p - v);
			if (n2 >= cap) n2 = cap - 1;
			memcpy(out, v, (size_t)n2);
			out[n2] = 0;
			return true;
		}
		if (q && *p) p++;
	}
	return false;
}

static void picture(html_t *h, const char *alt)
{
	writer_t *w = h->w;
	/* a single letter is a drop capital: it's the start of a word */
	if (alt[0] && !alt[1] && ((alt[0] | 32) >= 'a' && (alt[0] | 32) <= 'z')) { w_char(w, (unsigned char)alt[0]); return; }
	if (w_text_len(w) == h->last_pic) return;	/* one picture after another */
	w_para(w, 0);
	w_italic(w, true);
	for (const char *s = "[illustration]"; *s; s++) w_char(w, (unsigned char)*s);
	w_italic(w, false);
	w_para(w, 0);
	h->last_pic = w_text_len(w);
}

static void do_tag(html_t *h)
{
	writer_t *w = h->w;
	char *t = h->tag;
	t[h->nt] = 0;
	if (t[0] == '!' || t[0] == '?') return;		/* <!DOCTYPE>, <?xml?> */
	bool close = t[0] == '/';
	if (close) t++;
	int len = (int)strlen(t);
	bool self = len && t[len - 1] == '/';
	/* the name, lower-case, without a namespace */
	char name[16];
	int n = 0;
	const char *p = t;
	const char *colon = NULL;
	for (const char *q = t; *q && *q != ' ' && *q != '\t' && *q != '\n' && *q != '\r' && *q != '/'; q++)
		if (*q == ':') colon = q;
	if (colon) p = colon + 1;
	for (; *p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' && *p != '/' && n < 15; p++)
		name[n++] = (char)(*p >= 'A' && *p <= 'Z' ? *p + 32 : *p);
	name[n] = 0;

	if (h->raw[0]) {			/* only the end of <style> or <script> counts */
		if (close && !strcmp(name, h->raw)) h->raw[0] = 0;
		return;
	}
	if (!strcmp(name, "head")) { h->skip += close ? (h->skip > 0 ? -1 : 0) : (self ? 0 : 1); return; }
	if (!close && !self && (!strcmp(name, "style") || !strcmp(name, "script"))) { strcpy(h->raw, name); return; }
	if (h->skip) return;

	if (!close && h->on_id) {
		char id[128];
		if (attr(t, "id", id, sizeof id) || (!strcmp(name, "a") && attr(t, "name", id, sizeof id)))
			h->on_id(h->ctx, id);
	}
	if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
		int lv = name[1] - '0';
		w_para(w, close || self ? 0 : lv == 1 ? K_H1 : lv == 2 ? K_H2 : K_H3);
		return;
	}
	if (h->unwrap && !strcmp(name, "p") && !self) {
		if (!close) {			/* a line starts */
			if (!h->joined) w_para(w, 0);
			h->joined = false;
			h->p_len = 0;
		} else if (h->p_len * 4 >= h->unwrap * 3) {	/* a full line: the paragraph goes on */
			w_char(w, ' ');
			h->joined = true;
		} else w_para(w, 0);
		return;
	}
	if (is(name, blocks)) { h->joined = false; w_para(w, 0); return; }
	if (!strcmp(name, "br")) { if (!close) w_br(w); return; }
	if (!strcmp(name, "hr")) { if (!close) w_gap(w); return; }
	if (!strcmp(name, "pre")) { w_para(w, 0); h->pre += close ? -1 : 1; if (h->pre < 0) h->pre = 0; return; }
	if (is(name, italics)) { if (!self) w_italic(w, !close); return; }
	if (is(name, bolds)) { if (!self) w_bold(w, !close); return; }
	if (!close && (!strcmp(name, "img") || !strcmp(name, "image"))) {
		char alt[64] = "";
		attr(t, "alt", alt, sizeof alt);
		picture(h, alt);
	}
}

void html_cp(void *hv, unsigned cp)
{
	html_t *h = hv;
	switch (h->state) {
	case S_TEXT:
		if (cp == '<') { h->state = S_TAG; h->nt = 0; h->quote = 0; return; }
		if (h->skip || h->raw[0]) return;
		if (cp == '&') { h->state = S_ENTITY; h->ne = 0; return; }
		if (h->pre && cp == '\n') { w_br(h->w); return; }
		if (cp > ' ' && cp != 0xA0) h->p_len++;
		else if (h->p_len) h->p_len++;
		w_char(h->w, cp);
		return;
	case S_TAG:
		if (h->raw[0] && h->nt == 0 && cp != '/') {	/* a '<' inside a script */
			h->state = S_TEXT;
			html_cp(h, cp);
			return;
		}
		if (h->quote) { if (cp == (unsigned)h->quote) h->quote = 0; }
		else if (cp == '>') { h->state = S_TEXT; do_tag(h); return; }
		else if ((cp == '"' || cp == '\'') && h->nt && !(h->tag[0] == '!')) h->quote = (char)cp;
		if (h->nt < (int)sizeof h->tag - 1) h->tag[h->nt++] = cp < 128 ? (char)cp : '?';
		if (h->nt == 3 && !memcmp(h->tag, "!--", 3)) { h->state = S_COMMENT; h->dashes = 0; }
		return;
	case S_COMMENT:
		if (cp == '-') h->dashes++;
		else if (cp == '>' && h->dashes >= 2) h->state = S_TEXT;
		else h->dashes = 0;
		return;
	case S_ENTITY:
		if (cp == ';' || h->ne >= (int)sizeof h->ent - 1 || !(cp == '#' || (cp >= '0' && cp <= '9') || ((cp | 32) >= 'a' && (cp | 32) <= 'z'))) {
			h->ent[h->ne] = 0;
			unsigned v = cp == ';' ? html_entity(h->ent) : 0;
			h->state = S_TEXT;
			if (v) { w_char(h->w, v); return; }
			/* not an entity after all: the text as it was */
			w_char(h->w, '&');
			for (int i = 0; i < h->ne; i++) w_char(h->w, (unsigned char)h->ent[i]);
			if (cp == ';') w_char(h->w, ';'); else html_cp(h, cp);
			return;
		}
		h->ent[h->ne++] = (char)cp;
		return;
	}
}

void html_end(html_t *h)
{
	if (!h) return;
	w_para(h->w, 0);
	free(h);
}

/* ---- printed lines as paragraphs ---- */

void html_lines_start(html_lines_t *c) { memset(c, 0, sizeof *c); }

void html_lines_feed(html_lines_t *c, const uint8_t *p, int n)
{
	for (int i = 0; i < n; i++) {
		uint8_t b = p[i];
		if (c->state == 1) {			/* in a tag: its name's first letters */
			if (b == '>') {
				c->name[c->nn < 3 ? c->nn : 3] = 0;
				if (!strcmp(c->name, "p") || !strncmp(c->name, "p ", 2)) { c->in_p = true; c->len = 0; c->space = false; }
				else if (!strcmp(c->name, "/p")) {
					if (c->in_p) { c->hist[c->len < 127 ? c->len : 127]++; c->n++; }
					c->in_p = false;
				}
				c->state = 0;
			} else if (c->nn < 3) c->name[c->nn++] = (char)(b >= 'A' && b <= 'Z' ? b + 32 : (b == '\t' || b == '\n' || b == '\r' ? ' ' : b));
			else if (c->nn == 3) { c->name[3] = 0; c->nn = 4; }
			continue;
		}
		if (c->state == 2) { if (b == ';') c->state = 0; continue; }	/* an entity: one character */
		if (b == '<') { c->state = 1; c->nn = 0; continue; }
		if (!c->in_p) continue;
		if (b == '&') { c->state = 2; c->len++; continue; }
		if (b == ' ' || b == '\t' || b == '\n' || b == '\r') { if (c->len && !c->space) { c->len++; c->space = true; } continue; }
		if ((b & 0xC0) != 0x80) { c->len++; c->space = false; }
	}
}

int html_line_length(const html_lines_t *c)
{
	/* most paragraphs between 40 and 100 characters, and plenty of them */
	if (c->n < 40) return 0;
	int lines = 0, nonempty = c->n - c->hist[0] - c->hist[1];
	for (int i = 40; i <= 100; i++) lines += c->hist[i];
	if (nonempty <= 0 || lines * 10 < nonempty * 7) return 0;
	/* the typical full line: the length 80% of lines are no longer than */
	int seen = 0;
	for (int i = 2; i < 128; i++) {
		seen += c->hist[i];
		if (seen * 10 >= nonempty * 8) return i;
	}
	return 0;
}
