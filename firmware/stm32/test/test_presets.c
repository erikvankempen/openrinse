#include <string.h>

#include "test.h"
#include "presets.h"

TEST(presets_codec)
{
	struct presets p, d;
	char buf[PRESETS_BUF_MAX + 1];

	presets_clear(&p);
	CHECK_EQ(p.count, 0);
	CHECK(presets_encode(&p, buf, sizeof(buf)));
	CHECK(!strcmp(buf, ""));
	CHECK(presets_decode("", &d));
	CHECK_EQ(d.count, 0);

	CHECK_EQ(presets_upsert(&p, -1, "Glaswerk", 40, 50), 0);
	CHECK_EQ(presets_upsert(&p, -1, "Baby", 60, 70), 1);
	CHECK(presets_encode(&p, buf, sizeof(buf)));
	CHECK(!strcmp(buf, "40,50,Glaswerk;60,70,Baby"));
	CHECK(presets_decode(buf, &d));
	CHECK_EQ(d.count, 2);
	CHECK(!strcmp(d.p[0].name, "Glaswerk"));
	CHECK_EQ(d.p[0].minutes, 40);
	CHECK_EQ(d.p[1].temp_c, 70);

	CHECK_EQ(presets_upsert(&p, 0, "  Groot  ", 50, 60), 0);
	CHECK(!strcmp(p.p[0].name, "Groot"));
	CHECK_EQ(presets_upsert(&p, 5, "Bad", 40, 50), -1);
	CHECK(presets_delete(&p, 0));
	CHECK_EQ(p.count, 1);
	CHECK(!strcmp(p.p[0].name, "Baby"));
	CHECK(!presets_delete(&p, 3));
}

TEST(presets_validation)
{
	struct presets p;
	char out[PRESET_NAME_MAX + 1];

	presets_clear(&p);
	CHECK_EQ(presets_upsert(&p, -1, "", 40, 50), -1);
	CHECK_EQ(presets_upsert(&p, -1, "Bad;Name", 40, 50), -1);
	CHECK_EQ(presets_upsert(&p, -1, "Bad,Name", 40, 50), -1);
	CHECK_EQ(presets_upsert(&p, -1, "Bad\nName", 40, 50), -1);
	CHECK_EQ(presets_upsert(&p, -1, "ThisNameIsWayTooLong", 40, 50), -1);
	CHECK_EQ(presets_upsert(&p, -1, "Emoji😀", 40, 50), -1);
	CHECK_EQ(presets_upsert(&p, -1, "Ok", 99, 50), -1);
	CHECK(preset_name_clean("Café", out));
	CHECK(!strcmp(out, "Café"));
	CHECK(presets_upsert(&p, -1, "Café", 40, 50) == 0);
	for (int i = 0; i < 5; i++)
		CHECK(presets_upsert(&p, -1, "Extra", 40, 50) == i + 1);
	CHECK_EQ(p.count, PRESET_MAX);
	CHECK_EQ(presets_upsert(&p, -1, "OneMore", 40, 50), -1);
	CHECK(!presets_decode("bad", &p));
	CHECK_EQ(p.count, 0);
	CHECK(!presets_decode("40,50,Name;broken", &p));
}
