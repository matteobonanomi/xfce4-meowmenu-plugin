/*
 * The scroller survives view replacement. Its adjustment must stop calling
 * the old view even if GTK emits another value change after destruction.
 */

#include "support/gtk-fixture.h"
#include "ui/launcher-view.h"
#include "ui/grid-presentation.h"
#include "core/opacity-model.h"
#include "config/xfce-helpers.h"
#include "launcher/command-timeout.h"
#include "launcher/launcher-safety.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>

#include <cstdio>
#include <cstdlib>
#include <unistd.h>

using namespace WhiskerMenu;

namespace
{

int g_failures = 0;

// Keep the redraw count outside the view to detect calls after destruction.
int g_get_widget_calls = 0;

#define CHECK(cond) do { \
		if (!(cond)) { \
			std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++g_failures; \
		} \
	} while (0)

// Minimal concrete LauncherView over a real GtkTreeView. It wires the shared base
// safeguard the same way the production views do (enable_hover_selection on the
// scrollable view widget) and tears the widget down in its destructor exactly as
// LauncherTreeView::~LauncherTreeView does, so the base "destroy" disconnect runs
// under the real lifecycle. Every other override is an inert stub: this test only
// drives the scroll-reveal lifetime path.
class TestLauncherView : public LauncherView
{
public:
	TestLauncherView()
	{
		m_widget = gtk_tree_view_new();
		g_object_ref_sink(m_widget);
		enable_hover_selection(m_widget);
	}

	~TestLauncherView() override
	{
		gtk_widget_destroy(m_widget);
		g_object_unref(m_widget);
	}

	GtkWidget* get_widget() const override
	{
		++g_get_widget_calls;
		return m_widget;
	}

	GtkTreePath* get_cursor() const override { return nullptr; }
	GtkTreePath* get_path_at_pos(int, int) const override { return nullptr; }
	GtkTreePath* get_selected_path() const override { return nullptr; }
	bool is_path_selected(GtkTreePath*) const override { return false; }
	void activate_path(GtkTreePath*) override {}
	void scroll_to_path(GtkTreePath*) override {}
	void select_path(GtkTreePath*) override {}
	void set_cursor(GtkTreePath*) override {}
	bool is_first_visual_row(GtkTreePath*) const override { return false; }

	void set_fixed_height_mode(bool) override {}
	void set_selection_mode(GtkSelectionMode) override {}

	void hide_tooltips() override {}
	void show_tooltips() override {}

	void clear_selection() override {}
	void collapse_all() override {}

	void set_model(GtkTreeModel*) override {}
	void unset_model() override {}

	void set_drag_source(GdkModifierType, const GtkTargetEntry*, gint, GdkDragAction) override {}
	void set_drag_dest(const GtkTargetEntry*, gint, GdkDragAction) override {}
	void unset_drag_source() override {}
	void unset_drag_dest() override {}

	void reload_icon_size() override {}

private:
	GtkWidget* m_widget;
};

} // namespace

