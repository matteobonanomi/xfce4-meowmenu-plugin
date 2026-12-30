/*
 * Copyright (C) 2026 MeowMenu contributors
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

#ifndef MEOWMENU_CORE_SIDEBAR_LAYOUT_H
#define MEOWMENU_CORE_SIDEBAR_LAYOUT_H

#include "menu-composition.h"

#include <cstring>

namespace WhiskerMenu
{

// Supported stored positions plus derived physical edges for Horizontal.
enum class SidebarPosition
{
	Left,
	Right,
	Horizontal,
	Top,
	Bottom
};

enum class SwitchOrientation
{
	Horizontal,
	Vertical
};

enum class SelectorHome
{
	Hidden,
	Sidebar,
	SecondaryRow,
	WindowedPrimary,
	FullScreenSearch
};

enum class SelectorIconSizeSource
{
	None,
	Category,
	Search,
	SessionToolbar
};

enum class SelectorContent
{
	Icons,
	Labels
};

enum class SelectorActiveMode
{
	Applications,
	Places
};

struct SelectorPresentation
{
	SelectorHome home;
	SwitchOrientation orientation;
	SelectorContent content;
	SelectorIconSizeSource icon_size_source;
	int icon_px;
	bool natural_height;
	SelectorActiveMode active_mode;
};

/* meow_resolve_selector_presentation:
 * @location: final selector home from the resolved menu composition.
 * @layout_mode: current effective layout mode.
 * @category_names_visible: whether a vertical sidebar shows category labels.
 * @icons_requested: stored selector icon/text choice.
 * @places_active: true when Places is the selected mode.
 * @category_px: configured category icon allocation.
 * @search_px: measured windowed Search-row control allocation.
 * @session_px: effective Session toolbar allocation.
 *
 * Rows keep natural height. Only an icon-only vertical sidebar can stack the
 * switch.
 *
 * Returns: a complete selector presentation by value.
 */
SelectorPresentation meow_resolve_selector_presentation(
		MenuControlLocation location, LayoutMode layout_mode,
		bool category_names_visible, bool icons_requested, bool places_active,
		int category_px, int search_px, int session_px);

/* SidebarLayoutState:
 *
 * Horizontal layout overrides apply only while rendering.
 */
struct SidebarLayoutState
{
	bool sidebar_enabled;       // /sidebar-enabled
	SidebarPosition position;   // /sidebar-position
	bool category_show_name;    // /category-show-name (intent)
};

/* SidebarPresentation:
 *
 * Resolve the selector separately after menu composition.
 */
struct SidebarPresentation
{
	bool sidebar_visible;
	bool categories_horizontal;
	bool effective_show_category_names;
	bool show_default_category_heading;
};

/* meow_parse_sidebar_position:
 * @value: a stored /sidebar-position string; may be NULL.
 *
 * Maps left, right, and horizontal to the supported positions. Any other value
 * falls back to Left without mutating storage.
 *
 * Returns: the matching SidebarPosition (Left for unknown/NULL/"hidden").
 */
SidebarPosition meow_parse_sidebar_position(const char* value);

/* meow_sidebar_position_key_is_supported:
 * @value: raw /sidebar-position value; may be NULL.
 *
 * Returns: true only for values in the persisted sidebar-position domain.
 */
inline bool meow_sidebar_position_key_is_supported(const char* value)
{
	return value && (std::strcmp(value, "left") == 0
			|| std::strcmp(value, "right") == 0
			|| std::strcmp(value, "horizontal") == 0);
}

/* meow_resolve_sidebar_edge:
 * @position: stored supported or tolerated legacy sidebar position.
 * @search_bar_bottom: true when the windowed primary row is at the bottom.
 * @fullscreen: true for the fixed Full Screen composition.
 *
 * Converts the single Horizontal choice to its physical edge. Windowed menus
 * place it opposite the primary row; Full Screen always places it below
 * Results. Explicit Left and Right pass through unchanged.
 *
 * Returns: Top or Bottom for Horizontal, otherwise @position.
 */
