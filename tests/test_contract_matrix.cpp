/* Compact production-linked checks for independent contracts. */

#include "support/gtk-fixture.h"
#include "core/category-lifetime.h"
#include "core/interactive-resize.h"
#include "core/layout-mode.h"
#include "core/menu-composition.h"
#include "core/opacity-model.h"
#include "core/sidebar-layout.h"
#include "core/window-frame.h"
#include "core/window-keyboard.h"
#include "core/window-size-clamp.h"
#include "support/temp-tree.h"
#include <fstream>
#include <unordered_map>
#define private public
#include "config/usage-stats.h"
#undef private
#include "launcher/application-load-generation.h"
#include "settings.h"
#include "ui/grid-cell-metrics.h"
#include "ui/switch-icons.h"
#include "core/user-session-relayout.h"

#include <gtk/gtk.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace WhiskerMenu;

namespace
{

int failures = 0;
bool display_unavailable = false;

#define CHECK(value) do { \
	if (!(value)) { \
		std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #value); \
		++failures; \
	} \
} while (0)

void test_focus_contract();

/* ensure_contract_display:
 *
 * Initialises GTK for the display-backed matrix cases. Package checks can
 * require a display so an unavailable graphical gate fails instead of being
 * reported as an environmental skip.
 *
 * Returns: true when GTK has a usable display.
 */
bool ensure_contract_display()
{
	const int status = meowmenu_test::display_status("contract matrix");
	if (status == 1)
		++failures;
	if (status == 77)
		display_unavailable = true;
	return status == 0;
}

void test_keyboard_contract()
{
	using namespace Keyboard;
	PhysicalDirection direction = PhysicalDirection::Up;
	CHECK(normalize_direction(GDK_KEY_Left, &direction));
	CHECK(direction == PhysicalDirection::Left);
	CHECK(normalize_direction(GDK_KEY_KP_Right, &direction));
	CHECK(direction == PhysicalDirection::Right);
	CHECK(tab_action(true) == TabAction::ToggleMode);
	CHECK(tab_action(false) == TabAction::Inert);
	CHECK(esc_action(classify_esc_state(false, false, true))
			== EscAction::ClearQuery);
	CHECK(esc_action(classify_esc_state(true, true, true))
			== EscAction::CloseContextMenu);
	GdkEventKey event = {};
	event.keyval = GDK_KEY_a;
	CHECK(classify_key(&event) == KeyClass::Printable);
	CHECK(is_printable_for_search(&event));
	test_focus_contract();
}

void test_focus_contract()
{
	using namespace Keyboard;
	FocusTarget origin;
	origin.target_id = 1;
	origin.region = NavigationRegion::Results;
	origin.kind = FocusTargetKind::ResultItem;
	origin.rectangle = NavigationRect(50, 50, 10, 10);
	origin.usable = true;
	FocusTarget candidate = origin;
	candidate.target_id = 2;
	candidate.rectangle = NavigationRect(70, 50, 10, 10);
	std::vector<FocusTarget> targets{candidate};
	CHECK(choose_spatial_target(origin.rectangle, PhysicalDirection::Right,
			targets, false) == 0);
	CHECK(decide_navigation(origin, PhysicalDirection::Right, targets, {}, false)
			.kind == NavigationDecisionKind::InternalMove);
	auto target = [&](int x, int y)
	{
		FocusTarget item = candidate;
		item.rectangle = NavigationRect(x, y, 10, 10);
		return item;
	};
	for (auto direction : {PhysicalDirection::Left, PhysicalDirection::Right,
			PhysicalDirection::Up, PhysicalDirection::Down})
	{
		const int dx = direction == PhysicalDirection::Left ? -1
				: direction == PhysicalDirection::Right ? 1 : 0;
		const int dy = direction == PhysicalDirection::Up ? -1
				: direction == PhysicalDirection::Down ? 1 : 0;
		const auto near = target(50 + 20 * dx, 50 + 20 * dy);
		const auto far = target(50 + 40 * dx, 50 + 40 * dy);
		const auto offset = target(50 + 20 * dx + 5 * dy, 50 + 20 * dy + 5 * dx);
		CHECK(choose_spatial_target(origin.rectangle, direction, {far, offset}, false) == 1);
		CHECK(choose_spatial_target(origin.rectangle, direction, {offset, near}, false) == 1);
		FocusTarget disabled = near;
		disabled.usable = false;
		CHECK(choose_spatial_target(origin.rectangle, direction, {disabled, far}, false) == 1);
		CHECK(decide_navigation(origin, direction, {disabled}, {}, false).kind
				== NavigationDecisionKind::NoOp);
		CHECK(choose_spatial_target(near.rectangle, direction, {origin}, false) == NO_TARGET);
	}
	const std::vector<FocusTarget> tied{target(40, 70), target(60, 70)};
	CHECK(choose_spatial_target(origin.rectangle, PhysicalDirection::Down, tied, false) == 0);
	CHECK(choose_spatial_target(origin.rectangle, PhysicalDirection::Down, tied, true) == 1);
}

