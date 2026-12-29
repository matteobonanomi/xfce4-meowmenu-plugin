/* Production preset-file parser checks. */

#include "presets/preset-io.h"

#include <glib.h>
#include <glib/gstdio.h>

#include "support/temp-tree.h"
#include "ui/properties/preset-sync.h"
#include <set>
#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace WhiskerMenu;

namespace
{

int failures = 0;

#define CHECK(value) do { \
	if (!(value)) { \
		std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #value); \
		++failures; \
	} \
} while (0)

/* matches_seed:
 * @directory: private copy or packaged source directory.
 * @actual: result from the production file reader.
 * @expected: compiled fallback with the same ID.
 *
 * Inspect raw keys too because the reader discards unknown settings.
 */
bool matches_seed(const std::string& directory, const LayoutPreset& actual,
		const LayoutPreset& expected)
{
	g_autoptr(GKeyFile) file = g_key_file_new();
	const std::string path = directory + "/" + expected.id + ".meowpreset";
	bool ok = g_key_file_load_from_file(file, path.c_str(), G_KEY_FILE_NONE, nullptr);
	g_autofree gchar* id = g_key_file_get_string(file, "Preset", "Id", nullptr);
	gsize count = 0;
	g_auto(GStrv) keys = g_key_file_get_keys(file, "Settings", &count, nullptr);
	ok &= id && expected.id == id && actual.id == expected.id
			&& actual.name == expected.name && actual.display_name == expected.display_name
			&& actual.description == expected.description && actual.is_builtin
			&& actual.identity_localizable && count == expected.values.size()
			&& actual.values.size() == count;
	for (const auto& pair : expected.values)
	{
		auto found = actual.values.find(pair.first);
		const auto& value = pair.second;
		if (!g_key_file_has_key(file, "Settings", pair.first.c_str(), nullptr)
				|| found == actual.values.end() || found->second.kind != value.kind
				|| (value.kind == PresetValue::Bool && value.b != found->second.b)
				|| (value.kind == PresetValue::Int && value.i != found->second.i)
				|| (value.kind == PresetValue::Str && value.s != found->second.s))
		{
			std::fprintf(stderr, "%s: mismatched %s\n", path.c_str(), pair.first.c_str());
			ok = false;
		}
	}
	return ok;
}

/* test_packaged_presets:
 *
 * Use an empty overlay and mutate only disposable copies. A parser that
 * silently drops a new key must still fail the inventory comparison.
 */
void test_packaged_presets()
{
	meowmenu_test::TemporaryTree scratch;
	CHECK(scratch.valid() && scratch.mkdir("overlay"));
	const auto seeds = enumerate_preset_files(MEOWMENU_TEST_PRESET_DIR, scratch.path("overlay"));
	CHECK(seeds.size() == PRESET_BUILTIN_COUNT);
	std::set<std::string> keys;
	for (const auto& control : preset_sync_descriptors())
	{
		CHECK(control.key);
		if (control.key)
			CHECK(keys.insert(control.key).second);
	}
	for (const auto& key : governed_keys())
		CHECK(keys.count(key));

	for (const auto& expected : BUILTIN_PRESETS)
	{
		CHECK(expected.is_builtin && !expected.name.empty());
		CHECK(!expected.values.empty());
		for (const auto& key : governed_keys())
			CHECK(expected.values.count(key));
		auto it = std::find_if(seeds.begin(), seeds.end(),
				[&](const LayoutPreset& p) { return p.id == expected.id; });
		CHECK(it != seeds.end());
		if (it == seeds.end())
			continue;
		if (!matches_seed(MEOWMENU_TEST_PRESET_DIR, *it, expected))
		{
			std::fprintf(stderr, "packaged preset %s\n", expected.id.c_str());
			++failures;
		}
	}
	g_autoptr(GKeyFile) file = g_key_file_new();
	CHECK(g_key_file_load_from_file(file, MEOWMENU_TEST_PRESET_DIR "/modern.meowpreset",
			G_KEY_FILE_NONE, nullptr));
	for (int fault = 0; fault < 3; ++fault)
	{
		if (!fault)
			g_key_file_set_boolean(file, "Settings", "menu-width", TRUE);
		else if (fault == 1)
			CHECK(g_key_file_remove_key(file, "Settings", "menu-width", nullptr));
		else
		{
			g_key_file_set_integer(file, "Settings", "menu-width", 590);
			g_key_file_set_boolean(file, "Settings", "unknown", TRUE);
		}
		CHECK(g_key_file_save_to_file(file, scratch.path("modern.meowpreset").c_str(), nullptr));
		auto altered = enumerate_preset_files(scratch.root(), scratch.path("overlay"));
		CHECK(altered.size() == 1 && !matches_seed(scratch.root(), altered.front(),
				BUILTIN_PRESETS[PRESET_MODERN]));
	}
}

void test_parser_accepts_supported_values()
{
	meowmenu_test::TemporaryTree tree;
	const char contents[] =
		"[Preset]\nName=Sample\nSchemaVersion=99\n\n"
		"[Settings]\nmenu-opacity=60\nsidebar-position=left\n";
	CHECK(tree.valid() && tree.write("sample.meowpreset", contents));
	const auto presets = enumerate_preset_files(tree.root(), tree.root());
	CHECK(presets.size() == 1);
	if (!presets.empty())
	{
		CHECK(presets[0].id == "sample");
		CHECK(presets[0].display_name == "Sample");
		CHECK(presets[0].values.at("menu-opacity").i == 60);
	}
}

void test_parser_skips_invalid_and_deduplicates_user_files()
{
	meowmenu_test::TemporaryTree system, user;
	CHECK(system.valid() && user.valid());
	const char system_file[] =
		"[Preset]\nName=System\n\n[Settings]\nmenu-opacity=80\n";
	const char user_file[] =
		"[Preset]\nName=User\n\n[Settings]\nmenu-opacity=40\n";
	CHECK(system.write("same.meowpreset", system_file));
	CHECK(user.write("same.meowpreset", user_file));
	CHECK(system.write("broken.meowpreset", "not a key file"));
	const auto presets = enumerate_preset_files(system.root(), user.root());
	CHECK(presets.size() == 1);
	if (!presets.empty())
		CHECK(presets[0].display_name == "User");
}

}

int main()
{
	test_packaged_presets();
	test_parser_accepts_supported_values();
	test_parser_skips_invalid_and_deduplicates_user_files();
	return failures == 0 ? 0 : 1;
}
