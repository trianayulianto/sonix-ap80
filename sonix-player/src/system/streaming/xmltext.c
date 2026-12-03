#include "xmltext.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ---------------------------------------------------------------------------
// finding markup
// ---------------------------------------------------------------------------

// The next '<' in [p, end) that opens markup, past any CDATA section: show
// notes carry HTML in CDATA, "<item>" and "</title>" included.
const char *xml_next_markup(const char *p, const char *end) {
	while (p && p < end) {
		const char *lt = memchr(p, '<', (size_t)(end - p));
		if (!lt) {
			return NULL;
		}
		if (end - lt >= 9 && strncmp(lt, "<![CDATA[", 9) == 0) {
			const char *stop = strstr(lt + 9, "]]>");
			if (!stop || stop >= end) {
				return NULL;
			}
			p = stop + 3;
			continue;
		}
		return lt;
	}
	return NULL;
}

// The next start tag `name` in [p, end): "<name" followed by '>', '/' or space,
// so "<title" does not match "<titles". NULL when there is none.
const char *xml_find_tag(const char *p, const char *end, const char *name) {
	size_t n = strlen(name);
	while (p && p < end) {
		const char *lt = xml_next_markup(p, end);
		if (!lt || lt + 1 + n >= end) {
			return NULL;
		}
		if (strncmp(lt + 1, name, n) == 0) {
			char c = lt[1 + n];
			if (c == '>' || c == '/' || isspace((unsigned char)c)) {
				return lt;
			}
		}
		p = lt + 1;
	}
	return NULL;
}

// The end tag "</name>" from p on, or NULL.
const char *xml_find_end(const char *p, const char *end, const char *name) {
	char close[64];
	int n = snprintf(close, sizeof(close), "</%s>", name);
	while (p && p < end) {
		const char *lt = xml_next_markup(p, end);
		if (!lt || lt + n > end) {
			return NULL;
		}
		if (strncmp(lt, close, (size_t)n) == 0) {
			return lt;
		}
		p = lt + 1;
	}
	return NULL;
}

// ---------------------------------------------------------------------------
// entities
// ---------------------------------------------------------------------------

// Turns the character references and the five named entities, plus a few that
// feeds use as if XML had them, into UTF-8, in place.
void xml_decode_entities(char *s) {
	static const struct {
		const char *name;
		const char *text;
	} NAMED[] = {
		{"amp", "&"},		{"lt", "<"},			{"gt", ">"},			 {"quot", "\""},
		{"apos", "'"},		{"nbsp", " "},			{"rsquo", "\xE2\x80\x99"}, {"lsquo", "\xE2\x80\x98"},
		{"rdquo", "\xE2\x80\x9D"}, {"ldquo", "\xE2\x80\x9C"}, {"ndash", "\xE2\x80\x93"}, {"mdash", "\xE2\x80\x94"},
		{"hellip", "\xE2\x80\xA6"},
	};
	char *w = s;
	for (char *r = s; *r;) {
		if (*r != '&') {
			*w++ = *r++;
			continue;
		}
		char *semi = strchr(r, ';');
		if (!semi || semi - r > 10) {
			*w++ = *r++;
			continue;
		}
		bool done = false;
		if (r[1] == '#') {
			unsigned long code = r[2] == 'x' || r[2] == 'X' ? strtoul(r + 3, NULL, 16) : strtoul(r + 2, NULL, 10);
			if (code > 0 && code < 0x110000) {
				if (code < 0x80) {
					*w++ = (char)code;
				} else if (code < 0x800) {
					*w++ = (char)(0xC0 | (code >> 6));
					*w++ = (char)(0x80 | (code & 0x3F));
				} else if (code < 0x10000) {
					*w++ = (char)(0xE0 | (code >> 12));
					*w++ = (char)(0x80 | ((code >> 6) & 0x3F));
					*w++ = (char)(0x80 | (code & 0x3F));
				} else {
					*w++ = (char)(0xF0 | (code >> 18));
					*w++ = (char)(0x80 | ((code >> 12) & 0x3F));
					*w++ = (char)(0x80 | ((code >> 6) & 0x3F));
					*w++ = (char)(0x80 | (code & 0x3F));
				}
				done = true;
			}
		} else {
			for (size_t i = 0; i < sizeof(NAMED) / sizeof(NAMED[0]) && !done; i++) {
				size_t n = strlen(NAMED[i].name);
				if ((size_t)(semi - r - 1) == n && strncmp(r + 1, NAMED[i].name, n) == 0) {
					for (const char *t = NAMED[i].text; *t;) {
						*w++ = *t++;
					}
					done = true;
				}
			}
		}
		if (done) {
			r = semi + 1;
		} else {
			*w++ = *r++;
		}
	}
	*w = '\0';
}

// ---------------------------------------------------------------------------
// attributes, the OPML way: case ignored, quoted or not, trimmed
// ---------------------------------------------------------------------------

