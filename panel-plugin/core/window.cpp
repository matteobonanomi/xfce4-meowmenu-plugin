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

#include "window.h"

#include "category-lifetime.h"
#include "drag-to-favourites.h"
#include "launcher/applications-page.h"
#include "launcher/category-button.h"
#include "launcher/command.h"
#include "launcher/favorites-page.h"
#include "launcher/launcher.h"
#include "launcher/page.h"
#include "places/favourites-section.h"
#include "places/history-section.h"
#include "places/home-section.h"
#include "places/places-item.h"
#include "ui/launcher-view.h"
#include "ui/grid-presentation.h"
#include "places/places-page.h"
#include "plugin.h"
#include "profile.h"
#include "launcher/recent-page.h"
#include "menu-composition.h"
#include "resizer.h"
#include "opacity-model.h"
#include "search/search-page.h"
#include "settings.h"
#include "sidebar-layout.h"
#include "theme-fallback.h"
#include "user-session-relayout.h"
#include "window-frame.h"
#include "ui/slot.h"
#include "ui/switch-icons.h"
#include "window-keyboard.h"

#include <libxfce4ui/libxfce4ui.h>
#include <gdk/gdkkeysyms.h>

#ifdef HAVE_GTK_LAYER_SHELL
#include <gtk-layer-shell.h>
#endif

#include <algorithm>
#include <ctime>
#include <iterator>
#include <string>
#include <vector>

using namespace WhiskerMenu;

namespace
{

/* selection_data_to_string:
 * @data: GTK selection data from an in-process favourite drop.
 *
 * Copy the desktop ID or URI by length. GTK need not terminate it.
 *
 * Returns: copied payload text, or an empty string when no payload is present.
 */
static std::string selection_data_to_string(GtkSelectionData* data)
{
	if (!data || gtk_selection_data_get_length(data) <= 0)
	{
		return {};
	}

	const guchar* raw = gtk_selection_data_get_data(data);
	if (!raw)
	{
		return {};
	}

	return std::string(reinterpret_cast<const char*>(raw),
			gtk_selection_data_get_length(data));
}

/* scroller_add_child:
 * @scroller: a GtkScrolledWindow that wraps non-scrollable content in a viewport.
 * @child: the widget to (re-)insert.
 *
 * Reuse the viewport left after removal. GTK rejects a second child, so
 * releasing the caller’s reference could otherwise destroy @child.
 */
static void scroller_add_child(GtkScrolledWindow* scroller, GtkWidget* child)
{
	GtkWidget* viewport = gtk_bin_get_child(GTK_BIN(scroller));
	if (GTK_IS_VIEWPORT(viewport))
		gtk_container_add(GTK_CONTAINER(viewport), child);
	else
		gtk_container_add(GTK_CONTAINER(scroller), child);
}

/* focusable_category_siblings:
 * @parent: the GtkBox holding a category GtkRadioButton group.
 *
 * Only visible, sensitive category radios participate in arrow navigation.
 * Physical box order excludes separators and the inactive mode.
 *
 * Returns: heap-allocated GList* of GtkWidget*; the caller frees it with
 * g_list_free (the nodes point at borrowed widgets — do not free those).
 */
static GList* focusable_category_siblings(GtkContainer* parent)
{
	GList* out = nullptr;
	GList* children = gtk_container_get_children(parent);
	for (GList* li = children; li; li = li->next)
	{
		GtkWidget* w = GTK_WIDGET(li->data);
		if (!GTK_IS_RADIO_BUTTON(w))
			continue;
		if (!gtk_widget_get_visible(w) || !gtk_widget_get_sensitive(w)
				|| !gtk_widget_get_can_focus(w))
			continue;
		out = g_list_append(out, w);
	}
	g_list_free(children);
	return out;
}

/* widget_navigation_rect:
 * @widget: live widget whose allocated bounds are requested.
 * @toplevel: coordinate space receiving the translated rectangle.
 * @rectangle: output integer geometry; unchanged when translation fails.
 *
 * Reads visibility, mapping, allocation, and hierarchy coordinates at the
 * moment of one arrow event. No result is cached between events.
 *
 * Returns: true when the widget has a usable positive rectangle.
 */
bool widget_navigation_rect(GtkWidget* widget, GtkWidget* toplevel,
		Keyboard::NavigationRect* rectangle)
{
	if (!widget || !rectangle || !gtk_widget_get_visible(widget)
			|| !gtk_widget_get_mapped(widget))
		return false;
	GtkAllocation allocation = {};
	gtk_widget_get_allocation(widget, &allocation);
	if (allocation.width <= 0 || allocation.height <= 0)
		return false;
	int x = allocation.x;
	int y = allocation.y;
	if (toplevel && toplevel != widget)
	{
		int translated_x = 0;
		int translated_y = 0;
		if (!gtk_widget_translate_coordinates(widget, toplevel,
				0, 0, &translated_x, &translated_y))
			return false;
		x = translated_x;
		y = translated_y;
	}
	*rectangle = Keyboard::NavigationRect(x, y,
			allocation.width, allocation.height);
	return rectangle->is_valid();
}

} // namespace

WhiskerMenu::Window::Window(Settings* settings, Plugin* plugin) :
	m_settings(settings),
	m_plugin(plugin),
	m_window(nullptr),
	m_css_provider(nullptr),
	m_position(PositionAtButton),
	m_monitor{0,0,0,0},
	m_workarea{0,0,0,0},
	m_favorites_heading(nullptr),
	m_recent_heading(nullptr),
	m_places(nullptr),
	m_mode_selector_box(nullptr),
	m_mode_btn_apps(nullptr),
	m_mode_btn_places(nullptr),
	m_places_home_btn(nullptr),
	m_places_history_btn(nullptr),
	m_places_fav_btn(nullptr),
	m_places_active(false),
	m_mode_switch_in_progress(false),
	m_keyboard_category_nav(false),
	m_places_property_slot(0),
	m_live_settings_property_slot(0),
	m_mode_selector_separator(nullptr),
	m_category_group_separator(nullptr),
	m_strip_scroll(nullptr),
	m_strip_lead_spacer(nullptr),
	m_strip_trail_spacer(nullptr),
	m_sidebar_struct(1),
	m_category_width_group(nullptr),
	m_mode_button_size_group(nullptr),
	m_geometry{0,0,1,1},
	m_layout_ltr(true),
	m_layout_categories_horizontal(false),
	m_layout_vertical_sidebar(true),
	m_layout_sidebar_position(CompositionSidebar::Left),
	m_layout_sidebar_enabled(true),
	m_layout_available_session_actions(0),
	m_composition{},
	m_layout_snapshot{},
	m_surface_palette{},
	m_layout_metrics{6, ThemeMetricsSource::SafeFallback},
	m_style_refresh_source(0),
	m_style_refresh_running(false),
	m_focus_out_idle(0),
	m_profile_shape(0),
	m_supports_alpha(false),
	m_child_has_focus(false),
	m_resizing(false),
	m_resize_tick_id(0),
	m_resize_monitor(nullptr),
	m_resize_monitor_notify_slot(0),
	m_resize_monitor_removed_slot(0)
{
	m_window = GTK_WINDOW(gtk_window_new(GTK_WINDOW_TOPLEVEL));
	m_frame = nullptr;
	gtk_widget_set_name(GTK_WIDGET(m_window), "meowmenu-window");
	// Untranslated window title to allow window managers to identify it; not visible to users.
	gtk_window_set_title(m_window, "Meow Menu");
#ifdef HAVE_GTK_LAYER_SHELL
	if (!gtk_layer_is_supported())
#endif
	{
		gtk_window_set_modal(m_window, true);
	}
	gtk_window_set_decorated(m_window, false);
	gtk_window_set_skip_taskbar_hint(m_window, true);
	gtk_window_set_skip_pager_hint(m_window, true);
	gtk_window_set_type_hint(m_window, GDK_WINDOW_TYPE_HINT_MENU);
	gtk_window_stick(m_window);
	gtk_widget_add_events(GTK_WIDGET(m_window), GDK_FOCUS_CHANGE_MASK | GDK_STRUCTURE_MASK);

#ifdef HAVE_GTK_LAYER_SHELL
	if (gtk_layer_is_supported())
	{
		gtk_layer_init_for_window(m_window);

		gtk_layer_set_exclusive_zone(m_window, -1);
		gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_TOP, true);
		gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_BOTTOM, false);
		gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_LEFT, true);
		gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_RIGHT, false);

		gtk_layer_set_keyboard_mode(m_window, GTK_LAYER_SHELL_KEYBOARD_MODE_ON_DEMAND);

		gtk_layer_set_layer(m_window, GTK_LAYER_SHELL_LAYER_OVERLAY);
	}