/* check_resize:
 *
 * Vary the anchor, backend and terminal event independently. Drain pending
 * geometry after each terminal event to catch a late frame.
 */
void check_resize()
{
	using namespace InteractiveResize;
	const Rectangle monitor{0, 0, 800, 600};
	const Rectangle initial{200, 150, 400, 300};
	const DisplaySignature screen{1, monitor, monitor, 1, 1};
	for (bool centered : {false, true})
	for (bool live : {false, true})
	for (int finish = 0; finish < 3; ++finish)
	{
		Transaction transaction;
		const auto policy = live ? BackendPolicy::X11Live : BackendPolicy::WaylandReleaseToApply;
		const auto space = live ? CoordinateSpace::Screen : CoordinateSpace::Handle;
		const auto anchor = centered ? monitor_center_anchor(monitor) : opposite_edge_anchor(initial);
		CHECK(transaction.begin(Direction::Right, policy, initial, {600, 300, 1, space},
				{{200, 700}, {150, 550}}, anchor, {385, 280}, screen, true));
		Rectangle rect = {};
		SavedNormalSize saved = {};
		CHECK(transaction.motion({610, 300, 2, space}, &rect));
		CHECK(transaction.motion({620, 300, 3, space}, &rect));
		CHECK(transaction.take_pending(&rect) == live);
		const int width = centered ? 440 : 420;
		if (live)
		{
			CHECK(rect.width == width && rect.x == (centered ? 180 : 200));
			transaction.mark_displayed(rect);
		}
		CHECK(transaction.motion({630, 300, 4, space}, &rect));
		const PointerSample invalid{1500, 300, 5, space};
		CHECK(transaction.motion(invalid, &rect));
		CHECK(!transaction.take_pending(&rect));
		CHECK(transaction.rectangle().width == (live ? width : 400));
		CHECK(transaction.motion({610, 300, 6, space}, &rect));
		if (finish == 0)
		{
			DisplaySignature changed = screen;
			changed.scale = 2;
			CHECK(transaction.display_matches(screen) && !transaction.display_matches(changed));
			CHECK(transaction.cancel(&rect, &saved));
			CHECK(transaction.cancel(&rect, &saved));
			CHECK(rect.x == 200 && rect.width == 400 && saved.width == 385);
		}
		else
		{
			const PointerSample valid{620, 300, 7, space};
			CHECK(transaction.complete(finish == 1 ? valid : invalid, &rect, &saved));
			CHECK(transaction.complete({640, 300, 8, space}, &rect, &saved));
			CHECK(transaction.completion_valid() == (finish == 1));
			CHECK(rect.width == (live || finish == 1 ? width : 400));
			CHECK(saved.width == (finish == 1 ? width : 385));
		}
		CHECK(!transaction.take_pending(&rect) && !transaction.frame_pending());
	}
}

void test_geometry_contract()
{
	check_resize();
	int width = 0;
	int height = 0;
	meow::clamp_default_size(820, 600, 640, 480, &width, &height);
	CHECK(width <= 640 && height <= 480 && width > 0 && height > 0);
	GdkRectangle monitor{100, 50, 1000, 800};
	int x = 0;
	int y = 0;
	meow::centered_origin(monitor, 400, 300, &x, &y);
	CHECK(x == 400 && y == 300);
	using namespace InteractiveResize;
	CHECK(direction_axes(Direction::Right).horizontal);
	CHECK(opposite_edge_anchor(Rectangle{10, 20, 30, 40}).left == 10);
}

void test_layout_domain_contract()
{
	CHECK(layout_mode_from_key("centered") == LayoutMode::Centered);
	CHECK(layout_mode_from_key("unknown") == LayoutMode::Docked);
	CHECK(layout_mode_key_is_supported("fullscreen"));
	CHECK(!layout_mode_key_is_supported("floating"));
	CHECK(control_enabled(LayoutControl::MenuWidth, LayoutMode::Docked));
	CHECK(!control_enabled(LayoutControl::MenuWidth, LayoutMode::FullScreen));
	CHECK(meow_parse_sidebar_position("right") == SidebarPosition::Right);
	CHECK(meow_parse_sidebar_position("invalid") == SidebarPosition::Left);
	CHECK(meow_resolve_sidebar_edge(SidebarPosition::Horizontal, false, false)
			== SidebarPosition::Bottom);
}