int main()
{
	GtkAdjustment* signal_owner = GTK_ADJUSTMENT(
			gtk_adjustment_new(0, 0, 10, 1, 1, 0));
	int signal_calls = 0;
	gulong signal_id = connect(signal_owner, "value-changed",
		[&signal_calls](GtkAdjustment*)
		{
			++signal_calls;
		});
	disconnect_signal(signal_owner, signal_id);
	g_signal_emit_by_name(signal_owner, "value-changed");
	CHECK(signal_calls == 0);
	CHECK(signal_id == 0);
	g_object_unref(signal_owner);

	CHECK(command_timeout_source_is_active(60));
	CHECK(command_timeout_source_is_active(0));
	CHECK(!command_timeout_source_is_active(-1));

	gchar** argv = launcher_editor_argv("xfce-desktop-item-edit",
			"file:///tmp/app '$(touch nope)'.desktop");
	CHECK(argv != nullptr);
	CHECK(g_strcmp0(argv[0], "xfce-desktop-item-edit") == 0);
	CHECK(g_strcmp0(argv[1], "file:///tmp/app '$(touch nope)'.desktop") == 0);
	CHECK(argv[2] == nullptr);
	g_strfreev(argv);

	CHECK(g_strcmp0(xfce_desktop_item_editor(XfceDependencyRegime::Legacy),
			"exo-desktop-item-edit") == 0);
	CHECK(g_strcmp0(xfce_desktop_item_editor(XfceDependencyRegime::Successor),
			"xfce-desktop-item-edit") == 0);

	gchar* relpath = launcher_hide_relpath_for_uri(
			"file:///usr/share/applications/app%20name.desktop",
			"/usr/share/applications");
	CHECK(g_strcmp0(relpath, "applications/app name.desktop") == 0);
	g_free(relpath);
	for (const char* uri : {
			"https://example.invalid/app.desktop",
			"file:///opt/apps/app.desktop",
			"file:///usr/share/applications-other/app.desktop",
			"file:///usr/share/applications/../outside.desktop",
			"smb://example.invalid/app.desktop" })
	{
		CHECK(!launcher_hide_relpath_for_uri(uri, "/usr/share/applications"));
	}

	GError* error = nullptr;
	g_autofree gchar* scratch = g_dir_make_tmp("meow-launcher-safety-XXXXXX", &error);
	CHECK(scratch != nullptr);
	CHECK(error == nullptr);
	g_autofree gchar* applications_dir = g_build_filename(scratch, "applications", nullptr);
	g_autofree gchar* outside_dir = g_build_filename(scratch, "outside", nullptr);
	CHECK(g_mkdir(applications_dir, 0700) == 0);
	CHECK(g_mkdir(outside_dir, 0700) == 0);
	g_autofree gchar* link_path = g_build_filename(applications_dir, "linked", nullptr);
	CHECK(symlink(outside_dir, link_path) == 0);
	g_autofree gchar* escaped_path = g_build_filename(link_path, "app.desktop", nullptr);
	g_autofree gchar* escaped_uri = g_filename_to_uri(escaped_path, nullptr, &error);
	CHECK(escaped_uri != nullptr);
	CHECK(error == nullptr);
	relpath = launcher_hide_relpath_for_uri(escaped_uri, applications_dir);
	CHECK(g_strcmp0(relpath, "applications/linked/app.desktop") == 0);
	g_free(relpath);
	CHECK(g_remove(link_path) == 0);
	CHECK(g_rmdir(outside_dir) == 0);
	CHECK(g_rmdir(applications_dir) == 0);
	CHECK(g_rmdir(scratch) == 0);

	GtkListStore* store = gtk_list_store_new(1, G_TYPE_STRING);
	gtk_list_store_insert_with_values(store, nullptr, -1, 0, "row", -1);
	GtkTreeIter iter;
	GtkTreePath* valid_path = gtk_tree_path_new_from_indices(0, -1);
	GtkTreePath* stale_path = gtk_tree_path_new_from_indices(9, -1);
	CHECK(launcher_model_get_iter(GTK_TREE_MODEL(store), valid_path, &iter));
	CHECK(!launcher_model_get_iter(GTK_TREE_MODEL(store), stale_path, &iter));
	CHECK(!launcher_model_get_iter(GTK_TREE_MODEL(store), nullptr, &iter));
	gtk_tree_path_free(valid_path);
	gtk_tree_path_free(stale_path);
	g_object_unref(store);

	// Constructing the widgets below builds their style contexts, which GTK 3
	// cannot do without a display connection. Skip cleanly on a headless host
	// instead of aborting; CI supplies a virtual display so the safeguard
	// lifetime path still runs under the sanitizers.
	if (const int display = meowmenu_test::display_status("launcher_safeguard_lifecycle"))
		return display;

	GtkWidget* scrolled = gtk_scrolled_window_new(nullptr, nullptr);
	g_object_ref_sink(scrolled);

	TestLauncherView* view = new TestLauncherView();

	// Adding the scrollable view installs the scrolled window's vertical
	// adjustment on it (notify::vadjustment), binding the base safeguard. Enable
	// the guard so the callback takes the active path.
	gtk_container_add(GTK_CONTAINER(scrolled), view->get_widget());
	int before = g_get_widget_calls;
	view->request_content_redraw();
	CHECK(g_get_widget_calls > before);
	before = g_get_widget_calls;
	// Exercise the real decision before binding the translucent view.
	CHECK(meowmenu_effective_background_alpha(60, false) == 1.0);
	using Kind = LauncherViewKind;
	CHECK(!full_redraw_safeguard_required(100, Kind::List, true));
	CHECK(!full_redraw_safeguard_required(100, Kind::IconGrid, false));
	CHECK(full_redraw_safeguard_required(100, Kind::IconGrid, true));
	const bool translucent = full_redraw_safeguard_required(99, Kind::Tree, false);
	CHECK(translucent);
	view->set_full_redraw_safeguard(translucent);
	view->request_content_redraw();
	CHECK(g_get_widget_calls > before);

	// Hold our own ref: the adjustment must outlive the view, like the reused
	// scrolled window's adjustment in production.
	GtkAdjustment* adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scrolled));
	g_object_ref(adj);

	// Live path: with the guarded view alive, a value-changed must reach
	// the safeguard (it calls get_widget()).
	before = g_get_widget_calls;
	g_signal_emit_by_name(adj, "value-changed");
	CHECK(g_get_widget_calls > before);

	// Destroy the view. Its "destroy" (and the adjustment unbinding the scrolled
	// window performs on child removal) must leave no live safeguard handler.
	delete view;

	// the documented behavior: emitting on the surviving adjustment after teardown must NOT reach
	// the safeguard — get_widget() is not called and nothing dereferences the
	// freed view. Against the pre-fix code this emission is a use-after-free.
	before = g_get_widget_calls;
	g_signal_emit_by_name(adj, "value-changed");
	CHECK(g_get_widget_calls == before);

	g_object_unref(adj);
	g_object_unref(scrolled);

	if (g_failures != 0)
	{
		std::fprintf(stderr, "test_launcher_safeguard_lifecycle: %d failure(s)\n", g_failures);
		return EXIT_FAILURE;
	}
	std::printf("test_launcher_safeguard_lifecycle: ok\n");
	return EXIT_SUCCESS;
}