#endif

	connect(m_window, "enter-notify-event",
		[this](GtkWidget*, GdkEvent*) -> gboolean
		{
			m_child_has_focus = false;
			return GDK_EVENT_PROPAGATE;
		});

	connect(m_window, "focus-in-event",
		[this](GtkWidget*, GdkEvent*) -> gboolean
		{
			m_child_has_focus = false;
			return GDK_EVENT_PROPAGATE;
		});

	connect(m_window, "focus-out-event",
		[this](GtkWidget* widget, GdkEvent*) -> gboolean
		{
			if (m_resizing)
				interactive_resize_cancel();

			if (m_settings->stay_on_focus_out || m_child_has_focus || !gtk_widget_get_visible(widget))
			{
				return GDK_EVENT_PROPAGATE;
			}

			// Needed to make focus out event happen after button press event,
			// otherwise it is impossible to toggle panel button.
			if (m_focus_out_idle == 0)
				m_focus_out_idle = g_idle_add(
				+[](gpointer user_data) -> gboolean
				{
					Window* self = static_cast<Window*>(user_data);
					// Clear ownership before dismissal because hiding can synchronously
					// trigger panel callbacks that inspect the Window lifecycle.
					self->m_focus_out_idle = 0;
					self->dismiss(DismissReason::FocusLoss);
					return G_SOURCE_REMOVE;
				},
			this);

			return GDK_EVENT_PROPAGATE;
		});

	connect(m_window, "key-press-event",
		[this](GtkWidget* widget, GdkEvent* event) -> gboolean
		{
			return on_key_press_event(widget, reinterpret_cast<GdkEventKey*>(event));
		});

	connect(m_window, "key-press-event",
		[this](GtkWidget* widget, GdkEvent* event) -> gboolean
		{
			return on_key_press_event_after(widget, reinterpret_cast<GdkEventKey*>(event));
		},
		Connect::After);

	connect(m_window, "map-event",
		[this](GtkWidget*, GdkEvent*) -> gboolean
		{
			return on_map_event();
		});

	connect(m_window, "unmap-event",
		[this](GtkWidget*, GdkEvent*) -> gboolean
		{
			if (m_resizing)
				interactive_resize_cancel();
			return GDK_EVENT_PROPAGATE;
		});

	connect(m_window, "state-flags-changed",
		[this](GtkWidget* widget, GtkStateFlags)
		{
			on_state_flags_changed(widget);
		});

	g_signal_connect(G_OBJECT(m_window), "delete-event", G_CALLBACK(&gtk_widget_hide_on_delete), nullptr);

	// Structural container only — the frame no longer carries a visible border.
	// The rounded draw path owns the border. A frame shadow adds a square
	// outline.
	m_frame = GTK_FRAME(gtk_frame_new(nullptr));
	gtk_frame_set_shadow_type(m_frame, GTK_SHADOW_NONE);
	gtk_container_add(GTK_CONTAINER(m_window), GTK_WIDGET(m_frame));

	m_window_stack = GTK_STACK(gtk_stack_new());
	gtk_container_add(GTK_CONTAINER(m_frame), GTK_WIDGET(m_window_stack));

	m_window_load_spinner = GTK_SPINNER(gtk_spinner_new());
	gtk_widget_set_halign(GTK_WIDGET(m_window_load_spinner), GTK_ALIGN_CENTER);
	gtk_widget_set_valign(GTK_WIDGET(m_window_load_spinner), GTK_ALIGN_CENTER);
	gtk_stack_add_named(m_window_stack, GTK_WIDGET(m_window_load_spinner), "load");

	m_resize[Resizer::TopLeft] = new Resizer(Resizer::TopLeft, this);
	m_resize[Resizer::Top] = new Resizer(Resizer::Top, this);
	m_resize[Resizer::TopRight] = new Resizer(Resizer::TopRight, this);
	m_resize[Resizer::Left] = new Resizer(Resizer::Left, this);
	m_resize[Resizer::Right] = new Resizer(Resizer::Right, this);
	m_resize[Resizer::BottomLeft] = new Resizer(Resizer::BottomLeft, this);
	m_resize[Resizer::Bottom] = new Resizer(Resizer::Bottom, this);
	m_resize[Resizer::BottomRight] = new Resizer(Resizer::BottomRight, this);

	m_profile = new Profile(m_settings, this);

	// Share the monotonic 250 ms debounce across session buttons so held
	// Enter cannot trigger adjacent commands.
	static Keyboard::ActivationDebounce s_command_debounce;
	for (int i = 0; i < 9; ++i)
	{
		m_commands_button[i] = m_settings->command[i]->get_button();
		// Include session buttons in keyboard traversal.
		gtk_widget_set_can_focus(m_commands_button[i], TRUE);
		gtk_style_context_add_class(gtk_widget_get_style_context(m_commands_button[i]),
				"meow-focus-ring");
		m_command_slots[i] = connect(m_commands_button[i], "clicked",
			[this](GtkButton*)
			{
				if (!s_command_debounce.accept(g_get_monotonic_time()))
				{
					return;
				}
				dismiss(DismissReason::Explicit);
			});
	}

	// Skip decorative Profile widgets so Tab reaches the first visible
	// command.
	if (m_profile)
	{
		gtk_widget_set_can_focus(m_profile->get_picture(), FALSE);
		gtk_widget_set_can_focus(m_profile->get_username(), FALSE);
	}

	m_search_entry = GTK_ENTRY(gtk_search_entry_new());
	gtk_window_set_focus(m_window, GTK_WIDGET(m_search_entry));

	connect(m_search_entry, "changed",
		[this](GtkEditable*)
		{
			search();
		});

	connect(m_search_entry, "button-press-event",
		[this](GtkWidget*, GdkEventButton*) -> gboolean
		{
			if (m_places_active)
				m_places->note_deliberate_navigation();
			return GDK_EVENT_PROPAGATE;
		});

	// Enter activates the first match once per burst. Empty results do
	// nothing.
	connect(m_search_entry, "activate",
		[this](GtkEntry*)
		{
			const gchar* text = gtk_entry_get_text(m_search_entry);
			if (xfce_str_is_empty(text))
			{
				return;
			}
			m_search_results->activate_first();
		});

	connect(m_search_entry, "populate-popup",
		[this](GtkEntry*, GtkWidget*)
		{
			set_child_has_focus();
		});

	m_favorites = new FavoritesPage(m_settings, this);
	m_favorites->set_item_inserted_callback(
		[this]()
		{
			show_favorites();
		});

	CategoryButton* favorites_button = m_favorites->get_button();
	connect(favorites_button->get_widget(), "toggled",
		[this](GtkToggleButton* button)
		{
			favorites_toggled(button);
		});
	connect(favorites_button->get_widget(), "drag-motion",
		[this](GtkWidget*, GdkDragContext* context, gint, gint, guint time) -> gboolean
		{
			return on_application_favourites_drag_motion(context, time);
		});
	connect(favorites_button->get_widget(), "drag-leave",
		[this](GtkWidget* widget, GdkDragContext*, guint)
		{
			on_favourite_drag_leave(widget);
		});
	connect(favorites_button->get_widget(), "drag-data-received",
		[this](GtkWidget*, GdkDragContext* context, gint, gint, GtkSelectionData* data,
				guint info, guint time)
		{
			on_application_favourites_drag_data_received(context, data, info, time);
		});

	m_recent = new RecentPage(m_settings, this);

	CategoryButton* recent_button = m_recent->get_button();
	recent_button->join_group(favorites_button);
	connect(recent_button->get_widget(), "toggled",
		[this](GtkToggleButton* button)
		{
			recent_toggled(button);
		});

	m_applications = new ApplicationsPage(m_settings, this);
	CategoryActivation* category_activation =
			m_applications->get_category_activation();
	favorites_button->set_activation_policy(category_activation);
	recent_button->set_activation_policy(category_activation);

	CategoryButton* applications_button = m_applications->get_button();
	applications_button->join_group(recent_button);
	connect(applications_button->get_widget(), "toggled",
		[this](GtkToggleButton* button)
		{
			category_toggled(button);
		});

	// Places mode — built unconditionally; visibility is gated
	// on m_settings->places_enabled in update_layout().
	m_places = new PlacesPage(m_settings, this);

	{
		GIcon* home_icon = g_themed_icon_new(m_places->get_home_section()->get_icon_name());
		m_places_home_btn = new CategoryButton(m_settings, category_activation,
				home_icon,
				m_places->get_home_section()->get_display_name());
		g_object_unref(home_icon);

		GIcon* hist_icon = g_themed_icon_new(m_places->get_history_section()->get_icon_name());
		m_places_history_btn = new CategoryButton(m_settings, category_activation,
				hist_icon,
				m_places->get_history_section()->get_display_name());
		g_object_unref(hist_icon);
		m_places_history_btn->join_group(m_places_home_btn);

		GIcon* fav_icon = g_themed_icon_new(m_places->get_favourites_section()->get_icon_name());
		m_places_fav_btn = new CategoryButton(m_settings, category_activation,
				fav_icon,
				m_places->get_favourites_section()->get_display_name());
		g_object_unref(fav_icon);
		m_places_fav_btn->join_group(m_places_history_btn);
	}

	// Pointer activation focuses Search. Keep keyboard focus in Places for
	// arrow navigation.
	connect(m_places_home_btn->get_widget(), "toggled",
		[this](GtkToggleButton* b)
		{
			if (!gtk_toggle_button_get_active(b))
				return;
			m_places->set_active_section(m_places->get_home_section());
			gtk_stack_set_visible_child_name(m_panels_stack, "places");
			m_places->present();
			if (!m_keyboard_category_nav)
				gtk_widget_grab_focus(GTK_WIDGET(m_search_entry));
		});
	connect(m_places_history_btn->get_widget(), "toggled",
		[this](GtkToggleButton* b)
		{
			if (!gtk_toggle_button_get_active(b))
				return;
			m_places->set_active_section(m_places->get_history_section());
			gtk_stack_set_visible_child_name(m_panels_stack, "places");
			m_places->present();
			if (!m_keyboard_category_nav)
				gtk_widget_grab_focus(GTK_WIDGET(m_search_entry));
		});
	connect(m_places_fav_btn->get_widget(), "toggled",
		[this](GtkToggleButton* b)
		{
			if (!gtk_toggle_button_get_active(b))
				return;
			m_places->set_active_section(m_places->get_favourites_section());
			gtk_stack_set_visible_child_name(m_panels_stack, "places");
			m_places->present();
			if (!m_keyboard_category_nav)
				gtk_widget_grab_focus(GTK_WIDGET(m_search_entry));
		});
	connect(m_places_fav_btn->get_widget(), "drag-motion",
		[this](GtkWidget*, GdkDragContext* context, gint, gint, guint time) -> gboolean
		{
			return on_places_favourites_drag_motion(context, time);
		});
	connect(m_places_fav_btn->get_widget(), "drag-leave",
		[this](GtkWidget* widget, GdkDragContext*, guint)
		{
			on_favourite_drag_leave(widget);
		});
	connect(m_places_fav_btn->get_widget(), "drag-data-received",
		[this](GtkWidget*, GdkDragContext* context, gint, gint, GtkSelectionData* data,
				guint info, guint time)
		{
			on_places_favourites_drag_data_received(context, data, info, time);
		});

	// Mode selector: two toggle buttons forming a manual radio group.
	m_mode_selector_box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0));
	g_object_ref_sink(m_mode_selector_box);
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_mode_selector_box)),
			"places-mode-selector");
	m_mode_btn_apps = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label(_("Apps")));
	m_mode_btn_places = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label(_("Places")));
	gtk_button_set_relief(GTK_BUTTON(m_mode_btn_apps), GTK_RELIEF_NONE);
	gtk_button_set_relief(GTK_BUTTON(m_mode_btn_places), GTK_RELIEF_NONE);
	// No Alt-mnemonic activation on the mode toggles — the labels
	// "Apps"/"Places" must render verbatim, not as "_Apps"/"_Places".
	gtk_button_set_use_underline(GTK_BUTTON(m_mode_btn_apps),   FALSE);
	gtk_button_set_use_underline(GTK_BUTTON(m_mode_btn_places), FALSE);
	// Expose the keyboard ring to theme overrides.
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_mode_btn_apps)),
			"meow-focus-ring");
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_mode_btn_places)),
			"meow-focus-ring");
	gtk_toggle_button_set_active(m_mode_btn_apps, true);
	gtk_box_pack_start(m_mode_selector_box, GTK_WIDGET(m_mode_btn_apps), true, true, 0);
	gtk_box_pack_start(m_mode_selector_box, GTK_WIDGET(m_mode_btn_places), true, true, 0);
	// Keep equal widths through icon swaps and strip moves.
	m_mode_button_size_group = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	gtk_size_group_add_widget(m_mode_button_size_group, GTK_WIDGET(m_mode_btn_apps));
	gtk_size_group_add_widget(m_mode_button_size_group, GTK_WIDGET(m_mode_btn_places));

	connect(m_mode_btn_apps, "toggled",
		[this](GtkToggleButton* b)
		{
			if (m_mode_switch_in_progress) return;
			if (gtk_toggle_button_get_active(b))
				switch_mode(false);
			else if (!gtk_toggle_button_get_active(m_mode_btn_places))
				gtk_toggle_button_set_active(b, true);
		});
	connect(m_mode_btn_places, "toggled",
		[this](GtkToggleButton* b)
		{
			if (m_mode_switch_in_progress) return;
			if (gtk_toggle_button_get_active(b))
				switch_mode(true);
			else if (!gtk_toggle_button_get_active(m_mode_btn_apps))
				gtk_toggle_button_set_active(b, true);
		});

	// Tab and Shift+Tab switch modes directly. Keep pointer toggles
	// outside GTK focus traversal to avoid accidental arrow activation.
	gtk_widget_set_can_focus(GTK_WIDGET(m_mode_btn_apps),   FALSE);
	gtk_widget_set_can_focus(GTK_WIDGET(m_mode_btn_places), FALSE);

	m_search_results = new SearchPage(m_settings, this);

	GtkBox* search_results = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0));
	gtk_box_pack_start(search_results, m_search_results->get_calculator_result(), false, false, 0);
	gtk_box_pack_start(search_results, m_search_results->get_message(), false, false, 0);
	gtk_box_pack_start(search_results, m_search_results->get_widget(), true, true, 0);
	gtk_container_set_border_width(GTK_CONTAINER(search_results), 0);

	GtkGrid* grid = GTK_GRID(gtk_grid_new());
	gtk_grid_attach(grid, m_resize[Resizer::TopLeft]->get_widget(), 0, 0, 1, 1);
	gtk_grid_attach(grid, m_resize[Resizer::Top]->get_widget(), 1, 0, 1, 1);
	gtk_grid_attach(grid, m_resize[Resizer::TopRight]->get_widget(), 2, 0, 1, 1);
	gtk_grid_attach(grid, m_resize[Resizer::Left]->get_widget(), 0, 1, 1, 1);
	gtk_grid_attach(grid, m_resize[Resizer::Right]->get_widget(), 2, 1, 1, 1);
	gtk_grid_attach(grid, m_resize[Resizer::BottomLeft]->get_widget(), 0, 2, 1, 1);
	gtk_grid_attach(grid, m_resize[Resizer::Bottom]->get_widget(), 1, 2, 1, 1);
	gtk_grid_attach(grid, m_resize[Resizer::BottomRight]->get_widget(), 2, 2, 1, 1);
	gtk_stack_add_named(m_window_stack, GTK_WIDGET(grid), "contents");

	m_vbox = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 6));
	gtk_container_set_border_width(GTK_CONTAINER(m_vbox), 0);
	gtk_grid_attach(grid, GTK_WIDGET(m_vbox), 1, 1, 1, 1);

	m_commands_box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0));
	m_commands_spacer = gtk_label_new(nullptr);
	gtk_box_pack_start(m_commands_box, m_commands_spacer, true, true, 0);
	for (auto command : m_commands_button)
	{
		gtk_box_pack_start(m_commands_box, command, false, false, 0);
	}

	m_title_box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6));
	m_primary_row = m_title_box;
	m_primary_middle = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6));
	m_sidebar_header_reserve = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_can_focus(m_sidebar_header_reserve, FALSE);
	g_object_ref_sink(m_primary_middle);
	gtk_box_pack_start(m_vbox, GTK_WIDGET(m_title_box), false, false, 0);
	gtk_box_pack_start(m_title_box, m_profile->get_widget(), false, false, 0);
	gtk_box_pack_start(m_title_box, m_sidebar_header_reserve,
			false, false, 0);
	gtk_box_pack_start(m_title_box, GTK_WIDGET(m_commands_box), false, false, 0);

	m_search_box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6));
	m_secondary_row = m_search_box;
	gtk_box_pack_start(m_vbox, GTK_WIDGET(m_search_box), false, true, 0);
	gtk_box_pack_start(m_search_box, GTK_WIDGET(m_search_entry), true, true, 0);

	m_contents_stack = GTK_STACK(gtk_stack_new());
	m_contents_box = GTK_GRID(gtk_grid_new());
	gtk_grid_set_column_spacing(m_contents_box, 6);
	gtk_grid_set_row_spacing(m_contents_box, 0);
	gtk_stack_add_named(m_contents_stack, GTK_WIDGET(m_contents_box), "contents");
	gtk_box_pack_start(m_vbox, GTK_WIDGET(m_contents_stack), true, true, 0);

	m_categories_box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0));
	gtk_grid_attach(m_contents_box, GTK_WIDGET(m_categories_box), 0, 0, 2, 1);

	m_panels_stack = GTK_STACK(gtk_stack_new());
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_panels_stack)),
		"applications-area");
	gtk_grid_attach(m_contents_box, GTK_WIDGET(m_panels_stack), 0, 1, 1, 1);
	gtk_widget_set_hexpand(GTK_WIDGET(m_panels_stack), true);
	gtk_widget_set_vexpand(GTK_WIDGET(m_panels_stack), true);
	GtkWidget* favorites_outer = meow::meowmenu_create_default_heading_page(
			m_favorites->get_widget(), _("FAVORITES"), &m_favorites_heading);
	GtkWidget* recent_outer = meow::meowmenu_create_default_heading_page(
			m_recent->get_widget(), _("RECENTLY USED"), &m_recent_heading);
	gtk_stack_add_named(m_panels_stack, favorites_outer, "favorites");
	gtk_stack_add_named(m_panels_stack, recent_outer, "recent");
	// Include the default heading above results when navigation is hidden.
	gtk_stack_add_named(m_panels_stack, m_applications->get_outer_widget(), "applications");
	// Search results live inside the applications area so the sidebar remains visible
	// while the user types. This applies to all layout modes, not just fullscreen.
	gtk_stack_add_named(m_panels_stack, GTK_WIDGET(search_results), "search");

	// Wrap PlacesPage with its empty-state label, same pattern as search_results.
	GtkBox* places_box = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0));
	gtk_box_pack_start(places_box, m_places->get_message(), false, false, 0);
	gtk_box_pack_start(places_box, m_places->get_widget(), true, true, 0);
	gtk_stack_add_named(m_panels_stack, GTK_WIDGET(places_box), "places");

	m_category_buttons = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 0));
	gtk_box_pack_start(m_category_buttons, GTK_WIDGET(m_mode_selector_box), false, false, 0);
	m_mode_selector_separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_box_pack_start(m_category_buttons, m_mode_selector_separator, false, false, 4);
	gtk_box_pack_start(m_category_buttons, favorites_button->get_widget(), false, false, 0);
	gtk_box_pack_start(m_category_buttons, recent_button->get_widget(), false, false, 0);
	gtk_box_pack_start(m_category_buttons, applications_button->get_widget(), false, false, 0);
	gtk_box_pack_start(m_category_buttons, m_places_home_btn->get_widget(), false, false, 0);
	gtk_box_pack_start(m_category_buttons, m_places_history_btn->get_widget(), false, false, 0);
	gtk_box_pack_start(m_category_buttons, m_places_fav_btn->get_widget(), false, false, 0);
	m_category_group_separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_box_pack_start(m_category_buttons, m_category_group_separator,
			false, false, 4);

	// Align visible buttons within a mode. NOTE: hidden members size
	// unreliably, so sync_category_label_width() sets the cross-mode
	// floor.
	// HACK: gtk_size_group_set_ignore_hidden() is deprecated since GTK 3.22
	// (the behaviour it controls became the default in GTK 4), but GTK 3 still
	// requires the explicit call.  Suppress the deprecation warning locally.
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	m_category_width_group = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	gtk_size_group_set_ignore_hidden(m_category_width_group, FALSE);
G_GNUC_END_IGNORE_DEPRECATIONS
	// Include hidden sections to stabilize width across mode changes.
	gtk_size_group_add_widget(m_category_width_group, favorites_button->get_widget());
	gtk_size_group_add_widget(m_category_width_group, recent_button->get_widget());
	gtk_size_group_add_widget(m_category_width_group, applications_button->get_widget());
	gtk_size_group_add_widget(m_category_width_group, m_places_home_btn->get_widget());
	gtk_size_group_add_widget(m_category_width_group, m_places_history_btn->get_widget());
	gtk_size_group_add_widget(m_category_width_group, m_places_fav_btn->get_widget());

	// Measure built-ins now and repeat when categories arrive.
	sync_category_label_width();

	// NOTE: Box style changes track theme and scale without child hover.
	// Size requests cannot retrigger style updates.
	connect(GTK_WIDGET(m_category_buttons), "style-updated",
		[this](GtkWidget*)
		{
			sync_category_label_width();
			schedule_style_refresh();
		});

	m_sidebar = GTK_SCROLLED_WINDOW(gtk_scrolled_window_new(nullptr, nullptr));
	gtk_grid_attach(m_contents_box, GTK_WIDGET(m_sidebar), 1, 1, 1, 1);
	gtk_scrolled_window_set_propagate_natural_height(m_sidebar, true);
	gtk_scrolled_window_set_shadow_type(m_sidebar, GTK_SHADOW_NONE);
	gtk_scrolled_window_set_policy(m_sidebar, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_overlay_scrolling(m_sidebar, TRUE);
	gtk_container_add(GTK_CONTAINER(m_sidebar), GTK_WIDGET(m_category_buttons));

	// Create both hosts before taking the opening snapshot so layout moves
	// existing widgets.
	m_strip_scroll = GTK_SCROLLED_WINDOW(
			gtk_scrolled_window_new(nullptr, nullptr));
	gtk_scrolled_window_set_shadow_type(m_strip_scroll, GTK_SHADOW_NONE);
	gtk_scrolled_window_set_policy(m_strip_scroll,
			GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
	gtk_scrolled_window_set_overlay_scrolling(m_strip_scroll, TRUE);
	gtk_scrolled_window_set_propagate_natural_width(m_strip_scroll, FALSE);
	gtk_box_pack_start(m_categories_box, GTK_WIDGET(m_strip_scroll),
			true, true, 0);
	m_strip_lead_spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	m_strip_trail_spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_hexpand(m_strip_lead_spacer, TRUE);
	gtk_widget_set_hexpand(m_strip_trail_spacer, TRUE);
	gtk_box_pack_start(m_category_buttons, m_strip_lead_spacer, true, true, 0);
	gtk_box_pack_start(m_category_buttons, m_strip_trail_spacer, true, true, 0);
	gtk_widget_hide(m_strip_lead_spacer);
	gtk_widget_hide(m_strip_trail_spacer);

	bind_category_focus_adjustments();
	connect(GTK_WIDGET(m_category_buttons), "size-allocate",
		[this](GtkWidget*, GtkAllocation*)
		{
			reveal_active_category();
		});

	reset_default_button();

	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_window)), "meowmenu");
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_search_box)), "search-area");
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_title_box)), "title-area");
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_primary_row)), "primary-row");
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_primary_middle)), "primary-middle");
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_secondary_row)), "secondary-row");
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_commands_box)), "commands-area");
	gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(m_contents_stack)), "contents");

	m_css_provider = gtk_css_provider_new();
	GdkScreen* css_screen = gtk_widget_get_screen(GTK_WIDGET(m_window));
	gtk_style_context_add_provider_for_screen(
		css_screen ? css_screen : gdk_screen_get_default(),
		GTK_STYLE_PROVIDER(m_css_provider),
		GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	schedule_style_refresh();

	GtkStyleContext* context = gtk_widget_get_style_context(GTK_WIDGET(m_category_buttons));
	gtk_style_context_add_class(context, "categories");
	gtk_style_context_add_class(context, "right");

	gtk_widget_show_all(GTK_WIDGET(m_frame));

	// NOTE: Undo show_all() on the selector until the first layout pass.
	if (m_mode_selector_box)
	{
		gtk_widget_set_visible(GTK_WIDGET(m_mode_selector_box),
			m_settings->places_enabled);
	}
	if (m_mode_selector_separator)
	{
		gtk_widget_set_visible(m_mode_selector_separator,
			m_settings->places_enabled);
	}
	m_default_button->set_active(true);

	gtk_widget_set_app_paintable(GTK_WIDGET(m_window), true);

	connect(m_window, "draw",
		[this](GtkWidget* widget, cairo_t* cr) -> gboolean
		{
			return on_draw_event(widget, cr);
		});

	connect(m_window, "screen-changed",
		[this](GtkWidget* widget, GdkScreen*)
		{
			on_screen_changed(widget);
		});
	on_screen_changed(GTK_WIDGET(m_window));

	// Places settings retain only their mode/drop-target side effects here;
	// Settings owns the separate layout-refresh decision.
	if (m_settings->channel)
	{
		m_places_property_slot = g_signal_connect(m_settings->channel, "property-changed",
			G_CALLBACK(+[](XfconfChannel*, const gchar* property, const GValue*, gpointer user_data) -> void
			{
				static_cast<Window*>(user_data)->apply_places_setting_side_effects(
						property);
			}), this);
	}

	// Re-evaluate RGBA visual and redraw when corner-radius changes so that
	// the rounded-rect clip path is activated/deactivated without reopening the menu.
	if (m_settings->channel)
	{
		m_live_settings_property_slot = g_signal_connect(m_settings->channel, "property-changed",
			G_CALLBACK(+[](XfconfChannel*, const gchar* property, const GValue*, gpointer user_data) -> void
			{
				static_cast<Window*>(user_data)->apply_live_presentation_setting(
						property);
			}), this);
	}

	m_applications->load();
	update_favourite_drop_targets();

	g_object_ref_sink(m_window);
}

//-----------------------------------------------------------------------------

/* update_favourite_drop_targets:
 *
 * Unregister hidden or read-only favourites so drags cannot reach stale
 * targets.
 */
void WhiskerMenu::Window::update_favourite_drop_targets()
{
	GtkWidget* app_target = m_favorites->get_button()->get_widget();
	if (application_favourites_drop_available())
	{
		const GtkTargetEntry targets[] = {
			{ g_strdup(WHISKERMENU_APPLICATION_FAVOURITE_DND_TARGET),
				GTK_TARGET_SAME_APP, WHISKERMENU_APPLICATION_FAVOURITE_DND_INFO }
		};
		gtk_drag_dest_set(app_target, GTK_DEST_DEFAULT_ALL, targets, 1,
				GDK_ACTION_COPY);
		g_free(targets[0].target);
	}
	else
	{
		gtk_drag_dest_unset(app_target);
		gtk_drag_unhighlight(app_target);
	}

	GtkWidget* places_target = m_places_fav_btn->get_widget();
	if (places_favourites_drop_available())
	{
		const GtkTargetEntry targets[] = {
			{ g_strdup(WHISKERMENU_PLACES_FAVOURITE_DND_TARGET),
				GTK_TARGET_SAME_APP, WHISKERMENU_PLACES_FAVOURITE_DND_INFO }
		};
		gtk_drag_dest_set(places_target, GTK_DEST_DEFAULT_ALL, targets, 1,
				GDK_ACTION_COPY);
		g_free(targets[0].target);
	}
	else
	{
		gtk_drag_dest_unset(places_target);
		gtk_drag_unhighlight(places_target);
	}
}

//-----------------------------------------------------------------------------

bool WhiskerMenu::Window::application_favourites_drop_available() const
{
	GtkWidget* target = m_favorites->get_button()->get_widget();
	return WhiskerMenu::application_favourites_drop_available(
			m_settings->sidebar_enabled,
			m_places_active,
			gtk_widget_get_visible(target));
}

//-----------------------------------------------------------------------------

bool WhiskerMenu::Window::places_favourites_drop_available() const
{
	GtkWidget* target = m_places_fav_btn->get_widget();
	FavouritesSection* favourites = m_places->get_favourites_section();
	return WhiskerMenu::places_favourites_drop_available(
			m_settings->sidebar_enabled,
			m_settings->places_enabled,
			m_places_active,
			gtk_widget_get_visible(target),
			favourites && (favourites->get_mode() == FavouritesSection::MeowMenuOnly));
}

//-----------------------------------------------------------------------------

gboolean WhiskerMenu::Window::on_application_favourites_drag_motion(
		GdkDragContext* context, guint time)
{
	if (!application_favourites_drop_available())
	{
		gdk_drag_status(context, GdkDragAction(0), time);
		return GDK_EVENT_STOP;
	}

	gtk_drag_highlight(m_favorites->get_button()->get_widget());
	gdk_drag_status(context, GDK_ACTION_COPY, time);
	return GDK_EVENT_STOP;
}

//-----------------------------------------------------------------------------

