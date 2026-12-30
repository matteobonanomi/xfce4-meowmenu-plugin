/*
 * Direct normal-path transactions on the real launcher Window.
 */

#include "support/gtk-fixture.h"
#include <fstream>
#include <xfconf/xfconf.h>
#include "places/places-page.h"
#include "places/home-section.h"
#include "places/favourites-section.h"
#include "places/places-item.h"
#include <glib/gstdio.h>
#include "launcher/launcher.h"
#include "search/search-page.h"
#include "ui/launcher-view.h"
#include <cassert>
#include <cstdio>
#include <cstring>

#include "core/plugin.h"
#include "core/menu-mode-state.h"
#include "core/theme-fallback.h"
#include "core/window.h"
#include "launcher/applications-page.h"
#include "launcher/category-button.h"
#include "launcher/favorites-page.h"
#include "launcher/recent-page.h"
#include "private-xfconf-fixture.h"
#include "settings-defaults.h"
#include "settings.h"
#include "support/glib-main-loop.h"

using namespace WhiskerMenu;

namespace
{

// Sanitized GTK builds can need extra time to process the first layout pass;
// keep the deadline finite while allowing the slowest supported CI runner.
constexpr guint k_window_visibility_timeout_ms = 5000;

/* assert_dismissal_family_inventory:
 *
 * Keeps the external call-family audit beside the production transaction test.
 * The first ten entries carry a user action; the Plugin entries are explicit
 * toggle/reload/remote dismissals. Focus loss is exercised separately below.
 */
void assert_dismissal_family_inventory()
{
	static const char* const families[] = {
		"places-row-open",
		"places-menu-open",
		"places-open-containing",
		"places-open-terminal",
		"launcher-run",
		"launcher-desktop-action",
		"launcher-hide",
		"launcher-edit",
		"search-calculator-copy",
		"profile-command",
		"plugin-button-toggle",
		"plugin-reload",
		"plugin-remote-toggle",
	};
	static_assert(G_N_ELEMENTS(families) == 13,
			"external dismissal family inventory changed");
	for (const char* family : families)
		assert(family && std::strlen(family) > 0);
}

bool wait_for_publication(ApplicationsPage* applications)
{
	return meowmenu_test::run_until([&]() { return applications->has_publication(); },
			k_window_visibility_timeout_ms, "application publication");
}

void drain_ready_sources()
{
	while (g_main_context_pending(nullptr))
		g_main_context_iteration(nullptr, FALSE);
}

Page* expected_default_page(Settings* settings, Window* window)
{
	switch (static_cast<Settings::DefaultCategory>(
			static_cast<int>(settings->default_category)))
	{
	case Settings::CategoryRecent:
		return window->get_recent();
	case Settings::CategoryAll:
		return window->get_applications();
	default:
		return window->get_favorites();
	}
}

/* assert_publication_order:
 * @applications: production Applications page after its first publication.
 *
 * Confirms that models, categories, and the loaded state were committed in the
 * order required before the first visible result frame.
 */
void assert_publication_order(ApplicationsPage* applications)
{
	const std::vector<ApplicationsPage::PublicationStep>& steps =
			applications->last_publication_steps();
	assert((steps == std::vector<ApplicationsPage::PublicationStep>{
			ApplicationsPage::PublicationStep::Items,
			ApplicationsPage::PublicationStep::Categories,
			ApplicationsPage::PublicationStep::Loaded }));
}

/* assert_configured_defaults:
 * @settings: live configuration whose opening default is varied.
 * @window: real Window used for each opening transaction.
 *
 * Proves each supported configured page survives the same opening transaction
 * used after initial Applications publication.
 */
void assert_configured_defaults(Settings* settings, Window* window)
{
	for (Settings::DefaultCategory category : { Settings::CategoryFavorites,
			Settings::CategoryRecent, Settings::CategoryAll })
	{
		settings->default_category = category;
		settle_private_xfconf();
		window->show(Window::PositionAtCenter);
		assert(window->get_active_page() == expected_default_page(settings, window));
		window->dismiss(Window::DismissReason::Explicit);
	}
}

/* assert_stable_layout_reconciliation:
 * @settings: live configuration changed across the supported layout domain.
 * @window: real Window whose category hierarchy is observed.
 *
 * Repeating an identical layout pass must retain the category container rather
 * than reparenting it. The matrix also exercises each physical sidebar edge,
 * disabled state, horizontal strip, and interface direction.
 */
void assert_stable_layout_reconciliation(Settings* settings, Window* window)
{
	window->show(Window::PositionAtCenter);
	for (const char* mode : { "docked", "centered", "fullscreen" })
	for (bool enabled : { false, true })
	for (const char* position : { "left", "right", "horizontal" })
	for (GtkTextDirection direction : { GTK_TEXT_DIR_LTR, GTK_TEXT_DIR_RTL })
	{
		settings->layout_mode = mode;
		settings->sidebar_enabled = enabled;
		settings->sidebar_position = position;
		settle_private_xfconf();
		gtk_widget_set_default_direction(direction);
		window->refresh_layout();
		GtkWidget* button = window->get_applications()->get_button()->get_widget();
		GtkWidget* parent = gtk_widget_get_parent(button);
		assert(parent);
		window->refresh_layout();
		assert(gtk_widget_get_parent(button) == parent);
	}
	gtk_widget_set_default_direction(GTK_TEXT_DIR_LTR);
	window->dismiss(Window::DismissReason::Explicit);
	drain_ready_sources();
}

const char* const sample_id = "meow-sample.desktop";

/* prepare_launchers:
 *
 * Use only locally generated commands, including a separate action marker.
 * Point Garcon at a private menu before its first configuration lookup.
 */
void prepare_launchers()
{
	const std::string apps = std::string(g_get_user_data_dir()) + "/applications";
	const std::string menus = std::string(g_get_user_config_dir()) + "/menus";
	assert(g_mkdir_with_parents(apps.c_str(), 0700) == 0);
	assert(g_mkdir_with_parents(menus.c_str(), 0700) == 0);
	const std::string menu = "<Menu><Name>Applications</Name><AppDir>"
			+ apps + "</AppDir><Include><All/></Include></Menu>";
	assert(g_file_set_contents((menus + "/xfce-applications.menu").c_str(),
			menu.c_str(), -1, nullptr));
	const std::string script = std::string(g_get_home_dir()) + "/record";
	assert(g_file_set_contents(script.c_str(),
			"printf x >> \"$HOME/$1\"\n", -1, nullptr));
	auto seed = [&](const char* id, const char* name, const std::string& command)
	{
		const std::string entry = std::string("[Desktop Entry]\nType=Application\nName=")
				+ name + "\nExec=" + command + "\nActions=Other;\n"
				"[Desktop Action Other]\nName=Other\nExec=/bin/sh \""
				+ script + "\" action\n";
		assert(g_file_set_contents((apps + "/" + id).c_str(), entry.c_str(), -1, nullptr));
	};
	const std::string command = "/bin/sh \"" + script + "\" ";
	seed(sample_id, "MeowProbe", command + "ordinary");
	seed("meow-a.desktop", "MeowAtlas", command + "first");
	seed("meow-b.desktop", "MeowAtlas Studio", command + "second");
	const std::string invalid = std::string(g_get_home_dir()) + "/invalid";
	assert(g_file_set_contents(invalid.c_str(), "#!/bin/sh\nexit 1\n", -1, nullptr));
	assert(g_chmod(invalid.c_str(), 0700) == 0);
	seed("meow-invalid.desktop", "MeowInvalid", invalid);
}

/* row_index:
 * @page: active page with the actual launcher model.
 * @id: exact ID, never a translated row label.
 *
 * Returns the unique matching row index or -1 if absent.
 */
int row_index(Page* page, const char* id)
{
	GtkTreeModel* model = page->get_view()->get_model();
	GtkTreeIter iter;
	int found = -1;
	int index = 0;
	for (bool valid = model && gtk_tree_model_get_iter_first(model, &iter);
			valid; valid = gtk_tree_model_iter_next(model, &iter), ++index)
	{
		Element* element = nullptr;
		gtk_tree_model_get(model, &iter, LauncherView::COLUMN_LAUNCHER, &element, -1);
		Launcher* item = dynamic_cast<Launcher*>(element);
		if (item && !strcmp(id, item->get_desktop_id()))
		{
			assert(found == -1);
			found = index;
		}
	}
	return found;
}

/* saved_count:
 * @id: exact tab-delimited identifier in the disposable usage file.
 *
 * Read independently of the live Settings object after each transition.
 */
int saved_count(const char* id)
{
	std::ifstream input(std::string(g_get_user_cache_dir()) + "/xfce4/meowmenu/stats");
	std::string line;
	while (std::getline(input, line))
	{
		if (!line.compare(0, strlen(id) + 1, std::string(id) + "\t"))
			return std::atoi(line.substr(line.rfind('\t') + 1).c_str());
	}
	return 0;
}

int starts(const char* marker)
{
	std::ifstream file(std::string(g_get_home_dir()) + "/" + marker, std::ios::ate);
	return file ? static_cast<int>(file.tellg()) : 0;
}

/* open_profile:
 * @number: panel instance to construct or reopen.
 * @host: receives the owner used to emit free-data.
 *
 * Wait for publication before accessing launcher rows.
 */
Plugin* open_profile(int number, XfcePanelPlugin*& host)
{
	host = XFCE_PANEL_PLUGIN(g_object_new(XFCE_TYPE_PANEL_PLUGIN,
			"name", "meowmenu", "display-name", "MeowMenu",
			"comment", "Launch check", "unique-id", number, nullptr));
	seed_private_xfconf_profile(xfce_panel_get_channel_name(),
			xfce_panel_plugin_get_property_base(host), SETTINGS_SCHEMA_VERSION);
	settle_private_xfconf();
	Plugin* plugin = new Plugin(host);
	assert(meowmenu_test::run_until([&]() {
		return plugin->get_window()->get_applications()->find(sample_id) != nullptr;
	}, 5000, "private Garcon entry"));
	return plugin;
}

/* activate:
 * @page: visible source of an ordinary activation.
 * @id: desktop entry owned by this test.
 * @repeat: deliver a held key before dispatching any idle.
 */
void activate(Page* page, const char* id, bool repeat = false)
{
	const int row = row_index(page, id);
	assert(row >= 0);
	g_autoptr(GtkTreePath) path = gtk_tree_path_new_from_indices(row, -1);
	meowmenu_test::drain_for(260);
	page->get_view()->activate_path(path);
	if (repeat)
		page->get_view()->activate_path(path);
}

/* close_error:
 * @data: flag indicating a modal error actually appeared.
 *
 * Only respond to dialogs owned by this process, inside the nested loop.
 */
gboolean close_error(gpointer data)
{
	g_autoptr(GList) windows = gtk_window_list_toplevels();
	for (GList* row = windows; row; row = row->next)
	{
		if (GTK_IS_DIALOG(row->data) && gtk_widget_get_visible(GTK_WIDGET(row->data)))
		{
			*static_cast<bool*>(data) = true;
			gtk_dialog_response(GTK_DIALOG(row->data), GTK_RESPONSE_CLOSE);
			break;
		}
	}
	return *static_cast<bool*>(data) ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
}

/* check_result_order:
 *
 * Keep Recent empty and compare fresh searches in the real result model.
 * Only the last query gives one item a better textual match.
 */
void check_result_order()
{
	XfcePanelPlugin* host = nullptr;
	auto* plugin = open_profile(9011, host);
	// Invalidate before main-context delivery so a second load must win.
	auto* owner = plugin->get_window()->get_applications();
	auto* original = owner->find(sample_id);
	const auto previous = owner->m_load_generation;
	owner->invalidate();
	assert(!owner->load());
	owner->invalidate();
	assert(owner->find(sample_id) == original);
	assert(meowmenu_test::run_until([&]() {
		return owner->m_load_generation >= previous + 2 && !owner->m_load_job;
	}, 5000, "replacement publication"));
	assert(owner->has_publication() && owner->find(sample_id));
	assert(owner->m_status == ApplicationsPage::LoadStatus::Done);
	assert_publication_order(owner);
	auto* settings = plugin->get_settings();
	settings->custom_menu_file = std::string(g_get_home_dir()) + "/missing.menu";
	original = owner->find(sample_id);
	owner->invalidate();
	owner->load();
	assert(meowmenu_test::run_until([&]() { return !owner->m_load_job; },
			5000, "incomplete menu"));
	assert(owner->find(sample_id) == original);
	assert(owner->m_status == ApplicationsPage::LoadStatus::Invalid);
	settings->custom_menu_file = "";
	owner->invalidate();
	owner->load();
	assert(meowmenu_test::run_until([&]() { return !owner->m_load_job; },
			5000, "recovered menu"));
	assert(owner->find(sample_id));
	Window* window = plugin->get_window();
	const char* a = "meow-a.desktop";
	const char* b = "meow-b.desktop";
	settings->recent_items_max = 0;
	settings->recent.clear();
	settings->favorites.clear();
	settings->favorites.push_back(a);
	settings->favorites_boost_level = 3;
	assert(saved_count(a) == 0 && saved_count(b) == 0);
	auto order = [&](bool bonus, bool first, bool exact = false)
	{
		settings->favorites_boost_enabled = bonus;
		assert(settings->recent.empty() && settings->recent_items_max == 0);
		assert(settings->favorites.size() == 1 && settings->favorites[0] == (exact ? b : a));
		window->show(Window::PositionAtCenter);
		gtk_entry_set_text(window->get_search_entry(), "");
		gtk_entry_set_text(window->get_search_entry(), exact ? "MeowAtlas" : "MeowAtl");
		Page* page = window->get_active_page();
		assert(dynamic_cast<SearchPage*>(page));
		const int i = row_index(page, a);
		const int j = row_index(page, b);
		std::fprintf(stderr, "bonus=%d exact=%d A=%d B=%d\n", bonus, exact, i, j);
		assert(i >= 0 && j >= 0 && (i < j) == first);
	};
	order(false, true);
	activate(window->get_active_page(), b);
	// The child signal and the idle stats write can arrive in either order.
	assert(meowmenu_test::run_until([&]() {
		return starts("second") == 1 && saved_count(b) == 1;
	}, 2000, "ranking marker and saved count"));
	settle_private_xfconf();
	assert(saved_count(b) == 1 && !starts("first"));
	order(false, false);
	order(true, true);
	order(false, false);
	settings->favorites.set(0, b);
	order(true, true, true);
	window->dismiss(Window::DismissReason::Explicit);
	g_signal_emit_by_name(host, "free-data");
}

/* press:
 * @window: mapped launcher.
 * @key: logical key value.
 * @state: keyboard modifier mask.
 *
 * Deliver one local event through GTK without moving the system pointer.
 */
void press(Window* window, guint key, guint state = 0)
{
	GtkWidget* widget = window->get_widget();
	GdkEvent* event = gdk_event_new(GDK_KEY_PRESS);
	event->key.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(widget)));
	event->key.keyval = key;
	event->key.state = state;
	GdkDisplay* display = gtk_widget_get_display(widget);
	gdk_event_set_device(event, gdk_seat_get_keyboard(gdk_display_get_default_seat(display)));
	g_autofree GdkKeymapKey* codes = nullptr;
	gint count = 0;
	if (gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(display),
			key, &codes, &count))
		event->key.hardware_keycode = codes[0].keycode;
	gtk_widget_event(widget, event);
	gdk_event_free(event);
}