SidebarPosition meow_resolve_sidebar_edge(SidebarPosition position,
		bool search_bar_bottom, bool fullscreen);

/* meow_compute_sidebar_presentation:
 * @state: stored category-navigation intent for this layout pass.
 *
 * Horizontal strips hide labels. Only a disabled sidebar reveals the default
 * heading. Resolve selector placement after composition.
 *
 * Returns: the resolved SidebarPresentation; never modifies @state.
 */
SidebarPresentation meow_compute_sidebar_presentation(
		const SidebarLayoutState& state);

// Vertical stacking of a docked Top/Bottom category strip relative to the
// results box.
enum class StripOrder
{
	StripAboveResults,   // strip is rendered above the results box (Top)
	StripBelowResults    // strip is rendered below the results box (Bottom)
};

// Direction-relative anchoring of a group within the horizontal strip. Leading
// and Trailing map to GTK START and GTK END; Center uses symmetric expansion
// and is therefore unchanged by text direction.
enum class StripAnchor
{
	Leading,
	Trailing,
	Center
};

/* StripGeometry:
 *
 * Top and Bottom strips centre categories in the main column. Apps/Places uses
 * its own row. width_from_main_column is always true.
 */
struct StripGeometry
{
	StripOrder order;
	StripAnchor toggle_anchor;      // retained for the separate switch role
	StripAnchor categories_anchor;  // always Center — categories are centered
	bool width_from_main_column;    // always true — results/application column
};

struct FullscreenMainColumn
{
	int width;
	int margin;
};

/* meow_compute_strip_geometry:
 * @position: the stored sidebar position (only Top/Bottom produce a strip).
 * @ltr: text direction; passed for completeness — the vertical strip order is
 *       direction-independent (a Top strip is above the results in LTR and RTL),
 *       and the leading/trailing anchors are themselves direction-relative;
 *       centered category placement is direction-independent.
 *
 * Top precedes results below Search and Bottom follows them. Vertical layouts
 * ignore the Top fallback.
 *
 * Returns: the resolved StripGeometry; toggle_anchor remains Leading,
 * categories_anchor is Center, and width_from_main_column is always true.
 */
StripGeometry meow_compute_strip_geometry(SidebarPosition position, bool ltr);

/* meow_fullscreen_main_column:
 * @workarea_width: current monitor workarea width in pixels.
 *
 * Use grid metrics for Search and the horizontal strip to align all Full
 * Screen rows.
 *
 * Returns: width and symmetric side margin in pixels; both 0 for non-positive
 *          workarea widths.
 */
FullscreenMainColumn meow_fullscreen_main_column(int workarea_width);

/* meow_strip_spacer_order:
 * @categories_horizontal: true when the category box is the Horizontal strip.
 *
 * Restore the leading spacer on each layout pass so dynamic and built-in
 * categories stay together across mode changes.
 *
 * Returns: child index for the spacer, or -1 when no strip spacer is active.
 */
int meow_strip_spacer_order(bool categories_horizontal);

/* meow_strip_spacers_visible:
 * @categories_horizontal: true when category navigation is a Horizontal strip.
 *
 * Keeps expanding strip spacers out of vertical sidebars on every layout pass,
 * including steady-state passes that do not reparent the category box.
 *
 * Returns: true only when the Horizontal strip needs its centering spacers.
 */
bool meow_strip_spacers_visible(bool categories_horizontal);

/* meow_sidebar_group_separator_visible:
 * @leading_group_visible: whether the fixed navigation group has visible rows.
 * @following_group_visible: whether a non-empty visible group follows it.
 *
 * A separator is useful only between two visible groups. Keeping this decision
 * independent of menu mode also covers temporary empty category replacements.
 *
 * Returns: true when the separator has visible content on both sides.
 */
bool meow_sidebar_group_separator_visible(bool leading_group_visible,
		bool following_group_visible);

