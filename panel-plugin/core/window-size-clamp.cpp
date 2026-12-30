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

#include "window-size-clamp.h"

namespace meow
{

namespace
{

/* clamp_axis:
 * @desired: intended logical size on this axis.
 * @workarea: the monitor's usable size on this axis; <= 0 means "no
 *            constraint" (the monitor could not be resolved).
 *
 * Keep an edge margin without enlarging @desired. Even tiny work areas retain
 * one pixel.
 */
int clamp_axis(int desired, int workarea)
{
	// No usable constraint on this axis: keep the caller's intent verbatim.
	if (workarea <= 0)
		return desired;

	// Reserve ~4% of the work area as an edge margin so the window is not
	// flush to the screen edge. The exact fraction is not contractual; the
	// guarantees the test pins are shrink-only, on-screen, and never-zero.
	const int margin = workarea / 25;
	const int available = workarea - margin;

	int out = desired < available ? desired : available;
	if (out < 1)
		out = 1;
	return out;
}

} // namespace

void clamp_default_size(int desired_w, int desired_h,
                        int workarea_w, int workarea_h,
                        int* out_w, int* out_h)
{
	*out_w = clamp_axis(desired_w, workarea_w);
	*out_h = clamp_axis(desired_h, workarea_h);
}

/* centered_origin:
 * Recompute from monitor geometry on each resize to prevent drift.
 */
void centered_origin(const GdkRectangle& monitor, int win_w, int win_h,
                     int* out_x, int* out_y)
{
	// Clamp to the full monitor so an oversize window stays on-screen; never
	// enlarge. The window may then exactly fill, but never exceed, the monitor.
	int w = win_w < monitor.width  ? win_w : monitor.width;
	int h = win_h < monitor.height ? win_h : monitor.height;

	// Top-left so the window centre coincides with the monitor centre. With
	// w <= monitor.width / h <= monitor.height these offsets are >= 0, so the
	// window is always fully within the monitor.
	*out_x = monitor.x + (monitor.width  - w) / 2;
	*out_y = monitor.y + (monitor.height - h) / 2;
}

} // namespace meow