void test_composition_contract()
{
	MenuCompositionInput input{};
	input.layout_mode = LayoutMode::Docked;
	input.primary_edge = PrimaryEdge::Top;
	input.sidebar = CompositionSidebar::Right;
	input.show_profile = true;
	input.show_session = true;
	input.available_session_actions = 2;
	input.places_enabled = true;
	input.direction = MenuDirection::LeftToRight;
	const MenuComposition result = meow_resolve_menu_composition(input);
	CHECK(result.sidebar == CompositionSidebar::Right);
	CHECK(result.effective_profile);
	CHECK(result.effective_session);
	CHECK(result.apps_places_location != MenuControlLocation::Hidden);
	CHECK(meow_composition_has_vertical_sidebar(result.sidebar));
}

void test_grid_contract()
{
	const GridCellMetrics metrics = meow_grid_cell_metrics(4, 32, 6, false, 2);
	CHECK(metrics.minimum_width > 0);
	CHECK(metrics.natural_height >= metrics.minimum_height);
	CHECK(meow_grid_cell_width(4, 32, false).minimum == metrics.minimum_width);
	const GridColumnLayout layout = meow_grid_column_layout(640, 8, 8, 4, 96);
	CHECK(layout.columns >= 1 && layout.item_width > 0);
	CHECK(meow_grid_effective_viewport_width(800, 900, 700) <= 700);
}

void test_opacity_contract()
{
	CHECK(std::fabs(meowmenu_opacity_alpha(0)) < 1e-9);
	CHECK(std::fabs(meowmenu_opacity_alpha(100) - 1.0) < 1e-9);
	CHECK(meowmenu_background_translucent(99));
	CHECK(!meowmenu_background_translucent(100));
	char css[MEOWMENU_CSS_ALPHA_BUFSZ] = {};
	CHECK(std::strcmp(meowmenu_format_css_alpha(0.6, css), "0.600") == 0);
	CHECK(meowmenu_effective_background_alpha(60, false) == 1.0);
}

void test_icon_contract()
{
	const ModeButtonLabels text = meow_mode_button_labels(false,
		"Apps", "Applications");
	CHECK(std::strcmp(text.visible_text, "Apps") == 0);
	CHECK(text.tooltip_text == nullptr);
	const ModeButtonLabels icons = meow_mode_button_labels(true,
		"Apps", "Applications");
	CHECK(icons.visible_text == nullptr);
	CHECK(std::strcmp(icons.tooltip_text, "Applications") == 0);
	CHECK(meow_selector_session_icon_px(20) > 0);
}

void test_reload_contract()
{
	CHECK(classify_reload_intent("/button-title") == ReloadIntent::Button);
	CHECK(classify_reload_intent("/view-mode") == ReloadIntent::Content);
	CHECK(classify_reload_intent("/menu-width") == ReloadIntent::Layout);
	CHECK(classify_reload_intent("/not-a-setting") == ReloadIntent::None);
}

void test_frame_contract()
{
	CHECK(meow::meowmenu_clamp_corner_radius(-1) == 0);
	CHECK(meow::meowmenu_clamp_corner_radius(100) == 24);
	CHECK(meow::meowmenu_frame_draws_border(false, true));
	CHECK(!meow::meowmenu_frame_draws_border(true, true));
	CHECK(std::strstr(meow::meowmenu_frameless_launcher_css(), "viewport") != nullptr);
}

void test_generation_contract()
{
	ApplicationLoadGeneration generation(4);
	CHECK(generation.start());
	CHECK(generation.candidate_ready(true));
	CHECK(generation.commit(4, true));
	CHECK(generation.status() == ApplicationLoadStatus::Committed);
	ApplicationLoadGeneration stale(5);
	CHECK(stale.start());
	CHECK(stale.candidate_ready(true));
	CHECK(stale.status() == ApplicationLoadStatus::CandidateReady);
	CHECK(!stale.commit(6, true));
	CHECK(stale.status() == ApplicationLoadStatus::Discarded);
	for (int fault = 0; fault < 4; ++fault)
	{
		ApplicationLoadGeneration load(7);
		CHECK(load.start());
		CHECK(load.candidate_ready(fault != 0) == (fault != 0));
		if (fault == 1)
			load.cancel();
		if (fault == 2)
			load.invalidate();
		CHECK(load.follow_up_required() == (fault == 2));
		CHECK(!load.commit(7, fault != 3));
		CHECK(load.status() == ApplicationLoadStatus::Discarded);
	}
	ApplicationLoadGeneration replacement(8);
	CHECK(replacement.start() && replacement.candidate_ready(true));
	CHECK(replacement.commit(8, true));
}

