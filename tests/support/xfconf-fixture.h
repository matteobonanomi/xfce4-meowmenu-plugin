#ifndef MEOWMENU_TEST_XFCONF_FIXTURE_H
#define MEOWMENU_TEST_XFCONF_FIXTURE_H

#include "glib-main-loop.h"
#include "temp-tree.h"

#include <string>
#include <memory>

#include <gio/gio.h>

namespace meowmenu_test
{

class XfconfFixture
{
public:
	XfconfFixture();
	~XfconfFixture();

	/* start:
	 *
	 * Starts an isolated session bus and xfconfd when both are available.
	 * On failure unavailable() distinguishes a missing prerequisite.
	 */
	bool start();
	void stop();
	bool unavailable() const { return unavailable_; }
	bool active() const { return active_; }
	const std::string& property_base() const { return property_base_; }

	XfconfFixture(const XfconfFixture&) = delete;
	XfconfFixture& operator=(const XfconfFixture&) = delete;

private:
	bool setup_error();
	bool wait_for_service();
	void stop_child();

	GTestDBus* bus_;
	GPid xfconfd_pid_;
	bool active_;
	bool unavailable_ = false;
	std::string property_base_;
	std::unique_ptr<TemporaryTree> scratch_;
	std::unique_ptr<EnvironmentScope> environment_;
};

}

#endif
