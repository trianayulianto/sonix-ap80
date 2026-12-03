// Host test for the shared XML/HTML scanners: the find, entity, attribute and
// strip behaviour the RSS, OPML and radio readers depend on.

#include <stdio.h>
#include <string.h>

#include "src/system/streaming/xmltext.h"

static int failures;

#define CHECK(cond)                                                                                                    \
	do {                                                                                                           \
		if (!(cond)) {                                                                                         \
			printf("test_xmltext: FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
			failures++;                                                                                    \
		}                                                                                                      \
	} while (0)

int main(void) {
	const char *doc = "<rss><item><title>T</title><![CDATA[<item>x</item>]]></item></rss>";
	const char *end = doc + strlen(doc);

	const char *item = xml_find_tag(doc, end, "item");
	CHECK(item != NULL);
	CHECK(item == doc + 5);
	CHECK(xml_find_tag(doc, end, "ite") == NULL); // name must end at a boundary
	CHECK(xml_find_end(item, end, "item") != NULL);

	// A CDATA section is skipped when looking for real markup.
	const char *after_title = xml_find_end(item, end, "title");
	CHECK(after_title != NULL);
	// The <item> inside the CDATA is not markup: only the outer close remains.
	CHECK(xml_find_tag(after_title, end, "item") == NULL);
	CHECK(xml_find_end(after_title, end, "item") != NULL);

	char entities[] = "a &amp; b &#65;&#x42; &rsquo; &unknown;";
	xml_decode_entities(entities);
	CHECK(strcmp(entities, "a & b AB \xE2\x80\x99 &unknown;") == 0);

	char tag[] = "outline type=text xmlUrl=\"x?a=1&amp;b=2\" TEXT='Hello'";
	char value[64];
	CHECK(xml_attribute(tag, tag + strlen(tag), "XMLURL", value, sizeof(value)));
	CHECK(strcmp(value, "x?a=1&b=2") == 0);
	CHECK(xml_attribute(tag, tag + strlen(tag), "text", value, sizeof(value)));
	CHECK(strcmp(value, "Hello") == 0);
	CHECK(!xml_attribute(tag, tag + strlen(tag), "missing", value, sizeof(value)));

	char html[] = "<b>Rock</b> &amp; Roll&nbsp;&#39;n&#039;";
	xml_strip_html(html);
	CHECK(strcmp(html, " Rock  & Roll 'n'") == 0);

	if (failures) {
		return 1;
	}
	printf("test_xmltext: ok\n");
	return 0;
}
