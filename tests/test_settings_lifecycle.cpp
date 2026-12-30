/*
 * Settings signal ownership checks against a retained Xfconf sender.
 */

#include "support/gtk-fixture.h"
#include <cassert>
#include <cstdio>

#include <xfconf/xfconf.h>

#include "core/plugin.h"
#include "private-xfconf-fixture.h"
#include "settings-defaults.h"
#include "settings.h"
#include "support/xfconf-xml.h"
#include "support/assertions.h"
#include "support/temp-tree.h"
#include "launcher/command.h"
#include "search/search-action.h"
#include "presets/preset-io.h"
#include <cstring>
#include <memory>

using namespace WhiskerMenu;

namespace
{

using namespace meowmenu_test;

XfcePanelPlugin* make_host(int id)
{
	return XFCE_PANEL_PLUGIN(g_object_new(XFCE_TYPE_PANEL_PLUGIN,
			"name", "meowmenu", "display-name", "MeowMenu",
			"comment", "Settings startup", "unique-id", id, nullptr));
}

/* check_startup:
 * @id: distinct panel slot reused across both starts.
 * @file: historical XML, or null for a fresh or unmarked profile.
 *
 * Capture the seeded state before construction and compare both the live
 * settings and typed properties after each teardown, without reseeding.
 */
void check_startup(int id, const char* file)
{
	XfcePanelPlugin* host = make_host(id);
	const std::string base = xfce_panel_plugin_get_property_base(host);
	XfconfChannel* root = xfconf_channel_new(xfce_panel_get_channel_name());
	XfconfChannel* channel = xfconf_channel_new_with_property_base(
			xfce_panel_get_channel_name(), base.c_str());
	if (id == 9101)
		assert(xfconf_channel_set_string(root, base.c_str(), "meowmenu"));
	if (id == 9102)
	{
		assert(xfconf_channel_set_string(channel, "/layout-mode", "centered"));
		for (const char* key : { "/categories-opacity", "/apps-opacity",
				"/full-screen-opacity" })
			assert(xfconf_channel_set_int(channel, key, 73));
	}
	if (file)
	{
		assert(load_xfconf_fixture(root, file, base.c_str()));
		assert(xfconf_channel_get_int(channel, "/schema-version", 0) == (id == 9103 ? 11 : 13));
		assert(xfconf_channel_get_bool(channel, "/initialized", FALSE));
		if (id == 9103)
		{
			const char* recent[] = {"first.desktop", "second.desktop", nullptr};
			const char* terms[] = {"fox", "browser", nullptr};
			assert(xfconf_channel_set_string_list(channel, "/recent", recent));
			assert(xfconf_channel_set_string_list(channel, "/search/aliases/firefox.desktop/terms", terms));
			assert(xfconf_channel_set_string(channel, "/command-settings", "test-settings"));
			assert(xfconf_channel_set_bool(channel, "/show-command-settings", FALSE));
			assert(xfconf_channel_set_int(channel, "/search-actions", 1));
			assert(xfconf_channel_set_string(channel, "/search-actions/action-0/name", "Test"));
			assert(xfconf_channel_set_string(channel, "/search-actions/action-0/pattern", "!t"));
			assert(xfconf_channel_set_string(channel, "/search-actions/action-0/command", "test %u"));
			assert(xfconf_channel_set_bool(channel, "/search-actions/action-0/regex", FALSE));
		}
	}
	settle_private_xfconf();
	const auto favorites = string_array(channel, "/favorites");
	const auto recent = string_array(channel, "/recent");
	const auto durable = durable_snapshot(channel);
	if (file)
	{
		assert(favorites.size() == (id == 9104 ? 3 : 2));
		assert(recent.size() == (id == 9105 ? 1 : 2));
		assert(xfconf_channel_get_int(channel, "/search-actions", 0) == 1);
	}
	std::vector<std::string> first;
	for (int pass = 0; pass < 2; ++pass)
	{
		std::fprintf(stderr, "profile %d start %d\n", id, pass + 1);
		if (pass)
			host = make_host(id);
		assert(base == xfce_panel_plugin_get_property_base(host));
		// Xfconf can cancel a superseded intermediate schema write.
		// Check the final stored version on each startup below.
		std::unique_ptr<ExpectedMessageScope> migration;
		const std::string message = "Failed to set property \"xfce4-panel::"
				+ base + "/schema-version\": Operation was cancelled";
		if (!pass && id <= 9103)
			migration.reset(new ExpectedMessageScope(G_LOG_LEVEL_WARNING, message.c_str()));
		Plugin* plugin = new Plugin(host);
		settle_private_xfconf();
		Settings& settings = *plugin->get_settings();
		assert(settings.initialized);
		if (id <= 9101)
		{
			assert(settings.current_preset_id == "modern");
			assert(settings.menu_width == 590 && settings.corner_radius == 12);
		}
		else
			assert(settings.layout_mode == "centered");
		if (file)
		{
			assert(std::vector<std::string>(settings.favorites.begin(), settings.favorites.end()) == favorites);
			assert(std::vector<std::string>(settings.recent.begin(), settings.recent.end()) == recent);
			const auto& aliases = settings.get_aliases(favorites.front().c_str());
			const auto terms = "/search/aliases/" + favorites.front() + "/terms";
			assert(aliases.size() == 2 && aliases == string_array(channel, terms.c_str()));
			auto* command = settings.command[Settings::CommandSettings];
			g_autofree gchar* expected = xfconf_channel_get_string(channel,
					"/command-settings", nullptr);
			assert(!g_strcmp0(command->get(), expected));
			assert(command->get_shown() == (id == 9104));
			assert(settings.search_actions.size() == 1);
			auto* action = settings.search_actions[0];
			g_autofree gchar* stored = xfconf_channel_get_string(channel,
					"/search-actions/action-0/command", nullptr);
			assert(!g_strcmp0(action->get_command(), stored));
			const auto& presets = enumerate_user_presets(channel);
			assert(presets.size() == 1 && presets[0].values.at("corner-radius").i
					== (id == 9103 ? 11 : id == 9104 ? 9 : 13));
			if (id == 9104)
			{
				assert(settings.sidebar_position == "horizontal");
				assert(settings.menu_width == 613 && settings.menu_height == 517);
			}
			if (id == 9105)
				assert(settings.sidebar_position == "right");
		}
		g_signal_emit_by_name(host, "free-data");
		settle_private_xfconf();
		assert(xfconf_channel_get_bool(channel, "/initialized", FALSE));
		assert(xfconf_channel_get_int(channel, "/schema-version", 0) == SETTINGS_SCHEMA_VERSION);
		if (!file)
		{
			for (const char* key : { "/categories-opacity", "/apps-opacity",
					"/full-screen-opacity" })
				assert(!xfconf_channel_has_property(channel, key));
		}
		if (file)
			assert(durable_snapshot(channel) == durable);
		if (pass)
			assert(property_snapshot(channel) == first);
		else
			first = property_snapshot(channel);
	}
	g_object_unref(channel);
	g_object_unref(root);
}

/* check_presets:
 * @settings: live instance backed by a disposable panel channel.
 *
 * Start with non-default values for keys deliberately omitted by some
 * layouts, then exercise the user file conflict paths on the same channel.
 */
void check_presets(Settings& settings)
{
	TemporaryTree tree;
	assert(tree.valid());
	const auto files = enumerate_preset_files(MEOWMENU_TEST_PRESET_DIR, tree.root());
	assert(files.size() == PRESET_BUILTIN_COUNT);
	for (const auto& file : files)
	{
		for (const auto& fallback : BUILTIN_PRESETS)
		{
			if (fallback.id != file.id)
				continue;
			for (auto* seed : {&file, &fallback})
			{
				settings.grid_density = "compact";
				settings.transparent_grid = false;
				settings.menu_width = 644;
				settings.menu_height = 511;
				settle_private_xfconf();
				apply_preset(*seed, settings);
				settle_private_xfconf();
				assert(!compute_preset_diff(fallback, settings));
				assert(settings.grid_density == (file.id == "classic" ? "compact" : "medium"));
				assert(settings.transparent_grid == (file.id == "modern" || file.id == "fullscreen"));
				if (file.id == "fullscreen")
					assert(settings.menu_width == 644 && settings.menu_height == 511);
			}
		}
	}
	const auto uuid = save_current_as_user_preset("Literal & <layout>", settings);
	assert(!uuid.empty());
	settle_private_xfconf();
	assert(rename_user_preset(uuid, "Custom & <new>", settings));
	settle_private_xfconf();
	const auto* saved = find_preset_by_id(uuid);
	assert(saved && preset_name_for_display(*saved) == "Custom & <new>");
	const std::string path = tree.path("layout.meowpreset");
	assert(export_user_preset(uuid, path, settings));
	auto conflict = import_user_preset(path, settings);
	assert(conflict.status == ImportStatus::ConflictUser && conflict.conflict_uuid == uuid);
	assert(import_user_preset(path, settings, "Modern").status == ImportStatus::ConflictBuiltin);
	auto copy = import_user_preset(path, settings, "Copy");
	assert(copy.status == ImportStatus::Ok && copy.new_uuid != uuid);
	settle_private_xfconf();
	auto overwritten = import_user_preset(path, settings, "Replacement", copy.new_uuid);
	assert(overwritten.status == ImportStatus::Ok && overwritten.new_uuid == copy.new_uuid);
	assert(find_preset_by_id(copy.new_uuid)->display_name == "Replacement");
	for (auto fault : {std::make_pair("broken", ImportStatus::ParseError),
			std::make_pair("[Preset]\nName=Bad\n", ImportStatus::MissingSection),
			std::make_pair("[Preset]\nId=x\n[Settings]\nmenu-width=500\n", ImportStatus::MissingKey),
			std::make_pair("[Preset]\nName=Modern\n[Settings]\nunified-bar=true\n",
					ImportStatus::IncompatibleLayout)})
	{
		assert(tree.write("layout.meowpreset", fault.first));
		const auto result = import_user_preset(path, settings);
		assert(result.status == fault.second && !result.error_message.empty());
	}
	assert(tree.write("layout.meowpreset",
			"[Preset]\nName=Future\nSchemaVersion=99\n[Settings]\nmenu-opacity=73\nmenu-width=oops\n"));
	const auto future = import_user_preset(path, settings);
	assert(future.status == ImportStatus::Ok);
	const auto& values = find_preset_by_id(future.new_uuid)->values;
	assert(values.at("menu-opacity").i == 73 && !values.count("menu-width"));
	settle_private_xfconf();
}

/* check_loader_errors:
 *
 * Missing attributes and unavailable destinations must fail before startup.
 */
void check_loader_errors()
{
	TemporaryTree tree;
	assert(tree.write("bad.xml", "<property type=\"array\"/>"));
	GError* error = nullptr;
	assert(!load_xfconf_fixture(nullptr, tree.path("bad.xml").c_str(), nullptr, &error));
	assert(error && strstr(error->message, "name and type"));
	g_clear_error(&error);
	assert(!load_xfconf_fixture(nullptr, MEOWMENU_FIXTURES "/xfconf-0.8.0.xml", nullptr, &error));
	assert(error && strstr(error->message, "cannot write"));
	g_clear_error(&error);
}

}

