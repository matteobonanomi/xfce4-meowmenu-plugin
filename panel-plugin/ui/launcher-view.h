/*
 * Copyright (C) 2013-2025 Graeme Gott <graeme@gottcode.org>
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

#ifndef WHISKERMENU_LAUNCHER_VIEW_H
#define WHISKERMENU_LAUNCHER_VIEW_H

#include "slot.h"
#include "core/window-keyboard.h"

#include <gtk/gtk.h>

namespace WhiskerMenu
{

class LauncherView
{
public:
	virtual ~LauncherView() = default;

	LauncherView(const LauncherView&) = delete;
	LauncherView(LauncherView&&) = delete;
	LauncherView& operator=(const LauncherView&) = delete;
	LauncherView& operator=(LauncherView&&) = delete;

	virtual GtkWidget* get_widget() const=0;

	virtual GtkTreePath* get_cursor() const=0;
	virtual GtkTreePath* get_path_at_pos(int x, int y) const=0;
	virtual GtkTreePath* get_selected_path() const=0;
	virtual bool is_path_selected(GtkTreePath* path) const=0;
	virtual void activate_path(GtkTreePath* path)=0;
	virtual void scroll_to_path(GtkTreePath* path)=0;
	virtual void select_path(GtkTreePath* path)=0;
	virtual void set_cursor(GtkTreePath* path)=0;
	virtual bool is_first_visual_row(GtkTreePath* path) const=0;
	virtual GtkTreePath* get_directional_path(GtkTreePath*,
			Keyboard::PhysicalDirection) const
	{
		return nullptr;
	}
	virtual bool get_path_rectangle(GtkTreePath*,
			Keyboard::NavigationRect*) const
	{
		return false;
	}
	virtual bool apply_keyboard_target(GtkTreePath*)
	{
		return false;
	}

	virtual void set_fixed_height_mode(bool fixed_height)=0;
	virtual void set_selection_mode(GtkSelectionMode mode)=0;

	virtual void hide_tooltips()=0;
	virtual void show_tooltips()=0;

	virtual void clear_selection()=0;
	virtual void collapse_all()=0;

	GtkTreeModel* get_model() const
	{
		return m_model;
	}

	virtual void set_model(GtkTreeModel* model)=0;
	virtual void unset_model()=0;

	virtual void set_drag_source(GdkModifierType start_button_mask, const GtkTargetEntry* targets, gint n_targets, GdkDragAction actions)=0;
	virtual void set_drag_dest(const GtkTargetEntry* targets, gint n_targets, GdkDragAction actions)=0;
	virtual void unset_drag_source()=0;
	virtual void unset_drag_dest()=0;

	/* set_drag_icon:
	 * @path: source model row currently being dragged.
	 * @context: GTK drag context for the active drag operation.
	 * @icon_size: requested preview icon size in pixels.
	 *
	 * Renders the row icon at a caller-chosen size and installs it as the GTK
	 * drag preview. Falls back to GTK's GIcon preview if the theme lookup fails.
	 */
	void set_drag_icon(GtkTreePath* path, GdkDragContext* context, int icon_size) const
	{
		if (!path || !context || !m_model || icon_size <= 0)
		{
			return;
		}

		GtkTreeIter iter;
		if (!gtk_tree_model_get_iter(m_model, &iter, path))
		{
			return;
		}

		GIcon* icon = nullptr;
		gtk_tree_model_get(m_model, &iter, COLUMN_ICON, &icon, -1);
		if (!icon)
		{
			return;
		}

		GtkIconTheme* theme = gtk_icon_theme_get_for_screen(
				gtk_widget_get_screen(get_widget()));
		GtkIconInfo* info = gtk_icon_theme_lookup_by_gicon(
				theme, icon, icon_size, GTK_ICON_LOOKUP_FORCE_SIZE);
		GdkPixbuf* pixbuf = info ? gtk_icon_info_load_icon(info, nullptr) : nullptr;
		if (pixbuf)
		{
			gtk_drag_set_icon_pixbuf(context, pixbuf, icon_size / 2, icon_size / 2);
			g_object_unref(pixbuf);
		}
		else
		{
			gtk_drag_set_icon_gicon(context, icon, icon_size / 2, icon_size / 2);
		}
		if (info)
		{
			g_object_unref(info);
		}
		g_object_unref(icon);
	}

	virtual void reload_icon_size()=0;
	virtual void set_viewport_width(int)
	{
	}
	/* prepare_presentation:
	 *
	 * Gives a concrete result view one chance to complete layout work after its
	 * owner has supplied the visible viewport. List/tree views need no extra
	 * preparation; icon grids override this for hidden-model layout.
	 */
	virtual bool prepare_presentation()
	{
		return true;
	}
	virtual int get_minimum_viewport_width() const { return 0; }

	virtual int get_item_height() const { return 32; }
	virtual int get_icon_size() const { return 0; }
	virtual bool is_grid_view() const { return false; }

	/* set_full_redraw_safeguard:
	 * @enabled: whether this result surface requires full-view redraws.
	 *
	 * Pushed by the owner from the resolved opacity and view-style policy. The
	 * base remains settings-agnostic.
	 */
	void set_full_redraw_safeguard(bool enabled)
	{
		m_full_redraw_safeguard = enabled;
	}

	/* request_content_redraw:
	 *
	 * Always redraw after model changes or first presentation, even on
	 * opaque pages mapped after loading.
	 */
	void request_content_redraw()
	{
		gtk_widget_queue_draw(get_widget());
	}

	enum Columns
	{
		COLUMN_ICON = 0,
		COLUMN_TEXT,
		COLUMN_TOOLTIP,
		COLUMN_LAUNCHER,
		N_COLUMNS
	};

