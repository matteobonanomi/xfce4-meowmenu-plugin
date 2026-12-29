#include "private-xfconf-fixture.h"

#include "support/xfconf-fixture.h"
#include "support/gtk-fixture.h"
#include "support/glib-main-loop.h"
#include "support/assertions.h"

#include <cstdio>
#include <sys/wait.h>

#include <glib.h>
#include <glib/gstdio.h>
#include <xfconf/xfconf.h>

namespace
{

/* private_profile:
 *
 * Reject a direct invocation or a cached path outside the owned Home
 * before initializing any client of the session bus.
 */
bool private_profile()
{
	const char* home = g_getenv("HOME");
	const char* bus = g_getenv("MEOWMENU_TEST_BUS");
	if (!home || !g_path_is_absolute(home) || !bus || !*bus
			|| g_strcmp0(bus, g_getenv("DBUS_SESSION_BUS_ADDRESS"))
			|| g_strcmp0(home, g_get_home_dir()))
		return false;
	for (const char* key : {"XDG_DATA_HOME", "XDG_CONFIG_HOME",
			"XDG_CACHE_HOME", "XDG_RUNTIME_DIR"})
	{
		const std::string path = std::string(home) + "/" + key;
		if (g_strcmp0(path.c_str(), g_getenv(key))
				|| !g_file_test(path.c_str(), G_FILE_TEST_IS_DIR)
				|| g_file_test(path.c_str(), G_FILE_TEST_IS_SYMLINK))
			return false;
	}
	return !g_strcmp0(g_get_user_data_dir(), g_getenv("XDG_DATA_HOME"))
			&& !g_strcmp0(g_get_user_config_dir(), g_getenv("XDG_CONFIG_HOME"))
			&& !g_strcmp0(g_get_user_cache_dir(), g_getenv("XDG_CACHE_HOME"))
			&& !g_strcmp0(g_get_user_runtime_dir(), g_getenv("XDG_RUNTIME_DIR"));
}

const char* const k_child_argument = "--private-xfconf-child";

}

/* run_with_private_xfconf:
 * @argc: argument count from the test entry point.
 * @argv: argument vector from the test entry point.
 * @child_main: test function to run inside the private Xfconf process.
 *
 * Runs a test in a private Xfconf process and isolates its runtime data from
 * the developer's profile so local preset overrides cannot affect the result.
 *
 * Returns: the child result, or 77 when the private fixture is unavailable.
 */
int run_with_private_xfconf(int argc, char** argv,
		int (*child_main)(int argc, char** argv), bool needs_display)
{
	if (argc == 2 && g_strcmp0(argv[1], k_child_argument) == 0)
	{
		GError* error = nullptr;
		if (!private_profile() || !xfconf_init(&error))
		{
			std::fprintf(stderr, "private Xfconf initialization failed: %s\n",
					error ? error->message : "invalid profile");
			g_clear_error(&error);
			return 1;
		}
		meowmenu_test::install_fatal_diagnostics();
		const int display = needs_display ? meowmenu_test::display_status(argv[0]) : 0;
		const int result = display ? display : child_main(argc, argv);
		meowmenu_test::drain_for(250);
		xfconf_shutdown();
		return result;
	}

	meowmenu_test::XfconfFixture fixture;
	if (!fixture.start())
	{
		if (!fixture.unavailable() || g_strcmp0(g_getenv("MEOWMENU_REQUIRE_XFCONF"), "1") == 0)
		{
			std::fprintf(stderr, "required private Xfconf fixture unavailable\n");
			return 1;
		}
		if (needs_display && !g_strcmp0(g_getenv("MEOWMENU_REQUIRE_DISPLAY"), "1")
				&& meowmenu_test::display_status(argv[0]))
			return 1;
		std::printf("# SKIP: private D-Bus/xfconfd fixture unavailable\n");
		return 77;
	}

	gchar* child_argv[] = {
		argv[0], const_cast<gchar*>(k_child_argument), nullptr,
	};
	gint child_status = 0;
	GError* error = nullptr;
	const bool spawned = g_spawn_sync(nullptr, child_argv, nullptr,
			G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr,
			&child_status, &error);
	fixture.stop();
	if (!spawned)
	{
		std::fprintf(stderr, "private Xfconf child failed: %s\n",
				error ? error->message : "unknown error");
		g_clear_error(&error);
		return 1;
	}
	if (WIFEXITED(child_status))
	{
		const int status = WEXITSTATUS(child_status);
		if (status == 77 && needs_display
				&& !g_strcmp0(g_getenv("MEOWMENU_REQUIRE_DISPLAY"), "1"))
			return 1;
		return status;
	}
	if (WIFSIGNALED(child_status))
		std::fprintf(stderr, "private Xfconf child signal %d\n", WTERMSIG(child_status));
	else
		std::fprintf(stderr, "private Xfconf child ended abnormally\n");
	return 1;
}

void settle_private_xfconf()
{
	meowmenu_test::drain_for(10);
	GDBusConnection* connection = g_bus_get_sync(
			G_BUS_TYPE_SESSION, nullptr, nullptr);
	if (connection)
	{
		g_dbus_connection_flush_sync(connection, nullptr, nullptr);
		g_object_unref(connection);
	}
	meowmenu_test::drain_for(10);
}

void seed_private_xfconf_profile(const char* channel_name,
		const char* property_base, int schema_version)
{
	XfconfChannel* channel = xfconf_channel_new_with_property_base(
			channel_name, property_base);
	g_return_if_fail(channel != nullptr);
	const gboolean initialized = xfconf_channel_set_bool(
			channel, "/initialized", TRUE);
	const gboolean versioned = xfconf_channel_set_int(
			channel, "/schema-version", schema_version);
	g_object_unref(channel);
	g_return_if_fail(initialized && versioned);
}
