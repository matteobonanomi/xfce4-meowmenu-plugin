#include "xfconf-xml.h"

#include <algorithm>
#include <cstring>

#include <glib.h>

namespace meowmenu_test
{

struct FixtureNode
{
	std::string path;
	std::string type;
	GPtrArray* values = nullptr;
};

struct FixtureLoader
{
	XfconfChannel* channel;
	const char* base;
	std::vector<FixtureNode> nodes;
};

/* attribute_value:
 * Look up a named attribute in parallel, null-terminated arrays.
 */
static const char* attribute_value(const gchar** names, const gchar** values,
	const char* wanted)
{
	if (!names || !values)
		return nullptr;
	for (int i = 0; names[i] && values[i]; ++i)
		if (std::strcmp(names[i], wanted) == 0)
			return values[i];
	return nullptr;
}

/* fixture_value:
 * Return an owned scalar, rejecting missing or malformed values.
 */
static GValue* fixture_value(const char* type, const char* value)
{
	if (!type || !value)
		return nullptr;
	GValue* result = g_new0(GValue, 1);
	if (g_strcmp0(type, "string") == 0)
	{
		g_value_init(result, G_TYPE_STRING);
		g_value_set_string(result, value ? value : "");
	}
	else if (g_strcmp0(type, "int") == 0)
	{
		gchar* end = nullptr;
		const gint64 number = g_ascii_strtoll(value, &end, 10);
		if (!*value || *end || number < G_MININT || number > G_MAXINT)
		{
			g_free(result);
			return nullptr;
		}
		g_value_init(result, G_TYPE_INT);
		g_value_set_int(result, static_cast<int>(number));
	}
	else if (!strcmp(type, "bool") && (!strcmp(value, "true") || !strcmp(value, "false")))
	{
		g_value_init(result, G_TYPE_BOOLEAN);
		g_value_set_boolean(result, g_strcmp0(value, "true") == 0);
	}
	else
	{
		g_free(result);
		return nullptr;
	}
	return result;
}

/* fixture_start_element:
 * Rebase the plugin container and preserve nested scalar paths.
 */
static void fixture_start_element(GMarkupParseContext*, const gchar* element,
	const gchar** names, const gchar** values, gpointer user_data, GError** error)
{
	FixtureLoader* loader = static_cast<FixtureLoader*>(user_data);
	if (std::strcmp(element, "property") == 0)
	{
		const char* name = attribute_value(names, values, "name");
		const char* type = attribute_value(names, values, "type");
		if (!name || !type)
		{
			g_set_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
				"property requires name and type");
			return;
		}

		FixtureNode node;
		node.path = loader->nodes.empty()
			? "/" + std::string(name)
			: loader->nodes.back().path + "/" + name;
		if (loader->base && loader->nodes.size() == 1)
			node.path = loader->base;
		node.type = type;
		if (node.type == "array")
			node.values = g_ptr_array_new();
		loader->nodes.push_back(node);

		const char* value = attribute_value(names, values, "value");
		GValue* scalar = fixture_value(type, value);
		if (!scalar && node.type != "empty" && node.type != "array")
			g_set_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
					"invalid value at %s", node.path.c_str());
		if (scalar)
		{
			if (!loader->channel || !xfconf_channel_set_property(loader->channel,
					node.path.c_str(), scalar))
				g_set_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
						"cannot write %s", node.path.c_str());
			g_value_unset(scalar);
			g_free(scalar);
		}
	}
	else if (std::strcmp(element, "value") == 0)
	{
		if (loader->nodes.empty() || !loader->nodes.back().values)
		{
			g_set_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
				"value outside array property");
			return;
		}
		GValue* value = fixture_value(attribute_value(names, values, "type"),
			attribute_value(names, values, "value"));
		if (!value)
		{
			g_set_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_UNKNOWN_ATTRIBUTE,
				"unsupported fixture value type");
			return;
		}
		g_ptr_array_add(loader->nodes.back().values, value);
	}
}

/* fixture_end_element:
 * Publish each array only after all of its ordered values arrive.
 */
static void fixture_end_element(GMarkupParseContext*, const gchar* element,
	gpointer user_data, GError** error)
{
	FixtureLoader* loader = static_cast<FixtureLoader*>(user_data);
	if (std::strcmp(element, "property") != 0 || loader->nodes.empty())
		return;
	FixtureNode& node = loader->nodes.back();
	if (node.values)
	{
		if (!loader->channel || !xfconf_channel_set_arrayv(loader->channel,
				node.path.c_str(), node.values))
			g_set_error(error, G_MARKUP_ERROR, G_MARKUP_ERROR_INVALID_CONTENT,
					"cannot write array %s", node.path.c_str());
		xfconf_array_free(node.values);
	}
	loader->nodes.pop_back();
}