/* check_places:
 * @window: launcher with Places enabled and a private Home.
 *
 * Overlap requests before debounce and inject late results after section
 * and mode changes. Real workers handle the positive and empty queries.
 */
void check_places(Window* window)
{
	const std::string file = std::string(g_get_home_dir()) + "/meow-current";
	assert(g_file_set_contents(file.c_str(), "sample", -1, nullptr));
	GFile* source = g_file_new_for_path(file.c_str());
	auto* page = window->get_places();
	auto* entry = window->get_search_entry();
	press(window, GDK_KEY_Tab);
	assert(window->is_places_active());
	page->set_active_section(page->get_home_section());
	gtk_entry_set_text(entry, "meow-old");
	const auto stale = page->m_focus_lease.generation();
	gtk_entry_set_text(entry, "meow-current");
	page->on_home_search_result(new PlacesItem(source), stale);
	page->on_home_search_done(stale);
	assert(page->m_home_search_active && page->m_home_search_items.empty());
	auto complete = [&]() {
		assert(meowmenu_test::run_until([&]() { return !page->m_home_search_active; },
				3000, "Places completion"));
	};
	complete();
	assert(page->m_home_search_items.size() == 1);
	assert(page->m_focus_lease.state() == PlacesFocusLeaseState::Settled);
	auto focus = [&]() { return gtk_window_get_focus(GTK_WINDOW(window->get_widget())); };
	assert(focus() == page->get_view()->get_widget());
	gtk_widget_grab_focus(GTK_WIDGET(entry));
	page->on_home_search_result(new PlacesItem(source), page->m_focus_lease.generation());
	assert(focus() == GTK_WIDGET(entry));
	gtk_entry_set_text(entry, "meow-cur");
	page->note_deliberate_navigation();
	complete();
	assert(page->m_home_search_items.size() == 1 && focus() == GTK_WIDGET(entry));
	gtk_entry_set_text(entry, "meow-no-such-entry");
	complete();
	assert(page->m_home_search_items.empty() && focus() == GTK_WIDGET(entry));
	gtk_entry_set_text(entry, "meow-current");
	const auto previous = page->m_focus_lease.generation();
	page->set_active_section(page->get_favourites_section());
	page->on_home_search_result(new PlacesItem(source), previous);
	assert(page->m_home_search_items.empty());
	page->set_active_section(page->get_home_section());
	page->set_filter("meow-current");
	const auto abandoned = page->m_focus_lease.generation();
	press(window, GDK_KEY_ISO_Left_Tab, GDK_SHIFT_MASK);
	assert(!window->is_places_active());
	page->on_home_search_result(new PlacesItem(source), abandoned);
	assert(page->m_home_search_items.empty());
	gtk_entry_set_text(entry, "");
	g_object_unref(source);
}

