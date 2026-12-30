/*
 * Copyright (C) 2013 Graeme Gott <graeme@gottcode.org>
 *
 * This library is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this library.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef WHISKERMENU_WINDOW_H
#define WHISKERMENU_WINDOW_H

#include <functional>
#include <vector>

#include <gtk/gtk.h>

#include "interactive-resize.h"
#include "menu-composition.h"
#include "menu-mode-state.h"
#include "sidebar-layout.h"
#include "theme-fallback.h"
#include "window-keyboard.h"

namespace WhiskerMenu
{

class ApplicationsPage;
class CategoryButton;
class FavoritesPage;
class Page;
class PlacesPage;
class Plugin;
class Profile;
class Resizer;
class RecentPage;
class ResultSurface;
class SearchPage;
class Settings;

class Window
{
public:
	Window(Settings* settings, Plugin* plugin);
	~Window();

	Window(const Window&) = delete;
	Window(Window&&) = delete;
	Window& operator=(const Window&) = delete;
	Window& operator=(Window&&) = delete;

	enum Position
	{
		PositionAtButton,
		PositionAtCursor,
		PositionAtCenter
	};

	enum class DismissReason
	{
		Explicit,
		FocusLoss
	};

	GtkWidget* get_widget() const
	{
		return GTK_WIDGET(m_window);
	}

	GtkEntry* get_search_entry() const
	{
		return m_search_entry;
	}

	ApplicationsPage* get_applications() const
	{
		return m_applications;
	}

	FavoritesPage* get_favorites() const
	{
		return m_favorites;
	}

	RecentPage* get_recent() const
	{
		return m_recent;
	}

	Page* get_active_page();

	PlacesPage* get_places() const { return m_places; }
	bool is_places_active() const { return m_places_active; }
	void switch_mode(bool to_places);
	int get_result_toplevel_width_authority() const;
	int get_result_viewport_width_cap() const;

	/* dismiss:
	 * @reason: why the menu is closing; only FocusLoss suppresses the panel
	 *          notification used by explicit toggle and activation paths.
	 *
	 * Cancels resize work, persists the current menu state, clears transient UI,
	 * hides the window, and restores the configured default page.
	 */
	void dismiss(DismissReason reason);

	/* perform_then_dismiss:
	 * @action: synchronous action that may depend on the current result model.
	 *
	 * Runs @action before dismissal can clear filters or replace model objects.
	 * The callback is consumed synchronously and is not retained by Window.
	 */
	void perform_then_dismiss(const std::function<void()>& action);
	void show(const Position position);
	bool interactive_resize_begin(
			InteractiveResize::Direction direction,
			InteractiveResize::BackendPolicy policy,
			const InteractiveResize::PointerSample& pointer);
	bool interactive_resize_step(
			const InteractiveResize::PointerSample& pointer);
	bool interactive_resize_complete(
			const InteractiveResize::PointerSample& pointer);
	bool interactive_resize_cancel();
	void set_child_has_focus();
	/* detach_categories:
	 *
	 * Ends the current dynamic application-category borrow epoch. The window
	 * removes borrowed category widgets from its containers and forgets them,
	 * but ownership remains with ApplicationsPage/CategoryButton.
	 */
	void detach_categories();
	/* refresh_layout:
	 *
	 * Re-applies current settings to the existing window without invalidating
	 * Garcon application/category contents. If the menu is open, it also
	 * re-runs the visible sizing and placement pass.
	 */
	void refresh_layout();
	void set_categories(const std::vector<CategoryButton*>& categories);
	void set_items();
	void set_loaded();
	void unset_items();

