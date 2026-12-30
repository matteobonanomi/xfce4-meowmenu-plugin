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

#include "opacity-model.h"

#include <glib.h>

/* meowmenu_opacity_alpha:
 * Linear, clamped percentage->alpha map. Kept separate so the renderer and the
 * unit test share one definition of the endpoint contract.
 */
double meowmenu_opacity_alpha(int value)
{
	if (value <= 0)
		return 0.0;
	if (value >= 100)
		return 1.0;
	return value / 100.0;
}

/* meowmenu_background_translucent:
 * Use the renderer's clamped alpha to gate redraws, including for values above
 * 100.
 */
bool meowmenu_background_translucent(int menu_opacity)
{
	return meowmenu_opacity_alpha(menu_opacity) < 1.0;
}

double meowmenu_effective_background_alpha(int menu_opacity, bool composited)
{
	return composited ? meowmenu_opacity_alpha(menu_opacity) : 1.0;
}

/* meowmenu_format_css_alpha:
 * GTK rejects comma decimals in rgba(). Use g_ascii_formatd to avoid changing
 * the panel's locale.
 */
const char* meowmenu_format_css_alpha(double alpha, char* out)
{
	g_ascii_formatd(out, MEOWMENU_CSS_ALPHA_BUFSZ, "%.3f", alpha);
	return out;
}