const char* program;

/* usage_child:
 *
 * Select the cache before GLib can resolve a user directory, including
 * when the parent runs all cases and has already initialized GTK.
 */
int usage_child()
{
	meowmenu_test::TemporaryTree tree;
	if (!tree.valid() || !g_setenv("XDG_CACHE_HOME", tree.root().c_str(), TRUE)
			|| tree.root() != g_get_user_cache_dir()
			|| !tree.mkdir("xfce4/meowmenu")
			|| !tree.write("xfce4/meowmenu/stats",
					"two words.desktop\t42\t3\nother\t5\t8\ncap\t6\t100000\n"))
		return 1;
	const char* id = "two words.desktop";
	const gint64 start = g_get_real_time() / G_USEC_PER_SEC;
	for (int pass = 0; pass < 2; ++pass)
	{
		{
			UsageStats stats;
			CHECK(stats.get_frecency("missing.desktop", 0.5) == 0.0);
			CHECK(stats.get_frecency(nullptr, 0.5) == 0.0);
			CHECK(stats.get_frecency(id, 0) > 0);
			CHECK(stats.get_frecency("two", 0) == 0);
			CHECK(stats.get_frecency("cap", 0) == 1);
			stats.record_launch(nullptr);
			CHECK(!stats.m_write_idle_id);
			stats.record_launch(id);
			const guint pending = stats.m_write_idle_id;
			stats.record_launch(id);
			stats.record_launch("cap");
			CHECK(pending && pending == stats.m_write_idle_id);
			if (!pass)
			{
				while (g_main_context_iteration(nullptr, FALSE)) {}
				CHECK(!stats.m_write_idle_id);
			}
		}
		while (g_main_context_iteration(nullptr, FALSE)) {}
		UsageStats saved;
		CHECK(saved.m_stats.size() == 3);
		CHECK(saved.m_stats[id].launch_count == 5 + pass * 2);
		CHECK(saved.m_stats[id].last_launch_unix >= start);
		CHECK(saved.m_stats[id].last_launch_unix <= g_get_real_time() / G_USEC_PER_SEC);
		CHECK(saved.m_stats["other"].launch_count == 8);
		CHECK(saved.m_stats["other"].last_launch_unix == 5);
		CHECK(saved.m_stats["cap"].launch_count == 100000);
		if (pass)
		{
			saved.m_stats.clear();
			saved.save();
			std::ifstream disk(saved.m_cache_path);
			CHECK(disk && disk.peek() == EOF);
			CHECK(UsageStats().m_stats.empty());
		}
	}
	return failures ? 1 : 0;
}

/* test_usage_contract:
 *
 * A new process prevents prior lookups from pinning the real cache path.
 */
void test_usage_contract()
{
	gchar* args[] = {const_cast<char*>(program),
			const_cast<char*>("--usage-child"), nullptr};
	int status = -1;
	CHECK(g_spawn_sync(nullptr, args, nullptr, G_SPAWN_SEARCH_PATH,
			nullptr, nullptr, nullptr, nullptr, &status, nullptr));
	CHECK(status == 0);
}

/* test_category_contract:
 *
 * Covers the retained ownership, size-group removal, repeated detach, and
 * active-toggle selection rules used by dynamic category widgets.
 */
