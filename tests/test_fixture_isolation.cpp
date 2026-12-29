#include "private-xfconf-fixture.h"
#include "support/temp-tree.h"
#include "support/xfconf-fixture.h"

#include <cstdio>
#include <csignal>
#include <cstring>
#include <sys/wait.h>
#include <unistd.h>

using namespace meowmenu_test;

namespace
{

int unexpected_body(int, char**)
{
	std::puts("unexpected child body");
	return 2;
}

/* probe:
 * @program: child binary to run with a disposable inherited Home.
 * @argument: setup fault or positive control.
 * @reason: expected diagnostic, or null for a successful worker run.
 *
 * Capture both streams so a signal or a skipped body cannot pass.
 */
bool probe(const char* program, const char* argument, const char* reason)
{
	gchar* args[] = {const_cast<char*>(program), const_cast<char*>(argument), nullptr};
	gchar* output = nullptr;
	gchar* errors = nullptr;
	int status = 0;
	if (!g_spawn_sync(nullptr, args, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr,
			&output, &errors, &status, nullptr))
		return false;
	const std::string log = std::string(output) + errors;
	g_free(output);
	g_free(errors);
	std::printf("%s status=%d %s\n", argument, status, log.c_str());
	return WIFEXITED(status) && WEXITSTATUS(status) == (reason ? 1 : 0)
			&& log.find(reason ? reason : "scratch sample") != std::string::npos
			&& log.find("unexpected child body") == std::string::npos
			&& (!reason || log.find("worker start") == std::string::npos);
}

/* intact:
 * @tree: sibling outside the cleanup root.
 *
 * Check bytes as well as existence to catch accidental replacement.
 */
bool intact(const TemporaryTree& tree)
{
	gchar* bytes = nullptr;
	gsize length = 0;
	const bool ok = g_file_get_contents(tree.path("foobar-outer.txt").c_str(),
			&bytes, &length, nullptr) && length == 5 && !memcmp(bytes, "outer", 5);
	g_free(bytes);
	return ok;
}

}

/* main:
 * @argc: binary plus worker path or a controlled child argument.
 * @argv: executable names passed by Meson.
 *
 * The crash child demonstrates that an abnormal service client exit reaches
 * the parent even when both optional prerequisites are available.
 */
int main(int argc, char** argv)
{
	if (argc == 2 && !strcmp(argv[1], "--signal"))
		g_setenv("MEOWMENU_TEST_SIGNAL", "1", TRUE);
	if (g_getenv("MEOWMENU_TEST_SIGNAL"))
		return run_with_private_xfconf(argc, argv, [](int, char**) {
			raise(SIGTERM);
			return 0;
		});
	if (argc != 2)
		return 1;
	if (!strcmp(argv[1], "--private-xfconf-child"))
		return run_with_private_xfconf(argc, argv, unexpected_body);

	TemporaryTree outer;
	if (!outer.valid() || !outer.write("foobar-outer.txt", "outer"))
		return 1;
	EnvironmentScope scope({"HOME", "TMPDIR", "DBUS_SESSION_BUS_ADDRESS"});
	g_setenv("HOME", outer.root().c_str(), TRUE);
	g_setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/dev/null", TRUE);
	bool ok = probe(argv[0], "--private-xfconf-child", "private Xfconf");
	{
		EnvironmentScope tmp({"TMPDIR"});
		g_setenv("TMPDIR", "/dev/null", TRUE);
		ok &= probe(argv[1], "--creation", "cannot create scratch HOME");
	}
	ok &= probe(argv[1], "--selection", "cannot select scratch HOME");
	if (ok)
		ok &= probe(argv[1], "--sample", nullptr) && intact(outer);

	std::string root;
	{
		TemporaryTree scratch;
		if (!scratch.valid())
			return 1;
		root = scratch.root();
		ok &= symlink(outer.root().c_str(), scratch.path("external").c_str()) == 0;
	}
	std::printf("tree sentinel=%d\n", intact(outer));
	ok &= intact(outer) && !g_file_test(root.c_str(), G_FILE_TEST_EXISTS);
	if (!outer.write("foobar-outer.txt", "outer"))
		return 1;
	XfconfFixture fixture;
	if (!fixture.start())
	{
		if (!ok || !fixture.unavailable()
				|| !g_strcmp0(g_getenv("MEOWMENU_REQUIRE_XFCONF"), "1"))
			return 1;
		std::fprintf(stdout, "# SKIP: private D-Bus/xfconfd fixture unavailable\n");
		return 77;
	}
	{
		EnvironmentScope bus({"DBUS_SESSION_BUS_ADDRESS", "MEOWMENU_TEST_BUS"});
		g_setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/dev/null", TRUE);
		g_setenv("MEOWMENU_TEST_BUS", "unix:path=/dev/null", TRUE);
		ok &= probe(argv[0], "--private-xfconf-child", "initialization failed");
	}
	root = g_getenv("HOME");
	ok &= symlink(outer.root().c_str(), (root + "/external").c_str()) == 0;
	fixture.stop();
	std::printf("service sentinel=%d\n", intact(outer));
	ok &= intact(outer) && !g_file_test(root.c_str(), G_FILE_TEST_EXISTS);
	ok &= g_strcmp0(g_getenv("HOME"), outer.root().c_str()) == 0;
	return ok ? 0 : 1;
}