gboolean WhiskerMenu::Window::on_places_favourites_drag_motion(
		GdkDragContext* context, guint time)
{
	if (!places_favourites_drop_available())
	{
		gdk_drag_status(context, GdkDragAction(0), time);
		return GDK_EVENT_STOP;
	}

	gtk_drag_highlight(m_places_fav_btn->get_widget());
	gdk_drag_status(context, GDK_ACTION_COPY, time);
	return GDK_EVENT_STOP;
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::on_favourite_drag_leave(GtkWidget* widget)
{
	gtk_drag_unhighlight(widget);
}

//-----------------------------------------------------------------------------

/* on_application_favourites_drag_data_received:
 * @context: active GTK drag context to finish.
 * @data: selected desktop ID payload.
 * @info: target info emitted by the source.
 * @time: GTK event timestamp for gtk_drag_finish().
 *
 * Resolve the desktop ID against live apps. FavoritesPage handles duplicates
 * and persistence.
 */
void WhiskerMenu::Window::on_application_favourites_drag_data_received(
		GdkDragContext* context, GtkSelectionData* data, guint info, guint time)
{
	GtkWidget* target = m_favorites->get_button()->get_widget();
	gtk_drag_unhighlight(target);

	bool success = false;
	if ((info == WHISKERMENU_APPLICATION_FAVOURITE_DND_INFO)
			&& application_favourites_drop_available()
			&& favourite_drop_accepts(FavouriteDragPayload::Application,
				FavouriteDropTarget::ApplicationFavorites))
	{
		const std::string desktop_id = selection_data_to_string(data);
		Launcher* launcher = m_applications->find(desktop_id);
		if (launcher)
		{
			m_favorites->add(launcher);
			success = true;
		}
	}

	gtk_drag_finish(context, success, FALSE, time);
}

//-----------------------------------------------------------------------------

/* on_places_favourites_drag_data_received:
 * @context: active GTK drag context to finish.
 * @data: selected file/folder URI payload.
 * @info: target info emitted by the source.
 * @time: GTK event timestamp for gtk_drag_finish().
 *
 * Recheck URIs before saving plugin favourites. Thunar bookmarks remain read-
 * only.
 */
void WhiskerMenu::Window::on_places_favourites_drag_data_received(
		GdkDragContext* context, GtkSelectionData* data, guint info, guint time)
{
	GtkWidget* target = m_places_fav_btn->get_widget();
	gtk_drag_unhighlight(target);

	bool success = false;
	if ((info == WHISKERMENU_PLACES_FAVOURITE_DND_INFO)
			&& places_favourites_drop_available()
			&& favourite_drop_accepts(FavouriteDragPayload::Places,
				FavouriteDropTarget::PlacesFavourites))
	{
		const std::string uri = selection_data_to_string(data);
		GFile* file = uri.empty() ? nullptr : g_file_new_for_uri(uri.c_str());
		const bool exists = file && g_file_query_exists(file, nullptr);
		if (exists)
		{
			m_places->get_favourites_section()->add_favourite(uri.c_str());
			m_places->refresh_active();
			success = true;
		}
		if (file)
		{
			g_object_unref(file);
		}
	}

	gtk_drag_finish(context, success, FALSE, time);
}

//-----------------------------------------------------------------------------

/* Window::apply_places_setting_side_effects:
 * @property: base-relative Xfconf path delivered after Settings updated.
 *
 * Keeps Places mode synchronization and drop-target wiring with their Window
 * owner. Layout refresh is intentionally absent because Settings dispatches
 * that consequence once for the same property.
 */
void WhiskerMenu::Window::apply_places_setting_side_effects(
		const gchar* property)
{
	if (g_strcmp0(property, "/places/enabled") == 0
			|| g_strcmp0(property, "/places/history-enabled") == 0
			|| g_strcmp0(property, "/places/favourites-enabled") == 0
			|| g_strcmp0(property, "/recent-items-max") == 0)
	{
		update_favourite_drop_targets();
	}
	else if (g_strcmp0(property, "/places/favourite-sync") == 0)
	{
		m_places->get_favourites_section()->refresh_mode();
		if (m_places_active)
			m_places->refresh_active();
		update_favourite_drop_targets();
	}
}

//-----------------------------------------------------------------------------

/* Window::apply_live_presentation_setting:
 * @property: base-relative Xfconf path delivered after Settings updated.
 *
 * Applies drawing and view-side effects that are distinct from layout refresh.
 * The scheduled style transaction coalesces repeated notifications and ignores
 * recursive scheduling while it is running.
 */
void WhiskerMenu::Window::apply_live_presentation_setting(
		const gchar* property)
{
	const bool transparent_grid =
			g_strcmp0(property, "/transparent-grid") == 0;
	if (g_strcmp0(property, "/corner-radius") != 0
			&& g_strcmp0(property, "/menu-opacity") != 0
			&& !transparent_grid)
		return;

	// Radius and opacity repaint the shell; transparent-grid changes require
	// each existing result view to recompute its icon presentation.
	if (!transparent_grid)
	{
		update_background_css();
	}
	else
	{
		m_search_results->get_view()->reload_icon_size();
		m_favorites->get_view()->reload_icon_size();
		m_recent->get_view()->reload_icon_size();
		m_applications->get_view()->reload_icon_size();
		m_places->get_view()->reload_icon_size();
	}
	update_view_redraw_safeguards();
	on_screen_changed(GTK_WIDGET(m_window));
	gtk_widget_queue_draw(GTK_WIDGET(m_window));
}

//-----------------------------------------------------------------------------

/* ~Window:
 *
 * Releases the menu's GTK resources and cancels callbacks that may otherwise
 * retain the window after the panel plugin has begun shutting down.
 */
WhiskerMenu::Window::~Window()
{
	if (m_focus_out_idle != 0)
	{
		g_source_remove(m_focus_out_idle);
		m_focus_out_idle = 0;
	}
	if (m_resizing)
		interactive_resize_cancel();
	if (m_style_refresh_source != 0)
	{
		g_source_remove(m_style_refresh_source);
		m_style_refresh_source = 0;
	}

	for (int i = 0; i < 9; ++i)
	{
		g_signal_handler_disconnect(m_commands_button[i], m_command_slots[i]);
		gtk_container_remove(GTK_CONTAINER(m_commands_box), m_commands_button[i]);
	}

	if (m_settings && m_settings->channel)
	{
		disconnect_signal(m_settings->channel, m_places_property_slot);
		disconnect_signal(m_settings->channel, m_live_settings_property_slot);
	}

	delete m_applications;
	delete m_places;
	delete m_places_home_btn;
	delete m_places_history_btn;
	delete m_places_fav_btn;
	delete m_search_results;
	delete m_recent;
	delete m_favorites;

	delete m_profile;

	for (Resizer* resizer : m_resize)
	{
		delete resizer;
	}

	if (m_category_width_group)
	{
		g_object_unref(m_category_width_group);
		m_category_width_group = nullptr;
	}
	if (m_mode_button_size_group)
	{
		g_object_unref(m_mode_button_size_group);
		m_mode_button_size_group = nullptr;
	}


	if (m_css_provider)
	{
		GdkScreen* screen = gtk_widget_get_screen(GTK_WIDGET(m_window));
		if (screen)
		{
			gtk_style_context_remove_provider_for_screen(
				screen, GTK_STYLE_PROVIDER(m_css_provider));
		}
		g_object_unref(m_css_provider);
	}
	gtk_widget_destroy(GTK_WIDGET(m_window));
	g_object_unref(m_mode_selector_box);
	g_object_unref(m_primary_middle);
	g_object_unref(m_window);
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::clear_resize_handles()
{
	for (Resizer* resizer : m_resize)
		resizer->cancel();
}

//-----------------------------------------------------------------------------

/* Window::resize_display_signature:
 * @monitor: active monitor retained for the transaction; never NULL.
 *
 * Captures every display property that defines the transaction's coordinate
 * system and bounds. Any later difference invalidates the gesture.
 *
 * Returns: the current immutable comparison value for @monitor.
 */
InteractiveResize::DisplaySignature
WhiskerMenu::Window::resize_display_signature(GdkMonitor* monitor) const
{
	GdkRectangle geometry = {};
	GdkRectangle workarea = {};
	gdk_monitor_get_geometry(monitor, &geometry);
	gdk_monitor_get_workarea(monitor, &workarea);
	return {
		reinterpret_cast<std::uintptr_t>(monitor),
		{geometry.x, geometry.y, geometry.width, geometry.height},
		{workarea.x, workarea.y, workarea.width, workarea.height},
		gdk_monitor_get_scale_factor(monitor),
		reinterpret_cast<std::uintptr_t>(
				gtk_widget_get_screen(GTK_WIDGET(m_window)))
	};
}

//-----------------------------------------------------------------------------

/* Window::start_resize_display_watch:
 * @monitor: monitor captured by the new active transaction; never NULL.
 *
 * Retains the monitor and observes its properties plus display removal for
 * exactly the transaction lifetime.
 */
void WhiskerMenu::Window::start_resize_display_watch(GdkMonitor* monitor)
{
	stop_resize_display_watch();
	m_resize_monitor = GDK_MONITOR(g_object_ref(monitor));
	m_resize_monitor_notify_slot = connect(
			m_resize_monitor,
			"notify",
			[this](GObject*, GParamSpec*)
			{
				validate_resize_display();
			});

	GdkDisplay* display = gdk_monitor_get_display(m_resize_monitor);
	m_resize_monitor_removed_slot = connect(
			display,
			"monitor-removed",
			[this](GdkDisplay*, GdkMonitor* removed)
			{
				if (removed == m_resize_monitor)
					interactive_resize_cancel();
			});
}

//-----------------------------------------------------------------------------

/* Window::stop_resize_display_watch:
 *
 * Disconnects both active display subscriptions before releasing the retained
 * monitor. Repeated calls are safe.
 */
void WhiskerMenu::Window::stop_resize_display_watch()
{
	if (!m_resize_monitor)
		return;

	GdkDisplay* display = gdk_monitor_get_display(m_resize_monitor);
	disconnect_signal(display, m_resize_monitor_removed_slot);
	disconnect_signal(m_resize_monitor, m_resize_monitor_notify_slot);
	g_object_unref(m_resize_monitor);
	m_resize_monitor = nullptr;
}

//-----------------------------------------------------------------------------

/* Window::validate_resize_display:
 *
 * Compares the retained monitor with the frozen transaction signature and
 * cancels before more geometry can be accepted when any property changed.
 */
void WhiskerMenu::Window::validate_resize_display()
{
	if (!m_resizing || !m_resize_monitor)
		return;

	if (!m_resize_transaction.display_matches(
			resize_display_signature(m_resize_monitor)))
	{
		interactive_resize_cancel();
	}
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::dismiss(DismissReason reason)
{
	if (m_resizing)
		interactive_resize_cancel();

	// Persist only while remembering is enabled. A disabled preference leaves
	// the saved value intact so it can be ignored without destructive writes.
	const char* mode = mode_to_persist(m_settings->places_enabled,
			m_settings->places_remember_last_mode,
			m_places_active ? MenuMode::Places : MenuMode::Applications);
	if (mode)
	{
		m_settings->places_last_mode = mode;
	}

	m_settings->favorites.save();
	m_settings->places_favourites.save();
	m_settings->recent.save();

	gtk_drag_unhighlight(m_favorites->get_button()->get_widget());
	gtk_drag_unhighlight(m_places_fav_btn->get_widget());

	GtkAdjustment* adjustment = gtk_scrolled_window_get_vadjustment(m_sidebar);
	gtk_adjustment_set_value(adjustment, gtk_adjustment_get_lower(adjustment));

	// Hide command buttons to remove active border
	for (auto command : m_commands_button)
	{
		gtk_widget_set_visible(command, false);
	}

	gtk_widget_hide(GTK_WIDGET(m_window));

	show_default_page();

	if (reason != DismissReason::FocusLoss)
	{
		m_plugin->menu_hidden();
	}
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::perform_then_dismiss(
		const std::function<void()>& action)
{
	if (action)
	{
		action();
	}
	dismiss(DismissReason::Explicit);
}

//-----------------------------------------------------------------------------

int WhiskerMenu::Window::get_result_toplevel_width_authority() const
{
	if (layout_mode_from_key(m_settings->layout_mode) == LayoutMode::FullScreen)
		return m_workarea.width;
	int requested_width = -1;
	gtk_widget_get_size_request(GTK_WIDGET(m_window), &requested_width, nullptr);
	return requested_width;
}

//-----------------------------------------------------------------------------

int WhiskerMenu::Window::get_result_viewport_width_cap() const
{
	if (layout_mode_from_key(m_settings->layout_mode) != LayoutMode::FullScreen
			|| m_workarea.width <= 0)
	{
		return -1;
	}
	return meow_fullscreen_main_column(m_workarea.width).width;
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::show(const Position position)
{
	m_position = position;

	// Discard Full Screen geometry before restoring docked dimensions.
	m_geometry.width = 0;
	m_geometry.height = 0;

	m_search_results->update_view();
	m_favorites->update_view();
	m_recent->update_view();
	m_applications->update_view();
	m_places->reload_view();
	update_view_redraw_safeguards();

	if (m_settings->launcher_show_tooltip)
	{
		m_search_results->get_view()->show_tooltips();
		m_favorites->get_view()->show_tooltips();
		m_recent->get_view()->show_tooltips();
		m_applications->get_view()->show_tooltips();
		m_places->get_view()->show_tooltips();
	}
	else
	{
		m_search_results->get_view()->hide_tooltips();
		m_favorites->get_view()->hide_tooltips();
		m_recent->get_view()->hide_tooltips();
		m_applications->get_view()->hide_tooltips();
		m_places->get_view()->hide_tooltips();
	}
	m_profile->reset_tooltip();

	m_recent->enforce_item_count();

	// Make sure applications list is current; does nothing unless list has changed
	if (m_applications->load())
	{
		set_loaded();
	}
	else if (!m_applications->has_publication())
	{
		m_plugin->set_loaded(false);
		gtk_stack_set_visible_child_name(m_window_stack, "load");
		gtk_spinner_start(m_window_load_spinner);
	}
	else
	{
		// Reload retains the complete published graph until its replacement is
		// ready; only a true cold load presents the spinner.
		m_plugin->set_loaded(true);
		gtk_stack_set_visible_child_name(m_window_stack, "contents");
	}

	reset_default_button();
	// Resolve mode after view recreation, category setup and ordering to
	// prevent mixed content.
	apply_menu_mode(resolve_opening_mode(m_settings->places_enabled,
			m_settings->places_remember_last_mode,
			m_settings->places_last_mode),
			MenuModeTransition::Enter);

	m_favorites->reset_selection();
	m_recent->reset_selection();
	m_applications->reset_selection();

	// Refresh both modes together to keep category labels consistent.
	m_favorites->get_button()->reload_icon_size();
	m_recent->get_button()->reload_icon_size();
	m_applications->get_button()->reload_icon_size();
	m_places_home_btn->reload_icon_size();
	m_places_history_btn->reload_icon_size();
	const int category_icon_px = m_settings->category_icon_size.get_size();
	m_places_fav_btn->reload_icon_size(
			meow_favourites_icon_render_size(category_icon_px),
			category_icon_px);

	m_applications->reload_category_icon_size();

	m_search_results->get_view()->reload_icon_size();
	m_favorites->get_view()->reload_icon_size();
	m_recent->get_view()->reload_icon_size();
	m_applications->get_view()->reload_icon_size();
	m_places->get_view()->reload_icon_size();

	GdkMonitor* monitor_gdk = nullptr;
	// Use the panel monitor for Centred even on keyboard invocation.
	if (position == PositionAtButton || centered_layout())
	{
		// Wait up to half a second for auto-hidden panels to be shown
		int parent_x = 0, parent_y = 0;
		clock_t end = clock() + (CLOCKS_PER_SEC / 2);
		GtkWidget* parent = m_plugin->get_button();
		GtkWindow* parent_window = GTK_WINDOW(gtk_widget_get_toplevel(parent));
		gtk_window_get_position(parent_window, &parent_x, &parent_y);
		while ((parent_x == -9999) && (parent_y == -9999) && (clock() < end))
		{
			while (gtk_events_pending())
			{
				gtk_main_iteration();
			}
			gtk_window_get_position(parent_window, &parent_x, &parent_y);
		}

		m_plugin->get_menu_position(&m_geometry.x, &m_geometry.y);
		monitor_gdk = gdk_display_get_monitor_at_window(gtk_widget_get_display(parent), gtk_widget_get_window(parent));
	}
	else
	{
		GdkDisplay* display = gdk_display_get_default();
		GdkSeat* seat = gdk_display_get_default_seat(display);
		GdkDevice* device = gdk_seat_get_pointer(seat);
		gdk_device_get_position(device, nullptr, &m_geometry.x, &m_geometry.y);
		monitor_gdk = gdk_display_get_monitor_at_point(display, m_geometry.x, m_geometry.y);
	}

	// Fall back to a usable monitor if detection failed — e.g. the panel
	// button's monitor was just disconnected — so geometry/centering never
	// dereferences a null monitor or lands off-screen.
	if (monitor_gdk == nullptr)
	{
		GdkDisplay* display = gdk_display_get_default();
		monitor_gdk = gdk_display_get_primary_monitor(display);
		if (monitor_gdk == nullptr)
			monitor_gdk = gdk_display_get_monitor(display, 0);
	}

	// Resize window if necessary, and also prevent it from being larger than screen
#ifdef HAVE_GTK_LAYER_SHELL
	if (gtk_layer_is_supported())
	{
		gtk_layer_set_monitor(m_window, monitor_gdk);
	}
#endif
	gdk_monitor_get_geometry(monitor_gdk, &m_monitor);
	gdk_monitor_get_workarea(monitor_gdk, &m_workarea);
	bool resized = false;  // set below after fullscreen check

	if (position == PositionAtCenter)
	{
		center_window();
	}

	move_window();

	const bool is_fullscreen = (g_strcmp0(m_settings->layout_mode, "fullscreen") == 0);
	// Reconcile once before every presentation. The transaction is bounded and
	// idempotent, so no parallel cache predicate can omit a new layout input.
	if (m_profile_shape != m_settings->profile_shape)
	{
		m_profile->update_picture();
		m_profile_shape = m_settings->profile_shape;
	}
	update_layout();
	// Reset after ordering and reparenting so fixed buttons remain visible
	// on reopening.
	if (!is_fullscreen && m_layout_vertical_sidebar)
		meow_reset_vertical_sidebar_scroll(m_sidebar);

	// Layout handles strip and relocated navigation separately.
	gtk_widget_set_visible(GTK_WIDGET(m_sidebar),
			m_layout_vertical_sidebar);

	// Clear Full Screen child requests before shrinking the window.
	if (is_fullscreen)
	{
		// Use symmetric margins with FILL. CENTER would let the mode
		// switch widen the Full Screen search row past the main
		// column.
		const FullscreenMainColumn column =
				meow_fullscreen_main_column(m_workarea.width);
		gtk_widget_set_halign(GTK_WIDGET(m_primary_middle), GTK_ALIGN_FILL);
		gtk_widget_set_size_request(GTK_WIDGET(m_primary_middle), column.width, -1);
		gtk_widget_set_margin_start(GTK_WIDGET(m_primary_middle), 0);
		gtk_widget_set_margin_end(GTK_WIDGET(m_primary_middle), 0);
		// Reset margins on layout changes to align the strip with Full
		// Screen results.
		gtk_widget_set_halign(GTK_WIDGET(m_categories_box), GTK_ALIGN_FILL);
		gtk_widget_set_margin_start(GTK_WIDGET(m_categories_box), column.margin);
		gtk_widget_set_margin_end(GTK_WIDGET(m_categories_box), column.margin);
		// NOTE: Reserve equal space opposite the sidebar regardless of
		// icons, labels or switch placement. Without a sidebar the
		// switch uses the primary row.
		const int sidebar_width = m_workarea.width / 6;
		const bool sidebar_at_logical_start = m_layout_ltr
				== (m_layout_sidebar_position == CompositionSidebar::Left);
		gtk_widget_set_size_request(GTK_WIDGET(m_sidebar), sidebar_width, -1);
		// Only a vertical sidebar supplies its own margin. With a
		// strip or no sidebar, mirror both margins to centre results
		// under Search.
		const bool vertical_sidebar_visible = m_layout_vertical_sidebar;
		if (vertical_sidebar_visible)
		{
			gtk_widget_set_margin_start(GTK_WIDGET(m_panels_stack),
					sidebar_at_logical_start ? 0 : sidebar_width);
			gtk_widget_set_margin_end(GTK_WIDGET(m_panels_stack),
					sidebar_at_logical_start ? sidebar_width : 0);
		}
		else
		{
			gtk_widget_set_margin_start(GTK_WIDGET(m_panels_stack), sidebar_width);
			gtk_widget_set_margin_end(GTK_WIDGET(m_panels_stack), sidebar_width);
		}
	}
	else
	{
		gtk_widget_set_halign(GTK_WIDGET(m_primary_middle), GTK_ALIGN_FILL);
		gtk_widget_set_size_request(GTK_WIDGET(m_primary_middle), -1, -1);
		gtk_widget_set_margin_start(GTK_WIDGET(m_primary_middle), 0);
		gtk_widget_set_margin_end(GTK_WIDGET(m_primary_middle), 0);
		gtk_widget_set_size_request(GTK_WIDGET(m_sidebar), -1, -1);
		gtk_widget_set_margin_start(GTK_WIDGET(m_panels_stack), 0);
		gtk_widget_set_margin_end(GTK_WIDGET(m_panels_stack), 0);
		// Docked and Centered: the Horizontal category strip fills the menu width;
		// symmetric spacers center its category group.
		gtk_widget_set_halign(GTK_WIDGET(m_categories_box), GTK_ALIGN_FILL);
		gtk_widget_set_margin_start(GTK_WIDGET(m_categories_box), 0);
		gtk_widget_set_margin_end(GTK_WIDGET(m_categories_box), 0);
	}

	refresh_theme_metrics();
	update_background_css();

	if (is_fullscreen)
	{
#ifdef HAVE_GTK_LAYER_SHELL
		if (gtk_layer_is_supported())
		{
			gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_TOP,    true);
			gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_BOTTOM, true);
			gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_LEFT,   true);
			gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_RIGHT,  true);
			gtk_layer_set_exclusive_zone(m_window, -1);
			for (int edge = 0; edge < 4; ++edge)
				gtk_layer_set_margin(m_window, static_cast<GtkLayerShellEdge>(edge), 0);
		}
		else
#endif
		{
			resized = set_size(m_workarea.width, m_workarea.height);
			m_geometry.x = m_workarea.x;
			m_geometry.y = m_workarea.y;
		}
	}
	else
	{
#ifdef HAVE_GTK_LAYER_SHELL
		if (gtk_layer_is_supported())
		{
			gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_TOP,    true);
			gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_BOTTOM, false);
			gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_LEFT,   true);
			gtk_layer_set_anchor(m_window, GTK_LAYER_SHELL_EDGE_RIGHT,  false);
		}