void test_category_contract()
{
	if (!ensure_contract_display())
		return;
	GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	g_object_ref_sink(box);
	GtkSizeGroup* width_group = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	std::vector<GtkWidget*> widgets;
	std::vector<GtkWidget*> owned_widgets;
	for (int i = 0; i < 3; ++i)
	{
		GtkWidget* button = gtk_button_new();
		g_object_ref_sink(button);
		owned_widgets.push_back(button);
		gtk_box_pack_start(GTK_BOX(box), button, false, false, 0);
		gtk_size_group_add_widget(width_group, button);
		widgets.push_back(button);
	}
	detach_category_widgets(width_group, widgets);
	CHECK(widgets.empty());
	CHECK(gtk_size_group_get_widgets(width_group) == nullptr);
	GList* children = gtk_container_get_children(GTK_CONTAINER(box));
	CHECK(children == nullptr);
	g_list_free(children);
	detach_category_widgets(width_group, widgets);
	CHECK(widgets.empty());
	for (GtkWidget* button : owned_widgets)
	{
		CHECK(gtk_widget_get_parent(button) == nullptr);
		gtk_widget_destroy(button);
		g_object_unref(button);
	}

	GtkWidget* fallback = gtk_button_new();
	GtkWidget* spacer = gtk_label_new(nullptr);
	GtkWidget* inactive = gtk_toggle_button_new();
	GtkWidget* active = gtk_toggle_button_new();
	g_object_ref_sink(fallback);
	g_object_ref_sink(spacer);
	g_object_ref_sink(inactive);
	g_object_ref_sink(active);
	gtk_box_pack_start(GTK_BOX(box), spacer, false, false, 0);
	gtk_box_pack_start(GTK_BOX(box), inactive, false, false, 0);
	gtk_box_pack_start(GTK_BOX(box), active, false, false, 0);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(active), TRUE);
	CHECK(active_toggle_child_or_default(GTK_CONTAINER(box), fallback) == active);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(active), FALSE);
	CHECK(active_toggle_child_or_default(GTK_CONTAINER(box), fallback) == fallback);
	gtk_container_remove(GTK_CONTAINER(box), spacer);
	gtk_container_remove(GTK_CONTAINER(box), inactive);
	gtk_container_remove(GTK_CONTAINER(box), active);
	for (GtkWidget* widget : {fallback, spacer, inactive, active})
	{
		gtk_widget_destroy(widget);
		g_object_unref(widget);
	}
	gtk_widget_destroy(box);
	g_object_unref(box);
	g_object_unref(width_group);
}

/* test_user_session_relayout_contract:
 *
 * Exercises child reparenting, size-group idempotence, and the physical-edge
 * spacer decision used during repeated Profile and Session relayouts.
 */
void test_user_session_relayout_contract()
{
	if (!ensure_contract_display())
		return;
	GtkWidget* source = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget* target = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget* child = gtk_button_new();
	g_object_ref_sink(source);
	g_object_ref_sink(target);
	g_object_ref_sink(child);
	gtk_box_pack_start(GTK_BOX(source), child, false, false, 0);
	CHECK(meow_box_contains_child(GTK_BOX(source), child));
	CHECK(meow_box_repack_child(GTK_BOX(target), child,
			true, false, true, 4));
	CHECK(!meow_box_contains_child(GTK_BOX(source), child));
	CHECK(meow_box_contains_child(GTK_BOX(target), child));

	GtkSizeGroup* group = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	CHECK(meow_size_group_set_widget(group, child, true));
	CHECK(meow_size_group_set_widget(group, child, true));
	CHECK(meow_size_group_set_widget(group, child, false));
	CHECK(meow_size_group_set_widget(group, child, false));
	CHECK(meow_session_spacer_position(true, true) == 9);
	CHECK(meow_session_spacer_position(true, false) == 0);
	CHECK(meow_session_spacer_position(false, true) == 0);
	CHECK(meow_session_spacer_position(false, false) == 9);

	gtk_widget_destroy(source);
	gtk_widget_destroy(target);
	gtk_widget_destroy(child);
	g_object_unref(source);
	g_object_unref(target);
	g_object_unref(child);
	g_object_unref(group);
}

using Case = void (*)();

struct NamedCase
{
	const char* name;
	Case function;
};

const NamedCase cases[] = {
	{"keyboard", test_keyboard_contract},
	{"focus", test_focus_contract},
	{"geometry", test_geometry_contract},
	{"layout", test_layout_domain_contract},
	{"composition", test_composition_contract},
	{"grid", test_grid_contract},
	{"opacity", test_opacity_contract},
	{"icons", test_icon_contract},
	{"reload", test_reload_contract},
	{"frame", test_frame_contract},
	{"generation", test_generation_contract},
	{"usage", test_usage_contract},
	{"category", test_category_contract},
	{"relayout", test_user_session_relayout_contract},
};

Case find_case(const char* name)
{
	for (const NamedCase& item : cases)
		if (std::strcmp(item.name, name) == 0)
			return item.function;
	return nullptr;
}

}

int main(int argc, char** argv)
{
	program = argv[0];
	if (argc == 2 && !strcmp(argv[1], "--usage-child"))
		return usage_child();
	const char* requested = nullptr;
	for (int i = 1; i < argc; ++i)
	{
		if (std::strncmp(argv[i], "--case=", 7) == 0)
			requested = argv[i] + 7;
	}
	if (!requested)
	{
		for (const NamedCase& item : cases)
			item.function();
	}
	else if (Case function = find_case(requested))
		function();
	else
		return 2;
	if (failures != 0)
		return 1;
	if (display_unavailable)
		return 77;
	return 0;
}