protected:
	LauncherView() = default;

	void enable_hover_selection(GtkWidget* view)
	{
		gtk_widget_add_events(GTK_WIDGET(view), GDK_SCROLL_MASK);

		connect(view, "leave-notify-event",
			[this](GtkWidget*, GdkEvent*) -> gboolean
			{
				// NOTE: CSS suppresses prelight, so clearing
				// selection removes the only hover highlight
				// when the pointer leaves.
				clear_selection();
				queue_full_redraw_safeguard();
				return GDK_EVENT_PROPAGATE;
			});

		connect(view, "motion-notify-event",
			[this](GtkWidget*, GdkEvent* event) -> gboolean
			{
				GdkEventMotion* motion_event = reinterpret_cast<GdkEventMotion*>(event);
				select_path_at_pos(motion_event->x, motion_event->y);
				return GDK_EVENT_PROPAGATE;
			});

		connect(view, "scroll-event",
			[this](GtkWidget*, GdkEvent* event) -> gboolean
			{
				GdkEventScroll* scroll_event = reinterpret_cast<GdkEventScroll*>(event);
				select_path_at_pos(scroll_event->x, scroll_event->y);
				return GDK_EVENT_PROPAGATE;
			});

		// Translucent rows need repainting even on non-wheel scrolls.
		// LIFECYCLE: The adjustment can outlive the view. Disconnect
		// on replacement and view teardown to prevent stale callbacks.
		connect(view, "notify::vadjustment",
			[this](GtkWidget* w, GParamSpec*)
			{
				GtkAdjustment* adj = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(w));
				disconnect_scroll_safeguard();
				if (adj)
				{
					m_scroll_adjustment = adj;
					m_scroll_handler_id = connect(adj, "value-changed",
						[this](GtkAdjustment*)
						{
							queue_full_redraw_safeguard();
						});
				}
			});

		// Disconnect on widget destruction while the view is still
		// valid.
		connect(view, "destroy",
			[this](GtkWidget*)
			{
				disconnect_scroll_safeguard();
			});
	}

	/* queue_full_redraw_safeguard:
	 *
	 * Queues a full-widget redraw only for a surface whose presentation policy
	 * requires it. GTK coalesces overlapping requests, so navigation and scroll
	 * triggers still cost at most one redraw per frame.
	 */
	void queue_full_redraw_safeguard()
	{
		if (m_full_redraw_safeguard)
			gtk_widget_queue_draw(get_widget());
	}

	GtkTreeModel* m_model = nullptr;

private:
	/* disconnect_scroll_safeguard:
	 *
	 * Release the borrowed adjustment's handler on replacement and view
	 * destruction. Repeated disconnects are safe.
	 */
	void disconnect_scroll_safeguard()
	{
		if (m_scroll_adjustment && m_scroll_handler_id != 0)
		{
			g_signal_handler_disconnect(m_scroll_adjustment, m_scroll_handler_id);
		}
		m_scroll_adjustment = nullptr;
		m_scroll_handler_id = 0;
	}

	// Pushed by the owner after resolving opacity and view styling. Default false
	// so ordinary opaque list/tree views pay nothing.
	bool m_full_redraw_safeguard = false;

	// The scroller owns this adjustment. Disconnect on replacement or view
	// destruction. Both fields are clear while unbound.
	GtkAdjustment* m_scroll_adjustment = nullptr;
	gulong m_scroll_handler_id = 0;

	/* select_path_at_pos:
	 * @x: pointer x in widget coordinates.
	 * @y: pointer y in widget coordinates.
	 *
	 * Move cursor and selection together so arrows continue from the
	 * hovered row. Clear selection over empty space and ignore stationary
	 * pointers and already selected rows.
	 */
	void select_path_at_pos(int x, int y)
	{
		GtkTreePath* path = get_path_at_pos(x, y);
		if (!path)
		{
			clear_selection();
		}
		else if (!is_path_selected(path))
		{
			// Select explicitly after moving the GTK cursor.
			set_cursor(path);
			select_path(path);
		}
		gtk_tree_path_free(path);
		// Redraw translucent views after hover changes to erase
		// trails.
		queue_full_redraw_safeguard();
	}
};

}

#endif // WHISKERMENU_LAUNCHER_VIEW_H
