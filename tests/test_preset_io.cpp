/* Production preset-file parser checks. */

#include "presets/preset-io.h"

#include <glib.h>
#include <glib/gstdio.h>

#include "support/temp-tree.h"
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
	GKeyFile* file = g_key_file_new();
	const std::string path = directory + "/" + expected.id + ".meowpreset";
	bool ok = g_key_file_load_from_file(file, path.c_str(), G_KEY_FILE_NONE, nullptr);
	gchar* id = g_key_file_get_string(file, "Preset", "Id", nullptr);
	gsize count = 0;
	gchar** keys = g_key_file_get_keys(file, "Settings", &count, nullptr);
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
	g_free(id);
	g_strfreev(keys);
	g_key_file_unref(file);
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
	for (const auto& expected : BUILTIN_PRESETS)
	{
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
	GKeyFile* file = g_key_file_new();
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
	g_key_file_unref(file);
}

void test_parser_accepts_supported_values()
{
	gchar* raw = g_dir_make_tmp("meow-preset-io-XXXXXX", nullptr);
	CHECK(raw != nullptr);
	if (!raw)
		return;
	const std::string dir(raw);
	const std::string path = dir + "/sample.meowpreset";
	const char contents[] =
		"[Preset]\nName=Sample\nSchemaVersion=99\n\n"
		"[Settings]\nmenu-opacity=60\nsidebar-position=left\n";
	CHECK(g_file_set_contents(path.c_str(), contents, -1, nullptr));
	const auto presets = enumerate_preset_files(dir, dir);
	CHECK(presets.size() == 1);
	if (!presets.empty())
	{
		CHECK(presets[0].id == "sample");
		CHECK(presets[0].display_name == "Sample");
		CHECK(presets[0].values.at("menu-opacity").i == 60);
	}
	g_remove(path.c_str());
	g_rmdir(dir.c_str());
	g_free(raw);
}

void test_parser_skips_invalid_and_deduplicates_user_files()
{
	gchar* system_raw = g_dir_make_tmp("meow-preset-system-XXXXXX", nullptr);
	gchar* user_raw = g_dir_make_tmp("meow-preset-user-XXXXXX", nullptr);
	CHECK(system_raw && user_raw);
	if (!system_raw || !user_raw)
	{
		g_free(system_raw);
		g_free(user_raw);
		return;
	}
	const std::string system(system_raw);
	const std::string user(user_raw);
	const char system_file[] =
		"[Preset]\nName=System\n\n[Settings]\nmenu-opacity=80\n";
	const char user_file[] =
		"[Preset]\nName=User\n\n[Settings]\nmenu-opacity=40\n";
	g_file_set_contents((system + "/same.meowpreset").c_str(),
			system_file, -1, nullptr);
	g_file_set_contents((user + "/same.meowpreset").c_str(),
			user_file, -1, nullptr);
	g_file_set_contents((system + "/broken.meowpreset").c_str(),
			"not a key file", -1, nullptr);
	const auto presets = enumerate_preset_files(system, user);
	CHECK(presets.size() == 1);
	if (!presets.empty())
		CHECK(presets[0].display_name == "User");
	for (const char* name : {"same.meowpreset", "broken.meowpreset"})
	{
		g_remove((system + "/" + name).c_str());
		g_remove((user + "/" + name).c_str());
	}
	g_rmdir(system.c_str());
	g_rmdir(user.c_str());
	g_free(system_raw);
	g_free(user_raw);
}

}

int main()
{
	test_packaged_presets();
	test_parser_accepts_supported_values();
	test_parser_skips_invalid_and_deduplicates_user_files();
	return failures == 0 ? 0 : 1;
}