/* check_input:
 * @plugin: live launcher with private applications.
 *
 * Exercise the pre-default handler, focus recovery and Escape priority.
 * Compare saved size across cancellation, release and Full Screen.
 */
void check_input(Plugin* plugin)
{
	using namespace InteractiveResize;
	Window* window = plugin->get_window();
	auto* settings = plugin->get_settings();
	settings->layout_mode = "docked";
	settings->sidebar_position = "left";
	settings->sidebar_enabled = true;
	settings->search_bar_position = "top";
	settings->view_mode = Settings::ViewAsList;
	// Installed session commands would add distro-specific arrow targets.
	settings->show_session = false;
	settings->places_enabled = true;
	settings->stay_on_focus_out = true;
	settings->menu_width = 480;
	settings->menu_height = 500;
	settle_private_xfconf();
	window->show(Window::PositionAtCenter);
	window->get_applications()->get_button()->set_active(true);
	meowmenu_test::drain_for(100);
	GtkEntry* entry = window->get_search_entry();
	auto text = [&]() { return std::string(gtk_entry_get_text(entry)); };
	auto results = [&]() { assert(window->get_active_page()->focus_first_result()); };
	results();
	press(window, GDK_KEY_Left);
	auto focus = [&]() { return gtk_window_get_focus(GTK_WINDOW(window->get_widget())); };
	assert(focus() && gtk_widget_is_ancestor(focus(), GTK_WIDGET(window->m_sidebar)));
	press(window, GDK_KEY_Right);
	assert(focus() && !gtk_widget_is_ancestor(focus(), GTK_WIDGET(window->m_sidebar)));
	results();
	press(window, GDK_KEY_BackSpace);
	assert(text().empty() && gtk_widget_get_visible(window->get_widget()));
	press(window, GDK_KEY_m);
	assert(text() == "m");
	results();
	press(window, GDK_KEY_space);
	assert(text() == "m ");
	gtk_entry_set_text(entry, "Meow");
	gtk_editable_set_position(GTK_EDITABLE(entry), -1);
	results();
	press(window, GDK_KEY_BackSpace);
	assert(text() == "Meo");
	// GTK allocates filtered rows on the frame clock. A list shares one
	// horizontal center across rows, which may lie left of the entry center.
	auto* view = window->get_active_page()->get_view();
	g_autoptr(GtkTreePath) first = gtk_tree_path_new_first();
	Keyboard::NavigationRect row;
	gint x = 0;
	gint y = 0;
	assert(meowmenu_test::run_until([&]() {
		return gtk_widget_get_mapped(view->get_widget())
				&& view->get_path_rectangle(first, &row)
				&& gtk_widget_translate_coordinates(GTK_WIDGET(entry),
						window->get_widget(), 0, 0, &x, &y)
				&& row.y >= y + gtk_widget_get_allocated_height(GTK_WIDGET(entry));
	}, k_window_visibility_timeout_ms, "search result below entry"));
	gtk_widget_grab_focus(GTK_WIDGET(entry));
	gtk_editable_set_position(GTK_EDITABLE(entry), 2);
	press(window, GDK_KEY_Left);
	assert(gtk_editable_get_position(GTK_EDITABLE(entry)) == 1);
	press(window, GDK_KEY_Left, GDK_SHIFT_MASK);
	gint start = 0;
	gint end = 0;
	assert(gtk_editable_get_selection_bounds(GTK_EDITABLE(entry), &start, &end));
	assert(start == 0 && end == 1 && focus() == GTK_WIDGET(entry));
	gtk_editable_set_position(GTK_EDITABLE(entry), 0);
	press(window, GDK_KEY_Left);
	assert(gtk_editable_get_position(GTK_EDITABLE(entry)) == 0);
	const bool left = row.center_x2() < 2 * x + gtk_widget_get_allocated_width(GTK_WIDGET(entry));
	assert(focus() == (left ? view->get_widget() : GTK_WIDGET(entry)));
	gtk_entry_grab_focus_without_selecting(entry);
	press(window, GDK_KEY_Down);
	assert(focus() == view->get_widget());
	press(window, GDK_KEY_Tab, GDK_CONTROL_MASK);
	press(window, GDK_KEY_ISO_Left_Tab, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
	assert(!window->is_places_active() && text() == "Meo");
	const auto before = window->m_geometry;
	const int initial = settings->menu_width;
	assert(window->interactive_resize_begin(Direction::Right, BackendPolicy::X11Live,
			{500, 300, 1, CoordinateSpace::Screen}));
	assert(window->interactive_resize_step({520, 300, 2, CoordinateSpace::Screen}));
	press(window, GDK_KEY_Escape);
	settle_private_xfconf();
	assert(window->m_geometry.x == before.x && window->m_geometry.y == before.y);
	assert(window->m_geometry.width == before.width && settings->menu_width == initial);
	assert(text() == "Meo" && !window->m_resize_tick_id);
	press(window, GDK_KEY_Escape);
	assert(text().empty() && gtk_widget_get_visible(window->get_widget()));
	const char* saved = mode_to_persist(true, true, MenuMode::Places);
	assert(saved && !g_strcmp0(saved, "places"));
	assert(!g_strcmp0(mode_to_persist(true, true, MenuMode::Applications), "apps"));
	assert(resolve_opening_mode(true, true, saved) == MenuMode::Places);
	assert(!mode_to_persist(true, false, MenuMode::Places));
	assert(!mode_to_persist(false, true, MenuMode::Places));
	assert(resolve_opening_mode(true, false, saved) == MenuMode::Applications);
	settings->places_enabled = false;
	settle_private_xfconf();
	assert(resolve_opening_mode(false, true, saved) == MenuMode::Applications);
	press(window, GDK_KEY_Tab);
	assert(!window->is_places_active());
	settings->places_enabled = true;
	settle_private_xfconf();
	check_places(window);
	assert(window->interactive_resize_begin(Direction::Right, BackendPolicy::X11Live,
			{500, 300, 3, CoordinateSpace::Screen}));
	const int width = window->m_geometry.width + 20;
	assert(window->interactive_resize_step({510, 300, 4, CoordinateSpace::Screen}));
	assert(window->interactive_resize_complete({520, 300, 5, CoordinateSpace::Screen}));
	settle_private_xfconf();
	assert(settings->menu_width == width && window->m_geometry.width == width);
	assert(xfconf_channel_get_int(settings->channel, "/menu-width", 0) == width);
	gtk_widget_grab_focus(GTK_WIDGET(entry));
	assert(gtk_window_get_focus(GTK_WINDOW(window->get_widget())) == GTK_WIDGET(entry));
	for (const char* mode : {"fullscreen", "docked"})
	{
		settings->layout_mode = mode;
		settle_private_xfconf();
		window->refresh_layout();
		assert(meowmenu_test::run_until([&]() {
			return gtk_window_get_focus(GTK_WINDOW(window->get_widget())) != nullptr;
		}, 1000, mode));
		assert(settings->menu_width == width);
	}
	press(window, GDK_KEY_Escape);
	assert(!gtk_widget_get_visible(window->get_widget()));
	window->show(Window::PositionAtCenter);
	assert(window->m_geometry.width == width);
	window->dismiss(Window::DismissReason::Explicit);
}

/* check_launches:
 *
 * Measure starts separately from persisted credit, including an immediate
 * repeat and a new plugin instance reading each preceding result.
 */
void check_launches()
{
	XfcePanelPlugin* host = nullptr;
	Plugin* plugin = open_profile(9010, host);
	bool correct = true;
	int expected = 0;
	for (const char* route : {"applications", "favorites", "recent", "search"})
	{
		Window* window = plugin->get_window();
		Settings* settings = plugin->get_settings();
		auto* apps = window->get_applications();
		auto* favorites = window->get_favorites();
		auto* recent = window->get_recent();
		settings->recent_items_max = 10;
		settings->favorites_in_recent = false;
		settings->favorites.clear();
		settings->favorites.push_back(sample_id);
		favorites->set_menu_items();
		settings->recent.clear();
		recent->set_menu_items();
		window->show(Window::PositionAtCenter);
		Page* page = apps;
		if (!strcmp(route, "favorites"))
			page = favorites;
		else if (!strcmp(route, "recent"))
		{
			recent->add(apps->find(sample_id));
			page = recent;
		}
		if (!strcmp(route, "search"))
		{
			gtk_entry_set_text(window->get_search_entry(), "MeowProbe");
			page = window->get_active_page();
			assert(dynamic_cast<SearchPage*>(page));
		}
		else
			page->get_button()->set_active(true);
		assert(window->get_active_page() == page);
		const int before = saved_count(sample_id);
		activate(page, sample_id, page == apps);
		assert(!gtk_widget_get_visible(window->get_widget()));
		++expected;
		assert(meowmenu_test::run_until([&]() {
			return starts("ordinary") >= expected && saved_count(sample_id) > before;
		}, 2000, "launch marker and saved count"));
		settle_private_xfconf();
		const int after = saved_count(sample_id);
		const bool remembered = settings->recent.find(sample_id) >= 0;
		std::fprintf(stderr, "%s starts=%d count=%d->%d recent=%d\n",
				route, starts("ordinary"), before, after, remembered);
		assert(starts("ordinary") == expected);
		assert(remembered == (page != favorites));
		correct &= after == before + 1;
		window->show(Window::PositionAtCenter);
		assert(saved_count(sample_id) == after);
		window->dismiss(Window::DismissReason::Explicit);
		g_signal_emit_by_name(host, "free-data");
		settle_private_xfconf();
		plugin = open_profile(9010, host);
		assert(saved_count(sample_id) == after);
		assert(plugin->get_settings()->usage_stats.get_frecency(sample_id, 0) > 0);
	}
	auto* launcher = plugin->get_window()->get_applications()->find(sample_id);
	assert(!launcher->get_actions().empty());
	const int before = saved_count(sample_id);
	launcher->run(gdk_screen_get_default(), launcher->get_actions().front());
	assert(meowmenu_test::run_until([]() { return starts("action") == 1; },
			2000, "desktop action"));
	settle_private_xfconf();
	assert(saved_count(sample_id) == before);
	Window* window = plugin->get_window();
	window->show(Window::PositionAtCenter);
	auto* apps = window->get_applications();
	apps->get_button()->set_active(true);
	const char* invalid = "meow-invalid.desktop";
	// Garcon checks availability at load time. Remove the executable later.
	assert(row_index(apps, invalid) >= 0);
	assert(g_remove((std::string(g_get_home_dir()) + "/invalid").c_str()) == 0);
	{
		bool error = false;
		const guint timer = g_timeout_add(20, close_error, &error);
		activate(apps, invalid);
		if (!error)
			g_source_remove(timer);
		settle_private_xfconf();
		std::fprintf(stderr, "invalid error=%d count=%d visible=%d\n", error,
				saved_count(invalid), gtk_widget_get_visible(window->get_widget()));
		assert(error && !gtk_widget_get_visible(window->get_widget()));
		assert(saved_count(invalid) == 2);
	}
	// A second Desktop copy must leave existing bytes untouched.
	const std::string desktop = std::string(g_get_home_dir()) + "/Desktop";
	assert(!g_strcmp0(g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP), desktop.c_str()));
	const std::string destination = desktop + "/" + sample_id;
	apps->m_selected_launcher = launcher;
	apps->add_selected_to_desktop();
	assert(g_file_test(destination.c_str(), G_FILE_TEST_IS_EXECUTABLE));
	assert(g_file_set_contents(destination.c_str(), "preserve", 8, nullptr));
	bool collision = false;
	const guint timer = g_timeout_add(20, close_error, &collision);
	apps->add_selected_to_desktop();
	if (!collision)
		g_source_remove(timer);
	assert(collision);
	g_autofree gchar* bytes = nullptr;
	gsize length = 0;
	assert(g_file_get_contents(destination.c_str(), &bytes, &length, nullptr));
	assert(length == 8 && !memcmp(bytes, "preserve", 8));
	apps->m_selected_launcher = nullptr;
	check_input(plugin);
	g_signal_emit_by_name(host, "free-data");
	assert(correct);
}


}

