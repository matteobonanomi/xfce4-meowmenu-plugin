#ifndef MEOWMENU_TEST_GTK_FIXTURE_H
#define MEOWMENU_TEST_GTK_FIXTURE_H

#include <gtk/gtk.h>

namespace meowmenu_test
{

/* display_status:
 * @description: case name for diagnostics.
 *
 * Return success, an optional Meson skip or a required display failure.
 */
int display_status(const char* description);

}

#endif