/* meow_favourites_icon_render_size:
 * @category_icon_px: configured category icon slot size in logical pixels.
 *
 * Optically reduces the dense Favourites star to two thirds of its slot while
 * retaining the 16-pixel smallest visible size. The caller keeps the original
 * slot allocation so all Places labels remain aligned.
 *
 * Returns: the render size; values at or below 1 remain unchanged for None.
 */
int meow_favourites_icon_render_size(int category_icon_px);

/* meow_default_category_order_base:
 * @strip_spacer_visible: true when the horizontal strip spacer is visible.
 * @vertical_switch_controls: true when the vertical sidebar owns its upper
 *                            separator, Apps/Places selector, and lower
 *                            separator.
 *
 * Default-category reordering must leave fixed leading children ahead of the
 * built-in category buttons. The strip keeps its spacer at index 0; a vertical
 * sidebar keeps its selector and lower separator at 0..1.
 *
 * Returns: the first child index available for default-category buttons.
 */
int meow_default_category_order_base(bool strip_spacer_visible,
		bool vertical_switch_controls);

/* meow_category_label_visible:
 * @category_show_name: the stored "show category names" intent.
	 * @horizontal: whether the sidebar is the Horizontal category strip.
 *
 * Horizontal strips force icons in both Apps and Places.
 *
 * Returns: true when sidebar buttons should show their text label.
 */
bool meow_category_label_visible(bool category_show_name, bool horizontal);

// Cap labels in both modes before measuring the shared width floor so one long
// name cannot stretch the sidebar.
constexpr int MEOW_SIDEBAR_LABEL_MAX_CHARS = 22;

/* CategoryLabelCap:
 *
 * Use PANGO_ELLIPSIZE_END and max-width-chars only for capped labels.
 */
struct CategoryLabelCap
{
	bool ellipsize;        // apply PANGO_ELLIPSIZE_END to the label
	int  max_width_chars;  // gtk_label_set_max_width_chars() value; only
	                       // meaningful when ellipsize is true
};

/* meow_category_label_cap:
 * @label_chars: the label length in characters (e.g. g_utf8_strlen(text, -1)).
 * @cap_chars: the fixed maximum label width in characters
 *   (MEOW_SIDEBAR_LABEL_MAX_CHARS).
 *
 * Both modes keep natural width through @cap_chars and ellipsize longer
 * labels.
 *
 * Returns: a CategoryLabelCap; max_width_chars is @cap_chars and is only to be
 * applied when ellipsize is true.
 */
CategoryLabelCap meow_category_label_cap(long label_chars, int cap_chars);

/* meow_sidebar_max_label_width:
 * @widths: array of every sidebar button's measured natural label width in
 *   pixels (Apps category buttons and Places section buttons together), each
 *   already capped at measurement time.
 * @count: number of entries in @widths; may be 0.
 *
 * Pin visible buttons to the widest capped label across both modes. GTK size
 * groups cannot reliably account for hidden buttons after relayout.
 *
 * Returns: the per-button minimum label width in pixels; 0 when @count is 0.
 */
int meow_sidebar_max_label_width(const int* widths, int count);

// GTK mirrors leading placement before commands in RTL.
enum class EmbeddedSwitchSlot
{
	BeforeCommands,   // switch sits before (leading of) a present command box
	Trailing          // no command box shares the row → switch is trailing-most
};

/* meow_embedded_switch_slot:
 * @commands_in_row: true when the command box currently shares the embedded
 *   search-bar row; false when no commands are present in that row.
 *
 * Place the switch before commands in logical order. In the unified row it
 * follows the entry.
 *
 * Returns: BeforeCommands when commands share the row, Trailing otherwise.
 */
EmbeddedSwitchSlot meow_embedded_switch_slot(bool commands_in_row);

} // namespace WhiskerMenu

#endif // MEOWMENU_CORE_SIDEBAR_LAYOUT_H