static int run_test(int, char**)
{
	assert_dismissal_family_inventory();
	prepare_launchers();

	if (const int display = meowmenu_test::display_status("window_transactions"))
		return display;

	auto* host = XFCE_PANEL_PLUGIN(g_object_new(XFCE_TYPE_PANEL_PLUGIN,
			"name", "meowmenu", "display-name", "MeowMenu",
			"comment", "Window transaction test host", "unique-id", 9004, nullptr));
	assert(host);
	seed_private_xfconf_profile(xfce_panel_get_channel_name(),
			xfce_panel_plugin_get_property_base(host), SETTINGS_SCHEMA_VERSION);
	Plugin* plugin = new Plugin(host);
	Settings* settings = plugin->get_settings();
	Window* window = plugin->get_window();
	assert(wait_for_publication(window->get_applications()));
	assert_publication_order(window->get_applications());
	assert(window->get_active_page() == expected_default_page(settings, window));
	assert_configured_defaults(settings, window);
	assert_stable_layout_reconciliation(settings, window);

	settings->menu_width = 480;
	settings->menu_height = 520;
	settings->menu_opacity = 83;
	const GdkRGBA dark{0.12, 0.12, 0.12, 1};
	const auto palette = meow_resolve_surface_palette(
			false, nullptr, false, nullptr, dark);
	assert(palette.source == ThemePaletteSource::DarkFallback);
	assert(palette.distinguishable && palette.fullscreen.red == dark.red);
	settings->layout_mode = "docked";
	settings->sidebar_enabled = true;
	settings->sidebar_position = "horizontal";
	settings->places_enabled = true;
	settle_private_xfconf();
	window->show(Window::PositionAtCenter);
	assert(meowmenu_test::run_until(
			[&]() { return gtk_widget_get_visible(window->get_widget()); },
			k_window_visibility_timeout_ms, "window visibility after show"));
	for (const char* mode : {"docked", "centered", "unsupported"})
	{
		settings->layout_mode = mode;
		settle_private_xfconf();
		assert(window->get_result_toplevel_width_authority() == 480);
		assert(window->get_result_viewport_width_cap() == -1);
	}
	settings->layout_mode = "fullscreen";
	settle_private_xfconf();
	const int fullscreen_width = window->get_result_toplevel_width_authority();
	assert(fullscreen_width > 0);
	assert(window->get_result_viewport_width_cap()
			== meow_fullscreen_main_column(fullscreen_width).width);
	settings->layout_mode = "docked";
	settle_private_xfconf();
	window->refresh_layout();
	window->refresh_layout();
	drain_ready_sources();
	assert(meowmenu_test::run_until(
			[&]() { return gtk_widget_get_visible(window->get_widget()); },
			k_window_visibility_timeout_ms,
			"window visibility after layout refresh"));

	window->switch_mode(true);
	assert(window->is_places_active());
	window->switch_mode(false);
	assert(!window->is_places_active());

	window->set_child_has_focus();
	GdkEventFocus focus_out = {};
	focus_out.type = GDK_FOCUS_CHANGE;
	focus_out.in = FALSE;
	gboolean handled = FALSE;
	g_signal_emit_by_name(window->get_widget(), "focus-out-event",
			&focus_out, &handled);
	drain_ready_sources();
	assert(gtk_widget_get_visible(window->get_widget()));

	GdkEventFocus focus_in = {};
	focus_in.type = GDK_FOCUS_CHANGE;
	focus_in.in = TRUE;
	g_signal_emit_by_name(window->get_widget(), "focus-in-event",
			&focus_in, &handled);
	g_signal_emit_by_name(window->get_widget(), "focus-out-event",
			&focus_out, &handled);
	assert(gtk_widget_get_visible(window->get_widget()));
	drain_ready_sources();
	assert(!gtk_widget_get_visible(window->get_widget()));
	gboolean remote_handled = FALSE;
	g_signal_emit_by_name(host, "remote-event", "popup", nullptr,
			&remote_handled);
	assert(remote_handled);
	assert(!gtk_widget_get_visible(window->get_widget()));

	settle_private_xfconf();
	settings->default_category = Settings::CategoryFavorites;
	settle_private_xfconf();
	window->show(Window::PositionAtCenter);
	window->dismiss(Window::DismissReason::Explicit);
	assert(!gtk_widget_get_visible(window->get_widget()));
	assert(window->get_active_page() == window->get_favorites());

	window->show(Window::PositionAtCenter);
	window->switch_mode(false);
	gtk_entry_set_text(window->get_search_entry(), "dismissal-order");
	Page* action_page = window->get_active_page();
	bool action_ran = false;
	window->perform_then_dismiss(
			[&]()
			{
				assert(gtk_widget_get_visible(window->get_widget()));
				assert(window->get_active_page() == action_page);
				assert(std::strcmp(gtk_entry_get_text(window->get_search_entry()),
						"dismissal-order") == 0);
				action_ran = true;
			});
	assert(action_ran);
	assert(!gtk_widget_get_visible(window->get_widget()));
	assert(window->get_active_page() == window->get_favorites());

	window->show(Window::PositionAtCenter);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(plugin->get_button()), true);
	GdkEventButton button_press = {};
	button_press.type = GDK_BUTTON_PRESS;
	button_press.button = 1;
	g_signal_emit_by_name(window->get_widget(), "focus-out-event",
			&focus_out, &handled);
	assert(gtk_widget_get_visible(window->get_widget()));
	gboolean button_handled = FALSE;
	g_signal_emit_by_name(plugin->get_button(), "button-press-event",
			&button_press, &button_handled);
	assert(button_handled);
	assert(!gtk_widget_get_visible(window->get_widget()));
	drain_ready_sources();
	assert(!gtk_widget_get_visible(window->get_widget()));

	window->show(Window::PositionAtCenter);
	assert(gtk_widget_get_visible(window->get_widget()));
	g_signal_emit_by_name(window->get_widget(), "focus-out-event",
			&focus_out, &handled);
	settle_private_xfconf();
	g_signal_emit_by_name(host, "free-data");
	drain_ready_sources();
	check_launches();
	check_result_order();
	std::printf("test_window_transactions: ok\n");
	return 0;
}

int main(int argc, char** argv)
{
	return run_with_private_xfconf(argc, argv, &run_test, true);
}