#endif
		resized = set_size(m_settings->menu_width, m_settings->menu_height);
	}

	gtk_window_present(m_window);
	// Repaint on mapping so results loaded while hidden appear before
	// hover.
	meow::meowmenu_queue_complete_window_frame(GTK_WIDGET(m_window));

	if (resized)
	{
		check_scrollbar_needed();
	}

	// Recheck panel overlap at final size. Centred uses the entire monitor
	// regardless of launch trigger.
	if (centered_layout())
	{
		center_window();
	}
	else if (position == PositionAtButton)
	{
		m_plugin->get_menu_position(&m_geometry.x, &m_geometry.y);
	}
	else if (position == PositionAtCenter)
	{
		center_window();
	}

	move_window();
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::set_child_has_focus()
{
	m_child_has_focus = true;
}

//-----------------------------------------------------------------------------

/* Window::detach_categories:
 *
 * Detach borrowed buttons from containers and size groups before
 * ApplicationsPage replaces categories. CategoryButton owns destruction.
 */
void WhiskerMenu::Window::detach_categories()
{
	detach_category_widgets(m_category_width_group, m_app_category_widgets);
	m_app_categories.clear();

	sync_category_label_width();
}

//-----------------------------------------------------------------------------

/* Window::refresh_layout:
 *
 * Keep loaded categories. Reconcile visible menus now and hidden ones on
 * their next show.
 */
