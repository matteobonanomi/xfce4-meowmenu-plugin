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

#ifndef MEOWMENU_CORE_OPACITY_MODEL_H
#define MEOWMENU_CORE_OPACITY_MODEL_H

/*
 * Pure, GTK-free model for the single menu-opacity control.
 *
 * A single /menu-opacity percentage controls the baseline and replacement
 * surfaces. Foreground widgets stay opaque and adjacent alphas never compound.
 */

/* meowmenu_opacity_alpha:
 * @value: an opacity percentage; values outside [0, 100] are clamped.
 *
 * Divide the clamped percentage by 100 without a minimum opacity.
 *
 * Returns: clamped alpha in [0, 1].
 */
double meowmenu_opacity_alpha(int value);

/* meowmenu_background_translucent:
 * @menu_opacity: the single menu-opacity percentage; values outside [0, 100]
 *                are clamped, mirroring meowmenu_opacity_alpha.
 *
 * Translucent backgrounds need full redraws to clear stale highlights.
 *
 * Returns: true iff the resolved alpha is strictly less than 1.0.
 */
bool meowmenu_background_translucent(int menu_opacity);

/* meowmenu_effective_background_alpha:
 * @menu_opacity: the configured percentage.
 * @composited: whether an RGBA compositor path is available.
 *
 * Use opaque paint without a compositor and keep the configured value.
 *
 * Returns: 1.0 without compositing, otherwise the clamped configured alpha.
 */
double meowmenu_effective_background_alpha(int menu_opacity, bool composited);

/* Buffer size that is always sufficient to hold the textual form produced by
 * meowmenu_format_css_alpha (a fixed-3-decimal rendering such as "0.600",
 * plus its NUL terminator). */
#define MEOWMENU_CSS_ALPHA_BUFSZ 16

/* meowmenu_format_css_alpha:
 * @alpha: a CSS alpha in [0.0, 1.0] (callers pass the value from
 *         meowmenu_opacity_alpha; out-of-range input is formatted as given).
 * @out:   caller-owned buffer receiving a NUL-terminated, locale-independent
 *         fixed-3-decimal rendering (e.g. "0.600"); MEOWMENU_CSS_ALPHA_BUFSZ
 *         bytes is always sufficient.
 *
 * Use a decimal point without changing the host's locale.
 *
 * Returns: @out, for call-site convenience.
 */
const char* meowmenu_format_css_alpha(double alpha, char* out /* [MEOWMENU_CSS_ALPHA_BUFSZ] */);

#endif // MEOWMENU_CORE_OPACITY_MODEL_H
