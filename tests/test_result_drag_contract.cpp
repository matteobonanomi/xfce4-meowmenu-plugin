/*
 * Exact in-process drag target checks for application and Places results.
 */

#include "support/gtk-fixture.h"
#include <cassert>
#include <cstdio>
#include <cstring>

#include "core/plugin.h"
#include "launcher/applications-page.h"
#include "launcher/launcher.h"
#include "places/favourites-section.h"
#include "places/places-item.h"
#include "settings.h"
#include "support/glib-main-loop.h"
#include "core/window.h"
#include "launcher/favorites-page.h"
#include "launcher/page.h"
#include "places/places-page.h"
#include "private-xfconf-fixture.h"
#include "settings-defaults.h"
#include "ui/launcher-view.h"

using namespace WhiskerMenu;

static int finished = -1;

extern "C" void __wrap_gtk_drag_finish(GdkDragContext*, gboolean, gboolean, guint);

extern "C" void __wrap_gtk_drag_finish(GdkDragContext*, gboolean success,
		gboolean remove, guint)
{
	assert(finished == -1 && !remove);
	finished = success;
}

namespace
{

/* exercise_drop:
 * @window: mapped launcher with both favorite targets available.
 * @places: select the URI source instead of an application ID.
 *
 * GTK owns the opaque selection buffer. Use a private selection to carry
 * the real source payload into both the matching and the wrong receiver.
 */
void exercise_drop(Window* window, bool places)
{
	auto* apps = window->get_applications();
	auto* page = window->get_places();
	auto* section = page->get_favourites_section();
	window->switch_mode(places);
	const char* id = "meow-drop.desktop";
	auto* launcher = apps->find(id);
	assert(launcher);
	GFile* file = launcher->get_file();
	PlacesItem item(file);
	g_object_unref(file);
	const char* target = places ? WHISKERMENU_PLACES_FAVOURITE_DND_TARGET
			: WHISKERMENU_APPLICATION_FAVOURITE_DND_TARGET;
	const guint info = places ? WHISKERMENU_PLACES_FAVOURITE_DND_INFO
			: WHISKERMENU_APPLICATION_FAVOURITE_DND_INFO;
	GtkTargetEntry entry{const_cast<char*>(target), 0, info};
	const std::string selection = "MEOWMENU_TEST_" + std::to_string(g_get_real_time());
	GtkClipboard* clipboard = gtk_clipboard_get(gdk_atom_intern(selection.c_str(), FALSE));
	assert(gtk_clipboard_set_with_data(clipboard, &entry, 1,
			+[](GtkClipboard*, GtkSelectionData* data, guint type, gpointer owner)
			{
				auto* source = static_cast<Window*>(owner);
				if (type == WHISKERMENU_PLACES_FAVOURITE_DND_INFO)
					source->get_places()->on_drag_data_get(data, type);
				else
					source->get_applications()->view_drag_data_get(data, type);
			}, nullptr, window));
	for (int pass = 0; pass < 3; ++pass)
	{
		apps->m_selected_launcher = launcher;
		page->m_pressed_drag_item = &item;
		GtkSelectionData* data = gtk_clipboard_wait_for_contents(clipboard,
				gdk_atom_intern(target, FALSE));
		assert(data);
		const std::string payload(reinterpret_cast<const char*>(gtk_selection_data_get_data(data)),
				gtk_selection_data_get_length(data));
		assert(payload == (places ? item.get_uri() : id));
		finished = -1;
		if (pass)
		{
			if (places == (pass == 2))
				window->on_places_favourites_drag_data_received(nullptr, data, info, 0);
			else
				window->on_application_favourites_drag_data_received(nullptr, data, info, 0);
		}
		assert(finished == (pass - 1));
		gtk_selection_data_free(data);
		apps->view_drag_end();
		page->on_drag_end();
		assert(!apps->m_launcher_dragged && !apps->m_favourite_drag_payload_delivered);
		assert(!page->m_pressed_drag_item && !page->m_item_dragged && !page->m_pressed_drag_info);
		assert((places ? section->contains(item.get_uri())
				: window->get_favorites()->contains(launcher)) == (pass == 2));
		assert(gtk_widget_get_visible(window->get_widget()));
	}
	gtk_clipboard_clear(clipboard);
	apps->m_selected_launcher = nullptr;
}

void assert_drag_target(GtkWidget* widget, const char* mime, guint expected_info)
{
	GtkTargetList* targets = gtk_drag_source_get_target_list(widget);
	assert(targets);
	guint info = 0;
	assert(gtk_target_list_find(targets, gdk_atom_intern(mime, FALSE), &info));
	assert(info == expected_info);
}

}

static int run_test(int argc, char** argv)
{
	assert(std::strcmp(WHISKERMENU_APPLICATION_FAVOURITE_DND_TARGET,
			"application/x-meowmenu-application-favourite") == 0);
	assert(WHISKERMENU_APPLICATION_FAVOURITE_DND_INFO == 2);
	assert(std::strcmp(WHISKERMENU_PLACES_FAVOURITE_DND_TARGET,
			"application/x-meowmenu-places-favourite") == 0);
	assert(WHISKERMENU_PLACES_FAVOURITE_DND_INFO == 3);

	(void) argc;
	(void) argv;
	if (const int display = meowmenu_test::display_status("result_drag_contract"))
		return display;

	const std::string apps = std::string(g_get_user_data_dir()) + "/applications";
	assert(g_mkdir_with_parents(apps.c_str(), 0700) == 0);
	assert(g_file_set_contents((apps + "/meow-drop.desktop").c_str(),
			"[Desktop Entry]\nType=Application\nName=MeowDrop\nExec=true\nCategories=Utility;\n",
			-1, nullptr));
	XfcePanelPlugin* host = XFCE_PANEL_PLUGIN(g_object_new(
			XFCE_TYPE_PANEL_PLUGIN,
			"name", "meowmenu",
			"display-name", "MeowMenu",
			"comment", "Drag contract test host",
			"unique-id", 9003,
			nullptr));
	assert(host);
	seed_private_xfconf_profile(xfce_panel_get_channel_name(),
			xfce_panel_plugin_get_property_base(host), SETTINGS_SCHEMA_VERSION);
	Plugin* plugin = new Plugin(host);
	Window* window = plugin->get_window();
	assert_drag_target(window->get_favorites()->get_view()->get_widget(),
			WHISKERMENU_APPLICATION_FAVOURITE_DND_TARGET,
			WHISKERMENU_APPLICATION_FAVOURITE_DND_INFO);
	assert_drag_target(window->get_places()->get_view()->get_widget(),
			WHISKERMENU_PLACES_FAVOURITE_DND_TARGET,
			WHISKERMENU_PLACES_FAVOURITE_DND_INFO);

	Settings* settings = plugin->get_settings();
	settings->places_enabled = true;
	settings->sidebar_enabled = true;
	settings->stay_on_focus_out = true;
	settle_private_xfconf();
	window->show(Window::PositionAtCenter);
	assert(meowmenu_test::run_until([&]() {
		return window->get_applications()->find("meow-drop.desktop") != nullptr;
	}, 5000, "drag source"));
	exercise_drop(window, false);
	exercise_drop(window, true);
	assert(settings->recent.empty());
	g_signal_emit_by_name(host, "free-data");
	settle_private_xfconf();
	std::printf("test_result_drag_contract: ok\n");
	return 0;
}

int main(int argc, char** argv)
{
	return run_with_private_xfconf(argc, argv, &run_test, true);
}
