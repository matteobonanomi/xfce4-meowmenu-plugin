#ifndef MEOWMENU_TEST_XFCONF_XML_H
#define MEOWMENU_TEST_XFCONF_XML_H

#include <xfconf/xfconf.h>
#include <string>
#include <vector>

namespace meowmenu_test
{

bool load_xfconf_fixture(XfconfChannel* channel, const char* path,
		const char* base = nullptr, GError** error = nullptr);
std::vector<std::string> property_snapshot(XfconfChannel* channel,
		const std::vector<std::string>& prefixes = {});
std::vector<std::string> durable_snapshot(XfconfChannel* channel);
std::vector<std::string> string_array(XfconfChannel* channel, const char* key);


}

#endif