private:
	ResultSurface* get_active_result_surface();

	/* sync_category_label_width:
	 *
	 * After initial setup and category changes, apply the widest capped
	 * Apps or Places label to both groups to prevent width jumps.
	 */
	void sync_category_label_width();
	void bind_category_focus_adjustments();
	void reveal_active_category();

	GtkWidget* get_active_category_button();
	gboolean on_key_press_event(GtkWidget* widget, GdkEventKey* key_event);
	gboolean on_key_press_event_after(GtkWidget* widget, GdkEventKey* key_event);

	/* keyboard_navigate_category:
	 * @target: the category radio button to move keyboard focus to (already
	 *          confirmed visible/sensitive/focusable; must not be NULL).
	 *
	 * Guard focus during toggles and suppress hover until pointer motion.
	 * Hover mode activates immediately. Otherwise Enter or Space commits
	 * the focused category.
	 */
	void keyboard_navigate_category(GtkWidget* target);
	bool dispatch_directional_navigation(Keyboard::PhysicalDirection direction);

	/* current_menu_state:
	 *
	 * Returns Searching iff the search entry holds at least one
	 * character, Browsing otherwise. Used by the focus router to skip
	 * the inert sidebar while typing.
	 */
	Keyboard::MenuState current_menu_state() const;
	gboolean on_map_event();
	void on_state_flags_changed(GtkWidget* widget);
	void on_screen_changed(GtkWidget* widget);
	gboolean on_draw_event(GtkWidget* widget, cairo_t* cr);

	/* apply_window_shape:
	 * @width:      current window allocation width in pixels.
	 * @height:     current window allocation height in pixels.
	 * @radius:     clamped corner radius in pixels (0 = square).
	 * @composited: true when an RGBA visual / compositor is available.
	 *
	 * HACK: Native children bypass the Cairo clip. Mask the window only
	 * when geometry or compositing changes, clearing the mask for zero
	 * radius or no compositor.
	 */
	void apply_window_shape(int width, int height, int radius, bool composited);

	void update_background_css();
	void schedule_style_refresh();
	void refresh_theme_metrics();
	void update_view_redraw_safeguards();
	void prepare_results_width_resize(int current_width,
			int requested_width);
	void check_scrollbar_needed();
	void favorites_toggled(GtkToggleButton* button);
	void recent_toggled(GtkToggleButton* button);
	void category_toggled(GtkToggleButton* button);
	void center_window();
	void move_window();
	// Centred follows the panel without a gap during resize. Unknown modes
	// dock.
	bool centered_layout() const;
	void clear_resize_handles();
	InteractiveResize::DisplaySignature resize_display_signature(
			GdkMonitor* monitor) const;
	void start_resize_display_watch(GdkMonitor* monitor);
	void stop_resize_display_watch();
	void validate_resize_display();
	void apply_resize_rectangle(
			const InteractiveResize::Rectangle& rectangle);
	void schedule_resize_frame();
	void cancel_resize_frame();
	void settle_resize_position();
	bool set_size(int width, int height);
	void reset_default_button();
	void show_favorites();
	void show_default_page();
	void apply_menu_mode(MenuMode requested_mode,
			MenuModeTransition transition);
	MenuContentTarget current_menu_content() const;
	void search();
	void update_layout();
	void apply_menu_composition(const MenuComposition& composition);
	void apply_places_setting_side_effects(const gchar* property);
	void apply_live_presentation_setting(const gchar* property);

	/* set_mode_button_content:
	 * @button: one of the Apps/Places mode toggles.
	 * @show_icons: TRUE for a themed icon child, FALSE for the text label.
	 * @icon_chain: NULL-terminated icon fallback chain used when @show_icons.
	 * @short_label: gettext-translated short name ("Apps"/"Places") used to
	 *         build the visible text-mode label.
	 * @long_label: gettext-translated descriptive name ("Applications"/"Places")
	 *         used for the tooltip + accessible name in both modes, so the full
	 *         meaning survives even in icon-only mode.
	 * @icon_size: GTK theme size role used for the image request.
	 * @icon_px: pixel size for the icon child, derived from the toggle's region.
	 *         A negative value preserves @icon_size exactly when no usable
	 *         region metric is available.
	 *
	 * Preserve toggle state and styling. Resize existing images in place
	 * when category icon size changes.
	 */
	void set_mode_button_content(GtkToggleButton* button, bool show_icons,
			const char* const* icon_chain, const char* short_label,
			const char* long_label, GtkIconSize icon_size, int icon_px);

	/* apply_switch_presentation:
	 * @pres: the computed presentation for this layout pass.
	 *
	 * Hold references while moving the switch between categories and
	 * Search. Apply @pres without writing settings.
	 */
	void apply_switch_presentation(const SelectorPresentation& presentation);
	void update_favourite_drop_targets();
	bool application_favourites_drop_available() const;
	bool places_favourites_drop_available() const;
	gboolean on_application_favourites_drag_motion(GdkDragContext* context,
			guint time);
	gboolean on_places_favourites_drag_motion(GdkDragContext* context,
			guint time);
	void on_favourite_drag_leave(GtkWidget* widget);
	void on_application_favourites_drag_data_received(GdkDragContext* context,
			GtkSelectionData* data, guint info, guint time);
	void on_places_favourites_drag_data_received(GdkDragContext* context,
			GtkSelectionData* data, guint info, guint time);

