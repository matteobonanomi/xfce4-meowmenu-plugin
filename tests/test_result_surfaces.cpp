/*
 * Shared behavior checks for the two runtime result-page implementations.
 */

#include "support/gtk-fixture.h"
#include <cassert>
#include <cstdio>
#include <functional>

#include "core/plugin.h"
#include "core/result-surface.h"
#include "core/window.h"
#include "launcher/applications-page.h"
#include "launcher/favorites-page.h"
#include "places/places-page.h"
#include "private-xfconf-fixture.h"
#include "settings-defaults.h"
#include "settings.h"
#include "ui/launcher-view.h"

using namespace WhiskerMenu;

namespace
{

/* exercise_result_surface:
 * @surface: borrowed result adapter.
 * @list: whether the layout requires tree navigation.
 *
 * Check viewport, selection and keyboard focus across model changes.
 */
void exercise_result_surface(ResultSurface* surface, bool list)
{
	auto* view = surface->get_view();
	g_autoptr(GtkListStore) store = gtk_list_store_new(LauncherView::N_COLUMNS,
			G_TYPE_ICON, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_POINTER);
	view->set_model(GTK_TREE_MODEL(store));
	assert(!surface->focus_first_result());

	GtkAllocation allocation = { 0, 0, 320, 240 };
	gtk_widget_size_allocate(surface->get_widget(), &allocation);
	surface->present();
	assert(surface->get_viewport_width() > 0);
	assert(surface->get_minimum_viewport_width() >= 0);
	const int viewport_width = surface->get_viewport_width();
	surface->prepare_viewport_resize(320, 360);
	assert(surface->get_viewport_width() >= viewport_width);

	GtkTreeIter iter;
	for (const char* text : {"First", "Middle", "Last"})
		gtk_list_store_insert_with_values(store, &iter, -1,
				LauncherView::COLUMN_TEXT, text,
				LauncherView::COLUMN_TOOLTIP, "Result tooltip", -1);
	surface->select_first();
	g_autoptr(GtkTreePath) first = view->get_selected_path();
	assert(first);
	assert(surface->focus_first_result());
	g_autoptr(GtkTreePath) selected = view->get_selected_path();
	assert(selected && gtk_tree_path_get_indices(selected)[0] == 0);
	assert(GTK_IS_TREE_VIEW(view->get_widget()) == list);
	if (list)
	{
		using Keyboard::PhysicalDirection;
		assert(!view->get_directional_path(selected,
				PhysicalDirection::Up));
		g_autoptr(GtkTreePath) next = view->get_directional_path(
				selected, PhysicalDirection::Down);
		assert(next && gtk_tree_path_get_indices(next)[0] == 1);
		assert(!view->get_directional_path(next, PhysicalDirection::Right));
	}

	gtk_list_store_clear(store);
	assert(!view->get_selected_path());
	assert(!surface->focus_first_result());
	gtk_list_store_insert_with_values(store, &iter, 0,
			LauncherView::COLUMN_TEXT, "Replacement", -1);
	assert(surface->focus_first_result());
	g_autoptr(GtkTreePath) replacement = view->get_selected_path();
	assert(replacement && gtk_tree_path_get_indices(replacement)[0] == 0);
	view->unset_model();
}

/* exercise_view_replacement:
 * @settings: live configuration used by both production pages.
 * @favorites: Applications result page whose view is replaced by update_view.
 * @places: Places result page whose view is replaced by reload_view.
 *
 * Starts presentation from hidden icon views and immediately replaces each
 * concrete view. The old widgets must be released without a later frame using
 * their page-owned preparation context.
 */
void exercise_view_replacement(Settings* settings, FavoritesPage* favorites,
		PlacesPage* places)
{
	settings->view_mode = Settings::ViewAsIcons;
	settle_private_xfconf();
	favorites->update_view();
	places->reload_view();

	auto replace = [](ResultSurface* page, const std::function<void()>& reload)
	{
		GtkWidget* old = page->get_view()->get_widget();
		g_object_add_weak_pointer(G_OBJECT(old), reinterpret_cast<gpointer*>(&old));
		gtk_widget_hide(old);
		page->present();
		reload();
		while (g_main_context_pending(nullptr))
			g_main_context_iteration(nullptr, FALSE);
		assert(old == nullptr);
	};
	replace(favorites, [&]()
	{
		settings->view_mode = Settings::ViewAsList;
		settle_private_xfconf();
		favorites->update_view();
	});
	replace(places, [&]() { places->reload_view(); });
}

}

static int run_test(int, char**)
{
	if (const int display = meowmenu_test::display_status("result_surfaces"))
		return display;

	auto* host = XFCE_PANEL_PLUGIN(g_object_new(XFCE_TYPE_PANEL_PLUGIN,
			"name", "meowmenu", "display-name", "MeowMenu",
			"comment", "Result surface test host", "unique-id", 9002, nullptr));
	assert(host);
	seed_private_xfconf_profile(xfce_panel_get_channel_name(),
			xfce_panel_plugin_get_property_base(host), SETTINGS_SCHEMA_VERSION);
	Plugin* plugin = new Plugin(host);
	Window* window = plugin->get_window();
	for (auto mode : {Settings::ViewAsIcons, Settings::ViewAsList})
	{
		plugin->get_settings()->view_mode = mode;
		settle_private_xfconf();
		window->get_applications()->update_view();
		window->get_places()->reload_view();
		const bool list = mode == Settings::ViewAsList;
		exercise_result_surface(window->get_applications(), list);
		exercise_result_surface(window->get_places(), list);
	}
	exercise_view_replacement(plugin->get_settings(),
			window->get_favorites(), window->get_places());
	settle_private_xfconf();

	std::printf("test_result_surfaces: ok\n");
	return 0;
}

int main(int argc, char** argv)
{
	return run_with_private_xfconf(argc, argv, &run_test, true);
}
