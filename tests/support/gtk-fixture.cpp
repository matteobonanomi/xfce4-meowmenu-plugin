#include "gtk-fixture.h"

#include <glib.h>

namespace
{

bool display_checked = false;
bool display_available = false;

}

namespace meowmenu_test
{

int display_status(const char* description)
{
	if (!display_checked)
	{
		display_available = gtk_init_check(nullptr, nullptr);
		display_checked = true;
	}
	if (display_available)
		return 0;
	const bool required = !g_strcmp0(g_getenv("MEOWMENU_REQUIRE_DISPLAY"), "1");
	g_printerr("%s GTK display unavailable for %s\n",
			required ? "required" : "# SKIP:", description);
	return required ? 1 : 77;
}

}