static int run_test(int, char**)
{
	if (const int display = meowmenu_test::display_status("settings_lifecycle"))
		return display;

	check_loader_errors();
	check_startup(9100, nullptr);
	check_startup(9101, nullptr);
	check_startup(9102, nullptr);
	check_startup(9103, MEOWMENU_FIXTURES "/xfconf-0.8.0.xml");
	check_startup(9104, MEOWMENU_FIXTURES "/xfconf-1.0.0-rc2.xml");
	check_startup(9105, MEOWMENU_FIXTURES "/xfconf-affected-composition-reset.xml");

	XfcePanelPlugin* host = make_host(9007);
	assert(host);
	assert(xfconf_init(nullptr));
	seed_private_xfconf_profile(xfce_panel_get_channel_name(),
			xfce_panel_plugin_get_property_base(host), SETTINGS_SCHEMA_VERSION);
	Plugin* plugin = new Plugin(host);
	// This initialized, current-schema channel has no preset overrides.
	Settings& settings = *plugin->get_settings();
	assert(!settings.places_enabled && !settings.places_remember_last_mode);
	assert(settings.places_last_mode == "apps");
	assert(settings.places_max_items == 20);
	assert(settings.calculator_engine == "none");
	assert(settings.calculator_max_decimal_places == 4);
	assert(settings.calculator_result_font_size == -1);
	assert(settings.corner_radius == 0 && settings.panel_gap == 0);
	check_presets(settings);
	auto* channel = XFCONF_CHANNEL(g_object_ref(settings.channel));

	g_signal_emit_by_name(host, "free-data");

	GValue value = G_VALUE_INIT;
	g_value_init(&value, G_TYPE_INT);
	g_value_set_int(&value, 73);
	g_signal_emit_by_name(channel, "property-changed", "/menu-opacity", &value);
	g_value_unset(&value);
	g_object_unref(channel);

	std::printf("test_settings_lifecycle: ok\n");
	return 0;
}

int main(int argc, char** argv)
{
	return run_with_private_xfconf(argc, argv, &run_test, true);
}