void WhiskerMenu::Window::refresh_layout()
{
	// Layout and presentation define the transaction's anchors and bounds.
	// Changing either invalidates the active gesture rather than mixing states.
	if (m_resizing)
		interactive_resize_cancel();

	schedule_style_refresh();
	m_search_results->refresh_calculator_presentation();

	if (gtk_widget_get_visible(GTK_WIDGET(m_window)))
	{
		update_layout();
		gtk_widget_queue_resize(GTK_WIDGET(m_window));
		gtk_widget_queue_draw(GTK_WIDGET(m_window));
	}
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::set_categories(const std::vector<CategoryButton*>& categories)
{
	const bool favorites_active = m_favorites->get_button()->get_active();
	const bool recent_active = m_recent->get_button()->get_active();
	const bool all_active = m_applications->get_button()->get_active();
	detach_categories();

	CategoryButton* last_button = m_applications->get_button();
	m_app_categories = categories;
	for (auto button : categories)
	{
		button->join_group(last_button);
		last_button = button;
		gtk_box_pack_start(m_category_buttons, button->get_widget(), false, false, 0);
		m_app_category_widgets.push_back(button->get_widget());
		if (m_category_width_group)
		{
			gtk_size_group_add_widget(m_category_width_group, button->get_widget());
		}
		connect(button->get_widget(), "toggled",
			[this](GtkToggleButton* active_button)
			{
				category_toggled(active_button);
			});
	}
	if (m_layout_categories_horizontal && m_strip_trail_spacer)
	{
		// Category discovery appends new buttons after the trailing spacer;
		// restore the centered strip order before the next allocation pass.
		gtk_box_reorder_child(m_category_buttons, m_strip_trail_spacer, -1);
	}
	const bool windowed_vertical_sidebar = m_layout_vertical_sidebar
			&& g_strcmp0(m_settings->layout_mode, "fullscreen") != 0;
	meow_configure_vertical_sidebar_content(
			GTK_WIDGET(m_category_buttons), windowed_vertical_sidebar);

	// Now that the application categories are known, recompute the shared
	// minimum label width so the sidebar floor accounts for them too.
	sync_category_label_width();

	// The temporary Apps page replaces the opening target during
	// discovery. Restore it after first publication and preserve later
	// choices on reload.
	const bool publishing_initial_load =
			g_strcmp0(gtk_stack_get_visible_child_name(m_window_stack), "load") == 0;
	if (!publishing_initial_load && !m_places_active)
	{
		// Built-in targets survive a reload. A retired dynamic category has no
		// stable identity, so its unavailable replacement falls back to All.
		if (favorites_active)
			m_favorites->get_button()->set_active(true);
		else if (recent_active)
			m_recent->get_button()->set_active(true);
		else if (all_active)
			m_applications->get_button()->set_active(true);
		else
			m_applications->get_button()->set_active(true);
	}
	apply_menu_mode(m_places_active ? MenuMode::Places
			: MenuMode::Applications,
			publishing_initial_load ? MenuModeTransition::Enter
					: MenuModeTransition::Reevaluate);
	if (gtk_widget_get_visible(GTK_WIDGET(m_window)) && !m_places_active
			&& g_strcmp0(m_settings->layout_mode, "fullscreen") != 0)
	{
		meow_reset_vertical_sidebar_scroll(m_sidebar);
		meow::meowmenu_queue_complete_window_frame(GTK_WIDGET(m_window));
	}
	bind_category_focus_adjustments();
	reveal_active_category();
}

//-----------------------------------------------------------------------------

/* Window::bind_category_focus_adjustments:
 *
 * Rebinds the category focus chain after vertical/horizontal reparenting. The
 * inactive scroller is deliberately left without adjustment ownership.
 */
void WhiskerMenu::Window::bind_category_focus_adjustments()
{
	if (!m_layout_sidebar_enabled)
	{
		gtk_container_set_focus_hadjustment(
				GTK_CONTAINER(m_category_buttons), nullptr);
		gtk_container_set_focus_vadjustment(
				GTK_CONTAINER(m_category_buttons), nullptr);
		return;
	}
	GtkScrolledWindow* presented = m_layout_categories_horizontal
			? m_strip_scroll : m_sidebar;
	meow_bind_navigation_scroller(GTK_CONTAINER(m_category_buttons), presented,
			m_layout_categories_horizontal
					? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL);
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::reveal_active_category()
{
	if (!m_layout_sidebar_enabled)
		return;
	GtkWidget* target = gtk_window_get_focus(m_window);
	if (!target || !gtk_widget_is_ancestor(target,
			GTK_WIDGET(m_category_buttons)))
	{
		target = get_active_category_button();
	}
	GtkScrolledWindow* presented = m_layout_categories_horizontal
			? m_strip_scroll : m_sidebar;
	meow_reveal_navigation_widget(presented, target);
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::sync_category_label_width()
{
	// Include both modes and any categories already loaded by Garcon.
	std::vector<CategoryButton*> buttons = {
		m_favorites->get_button(),
		m_recent->get_button(),
		m_applications->get_button(),
		m_places_home_btn,
		m_places_history_btn,
		m_places_fav_btn,
	};
	buttons.insert(buttons.end(), m_app_categories.begin(), m_app_categories.end());

	std::vector<int> widths;
	widths.reserve(buttons.size());
	for (CategoryButton* button : buttons)
	{
		if (button)
		{
			widths.push_back(button->measure_label_width());
		}
	}

	const int floor = meow_sidebar_max_label_width(
			widths.data(), static_cast<int>(widths.size()));

	for (CategoryButton* button : buttons)
	{
		if (button)
		{
			button->set_min_label_width(floor);
		}
	}
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::set_items()
{
	m_search_results->set_menu_items();
	m_favorites->set_menu_items();
	m_recent->set_menu_items();
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::set_loaded()
{
	gtk_spinner_stop(m_window_load_spinner);
	gtk_stack_set_visible_child_name(m_window_stack, "contents");

	gtk_widget_grab_focus(GTK_WIDGET(m_search_entry));

	m_plugin->set_loaded(true);

	check_scrollbar_needed();

	// Redraw view and parent after switching stacks to avoid a blank first
	// frame.
	if (ResultSurface* surface = get_active_result_surface())
		surface->present();
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::unset_items()
{
	m_search_results->unset_menu_items();
	m_favorites->unset_menu_items();
	m_recent->unset_menu_items();
}

//-----------------------------------------------------------------------------

Keyboard::MenuState WhiskerMenu::Window::current_menu_state() const
{
	const gchar* text = gtk_entry_get_text(m_search_entry);
	return xfce_str_is_empty(text)
			? Keyboard::MenuState::Browsing
			: Keyboard::MenuState::Searching;
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::keyboard_navigate_category(GtkWidget* target)
{
	// Keep focus in navigation and block hover until real pointer motion.
	m_keyboard_category_nav = true;
	CategoryActivation* activation = m_applications->get_category_activation();
	activation->note_keyboard_navigation();

	gtk_widget_grab_focus(target);

	// Hover mode commits on movement. Otherwise wait for Enter or Space.
	if (activation->keyboard_should_activate(
			m_settings->category_hover_activate))
	{
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(target), true);
	}

	m_keyboard_category_nav = false;
	reveal_active_category();
}

/* dispatch_directional_navigation:
 * @direction: one normalized, unmodified physical arrow.
 *
 * Try the focused region first. Score other regions from live bounds on
 * each keypress so scrolls and asynchronous updates take effect.
 *
 * Returns: false when a modal/unknown child should retain normal GTK input;
 * true when the arrow was consumed, including an explicit no-op.
 */
bool WhiskerMenu::Window::dispatch_directional_navigation(
		Keyboard::PhysicalDirection direction)
{
	auto note_places_departure = [this]()
	{
		if (m_places_active)
			m_places->note_deliberate_navigation();
	};
	GtkWidget* focused = gtk_window_get_focus(m_window);
	if (!focused)
	{
		/* Stable row reparenting can briefly leave GtkWindow without a focus
		 * child. Search is the documented neutral origin, so recover it before
		 * classifying the arrow instead of consuming a dead first keypress. */
		gtk_entry_grab_focus_without_selecting(m_search_entry);
		focused = gtk_window_get_focus(m_window);
		if (!focused)
			return true;
	}
	for (GtkWidget* ancestor = focused; ancestor;
			ancestor = gtk_widget_get_parent(ancestor))
	{
		if (GTK_IS_MENU(ancestor))
			return false;
		if (GTK_IS_WINDOW(ancestor)
				&& ancestor != GTK_WIDGET(m_window)
				&& gtk_window_get_modal(GTK_WINDOW(ancestor)))
			return false;
	}

	Keyboard::NavigationRegion origin_region;
	GtkWidget* origin_widget = nullptr;
	Page* active_page = m_places_active ? nullptr : get_active_page();
	ResultSurface* active_surface = get_active_result_surface();
	LauncherView* active_view = active_surface
			? active_surface->get_view() : nullptr;
	GtkTreePath* origin_path = nullptr;
	Keyboard::NavigationRect origin_rect;
	bool origin_found = false;
	if (focused == GTK_WIDGET(m_search_entry))
	{
		origin_region = Keyboard::NavigationRegion::Search;
		origin_widget = GTK_WIDGET(m_search_entry);
		origin_found = widget_navigation_rect(origin_widget,
				GTK_WIDGET(m_window), &origin_rect);
	}
	else
	{
		if (!m_places_active && active_page == m_search_results
				&& m_search_results->has_calculator_result())
		{
			GtkWidget* calculator_focus =
					m_search_results->get_preferred_focus_widget();
			bool in_calculator = false;
			for (GtkWidget* ancestor = focused; ancestor;
					ancestor = gtk_widget_get_parent(ancestor))
			{
				if (ancestor == calculator_focus)
				{
					in_calculator = true;
					break;
				}
			}
			if (in_calculator)
			{
				origin_region = Keyboard::NavigationRegion::Results;
				origin_widget = calculator_focus;
				origin_found = widget_navigation_rect(calculator_focus,
						GTK_WIDGET(m_window), &origin_rect);
			}
		}
		if (origin_found)
		{
			/* Calculator is a separate first-result banner, so it has no
			 * model path. Its vertical neighbours are Search and the first
			 * ordinary result; horizontal arrows use live region geometry. */
		}
		else
		{
		for (GtkWidget* ancestor = focused; ancestor;
				ancestor = gtk_widget_get_parent(ancestor))
		{
			if ((m_sidebar && ancestor == GTK_WIDGET(m_sidebar))
					|| (m_categories_box
						&& ancestor == GTK_WIDGET(m_categories_box))
					|| (m_category_buttons
						&& ancestor == GTK_WIDGET(m_category_buttons)))
			{
				origin_region = Keyboard::NavigationRegion::Sidebar;
				origin_widget = focused;
				origin_found = widget_navigation_rect(focused,
						GTK_WIDGET(m_window), &origin_rect);
				break;
			}
			if (m_commands_box && ancestor == GTK_WIDGET(m_commands_box))
			{
				origin_region = Keyboard::NavigationRegion::SessionControls;
				origin_widget = focused;
				origin_found = widget_navigation_rect(focused,
						GTK_WIDGET(m_window), &origin_rect);
				break;
			}
			if (m_panels_stack && ancestor == GTK_WIDGET(m_panels_stack))
			{
				origin_region = Keyboard::NavigationRegion::Results;
				origin_widget = focused;
				if (active_view)
				{
					origin_path = active_view->get_selected_path();
					if (!origin_path)
						origin_path = active_view->get_cursor();
					if (origin_path)
						origin_found = active_view->get_path_rectangle(
								origin_path, &origin_rect);
					if (!origin_found)
						origin_found = widget_navigation_rect(
								active_view->get_widget(), GTK_WIDGET(m_window),
								&origin_rect);
				}
				break;
			}
		}
		}
	}

	if (!origin_found)
	{
		if (origin_path)
			gtk_tree_path_free(origin_path);
		return false;
	}

	/* Search's horizontal text editing is the first internal owner. */
	if (origin_region == Keyboard::NavigationRegion::Search
			&& (direction == Keyboard::PhysicalDirection::Left
					|| direction == Keyboard::PhysicalDirection::Right))
	{
		gint start = 0;
		gint end = 0;
		const bool has_selection = gtk_editable_get_selection_bounds(
			GTK_EDITABLE(m_search_entry), &start, &end);
		const gint position = gtk_editable_get_position(
			GTK_EDITABLE(m_search_entry));
		const gint length = gtk_entry_get_text_length(m_search_entry);
		const bool rtl = gtk_widget_get_direction(GTK_WIDGET(m_search_entry))
				== GTK_TEXT_DIR_RTL;
		const bool can_move = has_selection
			|| (direction == Keyboard::PhysicalDirection::Left
					? (rtl ? position < length : position > 0)
					: (rtl ? position > 0 : position < length));
		if (can_move)
		{
			gtk_tree_path_free(origin_path);
			return false;
		}
	}

	if (origin_region == Keyboard::NavigationRegion::Results && active_view)
	{
		bool moved = false;
		const bool calculator_origin =
				Keyboard::is_calculator_navigation_origin(
						m_search_results->has_calculator_result(),
						origin_widget
								== m_search_results->get_preferred_focus_widget());
		if (calculator_origin && direction == Keyboard::PhysicalDirection::Up)
		{
			gtk_widget_grab_focus(GTK_WIDGET(m_search_entry));
			moved = true;
		}
		else if (calculator_origin
				&& direction == Keyboard::PhysicalDirection::Down)
		{
			moved = active_page && active_page->focus_first_result();
		}
		else if (active_page && origin_path)
		{
			const bool first_row = active_page == m_search_results
					&& m_search_results->has_calculator_result()
					&& active_view->is_first_visual_row(origin_path);
			if (first_row && direction == Keyboard::PhysicalDirection::Up)
			{
				gtk_widget_grab_focus(
						m_search_results->get_preferred_focus_widget());
				moved = true;
			}
			else
				moved = active_page->keyboard_move(direction);
		}
		else if (active_page && !calculator_origin)
			moved = active_page->keyboard_move(direction);
		else if (origin_path)
		{
			GtkTreePath* target = active_view->get_directional_path(
					origin_path, direction);
			if (target)
			{
				moved = active_view->apply_keyboard_target(target);
				gtk_tree_path_free(target);
			}
		}
		if (moved)
		{
			note_places_departure();
			gtk_tree_path_free(origin_path);
			return true;
		}
	}

	/* Sidebar and Session controls have an internal physical order. */
	if (origin_region == Keyboard::NavigationRegion::Sidebar
			&& GTK_IS_RADIO_BUTTON(origin_widget))
	{
		GtkWidget* parent = gtk_widget_get_parent(origin_widget);
		GList* siblings = parent && GTK_IS_CONTAINER(parent)
			? focusable_category_siblings(GTK_CONTAINER(parent)) : nullptr;
		if (siblings)
		{
			const bool vertical = !GTK_IS_ORIENTABLE(parent)
					|| gtk_orientable_get_orientation(GTK_ORIENTABLE(parent))
							== GTK_ORIENTATION_VERTICAL;
			const bool along = vertical
					? (direction == Keyboard::PhysicalDirection::Up
							|| direction == Keyboard::PhysicalDirection::Down)
					: (direction == Keyboard::PhysicalDirection::Left
							|| direction == Keyboard::PhysicalDirection::Right);
			if (along)
			{
				std::vector<GtkWidget*> category_widgets;
				std::vector<Keyboard::FocusTarget> category_targets;
				for (GList* sibling = siblings; sibling; sibling = sibling->next)
				{
					GtkWidget* category = GTK_WIDGET(sibling->data);
					Keyboard::NavigationRect rectangle;
					if (!widget_navigation_rect(category,
							GTK_WIDGET(m_window), &rectangle))
						continue;
					Keyboard::FocusTarget target;
					target.target_id = category_widgets.size();
					target.kind = Keyboard::FocusTargetKind::CategoryButton;
					target.region = Keyboard::NavigationRegion::Sidebar;
					target.rectangle = rectangle;
					target.visual_ordinal = category_widgets.size();
					target.usable = true;
					category_widgets.push_back(category);
					category_targets.push_back(target);
				}
				const std::size_t selected = Keyboard::choose_spatial_target(
						origin_rect, direction, category_targets,
						gtk_widget_get_direction(GTK_WIDGET(m_window))
								== GTK_TEXT_DIR_RTL,
						current_menu_state());
				if (selected != Keyboard::NO_TARGET)
				{
					keyboard_navigate_category(category_widgets[selected]);
					note_places_departure();
				}
				g_list_free(siblings);
				gtk_tree_path_free(origin_path);
				return true;
			}
			g_list_free(siblings);
		}
	}

	if (origin_region == Keyboard::NavigationRegion::SessionControls)
	{
		std::vector<GtkWidget*> buttons;
		GList* children = gtk_container_get_children(
				GTK_CONTAINER(m_commands_box));
		for (GList* child = children; child; child = child->next)
		{
			GtkWidget* button = GTK_WIDGET(child->data);
			if (button && gtk_widget_get_visible(button)
					&& gtk_widget_get_sensitive(button)
					&& gtk_widget_get_can_focus(button))
				buttons.push_back(button);
		}
		g_list_free(children);
		const auto current = std::find(buttons.begin(), buttons.end(),
				origin_widget);
		const bool horizontal = direction == Keyboard::PhysicalDirection::Left
				|| direction == Keyboard::PhysicalDirection::Right;
		if (horizontal && current != buttons.end())
		{
			std::vector<Keyboard::FocusTarget> button_targets;
			button_targets.reserve(buttons.size());
			for (std::size_t i = 0; i < buttons.size(); ++i)
			{
				Keyboard::NavigationRect rectangle;
				if (!widget_navigation_rect(buttons[i], GTK_WIDGET(m_window),
						&rectangle))
					continue;
				Keyboard::FocusTarget target;
				target.target_id = i;
				target.kind = Keyboard::FocusTargetKind::SessionButton;
				target.region = Keyboard::NavigationRegion::SessionControls;
				target.rectangle = rectangle;
				target.visual_ordinal = i;
				target.usable = true;
				button_targets.push_back(target);
			}
			const std::size_t selected = Keyboard::choose_spatial_target(
					origin_rect, direction, button_targets,
					gtk_widget_get_direction(GTK_WIDGET(m_window))
							== GTK_TEXT_DIR_RTL,
					current_menu_state());
			if (selected != Keyboard::NO_TARGET
					&& button_targets[selected].target_id < buttons.size())
			{
				gtk_widget_grab_focus(
						buttons[button_targets[selected].target_id]);
				note_places_departure();
			}
			gtk_tree_path_free(origin_path);
			return true;
		}
	}

	struct Binding
	{
		Keyboard::FocusTarget target;
		GtkWidget* widget = nullptr;
		LauncherView* view = nullptr;
		GtkTreePath* path = nullptr;
	};
	std::vector<Binding> bindings;
	const Keyboard::MenuState state = current_menu_state();
	const bool sidebar_targets_allowed =
			Keyboard::allows_results_sidebar_exit(state, origin_region, direction);
	auto add_widget = [&](Keyboard::NavigationRegion region,
			Keyboard::FocusTargetKind kind, GtkWidget* target_widget)
	{
		Keyboard::NavigationRect rectangle;
		if (!target_widget || !widget_navigation_rect(target_widget,
				GTK_WIDGET(m_window), &rectangle)
			|| !gtk_widget_get_sensitive(target_widget)
			|| !gtk_widget_get_can_focus(target_widget))
			return;
		Binding binding;
		binding.target.target_id = bindings.size();
		binding.target.region = region;
		binding.target.kind = kind;
		binding.target.rectangle = rectangle;
		binding.target.visual_ordinal = bindings.size();
		binding.target.usable = true;
		binding.widget = target_widget;
		bindings.push_back(binding);
	};
	auto add_result = [&](LauncherView* view, GtkTreePath* path)
	{
		if (!view || !path)
			return;
		Keyboard::NavigationRect rectangle;
		if (!view->get_path_rectangle(path, &rectangle))
			return;
		Binding binding;
		binding.target.target_id = bindings.size();
		binding.target.region = Keyboard::NavigationRegion::Results;
		binding.target.kind = Keyboard::FocusTargetKind::ResultItem;
		binding.target.rectangle = rectangle;
		binding.target.visual_ordinal = bindings.size();
		binding.target.usable = true;
		binding.view = view;
		binding.path = gtk_tree_path_copy(path);
		bindings.push_back(binding);
	};

	if (origin_region != Keyboard::NavigationRegion::Search)
		add_widget(Keyboard::NavigationRegion::Search,
				Keyboard::FocusTargetKind::SearchEntry, GTK_WIDGET(m_search_entry));
	if (origin_region != Keyboard::NavigationRegion::Sidebar
			&& sidebar_targets_allowed && m_category_buttons)
	{
		GList* children = gtk_container_get_children(
				GTK_CONTAINER(m_category_buttons));
		for (GList* child = children; child; child = child->next)
		{
			GtkWidget* category = GTK_WIDGET(child->data);
			if (GTK_IS_RADIO_BUTTON(category))
				add_widget(Keyboard::NavigationRegion::Sidebar,
						Keyboard::FocusTargetKind::CategoryButton, category);
		}
		g_list_free(children);
	}
	if (origin_region != Keyboard::NavigationRegion::SessionControls)
	{
		GList* children = gtk_container_get_children(
				GTK_CONTAINER(m_commands_box));
		for (GList* child = children; child; child = child->next)
			add_widget(Keyboard::NavigationRegion::SessionControls,
					Keyboard::FocusTargetKind::SessionButton,
					GTK_WIDGET(child->data));
		g_list_free(children);
	}
	if (origin_region != Keyboard::NavigationRegion::Results && active_view)
	{
		struct ResultPaths
		{
			std::vector<GtkTreePath*> paths;
		};
		ResultPaths result_paths;
		GtkTreeModel* model = active_view->get_model();
		if (model)
		{
			gtk_tree_model_foreach(model,
					[](GtkTreeModel*, GtkTreePath* path, GtkTreeIter*,
							gpointer data) -> gboolean
					{
						static_cast<ResultPaths*>(data)->paths.push_back(
								gtk_tree_path_copy(path));
						return FALSE;
					}, &result_paths);
		}
		for (GtkTreePath* path : result_paths.paths)
		{
			add_result(active_view, path);
			gtk_tree_path_free(path);
		}
	}
	if (origin_region != Keyboard::NavigationRegion::Results
			&& !m_places_active && m_search_results->has_calculator_result())
		add_widget(Keyboard::NavigationRegion::Results,
				Keyboard::FocusTargetKind::CalculatorBanner,
				m_search_results->get_preferred_focus_widget());

	std::vector<Keyboard::FocusTarget> targets;
	for (const Binding& binding : bindings)
		targets.push_back(binding.target);
	const std::size_t selected = Keyboard::choose_spatial_target(origin_rect,
		direction, targets,
		gtk_widget_get_direction(GTK_WIDGET(m_window)) == GTK_TEXT_DIR_RTL,
		sidebar_targets_allowed ? Keyboard::MenuState::Browsing : state);
	if (selected != Keyboard::NO_TARGET)
	{
		Binding& binding = bindings[selected];
		if (binding.view && binding.path)
			binding.view->apply_keyboard_target(binding.path);
		else if (binding.widget)
		{
			if (binding.target.kind == Keyboard::FocusTargetKind::CategoryButton)
				keyboard_navigate_category(binding.widget);
			else
				gtk_widget_grab_focus(binding.widget);
		}
		note_places_departure();
	}
	for (Binding& binding : bindings)
		gtk_tree_path_free(binding.path);
	gtk_tree_path_free(origin_path);
	return true;
}

//-----------------------------------------------------------------------------

/* Window::on_key_press_event:
 * @widget: event recipient.
 * @key_event: input before GTK dispatches default widget bindings.
 *
 * Give child menus priority. Route printable input to Search once before
 * a result can activate on Space. Backspace needs its own branch because
 * it is a control key and an empty query must leave the menu open.
 *
 * Returns: GDK_EVENT_STOP for a handled key, otherwise propagate it.
 */
gboolean WhiskerMenu::Window::on_key_press_event(GtkWidget* widget,
		GdkEventKey* key_event)
{
	GtkWidget* entry = GTK_WIDGET(m_search_entry);
	GtkWidget* focused = gtk_window_get_focus(m_window);
	bool child_has_input_priority = false;
	for (GtkWidget* ancestor = focused; ancestor;
			ancestor = gtk_widget_get_parent(ancestor))
	{
		if (GTK_IS_MENU(ancestor)
				|| (GTK_IS_WINDOW(ancestor)
					&& ancestor != GTK_WIDGET(m_window)
					&& gtk_window_get_modal(GTK_WINDOW(ancestor))))
		{
			child_has_input_priority = true;
			break;
		}
	}
	if (Keyboard::should_recover_search_focus(focused != nullptr,
			child_has_input_priority))
	{
		/* GTK may clear the focus child between a stable-row reparent and map.
		 * Recover Search early so the current event follows its ordinary entry
		 * path and is neither lost nor delivered twice. */
		gtk_entry_grab_focus_without_selecting(m_search_entry);
		focused = gtk_window_get_focus(m_window);
	}
	if (focused && !child_has_input_priority
			&& Keyboard::is_query_space_key(key_event->keyval)
			&& !(key_event->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK
					| GDK_SUPER_MASK | GDK_META_MASK | GDK_HYPER_MASK)))
	{
		/* Space is a query character even when a result or button owns focus.
		 * Insert it through the editable API so no focused control sees its
		 * activation binding and no input-method candidate is advanced. */
		if (focused != entry)
			gtk_entry_grab_focus_without_selecting(m_search_entry);
		GtkEditable* editable = GTK_EDITABLE(m_search_entry);
		gint position = gtk_editable_get_position(editable);
		gtk_editable_delete_selection(editable);
		gtk_editable_insert_text(editable, " ", 1, &position);
		gtk_editable_set_position(editable, position);
		return GDK_EVENT_STOP;
	}
	if (focused && !child_has_input_priority && focused != entry)
	{
		if (Keyboard::is_search_text_event(key_event))
		{
			gtk_search_entry_handle_event(GTK_SEARCH_ENTRY(m_search_entry),
					reinterpret_cast<GdkEvent*>(key_event));
			return GDK_EVENT_STOP;
		}
		if (key_event->keyval == GDK_KEY_BackSpace)
		{
			if (xfce_str_is_empty(gtk_entry_get_text(m_search_entry)))
				return GDK_EVENT_STOP;
			gtk_search_entry_handle_event(GTK_SEARCH_ENTRY(m_search_entry),
					reinterpret_cast<GdkEvent*>(key_event));
			return GDK_EVENT_STOP;
		}
	}

	// Child menus take priority. Otherwise consume Tab before GTK
	// traversal, including Ctrl variants that leave the mode alone.
	if (key_event->keyval == GDK_KEY_Tab
			|| key_event->keyval == GDK_KEY_ISO_Left_Tab
			|| key_event->keyval == GDK_KEY_KP_Tab)
	{
		if (child_has_input_priority)
			return GDK_EVENT_PROPAGATE;
		if (key_event->state & GDK_CONTROL_MASK)
		{
			/* Ctrl+Tab is deliberately consumed. Mode switching is the only
			 * direct Tab transaction; GTK must not revive focus traversal. */
			return GDK_EVENT_STOP;
		}

		// Consume Tab even when Places is unavailable.
		switch (Keyboard::tab_action(m_settings->places_enabled))
		{
		case Keyboard::TabAction::ToggleMode:
			switch_mode(!m_places_active);
			if (m_places_active)
			{
				if (!m_places->focus_first_result())
					gtk_widget_grab_focus(GTK_WIDGET(m_search_entry));
			}
			else
			{
				Page* destination = get_active_page();
				if (destination)
				{
					if (destination == m_search_results)
						m_search_results->focus_first_visual_result();
					else if (!destination->focus_first_result())
						gtk_widget_grab_focus(GTK_WIDGET(m_search_entry));
				}
			}
			break;
		case Keyboard::TabAction::Inert:
			break;
		}
		return GDK_EVENT_STOP;
	}

	if (key_event->keyval == GDK_KEY_Escape)
	{
		// Escape closes one layer per press, starting with the child menu.
		GtkWidget* esc_focused = gtk_window_get_focus(m_window);
		bool context_menu_open = false;
		for (GtkWidget* w = esc_focused; w; w = gtk_widget_get_parent(w))
		{
			if (GTK_IS_MENU(w))
			{
				context_menu_open = true;
				break;
			}
		}
		const bool query_non_empty
				= !xfce_str_is_empty(gtk_entry_get_text(m_search_entry));

		const Keyboard::EscState st = Keyboard::classify_esc_state(
				context_menu_open, m_resizing, query_non_empty);
		switch (Keyboard::esc_action(st))
		{
		case Keyboard::EscAction::CloseContextMenu:
			// Let the active menu close first and restore launcher
			// focus.
			if (esc_focused)
			{
				for (GtkWidget* w = esc_focused; w; w = gtk_widget_get_parent(w))
				{
					if (GTK_IS_MENU(w))
					{
						gtk_menu_shell_cancel(GTK_MENU_SHELL(w));
						break;
					}
				}
			}
			break;

		case Keyboard::EscAction::CancelResize:
			interactive_resize_cancel();
			break;

		case Keyboard::EscAction::ClearQuery:
			gtk_entry_set_text(m_search_entry, "");
			// Escape always restores Search focus, even if
			// clearing text already did.
			gtk_widget_grab_focus(GTK_WIDGET(m_search_entry));
			break;

		case Keyboard::EscAction::CloseMenu:
			dismiss(DismissReason::Explicit);
			break;
		}
		return GDK_EVENT_STOP;
	}

	Keyboard::PhysicalDirection direction;
	if (Keyboard::normalize_direction(key_event->keyval, &direction))
	{
		/* Modified arrows belong to Search text selection, child menus, or
		 * the toolkit. Only the unmodified event enters the menu router. */
		if (!Keyboard::is_directional_key(key_event))
			return GDK_EVENT_PROPAGATE;
		return dispatch_directional_navigation(direction)
				? GDK_EVENT_STOP : GDK_EVENT_PROPAGATE;
	}

	ResultSurface* surface = get_active_result_surface();
	GtkWidget* view = surface->get_view()->get_widget();
	GtkWidget* search = GTK_WIDGET(m_search_entry);


	switch (key_event->keyval)
	{
	// Page keys need a starting row when Search has focus and results have
	// no selection yet.
	case GDK_KEY_Page_Up:
	case GDK_KEY_KP_Page_Up:
	case GDK_KEY_Page_Down:
	case GDK_KEY_KP_Page_Down:
		if ((widget == search) || (gtk_window_get_focus(m_window) == search))
		{
			gtk_widget_grab_focus(view);
			LauncherView* results_view = surface->get_view();
			GtkTreePath* selected = results_view->get_selected_path();
			if (!selected)
			{
				surface->select_first();
			}
			else
			{
				gtk_tree_path_free(selected);
			}
		}
		break;

	default:
		break;
	}

	return GDK_EVENT_PROPAGATE;
}

//-----------------------------------------------------------------------------

gboolean WhiskerMenu::Window::on_key_press_event_after(GtkWidget* /*widget*/, GdkEventKey* /*key_event*/)
{
	// Replaying input here would double-insert after Search moves focus.
	return GDK_EVENT_PROPAGATE;
}

//-----------------------------------------------------------------------------

/* Window::on_map_event:
 *
 * Restore mode visibility and redraw after mapping so Applications controls
 * appear without pointer motion.
 *
 * Returns: GDK_EVENT_PROPAGATE so normal map processing continues.
 */
gboolean WhiskerMenu::Window::on_map_event()
{
	gtk_window_set_keep_above(m_window, true);
	apply_menu_mode(m_places_active ? MenuMode::Places
			: MenuMode::Applications, MenuModeTransition::Reevaluate);
	meow::meowmenu_queue_complete_window_frame(GTK_WIDGET(m_window));

	return GDK_EVENT_PROPAGATE;
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::on_state_flags_changed(GtkWidget* widget)
{
	// Refocus and raise window if visible; skip when stay-on-focus-out is active
	// so that the menu remains visible without stealing focus from other windows.
	if (gtk_widget_get_visible(widget) && !m_settings->stay_on_focus_out)
	{
		gtk_window_present(m_window);
	}

	schedule_style_refresh();
}

//-----------------------------------------------------------------------------

/* update_view_redraw_safeguards:
 *
 * Refresh transparent drawing in Apps and Places after view replacement or
 * changes to opacity or grid transparency.
 */
void WhiskerMenu::Window::update_view_redraw_safeguards()
{
	LauncherView* views[] = {
		m_search_results->get_view(),
		m_favorites->get_view(),
		m_recent->get_view(),
		m_applications->get_view(),
		m_places->get_view()
	};
	for (LauncherView* view : views)
	{
		view->set_full_redraw_safeguard(full_redraw_safeguard_required(
				m_settings->menu_opacity,
				view->is_grid_view()
						? LauncherViewKind::IconGrid
						: LauncherViewKind::Tree,
				m_settings->transparent_grid));
	}
}

//-----------------------------------------------------------------------------

/* Window::prepare_results_width_resize:
 * @current_width: launcher width before the resize step.
 * @requested_width: launcher width requested by the resize step.
 *
 * Only the visible page needs the delta before allocation. Hidden grids
 * read their scroller width when shown.
 */
void WhiskerMenu::Window::prepare_results_width_resize(int current_width,
		int requested_width)
{
	if (ResultSurface* surface = get_active_result_surface())
	{
		surface->prepare_viewport_resize(current_width,
				requested_width);
	}
}

//-----------------------------------------------------------------------------

/* Window::schedule_style_refresh:
 *
 * Batch style changes at idle. Ignore recursive updates from reloading the
 * application CSS provider.
 */
void WhiskerMenu::Window::schedule_style_refresh()
{
	if (!meow_style_refresh_should_schedule(m_style_refresh_source,
			m_style_refresh_running))
		return;

	m_style_refresh_source = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
			+[](gpointer data) -> gboolean
			{
				auto* self = static_cast<Window*>(data);
				self->m_style_refresh_source = 0;
				self->m_style_refresh_running = true;
				self->refresh_theme_metrics();
				self->update_background_css();
				self->update_layout();
				gtk_widget_queue_resize(GTK_WIDGET(self->m_window));
				gtk_widget_queue_draw(GTK_WIDGET(self->m_window));
				self->m_style_refresh_running = false;
				return G_SOURCE_REMOVE;
			}, this, nullptr);
}

/* Window::refresh_theme_metrics:
 *
 * Resolve shared region spacing from normal Search and Session padding,
 * falling back when either measurement is unusable.
 */
void WhiskerMenu::Window::refresh_theme_metrics()
{
	int values[8];
	std::size_t count = 0;
	GtkWidget* widgets[] = {
		GTK_WIDGET(m_search_entry),
		m_commands_button[0]
	};
	for (GtkWidget* widget : widgets)
	{
		if (!GTK_IS_WIDGET(widget))
			continue;
		GtkBorder padding = {};
		gtk_style_context_get_padding(gtk_widget_get_style_context(widget),
				GTK_STATE_FLAG_NORMAL, &padding);
		values[count++] = padding.left;
		values[count++] = padding.right;
		values[count++] = padding.top;
		values[count++] = padding.bottom;
	}
	m_layout_metrics = meow_resolve_layout_metrics(values, count);
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::update_background_css()
{
	if (!m_css_provider || !m_window)
	{
		return;
	}

	GtkStyleContext* context = gtk_widget_get_style_context(GTK_WIDGET(m_window));
	// NOTE: Recompute on each call to follow live theme changes.
	GdkRGBA bg = { 0.12, 0.12, 0.12, 1.0 };
	gboolean bg_found = gtk_style_context_lookup_color(context, "theme_bg_color", &bg);
	if (!bg_found)
	{
		bg_found = gtk_style_context_lookup_color(context, "bg_color", &bg);
	}

	if (!bg_found)
	{
		// Infer the fallback grey from text or the dark preference so
		// a missing theme key cannot force a dark menu.
		GdkRGBA fg;
		gboolean have_fg = gtk_style_context_lookup_color(context, "theme_fg_color", &fg);
		if (!have_fg)
		{
			have_fg = gtk_style_context_lookup_color(context, "fg_color", &fg);
		}

		gboolean prefer_dark = FALSE;
		g_object_get(gtk_settings_get_default(),
			"gtk-application-prefer-dark-theme", &prefer_dark, nullptr);

		bg = meow_choose_background_fallback(have_fg, &fg, prefer_dark);
	}
	GdkRGBA base = {};
	gboolean base_found = gtk_style_context_lookup_color(
			context, "theme_base_color", &base);
	if (!base_found)
		base_found = gtk_style_context_lookup_color(context, "base_color", &base);
	m_surface_palette = meow_resolve_surface_palette(
			bg_found, &bg, base_found, &base, bg);

	const GdkRGBA& css_background = m_surface_palette.content;
	const int red = CLAMP(static_cast<int>(css_background.red * 255.0 + 0.5), 0, 255);
	const int green = CLAMP(static_cast<int>(css_background.green * 255.0 + 0.5), 0, 255);
	const int blue = CLAMP(static_cast<int>(css_background.blue * 255.0 + 0.5), 0, 255);
	// Contrast both separators against the theme background.
	const double sep_luma = 0.299 * red + 0.587 * green + 0.114 * blue;
	const int sep_step = 45;
	const int sep_r = (sep_luma < 128.0) ? CLAMP(red   + sep_step, 0, 255) : CLAMP(red   - sep_step, 0, 255);
	const int sep_g = (sep_luma < 128.0) ? CLAMP(green + sep_step, 0, 255) : CLAMP(green - sep_step, 0, 255);
	const int sep_b = (sep_luma < 128.0) ? CLAMP(blue  + sep_step, 0, 255) : CLAMP(blue  - sep_step, 0, 255);
	// Publish the seed for on_draw_event so the outer silhouette and the one
	// auxiliary-row boundary share the same theme-derived line colour.
	m_separator_rgba.red   = sep_r / 255.0;
	m_separator_rgba.green = sep_g / 255.0;
	m_separator_rgba.blue  = sep_b / 255.0;
	m_separator_rgba.alpha = 1.0;
	// Apply opacity once at the shell so overlapping children cannot
	// darken it.
	const double menu_alpha = meowmenu_effective_background_alpha(
			m_settings->menu_opacity,
			gdk_screen_is_composited(
					gtk_widget_get_screen(GTK_WIDGET(m_window)))
					&& m_supports_alpha);

	// NOTE: Draw only the rounded docked border. A CSS outline would
	// double it and show in Full Screen.

	// NOTE: GTK CSS requires a decimal point. Format alpha independently
	// of LC_NUMERIC so comma locales keep valid rgba() values.
	char alpha_shell[MEOWMENU_CSS_ALPHA_BUFSZ];
	meowmenu_format_css_alpha(menu_alpha, alpha_shell);

	gchar* css = g_strdup_printf(
		".meowmenu { background-image: none; background-color: rgba(%d, %d, %d, %s); }"
		// NOTE: GTK paints decorations outside our clip. Suppress the
		// theme shadow and border to avoid a second outline.
		"window.meowmenu decoration,"
		".meowmenu decoration"
		"{ box-shadow: none; border: none; background: transparent;"
		"  margin: 0; padding: 0; border-radius: 0; }"
		// NOTE: Remove the frame inset to prevent desktop bleed around
		// transparent content.
		".meowmenu frame,"
		".meowmenu frame > border"
		"{ border: none; padding: 0; margin: 0;"
		"  min-width: 0; min-height: 0; }"
		// NOTE: Only the shell paints the background so opacity never
		// compounds.
		".meowmenu > *,"
		".meowmenu frame,"
		".meowmenu frame > *,"
		".meowmenu stack,"
		".meowmenu stack > *,"
		".meowmenu scrolledwindow,"
		".meowmenu scrolledwindow > *,"
		".meowmenu grid,"
		".meowmenu grid > *,"
		".meowmenu .contents,"
		".meowmenu .contents > *,"
		".meowmenu .categories,"
		".meowmenu .search-area,"
		".meowmenu .title-area,"
		".meowmenu .commands-area,"
		".meowmenu .applications-area,"
		".meowmenu .applications-area > *,"
		".meowmenu treeview,"
		".meowmenu flowbox,"
		".meowmenu flowboxchild,"
		".meowmenu list,"
		".meowmenu row"
		"{ background-color: transparent; background-image: none; }"
		// HACK: Themes can highlight both hover and selection.
		// Suppress prelight only for unselected launcher rows,
		// preserving selection and keyboard focus.
		".meowmenu .launchers:hover:not(:selected),"
		".meowmenu .launchers cell:hover:not(:selected),"
		".meowmenu .launchers row:hover:not(:selected)"
		"{ background-color: transparent; background-image: none; }"
		// Remove idle tile boxes only. Preserve theme interaction
		// states.
		".meowmenu iconview.launchers.transparent-grid.view.cell:not(:selected):not(:hover):not(:active),"
		".meowmenu .launchers.transparent-grid.cell:not(:selected):not(:hover):not(:active),"
		".meowmenu iconview.launchers.transparent-grid cell:not(:selected):not(:hover):not(:active),"
		".meowmenu .launchers.transparent-grid cell:not(:selected):not(:hover):not(:active)"
		"{ background: none; background-color: transparent;"
		"  background-image: none; border: none; border-color: transparent;"
		"  box-shadow: none; }"
		// Clear container chrome while retaining the scrollbar thumb.
		"%s"
		// Use theme selection colours even when lists lose focus.
		"%s"
		".meowmenu .category-button,"
		".meowmenu .category-button *,"
		".meowmenu .category-button image,"
		".meowmenu .category-button label"
		"{ opacity: 1; }"
		// Translators control heading case. Themes control spacing and
		// weight.
		".meowmenu .meow-default-heading"
		"{ font-weight: bold; letter-spacing: 1px; opacity: 0.65;"
		"  margin: 6px 6px 2px 6px; }"
		// Inset the keyboard ring to avoid shifting layout. Themes can
		// override .meow-focus-ring.
		".meowmenu .meow-focus-ring:focus-visible,"
		".meowmenu .category-button:focus-visible,"
		".meowmenu entry:focus-visible,"
		".meowmenu treeview:focus-visible,"
		".meowmenu iconview:focus-visible"
		"{ outline: 1px solid @theme_selected_bg_color; outline-offset: -1px; }"
		// The selector has no enclosing track. Idle inactive choices are flat;
		// checked, hover, active, disabled, and focus states stay theme-owned.
		".meowmenu .places-mode-selector"
		"{ background: transparent; border: none; box-shadow: none; }"
		".meowmenu .places-mode-selector button:not(:checked):not(:hover):not(:active):not(:disabled):not(:focus)"
		"{ background: transparent; border-color: transparent; box-shadow: none; }",
		red, green, blue, alpha_shell,
		meow::meowmenu_frameless_launcher_css(),
		meow::meowmenu_list_selection_css());

	// Report generated CSS errors so invalid opacity rules are
	// diagnosable.
	GError* error = nullptr;
	gtk_css_provider_load_from_data(m_css_provider, css, -1, &error);
	if (error != nullptr)
	{
		g_warning("meowmenu: failed to apply menu background styling: %s",
		          error->message);
		g_clear_error(&error);
	}
	g_free(css);
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::on_screen_changed(GtkWidget* widget)
{
	if (m_resizing)
		interactive_resize_cancel();

	GdkScreen* screen = gtk_widget_get_screen(widget);
	GdkVisual* visual = gdk_screen_get_rgba_visual(screen);
	// Always request an RGBA visual when the compositor provides one so that
	// themed RGBA backgrounds and rounded-corner clipping can be composited.
	if (!visual)
	{
		visual = gdk_screen_get_system_visual(screen);
		m_supports_alpha = false;
	}
	else
	{
		m_supports_alpha = true;
	}
	gtk_widget_set_visual(widget, visual);
	schedule_style_refresh();
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::apply_window_shape(int width, int height, int radius, bool composited)
{
	// Re-mask only when the silhouette actually changes; on_draw_event runs
	// often and re-applying the shape every frame would thrash the window mask.
	if (width == m_shape_width && height == m_shape_height
			&& radius == m_shape_radius && composited == m_shape_composited)
		return;
	m_shape_width = width;
	m_shape_height = height;
	m_shape_radius = radius;
	m_shape_composited = composited;

	GtkWidget* widget = GTK_WIDGET(m_window);
	if (!gtk_widget_get_realized(widget))
		return;

	// Square window: clear any prior mask so the toplevel is its full rectangle.
	// HACK: Clear the mask for square and non-composited windows.
	if (radius <= 0 || !composited || width <= 0 || height <= 0)
	{
		gtk_widget_shape_combine_region(widget, nullptr);
		return;
	}

	// Keep the hard mask outside the antialiased stroke to preserve a
	// smooth edge.
	cairo_surface_t* mask = cairo_image_surface_create(CAIRO_FORMAT_A1, width, height);
	cairo_t* mc = cairo_create(mask);
	cairo_set_antialias(mc, CAIRO_ANTIALIAS_NONE);
	cairo_set_operator(mc, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_rgba(mc, 0.0, 0.0, 0.0, 0.0);
	cairo_paint(mc);
	cairo_set_source_rgba(mc, 0.0, 0.0, 0.0, 1.0);
	const double rr = radius;
	cairo_new_path(mc);
	cairo_arc(mc, rr,         rr,          rr, G_PI,       G_PI * 1.5);
	cairo_arc(mc, width - rr, rr,          rr, G_PI * 1.5, G_PI * 2.0);
	cairo_arc(mc, width - rr, height - rr, rr, 0.0,        G_PI * 0.5);
	cairo_arc(mc, rr,         height - rr, rr, G_PI * 0.5, G_PI);
	cairo_close_path(mc);
	cairo_fill(mc);
	cairo_destroy(mc);
	cairo_surface_flush(mask);

	cairo_region_t* region = gdk_cairo_region_create_from_surface(mask);
	gtk_widget_shape_combine_region(widget, region);
	cairo_region_destroy(region);
	cairo_surface_destroy(mask);
}

//-----------------------------------------------------------------------------

gboolean WhiskerMenu::Window::on_draw_event(GtkWidget* widget, cairo_t* cr)
{
	if (!gtk_widget_get_realized(widget))
	{
		gtk_widget_realize(widget);
	}

	const double width = gtk_widget_get_allocated_width(widget);
	const double height = gtk_widget_get_allocated_height(widget);

	GdkScreen* screen = gtk_widget_get_screen(widget);
	const bool enabled = gdk_screen_is_composited(screen);

	// Share the control's radius clamp on live redraws.
	const double r = meow::meowmenu_clamp_corner_radius(m_settings->corner_radius);

	// HACK: Native child windows bypass Cairo clipping. Shape the parent
	// to contain them.
	apply_window_shape(static_cast<int>(width), static_cast<int>(height),
		static_cast<int>(r), enabled && m_supports_alpha);

	auto clip_rounded = [&](cairo_t* c)
	{
		if (r > 0.0)
		{
			cairo_new_path(c);
			cairo_arc(c, r,         r,          r, G_PI,       G_PI * 1.5);
			cairo_arc(c, width - r, r,          r, G_PI * 1.5, G_PI * 2.0);
			cairo_arc(c, width - r, height - r, r, 0.0,        G_PI * 0.5);
			cairo_arc(c, r,         height - r, r, G_PI * 0.5, G_PI);
			cairo_close_path(c);
		}
		else
		{
			cairo_rectangle(c, 0.0, 0.0, width, height);
		}
	};

	// Inset by half the stroke to keep rounded edges inside the clip.
	const double border_width = 1.0;
	auto border_path = [&](cairo_t* c)
	{
		const double inset = border_width / 2.0;
		const double br = (r > inset) ? (r - inset) : 0.0;
		cairo_new_path(c);
		if (br > 0.0)
		{
			cairo_arc(c, inset + br,         inset + br,          br, G_PI,       G_PI * 1.5);
			cairo_arc(c, width - inset - br, inset + br,          br, G_PI * 1.5, G_PI * 2.0);
			cairo_arc(c, width - inset - br, height - inset - br, br, 0.0,        G_PI * 0.5);
			cairo_arc(c, inset + br,         height - inset - br, br, G_PI * 0.5, G_PI);
			cairo_close_path(c);
		}
		else
		{
			cairo_rectangle(c, inset, inset, width - border_width, height - border_width);
		}
	};

	const bool is_fullscreen = (g_strcmp0(m_settings->layout_mode, "fullscreen") == 0);
	GtkWidget* child = gtk_bin_get_child(GTK_BIN(widget));
	const double menu_alpha = meowmenu_opacity_alpha(m_settings->menu_opacity);

	auto widget_rectangle = [&](GtkWidget* target, GdkRectangle* rectangle) -> bool
	{
		if (!GTK_IS_WIDGET(target) || !gtk_widget_get_visible(target)
				|| !rectangle)
			return false;
		GtkAllocation allocation = {};
		gtk_widget_get_allocation(target, &allocation);
		if (allocation.width <= 0 || allocation.height <= 0)
			return false;
		int x = 0;
		int y = 0;
		if (!gtk_widget_translate_coordinates(target, widget, 0, 0, &x, &y))
			return false;
		*rectangle = { x, y, allocation.width, allocation.height };
		return true;
	};

	auto paint_rectangle = [&](const GdkRectangle& rectangle,
			const GdkRGBA& colour, double alpha)
	{
		GdkRGBA source = colour;
		source.alpha = alpha;
		cairo_save(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
		cairo_rectangle(cr, rectangle.x, rectangle.y,
				rectangle.width, rectangle.height);
		cairo_clip(cr);
		gdk_cairo_set_source_rgba(cr, &source);
		cairo_paint(cr);
		cairo_restore(cr);
	};

	auto paint_chrome_geometry = [&](const MenuChromeGeometry& geometry,
			const GdkRGBA& colour, double alpha)
	{
		if (!geometry.vertical.visible && !geometry.band.visible)
			return;
		GdkRGBA source = colour;
		source.alpha = alpha;
		cairo_save(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
		if (geometry.vertical.visible)
			cairo_rectangle(cr, geometry.vertical.x, geometry.vertical.y,
					geometry.vertical.width, geometry.vertical.height);
		if (geometry.band.visible)
			cairo_rectangle(cr, geometry.band.x, geometry.band.y,
					geometry.band.width, geometry.band.height);
		cairo_clip(cr);
		gdk_cairo_set_source_rgba(cr, &source);
		cairo_paint(cr);
		cairo_restore(cr);
	};

	auto paint_surfaces = [&](double alpha)
	{
		const GdkRGBA& baseline = is_fullscreen
				? m_surface_palette.fullscreen : m_surface_palette.content;
		paint_rectangle({ 0, 0, static_cast<int>(width),
				static_cast<int>(height) }, baseline, alpha);
		if (is_fullscreen)
			return;

		auto surface_rectangle = [&](GtkWidget* target) -> MenuSurfaceRectangle
		{
			GdkRectangle rectangle = {};
			if (!widget_rectangle(target, &rectangle))
				return { 0, 0, 0, 0, false };
			return { rectangle.x, rectangle.y, rectangle.width,
					rectangle.height, true };
		};
		const MenuChromeGeometry geometry = meow_resolve_chrome_geometry(
				m_composition, static_cast<int>(width), static_cast<int>(height),
				m_layout_metrics.region_gap_px,
				surface_rectangle(m_profile->get_widget()),
				surface_rectangle(GTK_WIDGET(m_sidebar)),
				surface_rectangle(GTK_WIDGET(m_categories_box)),
				surface_rectangle(GTK_WIDGET(m_secondary_row)));
		// Both rectangles enter one SOURCE clip, so their L-shaped intersection
		// is painted once at the resolved menu alpha rather than compounded.
		paint_chrome_geometry(geometry, m_surface_palette.chrome, alpha);
		if (geometry.separator.visible)
			paint_rectangle({ geometry.separator.x, geometry.separator.y,
					geometry.separator.width, geometry.separator.height },
					m_separator_rgba, alpha);
		if (geometry.secondary_separator.visible)
			paint_rectangle({ geometry.secondary_separator.x,
					geometry.secondary_separator.y,
					geometry.secondary_separator.width,
					geometry.secondary_separator.height },
					m_separator_rgba, alpha);
	};

	if (enabled && m_supports_alpha)
	{
		// Erase the previous frame so pixels outside the rounded clip are transparent.
		cairo_save(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
		cairo_paint(cr);
		cairo_restore(cr);

		// Clip children with the shell so they cannot paint over
		// rounded corners. A zero radius keeps a rectangular clip.
		cairo_save(cr);
		clip_rounded(cr);
		cairo_clip(cr);
		// SOURCE replaces the baseline so adjacent regions retain one
		// alpha.
		paint_surfaces(menu_alpha);
		if (child)
			gtk_container_propagate_draw(GTK_CONTAINER(widget), child, cr);
		cairo_restore(cr);

		// Exactly one intentional border, following the same rounded path, drawn
		// only docked + composited; full-screen reads as one seamless surface.
		if (meow::meowmenu_frame_draws_border(is_fullscreen, m_supports_alpha))
		{
			cairo_save(cr);
			cairo_set_line_width(cr, border_width);
			gdk_cairo_set_source_rgba(cr, &m_separator_rgba);
			border_path(cr);
			cairo_stroke(cr);
			cairo_restore(cr);
		}

		// Stop GTK from drawing children again outside the clip.
		return GDK_EVENT_STOP;
	}

	// HACK: Without RGBA use an opaque square surface. Only docked menus
	// draw a border.
	paint_surfaces(1.0);
	if (child)
		gtk_container_propagate_draw(GTK_CONTAINER(widget), child, cr);
	if (!is_fullscreen)
	{
		cairo_save(cr);
		cairo_set_line_width(cr, border_width);
		gdk_cairo_set_source_rgba(cr, &m_separator_rgba);
		cairo_rectangle(cr, border_width / 2.0, border_width / 2.0,
			width - border_width, height - border_width);
		cairo_stroke(cr);
		cairo_restore(cr);
	}
	return GDK_EVENT_STOP;
}

//-----------------------------------------------------------------------------

/* Window::centered_layout:
 *
 * Returns: true when /layout-mode classifies as Centered. Reads the stored key
 * through the shared classifier so an unknown/stale value falls back to Docked
 * (false) without ever being written back.
 */
bool WhiskerMenu::Window::centered_layout() const
{
	return layout_mode_from_key(m_settings->layout_mode) == LayoutMode::Centered;
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::center_window()
{
	// Centre within full monitor coordinates, including secondary display
	// offsets.
	m_geometry.x = m_monitor.x + (m_monitor.width - m_geometry.width) / 2;
	m_geometry.y = m_monitor.y + (m_monitor.height - m_geometry.height) / 2;
}

//-----------------------------------------------------------------------------

/* Window::move_window:
 *
 * Applies panel-relative gap and monitor clamping from the caller's current
 * unadjusted geometry, then moves either the normal toplevel or layer surface.
 * Resize completion resolves a fresh panel base before entering this path.
 */
void WhiskerMenu::Window::move_window()
{
	InteractiveResize::PanelEdge panel_edge =
			InteractiveResize::PanelEdge::None;
	if (m_position == PositionAtButton && !centered_layout())
	{
		const XfceScreenPosition screen_pos = m_plugin->get_screen_position();
		if (xfce_screen_position_is_top(screen_pos))
			panel_edge = InteractiveResize::PanelEdge::Top;
		else if (xfce_screen_position_is_bottom(screen_pos))
			panel_edge = InteractiveResize::PanelEdge::Bottom;
		else if (xfce_screen_position_is_left(screen_pos))
			panel_edge = InteractiveResize::PanelEdge::Left;
		else
			panel_edge = InteractiveResize::PanelEdge::Right;
	}

	// Recompute from the panel on resize to avoid accumulating gaps.
	const InteractiveResize::Rectangle placed =
			InteractiveResize::place_docked(
					{m_geometry.x, m_geometry.y,
						m_geometry.width, m_geometry.height},
					{m_monitor.x, m_monitor.y,
						m_monitor.width, m_monitor.height},
					panel_edge,
					m_settings->panel_gap);
	m_geometry.x = placed.x;
	m_geometry.y = placed.y;

#ifdef HAVE_GTK_LAYER_SHELL
	if (gtk_layer_is_supported())
	{
		gtk_layer_set_margin(m_window, GTK_LAYER_SHELL_EDGE_LEFT, m_geometry.x - m_monitor.x);
		gtk_layer_set_margin(m_window, GTK_LAYER_SHELL_EDGE_TOP, m_geometry.y - m_monitor.y);
	}
	else
#endif
	{
		gtk_window_move(m_window, m_geometry.x, m_geometry.y);
	}
}

//-----------------------------------------------------------------------------

void WhiskerMenu::Window::set_mode_button_content(GtkToggleButton* button,
		bool show_icons, const char* const* icon_chain, const char* short_label,
		const char* long_label, GtkIconSize icon_size, int icon_px)
{
	GtkWidget* child = gtk_bin_get_child(GTK_BIN(button));

	// Use short text and retain the long accessible name and icon tooltip.
	const ModeButtonLabels labels =
			meow_mode_button_labels(show_icons, short_label, long_label);
	atk_object_set_name(gtk_widget_get_accessible(GTK_WIDGET(button)), labels.accessible_name);
	gtk_widget_set_tooltip_text(GTK_WIDGET(button), labels.tooltip_text);

	if (show_icons)
	{
		GtkIconTheme* theme = gtk_icon_theme_get_default();
		const char* name = meow_resolve_icon_name(theme, icon_chain);
		// Refresh existing images on live icon size changes.
		GtkImage* image;
		if (GTK_IS_IMAGE(child))
		{
			image = GTK_IMAGE(child);
			gtk_image_set_from_icon_name(image, name, icon_size);
		}
		else
		{
			image = GTK_IMAGE(gtk_image_new_from_icon_name(name, icon_size));
			if (child)
				gtk_container_remove(GTK_CONTAINER(button), child);
			gtk_container_add(GTK_CONTAINER(button), GTK_WIDGET(image));
			gtk_widget_show(GTK_WIDGET(image));
		}
		// Use the live reference size or clear the override when
		// unavailable.
		gtk_image_set_pixel_size(image, icon_px);
	}
	else
	{
		// Visible text mode shows the short label; the long name stays on the
		// tooltip/accessible name set above.
		if (GTK_IS_LABEL(child))
		{
			gtk_label_set_text(GTK_LABEL(child), labels.visible_text);
			return;
		}
		GtkWidget* text = gtk_label_new(labels.visible_text);
		if (child)
			gtk_container_remove(GTK_CONTAINER(button), child);
		gtk_container_add(GTK_CONTAINER(button), text);
		gtk_widget_show(text);
	}
}

//-----------------------------------------------------------------------------

/* Window::apply_switch_presentation:
 * @presentation: final-home selector presentation for this pass.
 *
 * Size the selector for its final location. Shared rows compensate for
 * fuller icons relative to Session buttons.
 */
void WhiskerMenu::Window::apply_switch_presentation(
		const SelectorPresentation& presentation)
{
	const bool icons = presentation.content == SelectorContent::Icons;
	const bool session_size = presentation.icon_size_source
			== SelectorIconSizeSource::SessionToolbar;
	const GtkIconSize icon_size = session_size
			? MEOWMENU_SESSION_BUTTON_ICON_SIZE : GTK_ICON_SIZE_BUTTON;
	const int icon_px = session_size
			? meow_selector_session_icon_px(presentation.icon_px)
			: presentation.icon_px;

	// Keep the long accessible name and tooltip across label and icon
	// swaps.
	set_mode_button_content(m_mode_btn_apps, icons, MEOW_SWITCH_APPS_ICONS,
			_("Apps"), _("Applications"), icon_size, icon_px);
	set_mode_button_content(m_mode_btn_places, icons, MEOW_SWITCH_PLACES_ICONS,
			_("Places"), _("Places"), icon_size, icon_px);

	GtkStyleContext* selector_context =
			gtk_widget_get_style_context(GTK_WIDGET(m_mode_selector_box));
	gtk_style_context_remove_class(selector_context, "strip");
	gtk_widget_set_size_request(GTK_WIDGET(m_mode_btn_apps), -1, -1);
	gtk_widget_set_size_request(GTK_WIDGET(m_mode_btn_places), -1, -1);

	// Switch-box orientation: vertical only on a vertical
	// sidebar with category names hidden; horizontal everywhere else.
	gtk_orientable_set_orientation(GTK_ORIENTABLE(m_mode_selector_box),
			presentation.orientation == SwitchOrientation::Vertical
					? GTK_ORIENTATION_VERTICAL
					: GTK_ORIENTATION_HORIZONTAL);
}

//-----------------------------------------------------------------------------

/* Window::apply_menu_composition:
 * @composition: resolved rows, control homes, columns, and physical slot order.
 *
 * Move Profile as a unit and reuse Search and Session widgets to keep
 * signals intact. Hidden rows give up focus and space together.
 */
void WhiskerMenu::Window::apply_menu_composition(
		const MenuComposition& composition)
{
	GtkWidget* profile = m_profile ? m_profile->get_widget() : nullptr;
	GtkWidget* sidebar_reserve = m_sidebar_header_reserve;
	GtkWidget* profile_content = m_profile ? m_profile->get_content() : nullptr;
	GtkWidget* profile_leading = m_profile
			? m_profile->get_leading_spacer() : nullptr;
	GtkWidget* profile_trailing = m_profile
			? m_profile->get_trailing_spacer() : nullptr;
	GtkWidget* picture = m_profile ? m_profile->get_picture() : nullptr;
	GtkWidget* username = m_profile ? m_profile->get_username() : nullptr;
	const bool fullscreen_middle = composition.search_column
			== MenuColumnRole::MiddleResults;

	if (fullscreen_middle)
	{
		if (gtk_box_get_center_widget(m_primary_row)
				!= GTK_WIDGET(m_primary_middle))
		{
			gtk_box_set_center_widget(m_primary_row,
					GTK_WIDGET(m_primary_middle));
		}
		// The initial show_all() misses this unparented box. Packing
		// alone cannot reveal it on entry to Full Screen.
		gtk_widget_show(GTK_WIDGET(m_primary_middle));
		if (profile)
			meow_box_repack_child(m_primary_row, profile,
					false, false, false, 0);
		meow_box_repack_child(m_primary_middle, GTK_WIDGET(m_search_entry),
				false, true, true, 0);
		gtk_widget_show(GTK_WIDGET(m_search_entry));
		meow_box_repack_child(m_primary_row, GTK_WIDGET(m_commands_box),
				true, false, false, 0);
	}
	else
	{
		if (gtk_box_get_center_widget(m_primary_row)
				== GTK_WIDGET(m_primary_middle))
		{
			gtk_box_set_center_widget(m_primary_row, nullptr);
		}
		gtk_widget_hide(GTK_WIDGET(m_primary_middle));
		if (profile)
			meow_box_repack_child(m_primary_row, profile,
					false, false, false, 0);
		meow_box_repack_child(m_primary_row, GTK_WIDGET(m_search_entry),
				false, true, true, 0);
		meow_box_repack_child(
				composition.session_location == MenuControlLocation::PrimaryRow
						? m_primary_row : m_secondary_row,
				GTK_WIDGET(m_commands_box), false, true, true, 0);
	}

	GtkBox* switch_parent = nullptr;
	if (composition.apps_places_location == MenuControlLocation::PrimaryRow)
		switch_parent = fullscreen_middle ? m_primary_middle : m_primary_row;
	else if (composition.apps_places_location == MenuControlLocation::SecondaryRow)
		switch_parent = m_secondary_row;
	else if (composition.apps_places_location == MenuControlLocation::Sidebar)
		switch_parent = m_category_buttons;
	if (switch_parent)
		meow_box_repack_child(switch_parent, GTK_WIDGET(m_mode_selector_box),
				false, false, false, 0);
	else if (GtkWidget* parent = gtk_widget_get_parent(
			GTK_WIDGET(m_mode_selector_box)))
	{
		if (GTK_IS_CONTAINER(parent))
			gtk_container_remove(GTK_CONTAINER(parent),
					GTK_WIDGET(m_mode_selector_box));
	}
	if (fullscreen_middle
			&& composition.apps_places_location
					== MenuControlLocation::PrimaryRow)
	{
		// GtkBox mirrors this semantic start-to-end pair in RTL.
		gtk_box_reorder_child(m_primary_middle,
				GTK_WIDGET(m_mode_selector_box), 0);
		gtk_box_reorder_child(m_primary_middle,
				GTK_WIDGET(m_search_entry), 1);
	}
	else if (composition.apps_places_location == MenuControlLocation::Sidebar)
	{
		// This is the last selector-owning composition pass. Keep its canonical
		// prefix authoritative even after a cross-parent move or packing update.
		meow_restore_vertical_selector_prefix(m_category_buttons,
				GTK_WIDGET(m_mode_selector_box), m_mode_selector_separator);
	}

	meow_widget_set_visible_if_valid(profile, composition.effective_profile);
	const bool reserve_sidebar_header = !fullscreen_middle
			&& !composition.effective_profile
			&& (composition.sidebar == CompositionSidebar::Left
				|| composition.sidebar == CompositionSidebar::Right);
	meow_widget_set_visible_if_valid(sidebar_reserve, reserve_sidebar_header);
	meow_widget_set_visible_if_valid(picture, composition.effective_profile);
	meow_widget_set_visible_if_valid(username, composition.effective_profile);
	meow_widget_set_visible_if_valid(GTK_WIDGET(m_commands_box),
			composition.effective_session);
	meow_widget_set_visible_if_valid(GTK_WIDGET(m_mode_selector_box),
			composition.apps_places_location != MenuControlLocation::Hidden);
	for (GtkWidget* button : m_commands_button)
	{
		meow_widget_set_can_focus_if_valid(button,
				composition.effective_session && gtk_widget_get_visible(button)
						&& gtk_widget_get_sensitive(button));
	}

	meow_widget_set_hexpand_if_valid(profile, false);
	meow_widget_set_hexpand_if_valid(GTK_WIDGET(m_search_entry), true);
	meow_widget_set_halign_if_valid(GTK_WIDGET(m_search_entry), GTK_ALIGN_FILL);
	meow_widget_set_hexpand_if_valid(GTK_WIDGET(m_mode_selector_box), false);
	meow_widget_set_vexpand_if_valid(GTK_WIDGET(m_mode_selector_box), false);
	meow_widget_set_valign_if_valid(GTK_WIDGET(m_mode_selector_box), GTK_ALIGN_CENTER);
	meow_widget_set_hexpand_if_valid(GTK_WIDGET(m_commands_box), false);
	meow_widget_set_halign_if_valid(GTK_WIDGET(m_commands_box),
			composition.session_alignment == MenuAlignment::Fill
					? GTK_ALIGN_FILL : GTK_ALIGN_END);
	// Keep Session opposite a right sidebar and trailing elsewhere.
	const bool right_sidebar_session = composition.secondary_visible
			&& composition.sidebar == CompositionSidebar::Right
			&& composition.session_location
					== MenuControlLocation::SecondaryRow;
	gtk_box_reorder_child(m_commands_box, m_commands_spacer,
			meow_session_spacer_position(right_sidebar_session, m_layout_ltr));
	gtk_widget_set_margin_top(GTK_WIDGET(m_mode_selector_box), 0);
	gtk_widget_set_margin_bottom(GTK_WIDGET(m_mode_selector_box), 0);
	meow_widget_set_visible_if_valid(GTK_WIDGET(m_primary_row), true);
	meow_widget_set_visible_if_valid(GTK_WIDGET(m_secondary_row),
			composition.secondary_visible);

	int primary_position = 0;
	for (MenuSlot slot : composition.primary_slots)
	{
		GtkWidget* widget = nullptr;
		if (slot == MenuSlot::Profile)
			widget = profile;
		else if (slot == MenuSlot::SidebarReserve)
			widget = sidebar_reserve;
		else if (slot == MenuSlot::Search && !fullscreen_middle)
			widget = GTK_WIDGET(m_search_entry);
		else if (slot == MenuSlot::AppsPlaces && !fullscreen_middle)
			widget = GTK_WIDGET(m_mode_selector_box);
		else if (slot == MenuSlot::Session)
			widget = GTK_WIDGET(m_commands_box);
		if (widget && meow_container_contains_child(
				GTK_CONTAINER(m_primary_row), widget))
			gtk_box_reorder_child(m_primary_row, widget, primary_position++);
	}

	int secondary_position = 0;
	for (MenuSlot slot : composition.secondary_slots)
	{
		GtkWidget* widget = slot == MenuSlot::AppsPlaces
				? GTK_WIDGET(m_mode_selector_box)
				: (slot == MenuSlot::Session
					? GTK_WIDGET(m_commands_box) : nullptr);
		if (widget && meow_container_contains_child(
				GTK_CONTAINER(m_secondary_row), widget))
			gtk_box_reorder_child(m_secondary_row, widget,
					secondary_position++);
	}

	int band_position = 0;
	for (MenuBand band : composition.vertical_bands)
	{
		GtkWidget* widget = nullptr;
		if (band == MenuBand::Primary)
			widget = GTK_WIDGET(m_primary_row);
		else if (band == MenuBand::Results)
			widget = GTK_WIDGET(m_contents_stack);
		else if (band == MenuBand::Secondary)
			widget = GTK_WIDGET(m_secondary_row);
		// The horizontal sidebar is owned inside the Results grid.
		if (widget && meow_container_contains_child(GTK_CONTAINER(m_vbox), widget))
			gtk_box_reorder_child(m_vbox, widget, band_position++);
	}

	const bool vertical_sidebar = !fullscreen_middle
			&& m_layout_vertical_sidebar;
	if (vertical_sidebar)
	{
		// Avoid a cross-row size group that feeds surplus width into
		// navigation.
		meow_configure_profile_sidebar_alignment(profile, profile_content,
				profile_leading, profile_trailing,
				m_applications->get_button()->get_widget(), true,
				m_settings->category_show_name);
		const int sidebar_width = meow_configure_vertical_sidebar_width(
				GTK_WIDGET(m_sidebar), profile,
				true, composition.effective_profile);
		gtk_widget_set_size_request(sidebar_reserve,
				reserve_sidebar_header ? sidebar_width : -1, -1);
		meow_configure_vertical_sidebar_content(
				GTK_WIDGET(m_category_buttons), true);
		meow_widget_set_halign_if_valid(profile, GTK_ALIGN_FILL);
		meow_widget_set_halign_if_valid(GTK_WIDGET(m_mode_selector_box),
				GTK_ALIGN_START);
	}
	else
	{
		// Restore leading alignment before reusing Profile in a
		// primary row.
		meow_configure_profile_sidebar_alignment(profile, profile_content,
				profile_leading, profile_trailing,
				m_applications->get_button()->get_widget(), false, true);
		if (!fullscreen_middle)
		{
			meow_configure_vertical_sidebar_width(GTK_WIDGET(m_sidebar), profile,
					false, false);
			meow_widget_set_halign_if_valid(profile, GTK_ALIGN_START);
			meow_widget_set_halign_if_valid(GTK_WIDGET(m_mode_selector_box),
					GTK_ALIGN_START);
		}
		gtk_widget_set_size_request(sidebar_reserve, -1, -1);
		meow_configure_vertical_sidebar_content(
				GTK_WIDGET(m_category_buttons), false);
	}
}

//-----------------------------------------------------------------------------

/* Window::update_layout:
 *
 * Reconcile settings and available commands in place, even during repeated
 * preference changes.
 */
void WhiskerMenu::Window::update_layout()
{
	// Reparenting a focused row can clear the window's focus child.
	GtkWidget* focused = gtk_widget_get_mapped(GTK_WIDGET(m_window))
			? gtk_window_get_focus(m_window) : nullptr;
	if (focused)
		g_object_ref(focused);

	m_layout_ltr = gtk_widget_get_default_direction() != GTK_TEXT_DIR_RTL;
	m_layout_sidebar_enabled = m_settings->sidebar_enabled;

	// Resolve category navigation from stored sidebar intent. Selector placement
	// remains undecided until the complete menu composition is available.
	SidebarLayoutState layout_state;
	layout_state.sidebar_enabled = m_settings->sidebar_enabled;
	layout_state.position = meow_parse_sidebar_position(m_settings->sidebar_position);
	layout_state.category_show_name = m_settings->category_show_name;
	const SidebarPresentation sidebar_presentation =
			meow_compute_sidebar_presentation(layout_state);

	// Refresh Session before deriving switch size from its current row.
	unsigned int available_session_actions = 0;
	if (m_settings->show_session)
	{
		for (auto command : m_settings->command)
		{
			if (command->check())
				++available_session_actions;
		}
	}
	m_layout_available_session_actions = available_session_actions;

	CompositionSidebar composition_sidebar = CompositionSidebar::Hidden;
	if (layout_state.sidebar_enabled)
	{
		if (layout_state.position == SidebarPosition::Right)
			composition_sidebar = CompositionSidebar::Right;
		else if (layout_state.position == SidebarPosition::Horizontal)
			composition_sidebar = CompositionSidebar::Horizontal;
		else
			composition_sidebar = CompositionSidebar::Left;
	}
	m_layout_sidebar_position = composition_sidebar;
	m_layout_categories_horizontal = composition_sidebar
			== CompositionSidebar::Horizontal;
	MenuCompositionInput composition_input = {
			layout_mode_from_key(m_settings->layout_mode),
			g_strcmp0(m_settings->search_bar_position, "bottom") == 0
					? PrimaryEdge::Bottom : PrimaryEdge::Top,
			composition_sidebar,
			m_settings->show_profile,
			m_settings->show_session,
			available_session_actions,
			m_settings->places_enabled,
			m_layout_ltr ? MenuDirection::LeftToRight
					: MenuDirection::RightToLeft,
	};
	int session_icon_px = 0;
	gtk_icon_size_lookup(MEOWMENU_SESSION_BUTTON_ICON_SIZE,
			&session_icon_px, nullptr);
	int search_entry_h = 0;
	gtk_widget_get_preferred_height(GTK_WIDGET(m_search_entry), nullptr,
			&search_entry_h);
	const int search_bar_px = CLAMP(search_entry_h - 8, 16, 128);
	const MenuLayoutSnapshotInput snapshot_input = {
		composition_input,
			sidebar_presentation.effective_show_category_names,
			m_settings->places_switch_show_icons,
		m_settings->category_icon_size.get_size(),
		search_bar_px,
		session_icon_px
	};
	m_layout_snapshot = meow_resolve_layout_snapshot(snapshot_input);
	MenuComposition composition = m_layout_snapshot.composition;
	m_composition = composition;
	m_layout_vertical_sidebar =
			meow_composition_has_vertical_sidebar(composition.sidebar);
	const SelectorPresentation selector_presentation =
			meow_resolve_selector_presentation(
					composition.apps_places_location,
					composition_input.layout_mode,
					sidebar_presentation.effective_show_category_names,
					m_settings->places_switch_show_icons,
					m_places_active,
					m_settings->category_icon_size.get_size(),
					search_bar_px, session_icon_px);
	const bool switch_visible = selector_presentation.home != SelectorHome::Hidden;
	gtk_widget_set_visible(GTK_WIDGET(m_mode_selector_box), switch_visible);
	if (m_mode_selector_separator)
	{
		// The separator only belongs under the switch in the vertical sidebar
		// list; every row presentation drops it.
		gtk_widget_set_visible(m_mode_selector_separator,
				switch_visible
				&& selector_presentation.home == SelectorHome::Sidebar);
	}
	// Visibility is owned by the same transaction used for opening and mode
	// switches, so layout changes cannot reintroduce a divergent matrix.
	apply_menu_mode(m_places_active ? MenuMode::Places
			: MenuMode::Applications, MenuModeTransition::Reevaluate);
	apply_switch_presentation(selector_presentation);

	// Sidebar-free pages retain their identity even when the selected model is
	// intentionally empty. Each wrapper names the page it actually contains.
	const bool show_default_heading =
			sidebar_presentation.show_default_category_heading;
	gtk_widget_set_visible(m_favorites_heading, show_default_heading);
	gtk_widget_set_visible(m_recent_heading, show_default_heading);
	m_applications->set_default_heading(show_default_heading);

	// Reparent categories and the switch only when their destinations
	// change.
	const bool want_vertical = m_layout_vertical_sidebar;
	const bool want_strip = sidebar_presentation.sidebar_visible
			&& sidebar_presentation.categories_horizontal;
	const int  want_struct   = want_vertical ? 1 : (want_strip ? 2 : 3);

	if (want_struct != m_sidebar_struct)
	{
		// Hold the box through reparenting to keep the switch alive
		// until it moves to its final position below.
		g_object_ref(m_category_buttons);
		GtkWidget* cb_parent = gtk_widget_get_parent(GTK_WIDGET(m_category_buttons));
		if (cb_parent)
			gtk_container_remove(GTK_CONTAINER(cb_parent), GTK_WIDGET(m_category_buttons));

		if (want_strip)
		{
			gtk_orientable_set_orientation(GTK_ORIENTABLE(m_category_buttons),
					GTK_ORIENTATION_HORIZONTAL);
			// GtkViewport ignores child alignment. Use spacers to
			// centre without changing overflow.
			scroller_add_child(m_strip_scroll, GTK_WIDGET(m_category_buttons));
			// Centre categories between spacers inside the Full
			// Screen results margins.
			gtk_box_reorder_child(m_category_buttons, m_strip_lead_spacer,
				meow_strip_spacer_order(true));
			gtk_box_reorder_child(m_category_buttons, m_strip_trail_spacer, -1);
			gtk_widget_show(m_strip_lead_spacer);
			gtk_widget_show(m_strip_trail_spacer);
			gtk_widget_set_halign(GTK_WIDGET(m_categories_box), GTK_ALIGN_FILL);
			// show() aligns the strip with results. Avoid
			// show_all() here because it would reveal buttons
			// hidden by the current mode.
			gtk_widget_show(GTK_WIDGET(m_strip_scroll));
			if (GtkWidget* vp = gtk_bin_get_child(GTK_BIN(m_strip_scroll)))
				gtk_widget_show(vp);
			gtk_widget_show(GTK_WIDGET(m_category_buttons));
			gtk_widget_set_visible(GTK_WIDGET(m_sidebar), false);
			gtk_widget_set_visible(GTK_WIDGET(m_categories_box), true);
		}
		else
		{
			// Vertical sidebar, or hidden: the button box lives in the sidebar
			// scroller either way; the sidebar itself is shown only when enabled.
			gtk_orientable_set_orientation(GTK_ORIENTABLE(m_category_buttons),
					GTK_ORIENTATION_VERTICAL);
			// Strip-only spacers must not consume space in the vertical sidebar
			// list; hiding them removes them from allocation entirely.
			if (m_strip_lead_spacer)
				gtk_widget_hide(m_strip_lead_spacer);
			if (m_strip_trail_spacer)
				gtk_widget_hide(m_strip_trail_spacer);
			scroller_add_child(m_sidebar, GTK_WIDGET(m_category_buttons));
			gtk_widget_set_visible(GTK_WIDGET(m_categories_box), false);
			gtk_widget_set_visible(GTK_WIDGET(m_sidebar), want_vertical);
			// No strip in this structure: drop the strip alignment so the (hidden)
			// container imposes nothing on its size group.
			gtk_widget_set_halign(GTK_WIDGET(m_categories_box), GTK_ALIGN_FILL);
		}
		g_object_unref(m_category_buttons);
		m_sidebar_struct = want_struct;
	}
	if (m_strip_lead_spacer && m_strip_trail_spacer)
	{
		const bool spacers_visible =
				meow_strip_spacers_visible(want_strip);
		if (spacers_visible)
		{
			gtk_box_reorder_child(m_category_buttons, m_strip_lead_spacer,
					meow_strip_spacer_order(true));
			gtk_box_reorder_child(m_category_buttons, m_strip_trail_spacer, -1);
		}
		// Undo show_all() on every pass so vertical Places stays top-
		// aligned.
		gtk_widget_set_visible(m_strip_lead_spacer, spacers_visible);
		gtk_widget_set_visible(m_strip_trail_spacer, spacers_visible);
	}

	// Re-home the Apps/Places switch to match the computed presentation.
	{
		GtkWidget* sw = GTK_WIDGET(m_mode_selector_box);
		GtkWidget* cur = gtk_widget_get_parent(sw);
		GtkWidget* target = nullptr;
		switch (selector_presentation.home)
		{
		case SelectorHome::Sidebar:
			// Apps/Places is owned by a vertical category list only. Horizontal
			// category strips never use this location.
			target = GTK_WIDGET(m_category_buttons);
			break;
		case SelectorHome::SecondaryRow:
			// A visible Session group owns the secondary row. The composition
			// pass below performs the final logical leading/trailing reorder.
			target = GTK_WIDGET(m_secondary_row);
			break;
		case SelectorHome::WindowedPrimary:
		case SelectorHome::FullScreenSearch:
			// The resolver performs the final row placement below. Park the switch
			// in the ordinary row until that atomic pass chooses its supported home.
			target = GTK_WIDGET(m_search_box);
			break;
		case SelectorHome::Hidden:
		default:
			break;
		}

		if (target && cur != target)
		{
			g_object_ref(sw);
			if (cur)
				gtk_container_remove(GTK_CONTAINER(cur), sw);
			if (selector_presentation.home == SelectorHome::WindowedPrimary
					|| selector_presentation.home == SelectorHome::FullScreenSearch)
			{
				// Keep commands at the trailing edge. The
				// entry yields space to the switch, which ends
				// the row when there are no commands.
				gtk_box_pack_start(GTK_BOX(target), sw, false, false, 0);
				GtkWidget* cmd = GTK_WIDGET(m_commands_box);
				const bool commands_box_is_in_search_box =
						(gtk_widget_get_parent(cmd) == target);
				if (meow_embedded_switch_slot(commands_box_is_in_search_box)
						== EmbeddedSwitchSlot::BeforeCommands)
				{
					GList* kids = gtk_container_get_children(GTK_CONTAINER(target));
					gtk_box_reorder_child(GTK_BOX(target), sw,
							g_list_index(kids, cmd));
					g_list_free(kids);
				}
				else
				{
					gtk_box_reorder_child(GTK_BOX(target), sw, -1);
				}
			}
			else
			{
				// The vertical sidebar keeps the selector before its categories.
				gtk_box_pack_start(GTK_BOX(target), sw, false, false, 0);
				gtk_box_reorder_child(GTK_BOX(target), sw, 0);
			}
			g_object_unref(sw);
		}
		else if (target && cur == target
				&& selector_presentation.home == SelectorHome::Sidebar
				&& want_vertical)
		{
			gtk_box_reorder_child(GTK_BOX(target), sw, 0);
		}
		else if (!target && cur)
		{
			// A hidden selector owns no parent, allocation, or focus target.
			gtk_container_remove(GTK_CONTAINER(cur), sw);
		}
	}

	// Visibility follows the supported boolean controls and effective action
	// availability in every layout mode.
	const bool profile_hidden = !m_settings->show_profile;
	const bool commands_hidden = !m_settings->show_session
			|| m_layout_available_session_actions == 0;

	GtkWidget* profile_picture = m_profile ? m_profile->get_picture() : nullptr;
	GtkWidget* profile_username = m_profile ? m_profile->get_username() : nullptr;

	meow_widget_set_visible_if_valid(profile_picture, !profile_hidden);
	meow_widget_set_visible_if_valid(profile_username, !profile_hidden);
	meow_widget_set_visible_if_valid(GTK_WIDGET(m_commands_box), !commands_hidden);
	for (int i = 0; i < 9; ++i)
	{
		meow_widget_set_can_focus_if_valid(m_commands_button[i], !commands_hidden);
	}

	// Reparenting the selector during a layout transition can move it after a
	// category. Restore the stable vertical-sidebar order on every pass.
	if (want_vertical)
	{
		meow_box_reorder_child_if_present(m_category_buttons,
				GTK_WIDGET(m_mode_selector_box), 0);
		meow_box_reorder_child_if_present(m_category_buttons,
				m_mode_selector_separator, 1);
	}

	// Command buttons follow the physical row direction while the resolver
	// owns the Session group's parent and alignment.
	meow_widget_set_halign_if_valid(profile_username,
			m_layout_ltr ? GTK_ALIGN_START : GTK_ALIGN_END);
	for (int i = 0; i < 9; ++i)
	{
		meow_box_reorder_child_if_present(m_commands_box,
				m_commands_button[i], m_layout_ltr ? i : 8 - i);
	}

	g_object_ref(m_categories_box);
	g_object_ref(m_panels_stack);
	g_object_ref(m_sidebar);

	GtkStyleContext* context = gtk_widget_get_style_context(GTK_WIDGET(m_category_buttons));
	if (gtk_style_context_has_class(context, "left"))
	{
		gtk_style_context_remove_class(context, "left");
	}
	else if (gtk_style_context_has_class(context, "right"))
	{
		gtk_style_context_remove_class(context, "right");
	}
	else if (gtk_style_context_has_class(context, "top"))
	{
		gtk_style_context_remove_class(context, "top");
	}
	else if (gtk_style_context_has_class(context, "bottom"))
	{
		gtk_style_context_remove_class(context, "bottom");
	}

	// Horizontal is derived to the edge opposite the windowed primary row and
	// always below Results in Full Screen.
	const SidebarPosition strip_position = meow_resolve_sidebar_edge(
			meow_parse_sidebar_position(m_settings->sidebar_position),
			g_strcmp0(m_settings->search_bar_position, "bottom") == 0,
			g_strcmp0(m_settings->layout_mode, "fullscreen") == 0);
	const StripGeometry strip_geom = meow_compute_strip_geometry(
			strip_position, m_layout_ltr);
	const bool strip_below_results = m_layout_categories_horizontal
			&& strip_geom.order == StripOrder::StripBelowResults;
	const bool strip_top_row = m_layout_categories_horizontal
			? !strip_below_results
			: true;

	const int region_gap = m_layout_metrics.region_gap_px;
	gtk_container_set_border_width(GTK_CONTAINER(m_vbox), region_gap);
	gtk_box_set_spacing(m_vbox, region_gap);
	gtk_box_set_spacing(m_primary_row, region_gap);
	gtk_box_set_spacing(m_primary_middle, region_gap);
	gtk_box_set_spacing(m_secondary_row, region_gap);
	// The grid owns the strip/results or sidebar/results boundary. Widget
	// margins stay zero so adjacent regions can never sum two gaps.
	gtk_widget_set_margin_top(GTK_WIDGET(m_categories_box), 0);
	gtk_widget_set_margin_bottom(GTK_WIDGET(m_categories_box), 0);
	const MenuContentMargins contents_margins =
			meow_resolve_contents_frame_margins(composition,
					Resizer::HandleSize);
	// Keep Results inside the separator so native scrolling clips at the
	// painted edge.
	gtk_widget_set_margin_top(GTK_WIDGET(m_contents_stack),
			contents_margins.top);
	gtk_widget_set_margin_bottom(GTK_WIDGET(m_contents_stack),
			contents_margins.bottom);

	gtk_grid_remove_row(m_contents_box, 1);
	gtk_grid_remove_row(m_contents_box, 0);
	if (m_layout_categories_horizontal)
	{
		gtk_grid_set_column_spacing(m_contents_box, 0);
		gtk_grid_set_row_spacing(m_contents_box,
				meow_resolve_boundary_gap(true, true, region_gap));

		gtk_style_context_add_class(context, strip_below_results ? "bottom" : "top");
	}
	else
	{
		gtk_grid_set_column_spacing(m_contents_box,
				meow_resolve_boundary_gap(m_layout_vertical_sidebar,
						true, region_gap));
		gtk_grid_set_row_spacing(m_contents_box, 0);

		gtk_style_context_add_class(context,
				m_layout_sidebar_position == CompositionSidebar::Left
						? "left" : "right");
	}

	const bool sidebar_in_first_grid_column = m_layout_ltr
			== (m_layout_sidebar_position == CompositionSidebar::Left);
	if (!sidebar_in_first_grid_column)
	{
		gtk_grid_attach(m_contents_box, GTK_WIDGET(m_panels_stack), 0, 0, 1, 1);
		gtk_grid_attach(m_contents_box, GTK_WIDGET(m_sidebar), 1, 0, 1, 1);
	}
	else
	{
		gtk_grid_attach(m_contents_box, GTK_WIDGET(m_sidebar), 0, 0, 1, 1);
		gtk_grid_attach(m_contents_box, GTK_WIDGET(m_panels_stack), 1, 0, 1, 1);
	}

	if (strip_top_row)
	{
		// Strip above the results row (Top strip; below the search bar since the
		// whole grid sits under it). The inserted row pushes the results down.
		gtk_grid_insert_row(m_contents_box, 0);
		gtk_grid_attach(m_contents_box, GTK_WIDGET(m_categories_box), 0, 0, 2, 1);
	}
	else
	{
		gtk_grid_attach(m_contents_box, GTK_WIDGET(m_categories_box), 0, 1, 2, 1);
	}

	g_object_unref(m_sidebar);
	g_object_unref(m_panels_stack);
	g_object_unref(m_categories_box);

	apply_menu_composition(composition);

	bind_category_focus_adjustments();
	reveal_active_category();
	update_favourite_drop_targets();

	if (focused)
	{
		// Respect a new focus choice made during the layout change.
		if (!gtk_window_get_focus(m_window))
		{
			if (gtk_widget_get_mapped(focused) && gtk_widget_is_sensitive(focused)
					&& gtk_widget_get_can_focus(focused)
					&& gtk_widget_get_toplevel(focused) == GTK_WIDGET(m_window))
				gtk_widget_grab_focus(focused);
			else
				gtk_entry_grab_focus_without_selecting(m_search_entry);
		}
		g_object_unref(focused);
	}
}

//-----------------------------------------------------------------------------
