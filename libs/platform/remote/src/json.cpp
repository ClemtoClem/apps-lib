#include "remote/json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace remote {

Value::Value(double v) : m_node(std::isfinite(v) ? dataio::Node::MakeFloat(v) : dataio::Node::MakeNone()) {}

Value::Value(float v) {
	if (!std::isfinite(v)) {
		m_node = dataio::Node::MakeNone();
		return;
	}
	char text[32];
	const auto written = std::to_chars(text, text + sizeof(text), v); // le plus court qui redonne ce `float`
	double exact = double(v);
	(void)std::from_chars(text, written.ptr, exact);
	m_node = dataio::Node::MakeFloat(exact);
}

Value::Value(std::string_view v) {
	std::string text(v);
	if (!std::ranges::all_of(text, [](char c) { return (c & 0x80) == 0; })) {
		std::string valid;
		for (size_t i = 0; i < text.size();)
			unicode::AppendUtf8(valid, unicode::DecodeUtf8(text, i));
		text = std::move(valid);
	}
	m_node = dataio::Node::MakeString(String(text));
}

Json Object(std::initializer_list<Member> members) {
	Json out = dataio::Node::MakeObject();
	for (const auto &[key, value] : members)
		Put(out, key, value);
	return out;
}

Json Array(std::initializer_list<Value> items) {
	Json out = dataio::Node::MakeArray();
	for (const Value &item : items)
		out->Push(item.Node());
	return out;
}

Json Strings(const std::vector<std::string> &items) {
	return List(items, [](const std::string &s) { return s; });
}

std::string Compact(const Json &value) { return std::string(dataio::WriteJson(value, -1).c_str()); }

} // namespace remote
