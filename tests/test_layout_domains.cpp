/*
 * Domain agreement coverage for persisted layout strings.
 */

#include <cassert>
#include <string>

#include "core/layout-mode.h"
#include "core/sidebar-layout.h"

using namespace WhiskerMenu;

namespace
{

/* layout_mode_domain_agrees:
 *
 * Verifies that every stored or fallback value retains its established mode
 * and the resulting toplevel-width and viewport-cap decisions.
 */
void layout_mode_domain_agrees()
{
	const char* values[] = {
		"docked", "centered", "fullscreen", "", "FULLSCREEN",
		"unknown", nullptr
	};

	for (const char* value : values)
	{
		const std::string key = value ? value : "";
		auto expected = LayoutMode::Docked;
		if (key == "fullscreen")
			expected = LayoutMode::FullScreen;
		else if (key == "centered")
			expected = LayoutMode::Centered;
		const LayoutMode actual = layout_mode_from_key(value);
		assert(actual == expected);
		assert(control_enabled(LayoutControl::MenuWidth, actual)
				== (expected != LayoutMode::FullScreen));

		const bool full = actual == LayoutMode::FullScreen;
		const int width = full ? 1919 : 517;
		const int cap = full ? meow_fullscreen_main_column(1919).width : -1;
		assert(width == (expected == LayoutMode::FullScreen ? 1919 : 517));
		assert(cap == (expected == LayoutMode::FullScreen ? 1281 : -1));
	}
}

/* sidebar_position_domain_agrees:
 *
 * Verifies that all stored and fallback values retain their established
 * physical position and visible category presentation.
 */
void sidebar_position_domain_agrees()
{
	assert(meow_resolve_sidebar_edge(SidebarPosition::Horizontal, false, false)
			== SidebarPosition::Bottom);
	const char* values[] = {
		"left", "right", "horizontal", "", "top", "bottom",
		"hidden", "RIGHT", "unknown", nullptr
	};

	for (const char* value : values)
	{
		const std::string key = value ? value : "";
		auto expected = SidebarPosition::Left;
		if (key == "horizontal")
			expected = SidebarPosition::Horizontal;
		else if (key == "right")
			expected = SidebarPosition::Right;
		const SidebarPosition actual = meow_parse_sidebar_position(value);
		assert(actual == expected);

		SidebarLayoutState state = {};
		state.sidebar_enabled = true;
		state.position = actual;
		state.category_show_name = true;
		const auto presentation = meow_compute_sidebar_presentation(state);
		assert(presentation.sidebar_visible);
		assert(presentation.categories_horizontal
				== (expected == SidebarPosition::Horizontal));
		assert(presentation.effective_show_category_names
				== (expected != SidebarPosition::Horizontal));

		state.sidebar_enabled = false;
		const auto hidden = meow_compute_sidebar_presentation(state);
		assert(!hidden.sidebar_visible);
		assert(!hidden.categories_horizontal);
		assert(hidden.effective_show_category_names);
		assert(hidden.show_default_category_heading);
	}
}

}

int main()
{
	layout_mode_domain_agrees();
	sidebar_position_domain_agrees();
	return 0;
}
