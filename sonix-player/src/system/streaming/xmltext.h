#ifndef XMLTEXT_H
#define XMLTEXT_H

#include <stdbool.h>
#include <stddef.h>

// The scanning helpers the RSS, OPML and radio pages share: find the next
// markup outside CDATA, find a start/end tag by name, decode entities, read an
// attribute, and strip HTML from a display string.
//
// Not an XML parser: the elements these feeds are read for are found by name,
// which is all RSS asks for and what survives the feeds found in the wild.

const char *xml_next_markup(const char *p, const char *end);
const char *xml_find_tag(const char *p, const char *end, const char *name);
const char *xml_find_end(const char *p, const char *end, const char *name);

// Character references and the common named entities, into UTF-8, in place.
void xml_decode_entities(char *s);

// The value of attribute `want` inside the tag text [tag, tag_end), case
// ignored in the name. False when the tag does not have it.
bool xml_attribute(const char *tag, const char *tag_end, const char *want, char *out, size_t size);

// HTML tags go, and the common entities become their characters. Case ignored
// in the entities, as the radio directory writes them both ways.
void xml_strip_html(char *text);

#endif /* XMLTEXT_H */
