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

#ifndef WHISKERMENU_UI_PROPERTIES_COMMON_H
#define WHISKERMENU_UI_PROPERTIES_COMMON_H

#include <gtk/gtk.h>

namespace WhiskerMenu
{

/* make_aligned_frame:
 * @text: bold frame title; markup is escaped.
 * @content: child widget; ownership passes to the returned frame.
 *
 * Returns: a GtkFrame with a bold title label and a 12px start /
 * 6px top margin applied to @content. Caller owns the floating widget.
 */
GtkWidget* make_aligned_frame(const gchar* text, GtkWidget* content);

/* make_info_frame:
 * @title: bold frame title; markup is escaped.
 * @content: child widget; ownership passes to the returned frame.
 * @info_text: text shown by the "?" popover next to the title.
 *
 * Returns: a GtkFrame whose title row carries a "?" button revealing a
 * line-wrapped explanatory popover. Caller owns the floating widget.
 */
GtkWidget* make_info_frame(const gchar* title, GtkWidget* content, const gchar* info_text);

/* make_help_button:
 * @accessible_name: translatable name announced by assistive technology. The
 *   revealed description itself is set separately by the caller via
 *   gtk_widget_set_tooltip_text().
 *
 * Returns: a floating help button aligned to the start at natural width. Keep
 * its tooltip current for both hover and keyboard focus.
 */
GtkWidget* make_help_button(const gchar* accessible_name);

/* wrap_in_scrolled:
 * @content: widget hierarchy to wrap; must not be NULL.
 *
 * Allow vertical scrolling only and propagate natural height for short tabs.
 *
 * Returns: a new floating GtkWidget owned by the caller's container.
 */
GtkWidget* wrap_in_scrolled(GtkWidget* content);

/* COLUMN_C1 / COLUMN_C2:
 * C1 and C2 select the left and right halves in add_form_row().
 */
enum { COLUMN_C1 = 0, COLUMN_C2 = 1 };

/* make_two_column_section:
 *
 * A homogeneous grid aligns section midpoints and shares row heights even when
 * the second cell is empty.
 *
 * Returns: the container grid; caller owns the floating ref.
 */
GtkWidget* make_two_column_section();

/* add_form_row:
 * @grid: a container from make_two_column_section().
 * @column: COLUMN_C1 or COLUMN_C2 — which half to place the cell in.
 * @row: zero-based row index; the same row in the other column is its pair.
 * @label: mnemonic label for @control, or NULL for a control-only cell (e.g. a
 *   check button carrying its own text).
 * @control: the control widget; must not be NULL.
 * @wide: TRUE gives @control hexpand so it fills the rest of its half; FALSE
 *   left-aligns it (halign = START) at natural width with empty trailing space.
 * @label_group: optional GtkSizeGroup joining @label to its peers in the same
 *   column so the label colons line up. Pass NULL to skip. NOTE: aligns label
 *   widths only; the 50/50 split is owned by the homogeneous grid, not this.
 *
 * For a labelled cell, builds an inline [label | control] row (label
 * left-aligned) that hexpands to fill its homogeneous half. For a control-only
 * cell (@label NULL) the control is attached directly into the half.
 */
void add_form_row(GtkWidget* grid, int column, int row, GtkWidget* label,
	GtkWidget* control, bool wide, GtkSizeGroup* label_group);

/* make_form_switch:
 *
 * Returns: a floating inactive switch aligned at natural width, vertically
 * centred. The caller sets state and owns signal wiring and sensitivity.
 */
GtkWidget* make_form_switch();

enum class SettingsFormSwitch
{
	ProfileVisibility,
	SessionVisibility,
	SidebarEnabled,
	PlacesEnabled
};

/* make_settings_form_switch:
 * @role: bounded Settings-dialog switch role under test.
 *
 * Gives the corresponding production builders a shared, directly testable
 * construction seam without requiring a Plugin instance. Binding and active
 * state restoration remain owned by each builder.
 *
 * Returns: a switch with the make_form_switch() construction contract.
 */
GtkWidget* make_settings_form_switch(SettingsFormSwitch role);

}

#endif // WHISKERMENU_UI_PROPERTIES_COMMON_H