private:
	Settings* const m_settings;
	Plugin* m_plugin;

	GtkWindow* m_window;
	GtkFrame* m_frame;

	GtkStack* m_window_stack;
	GtkSpinner* m_window_load_spinner;

	GtkBox* m_vbox;
	// Stable row containers. The historical aliases remain while the Full
	// Screen path is replaced independently.
	GtkBox* m_primary_row;
	GtkBox* m_primary_middle;
	GtkBox* m_secondary_row;
	GtkBox* m_title_box;
	GtkBox* m_commands_box;
	GtkBox* m_search_box;
	GtkStack* m_contents_stack;
	GtkGrid* m_contents_box;
	GtkBox* m_categories_box;
	GtkStack* m_panels_stack;
	GtkCssProvider* m_css_provider;

	Resizer* m_resize[8];
	Position m_position;
	GdkRectangle m_monitor;
	GdkRectangle m_workarea;

	Profile* m_profile;
	// Empty, non-focusable primary-row column used above a visible windowed
	// vertical sidebar when Profile content is disabled.
	GtkWidget* m_sidebar_header_reserve;

	GtkWidget* m_commands_spacer;
	GtkWidget* m_commands_button[9];
	gulong m_command_slots[9];

	GtkEntry* m_search_entry;


	SearchPage* m_search_results;
	FavoritesPage* m_favorites;
	RecentPage* m_recent;
	ApplicationsPage* m_applications;
	GtkWidget* m_favorites_heading;
	GtkWidget* m_recent_heading;

	PlacesPage* m_places;
	GtkBox* m_mode_selector_box;
	GtkToggleButton* m_mode_btn_apps;
	GtkToggleButton* m_mode_btn_places;
	CategoryButton* m_places_home_btn;
	CategoryButton* m_places_history_btn;
	CategoryButton* m_places_fav_btn;
	bool m_places_active;
	bool m_mode_switch_in_progress;
	// Transient keyboard-origin guard for sidebar category activation. Set true
	// only for the span of a keyboard-driven category focus move / activation so
	// the category `toggled` handlers can tell keyboard navigation (keep focus in
	// the sidebar) from pointer selection (hand off to the search entry). Never
	// persisted and never observable across events; cleared immediately after the
	// activation completes. Mirrors the m_mode_switch_in_progress idiom above.
	bool m_keyboard_category_nav;
	gulong m_places_property_slot;
	gulong m_live_settings_property_slot;
	GtkWidget* m_mode_selector_separator;
	GtkWidget* m_category_group_separator;
	std::vector<GtkWidget*> m_app_category_widgets;
	// Rebuild the width measurement set whenever categories change.
	std::vector<CategoryButton*> m_app_categories;

	GtkScrolledWindow* m_sidebar;
	// Created on first strip layout. The mode switch lives elsewhere.
	GtkScrolledWindow* m_strip_scroll;
	// Centre strip categories with spacers that collapse on overflow.
	GtkWidget* m_strip_lead_spacer;
	GtkWidget* m_strip_trail_spacer;
	// Reparent only on transitions between vertical (1), strip (2) and
	// hidden (3).
	int m_sidebar_struct;
	GtkBox* m_category_buttons;
	CategoryButton* m_default_button;
	// NOTE: ignore_hidden=FALSE keeps the sidebar at the widest button's
	// width even while some buttons are hidden during an Apps↔Places switch.
	GtkSizeGroup* m_category_width_group;
	// Forces the two Apps/Places mode buttons to equal width in every layout
	// and preset, surviving the icon↔text child swap.
	GtkSizeGroup* m_mode_button_size_group;

	GdkRectangle m_geometry;
	bool m_layout_ltr;
	bool m_layout_categories_horizontal;
	bool m_layout_vertical_sidebar;
	CompositionSidebar m_layout_sidebar_position;
	bool m_layout_sidebar_enabled;
	unsigned int m_layout_available_session_actions;
	MenuComposition m_composition;
	MenuLayoutSnapshot m_layout_snapshot;
	ThemeSurfacePalette m_surface_palette;
	ThemeLayoutMetrics m_layout_metrics;
	guint m_style_refresh_source;
	bool m_style_refresh_running;
	guint m_focus_out_idle;
	int m_profile_shape;
	bool m_supports_alpha;
	// Cache one theme colour for the outer border and row divider.
	GdkRGBA m_separator_rgba = { 0.0, 0.0, 0.0, 1.0 };
	// Cached signature of the last shape mask applied to the toplevel window, so
	// apply_window_shape() re-masks only when the rounded silhouette changes.
	// Initialised to -1 so the first draw always applies a shape.
	int m_shape_width = -1;
	int m_shape_height = -1;
	int m_shape_radius = -1;
	bool m_shape_composited = false;
	bool m_child_has_focus;
	bool m_resizing;
	InteractiveResize::Transaction m_resize_transaction;
	guint m_resize_tick_id;
	GdkMonitor* m_resize_monitor;
	gulong m_resize_monitor_notify_slot;
	gulong m_resize_monitor_removed_slot;
};

}

#endif // WHISKERMENU_WINDOW_H