/* load_xfconf_fixture:
 * @channel: base-less private Xfconf channel receiving the fixture.
 * @base: replacement plugin path, or null to retain the original.
 * @error: receives parse and write errors.
 * @path: absolute path to an xfconf-query-compatible XML snapshot.
 *
 * Loads scalar and array properties through the real Xfconf API. Parent
 * properties only provide paths; the private daemon owns the resulting typed
 * values exactly as it would after an xfconf-query import.
 */
bool load_xfconf_fixture(XfconfChannel* channel, const char* path,
		const char* base, GError** error)
{
	gchar* xml = nullptr;
	gsize length = 0;
	if (!g_file_get_contents(path, &xml, &length, error))
		return false;

	FixtureLoader loader = { channel, base, {} };
	const GMarkupParser parser = {
		fixture_start_element,
		fixture_end_element,
		nullptr,
		nullptr,
		nullptr,
	};
	GMarkupParseContext* context = g_markup_parse_context_new(&parser,
		G_MARKUP_TREAT_CDATA_AS_TEXT, &loader, nullptr);
	const bool ok = g_markup_parse_context_parse(context, xml, length, error)
			&& g_markup_parse_context_end_parse(context, error);
	for (auto& node : loader.nodes)
		if (node.values)
			xfconf_array_free(node.values);
	g_markup_parse_context_free(context);
	g_free(xml);
	return ok;
}

/* value_text:
 * Keep type tags and array order in comparisons across restarts.
 */
static std::string value_text(const GValue* value)
{
	if (G_VALUE_HOLDS_STRING(value))
		return "s:" + std::string(g_value_get_string(value));
	if (G_VALUE_HOLDS_INT(value))
		return "i:" + std::to_string(g_value_get_int(value));
	if (G_VALUE_HOLDS_BOOLEAN(value))
		return g_value_get_boolean(value) ? "b:true" : "b:false";
	if (G_VALUE_HOLDS(value, G_TYPE_PTR_ARRAY))
	{
		std::string result = "a:[";
		const GPtrArray* values = static_cast<const GPtrArray*>(g_value_get_boxed(value));
		for (guint i = 0; values && i < values->len; ++i)
		{
			if (i)
				result += ",";
			result += value_text(static_cast<const GValue*>(g_ptr_array_index(values, i)));
		}
		return result + "]";
	}
	gchar* rendered = g_strdup_value_contents(value);
	const std::string result = rendered ? rendered : "";
	g_free(rendered);
	return result;
}

/* property_snapshot:
 * Sort typed properties so hash iteration order cannot affect results.
 */
std::vector<std::string> property_snapshot(XfconfChannel* channel,
	const std::vector<std::string>& prefixes)
{
	std::vector<std::string> result;
	GHashTable* properties = xfconf_channel_get_properties(channel, nullptr);
	if (!properties)
		return result;
	GHashTableIter iter;
	gpointer key = nullptr;
	gpointer value = nullptr;
	g_hash_table_iter_init(&iter, properties);
	while (g_hash_table_iter_next(&iter, &key, &value))
	{
		const std::string path(static_cast<const gchar*>(key));
		bool selected = prefixes.empty();
		for (const std::string& prefix : prefixes)
			selected = selected || path.find(prefix) != std::string::npos;
		if (selected)
			result.push_back(path + "=" + value_text(static_cast<const GValue*>(value)));
	}
	g_hash_table_unref(properties);
	std::sort(result.begin(), result.end());
	return result;
}

/* durable_snapshot:
 * Select user state that must survive a schema transition.
 */
std::vector<std::string> durable_snapshot(XfconfChannel* channel)
{
	return property_snapshot(channel, {
		"/favorites", "/recent", "/search/", "/search-actions",
		"/usage/", "/command-", "/show-command-", "/presets/",
		"/migration/composition-reset-",
	});
}

/* string_array:
 * Read the ordered string members of a private channel array.
 */
std::vector<std::string> string_array(XfconfChannel* channel, const char* key)
{
	std::vector<std::string> result;
	GPtrArray* values = xfconf_channel_get_arrayv(channel, key);
	for (guint i = 0; values && i < values->len; ++i)
	{
		const GValue* value = static_cast<const GValue*>(g_ptr_array_index(values, i));
		if (G_VALUE_HOLDS_STRING(value))
			result.emplace_back(g_value_get_string(value));
	}
	if (values)
		xfconf_array_free(values);
	return result;
}

}
