#pragma once
/// @file protocol_bytes.hpp
/// @brief Lecture / écriture petit-boutiste des charges utiles réseau (privé à platform.net).
#include <core/core.hpp>

#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace net {

class WriteBytes {
public:
	WriteBytes &U8(uint8_t v) {
		m_data.push_back(v);
		return *this;
	}
	WriteBytes &U16(uint16_t v) { return U8(uint8_t(v)).U8(uint8_t(v >> 8)); }
	WriteBytes &U32(uint32_t v) { return U16(uint16_t(v)).U16(uint16_t(v >> 16)); }
	WriteBytes &U64(uint64_t v) { return U32(uint32_t(v)).U32(uint32_t(v >> 32)); }
	WriteBytes &I16(int16_t v) { return U16(uint16_t(v)); }
	WriteBytes &I32(int32_t v) { return U32(uint32_t(v)); }
	WriteBytes &F32(float v) { return U32(std::bit_cast<uint32_t>(v)); }
	WriteBytes &Bytes(std::span<const uint8_t> bytes) {
		m_data.insert(m_data.end(), bytes.begin(), bytes.end());
		return *this;
	}
	WriteBytes &Text(std::string_view text) {
		const size_t n = std::min<size_t>(text.size(), 65535);
		U16(uint16_t(n));
		m_data.insert(m_data.end(), text.begin(), text.begin() + std::ptrdiff_t(n));
		return *this;
	}
	[[nodiscard]] std::vector<uint8_t> &Data() noexcept { return m_data; }
	[[nodiscard]] const std::vector<uint8_t> &Data() const noexcept { return m_data; }

private:
	std::vector<uint8_t> m_data;
};

class ReadBytes {
public:
	explicit ReadBytes(std::span<const uint8_t> data) : m_data(data) {}

	[[nodiscard]] Option<uint8_t> U8() {
		if (Remaining() < 1)
			return NONE;
		return Some(m_data[m_pos++]);
	}
	[[nodiscard]] Option<uint16_t> U16() {
		const auto lo = U8();
		const auto hi = U8();
		if (!lo || !hi)
			return NONE;
		return Some(uint16_t(*lo | uint16_t(*hi << 8)));
	}
	[[nodiscard]] Option<uint32_t> U32() {
		const auto lo = U16();
		const auto hi = U16();
		if (!lo || !hi)
			return NONE;
		return Some(uint32_t(*lo | (uint32_t(*hi) << 16)));
	}
	[[nodiscard]] Option<uint64_t> U64() {
		const auto lo = U32();
		const auto hi = U32();
		if (!lo || !hi)
			return NONE;
		return Some(uint64_t(*lo | (uint64_t(*hi) << 32)));
	}
	[[nodiscard]] Option<int16_t> I16() {
		const auto v = U16();
		return v ? Some(int16_t(*v)) : Option<int16_t>{};
	}
	[[nodiscard]] Option<int32_t> I32() {
		const auto v = U32();
		return v ? Some(int32_t(*v)) : Option<int32_t>{};
	}
	[[nodiscard]] Option<float> F32() {
		const auto v = U32();
		return v ? Some(std::bit_cast<float>(*v)) : Option<float>{};
	}
	[[nodiscard]] std::span<const uint8_t> Bytes(size_t n) {
		if (Remaining() < n) {
			m_pos = m_data.size();
			return {};
		}
		const auto out = m_data.subspan(m_pos, n);
		m_pos += n;
		return out;
	}
	[[nodiscard]] Option<std::string> Text() {
		const auto len = U16();
		if (!len || Remaining() < *len)
			return NONE;
		const auto bytes = Bytes(*len);
		return Some(std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
	}
	[[nodiscard]] size_t Remaining() const noexcept { return m_data.size() - std::min(m_pos, m_data.size()); }
	[[nodiscard]] size_t Position() const noexcept { return m_pos; }

private:
	std::span<const uint8_t> m_data;
	size_t m_pos = 0;
};

} // namespace net
