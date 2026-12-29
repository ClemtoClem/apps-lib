#pragma once
/**
 * @file data_io.hpp
 * @brief Outils internes de lecture et d'écriture des données d'un personnage (pièces, images, animations, sons).
 */
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <archive/archive.hpp>
#include <dataio/base64.hpp>
#include <dataio/node.hpp>

namespace voxelia::avatar::data {

using dataio::Node;
using dataio::NodePtr;

inline std::string Pack(const std::vector<uint8_t> &raw) {
	const auto z = archive::ZlibCompress(raw, 9);
	return dataio::Base64Encode({z.data(), z.size()});
}
inline std::optional<std::vector<uint8_t>> Unpack(std::string_view text, size_t most) {
	const auto b = dataio::Base64Decode(text);
	if (!b || b->empty())
		return std::nullopt;
	const auto z = archive::ZlibDecompress(*b, most);
	if (!z || z.Value().size() > most)
		return std::nullopt;
	return std::vector<uint8_t>(z.Value().begin(), z.Value().end());
}

inline NodePtr Vec(const std::array<float, 3> &v) {
	NodePtr n = Node::MakeArray();
	for (const float f : v)
		n->Push(Node::MakeFloat(std::round(double(f) * 1e5) / 1e5));
	return n;
}
inline float Num(const NodePtr &n, const char *k, float def) {
	const NodePtr f = n->Get(k);
	const float v = f && f->IsNumber() ? f->AsFloat(def) : def;
	return std::isfinite(v) ? v : def;
}
inline std::array<float, 3> VecOf(const NodePtr &n, const char *k, std::array<float, 3> def) {
	if (const NodePtr f = n->Get(k); f && f->IsArray() && f->Size() == 3)
		for (size_t i = 0; i < 3; ++i)
			if (const float v = f->At(i)->AsFloat(def[i]); std::isfinite(v))
				def[i] = v;
	return def;
}
inline std::string Text(const NodePtr &n, const char *k, std::string_view def = {}) {
	const NodePtr f = n->Get(k);
	return f && f->IsString() ? std::string(f->AsString()) : std::string(def);
}
inline bool Flag(const NodePtr &n, const char *k, bool def) {
	const NodePtr f = n->Get(k);
	return f ? f->AsBool(def) : def;
}
template <typename T> T Pick(const std::string &s, const char *(*id)(T) noexcept, T def) {
	for (uint8_t i = 0; i < uint8_t(T::Count); ++i)
		if (s == id(T(i)))
			return T(i);
	return def;
}
inline void Limit(float &v, float lo, float hi, float def) { v = std::isfinite(v) ? std::clamp(v, lo, hi) : def; }
/// Image PNG RGBA ; `text` : données jointes (bloc `tEXt`).
[[nodiscard]] std::vector<uint8_t> EncodePng(std::span<const uint8_t> rgba, int width, int height, std::string_view text = {});
/// Nom de fichier sûr : sert aussi dans l'archive.
inline std::string SafeName(std::string_view s) {
	std::string out;
	for (const char c : s)
		if (out.size() < 48 && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
			out += c;
	return out;
}
inline void Printable(std::string &s, size_t most) {
	std::erase_if(s, [](char c) { return uint8_t(c) < 32 || uint8_t(c) == 127; });
	if (s.size() > most) {
		size_t end = most;
		while (end > 0 && (uint8_t(s[end]) & 0xC0) == 0x80)
			--end;
		s.resize(end);
	}
}

} // namespace voxelia::avatar::data