static void put_utf8(unsigned long cp, char **at, const char *end) {
	char buf[4];
	size_t n;
	if (cp < 0x80) {
		buf[0] = (char)cp;
		n = 1;
	} else if (cp < 0x800) {
		buf[0] = (char)(0xC0 | (cp >> 6));
		buf[1] = (char)(0x80 | (cp & 0x3F));
		n = 2;
	} else if (cp < 0x10000) {
		buf[0] = (char)(0xE0 | (cp >> 12));
		buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
		buf[2] = (char)(0x80 | (cp & 0x3F));
		n = 3;
	} else if (cp < 0x110000) {
		buf[0] = (char)(0xF0 | (cp >> 18));
		buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
		buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
		buf[3] = (char)(0x80 | (cp & 0x3F));
		n = 4;
	} else {
		return;
	}
	if (*at + n >= end) {
		return;
	}
	memcpy(*at, buf, (size_t)n);
	*at += n;
}

// An attribute value from `from` to `to`, entities resolved, into `out`.
static void unescape(const char *from, const char *to, char *out, size_t size) {
	char *at = out;
	const char *end = out + size;
	while (from < to && at + 1 < end) {
		if (*from != '&') {
			*at++ = *from++;
			continue;
		}
		const char *semi = memchr(from, ';', (size_t)(to - from));
		if (!semi || semi - from > 10) {
			*at++ = *from++;
			continue;
		}
		size_t len = (size_t)(semi - from - 1);
		const char *name = from + 1;
		unsigned long cp = 0;
		bool known = true;
		if (len == 3 && strncmp(name, "amp", 3) == 0) {
			cp = '&';
		} else if (len == 2 && strncmp(name, "lt", 2) == 0) {
			cp = '<';
		} else if (len == 2 && strncmp(name, "gt", 2) == 0) {
			cp = '>';
		} else if (len == 4 && strncmp(name, "quot", 4) == 0) {
			cp = '"';
		} else if (len == 4 && strncmp(name, "apos", 4) == 0) {
			cp = '\'';
		} else if (len >= 2 && name[0] == '#') {
			char number[12];
			snprintf(number, sizeof(number), "%.*s", (int)len - 1, name + 1);
			if (number[0] == 'x' || number[0] == 'X') {
				cp = strtoul(number + 1, NULL, 16);
			} else {
				cp = strtoul(number, NULL, 10);
			}
			known = cp > 0;
		} else {
			known = false;
		}
		if (!known) {
			*at++ = *from++;
			continue;
		}
		put_utf8(cp, &at, end);
		from = semi + 1;
	}
	*at = '\0';

	// Leading and trailing white space, which a hand-edited file often has.
	char *start = out;
	while (*start && isspace((unsigned char)*start)) {
		start++;
	}
	if (start != out) {
		memmove(out, start, strlen(start) + 1);
	}
	size_t n = strlen(out);
	while (n > 0 && isspace((unsigned char)out[n - 1])) {
		out[--n] = '\0';
	}
}

bool xml_attribute(const char *tag, const char *tag_end, const char *want, char *out, size_t size) {
	size_t want_len = strlen(want);
	const char *p = tag;
	while (p < tag_end) {
		while (p < tag_end && (isspace((unsigned char)*p) || *p == '/')) {
			p++;
		}
		const char *name = p;
		while (p < tag_end && !isspace((unsigned char)*p) && *p != '=' && *p != '>' && *p != '/') {
			p++;
		}
		size_t name_len = (size_t)(p - name);
		while (p < tag_end && isspace((unsigned char)*p)) {
			p++;
		}
		if (p >= tag_end || *p != '=') {
			if (name_len == 0) {
				p++;
			}
			continue;
		}
		p++;
		while (p < tag_end && isspace((unsigned char)*p)) {
			p++;
		}
		const char *value;
		const char *value_end;
		if (p < tag_end && (*p == '"' || *p == '\'')) {
			char quote = *p++;
			value = p;
			while (p < tag_end && *p != quote) {
				p++;
			}
			value_end = p;
			if (p < tag_end) {
				p++;
			}
		} else {
			value = p;
			while (p < tag_end && !isspace((unsigned char)*p) && *p != '>') {
				p++;
			}
			value_end = p;
		}
		if (name_len == want_len && strncasecmp(name, want, want_len) == 0) {
			unescape(value, value_end, out, size);
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------
// HTML on a display line
// ---------------------------------------------------------------------------

// HTML tags go, and the common entities become their characters.
void xml_strip_html(char *text) {
	static const struct {
		const char *entity;
		char c;
	} ENTITIES[] = {{"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&#39;", '\''},
					{"&#039;", '\''}, {"&lt;", '<'}, {"&gt;", '>'},	 {"&nbsp;", ' '}};

	char *w = text;
	for (const char *r = text; *r;) {
		if (*r == '<' && (isalpha((unsigned char)r[1]) || r[1] == '/')) {
			const char *close = strchr(r, '>');
			if (close && close - r < 40) {
				*w++ = ' ';
				r = close + 1;
				continue;
			}
		}
		if (*r == '&') {
			bool done = false;
			for (size_t i = 0; i < sizeof(ENTITIES) / sizeof(ENTITIES[0]); i++) {
				size_t len = strlen(ENTITIES[i].entity);
				if (strncasecmp(r, ENTITIES[i].entity, len) == 0) {
					*w++ = ENTITIES[i].c;
					r += len;
					done = true;
					break;
				}
			}
			if (done) {
				continue;
			}
		}
		*w++ = *r++;
	}
	*w = '\0';
}
