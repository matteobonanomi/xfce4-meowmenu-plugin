/*
 * Production-linked characterization of Settings notification fan-out.
 */

#include "support/gtk-fixture.h"
#include <cassert>
#include <cmath>
#include <initializer_list>
#include <cstdio>

#include <xfconf/xfconf.h>

#include "core/plugin.h"
#include "core/window.h"
#include "private-xfconf-fixture.h"
#include "settings-dialog.h"
#include "settings.h"
#include "settings-bindings.h"

using namespace WhiskerMenu;

namespace
{

struct PropertyCount
{
	const char* property;
	unsigned int count;
};

// Descend in container order and release each child list on early return.
GtkSpinButton* find_spin_with_value(GtkWidget* widget, double value)
{
	if (GTK_IS_SPIN_BUTTON(widget))
	{
		auto* spin = GTK_SPIN_BUTTON(widget);
		if (std::fabs(gtk_spin_button_get_value(spin) - value) < 0.1)
			return spin;
	}
	if (!GTK_IS_CONTAINER(widget))
		return nullptr;
	auto* container = GTK_CONTAINER(widget);
	g_autoptr(GList) children = gtk_container_get_children(container);
	for (GList* child = children; child; child = child->next)
		if (auto* match = find_spin_with_value(GTK_WIDGET(child->data), value))
			return match;
	return nullptr;
}

void drain_ready_sources()
{
	while (g_main_context_iteration(nullptr, FALSE))
	{
	}
}

}

static int run_test(int, char**)
{
	if (const int display = meowmenu_test::display_status("settings_dispatch"))
		return display;

	auto* host = XFCE_PANEL_PLUGIN(g_object_new(XFCE_TYPE_PANEL_PLUGIN,
			"name", "meowmenu", "display-name", "MeowMenu",
			"comment", "Settings dispatch test host", "unique-id", 9009, nullptr));
	assert(host);
	assert(xfconf_init(nullptr));
	auto* seed = xfconf_channel_new_with_property_base(
			xfce_panel_get_channel_name(), xfce_panel_plugin_get_property_base(host));
	assert(seed);
	assert(xfconf_channel_set_bool(seed, "/initialized", true));
	assert(xfconf_channel_set_int(seed, "/schema-version", 13));
	g_object_unref(seed);

	// Reject malformed paths before indexing the action list.
	using Field = SearchActionPropertyField;
	int index = -1;
	Field field = Field::Invalid;
	auto parse = [&](const char* path)
	{
		return parse_search_action_property(path, 2, &index, &field);
	};
	assert(parse("/search-actions/action-1/command"));
	assert(index == 1 && field == Field::Command);
	assert(parse("/search-actions/action-0/regex"));
	assert(index == 0 && field == Field::Regex);
	for (const char* path : {"/search-actions/action--1/name",
			"/search-actions/action-9/name", "/search-actions/action-0/unknown"})
	{
		index = 99;
		field = Field::Name;
		assert(parse(path));
		assert(index == -1 && field == Field::Invalid);
	}
	assert(!parse("/search-actions/action-0/name/trailing"));

	auto* plugin = new Plugin(host);
	auto* settings = plugin->get_settings();
	auto* dialog = new SettingsDialog(settings, plugin);

	PropertyCount observed = { "/button-title", 0 };
	gulong observer = g_signal_connect(settings->channel, "property-changed",
			G_CALLBACK(+[](XfconfChannel*, const gchar* property,
					const GValue*, gpointer data)
			{
				auto* state = static_cast<PropertyCount*>(data);
				if (g_strcmp0(property, state->property) == 0)
					++state->count;
			}), &observed);

	// External writes reach Settings before observers. Live button editing
	// follows a separate transaction through Plugin::set_button_title().
	assert(xfconf_channel_set_string(settings->channel, observed.property,
			"Dispatch title"));
	assert(observed.count == 1);
	assert(settings->button_title == "Dispatch title");

	// The dialog's independent size subscription still observes local writes
	// while Settings blocks its own property handler.
	auto* width = find_spin_with_value(dialog->get_widget(), settings->menu_width);
	assert(width);
	observed = { "/menu-width", 0 };
	gtk_spin_button_set_value(width, 612.0);
	assert(observed.count == 1);
	assert(settings->menu_width == 612);
	assert(gtk_spin_button_get_value_as_int(width) == 612);

	// Both coupled-setting repairs remain part of every external notification.
	assert(xfconf_channel_set_bool(settings->channel, "/category-show-name", false));
	settle_private_xfconf();
	assert(xfconf_channel_set_int(settings->channel,
			"/category-icon-size", IconSize::NONE));
	settle_private_xfconf();
	assert(settings->category_show_name);
	assert(xfconf_channel_set_int(settings->channel, "/recent-items-max", 0));
	settle_private_xfconf();
	assert(xfconf_channel_set_int(settings->channel,
			"/default-category", Settings::CategoryRecent));
	settle_private_xfconf();
	assert(settings->default_category == Settings::CategoryFavorites);

	// Places and style adapters share the notification stream.
	assert(xfconf_channel_set_bool(settings->channel, "/places/enabled", true));
	assert(settings->places_enabled);
	assert(xfconf_channel_set_int(settings->channel, "/menu-opacity", 77));
	assert(settings->menu_opacity == 77);
	assert(xfconf_channel_set_int(settings->channel, "/corner-radius", 9));
	assert(settings->corner_radius == 9);

	// The idle refresh must accept more work after coalescing requests.
	plugin->get_window()->refresh_layout();
	plugin->get_window()->refresh_layout();
	drain_ready_sources();
	plugin->get_window()->refresh_layout();
	drain_ready_sources();

	g_signal_handler_disconnect(settings->channel, observer);
	delete dialog;
	auto* persisted = xfconf_channel_get_properties(settings->channel, nullptr);
	g_clear_pointer(&persisted, g_hash_table_destroy);
	settle_private_xfconf();
	g_signal_emit_by_name(host, "free-data");
	std::printf("test_settings_dispatch: ok\n");
	return 0;
}

int main(int argc, char** argv)
{
	return run_with_private_xfconf(argc, argv, &run_test, true);
}
