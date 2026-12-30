#pragma once
// Utilitaires internes de lecture binaire, partagés par les parseurs de format.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "rea/binary.hpp"

namespace rea::detail {

/// Vue d'octets bornée, lectures explicites petit/grand boutiste.
struct ByteView {
	const uint8_t *data = nullptr;
	size_t size = 0;

	ByteView() = default;
	explicit ByteView(std::span<const uint8_t> s) : data(s.data()), size(s.size()) {}
	explicit ByteView(const std::vector<uint8_t> &v) : data(v.data()), size(v.size()) {}

	[[nodiscard]] bool Has(uint64_t off, uint64_t len) const noexcept {
		return off <= size && len <= size - size_t(off);
	}
	[[nodiscard]] uint8_t U8(size_t off) const noexcept { return data[off]; }
	[[nodiscard]] int8_t I8(size_t off) const noexcept { return static_cast<int8_t>(data[off]); }
	[[nodiscard]] uint16_t U16Le(size_t off) const noexcept { return uint16_t(uint16_t(data[off]) | uint16_t(uint16_t(data[off + 1]) << 8)); }
	[[nodiscard]] uint16_t U16Be(size_t off) const noexcept { return uint16_t(uint16_t(data[off]) << 8 | uint16_t(data[off + 1])); }
	[[nodiscard]] uint32_t U32Le(size_t off) const noexcept {
		return uint32_t(data[off]) | (uint32_t(data[off + 1]) << 8) | (uint32_t(data[off + 2]) << 16) | (uint32_t(data[off + 3]) << 24);
	}
	[[nodiscard]] uint32_t U32Be(size_t off) const noexcept {
		return (uint32_t(data[off]) << 24) | (uint32_t(data[off + 1]) << 16) | (uint32_t(data[off + 2]) << 8) | uint32_t(data[off + 3]);
	}
	[[nodiscard]] uint64_t U64Le(size_t off) const noexcept { return uint64_t(U32Le(off)) | (uint64_t(U32Le(off + 4)) << 32); }
	[[nodiscard]] uint64_t U64Be(size_t off) const noexcept { return (uint64_t(U32Be(off)) << 32) | uint64_t(U32Be(off + 4)); }
	[[nodiscard]] uint64_t U64(size_t off, bool little) const noexcept { return little ? U64Le(off) : U64Be(off); }
	[[nodiscard]] uint32_t U32(size_t off, bool little) const noexcept { return little ? U32Le(off) : U32Be(off); }
	[[nodiscard]] uint16_t U16(size_t off, bool little) const noexcept { return little ? U16Le(off) : U16Be(off); }

	[[nodiscard]] std::string_view View(size_t off, size_t len) const noexcept {
		if (!Has(off, len))
			return {};
		return {reinterpret_cast<const char *>(data + off), len};
	}
	[[nodiscard]] std::string Str(size_t off, size_t len) const { return std::string(View(off, len)); }
	[[nodiscard]] std::string CStr(size_t off, size_t maxLen = 4096) const {
		if (off >= size)
			return {};
		const size_t limit = std::min(maxLen, size - off);
		const char *p = reinterpret_cast<const char *>(data + off);
		const size_t n = strnlen(p, limit);
		return std::string(p, n);
	}
	[[nodiscard]] std::span<const uint8_t> Slice(size_t off, size_t len) const noexcept {
		if (!Has(off, len))
			return {};
		return {data + off, len};
	}
};

/// Lit un entier non signé de taille variable (ULEB128) ; rend faux si tronqué.
[[nodiscard]] inline bool ReadUleb(const ByteView &v, size_t &pos, uint64_t &out, unsigned maxBytes = 10) {
	out = 0;
	unsigned shift = 0;
	for (unsigned i = 0; i < maxBytes; ++i) {
		if (pos >= v.size)
			return false;
		const uint8_t b = v.data[pos++];
		out |= uint64_t(b & 0x7f) << shift;
		if ((b & 0x80) == 0)
			return true;
		shift += 7;
	}
	return false;
}

[[nodiscard]] inline bool ReadSleb(const ByteView &v, size_t &pos, int64_t &out, unsigned maxBytes = 10) {
	uint64_t raw = 0;
	if (!ReadUleb(v, pos, raw, maxBytes))
		return false;
	const unsigned shift = (maxBytes * 7) & 63;
	if (shift != 0 && (raw & (uint64_t(1) << (shift - 1))))
		raw |= ~uint64_t(0) << shift;
	out = static_cast<int64_t>(raw);
	return true;
}

[[nodiscard]] std::string HexString(std::span<const uint8_t> bytes, std::string_view separator = {});
[[nodiscard]] std::string U16StringToString(std::string_view bytes); // UTF-16LE borné, pour les noms PE/Java
[[nodiscard]] bool IsPrintableAscii(uint8_t c) noexcept;
[[nodiscard]] std::string PrintableName(std::string_view raw);

/// Entrées de répertoire d'une archive (ZIP, tar…), sans extraction complète.
void ParseArchive(Binary &out);
void ParseElfBinary(Binary &out);
void ParsePe(Binary &out);
void ParseMachO(Binary &out);
void ParseWasm(Binary &out);
void ParseJavaClass(Binary &out);
void ParseDex(Binary &out);
void ParseDexBytes(Binary &out, std::span<const uint8_t> bytes);
void ParseApk(Binary &out);
void ParsePythonPyc(Binary &out);
void ParseLua(Binary &out);
void ParseBeam(Binary &out);
void ParseFirmware(Binary &out);

/// Contexte PE transmis au lecteur de métadonnées .NET (ECMA-335).
struct PeContext {
	struct SectionMap {
		uint32_t virtualAddress = 0;
		uint32_t virtualSize = 0;
		uint32_t rawOffset = 0;
		uint32_t rawSize = 0;
	};
	std::vector<SectionMap> sections;
	uint64_t imageBase = 0;
	uint64_t entryRva = 0;
	uint64_t metadataOffset = 0;
	uint64_t metadataSize = 0;
	uint64_t resourcesOffset = 0;
	uint64_t resourcesSize = 0;
	uint64_t strongNameOffset = 0;
	uint64_t strongNameSize = 0;
	uint32_t clrFlags = 0;
	uint32_t entryToken = 0;

	[[nodiscard]] bool RvaToOffset(uint32_t rva, uint64_t &offset) const;
};
void ParseManaged(Binary &out, const ByteView &v, const PeContext &ctx);

/// Extrait les entités/métadonnées d'un manifeste Android binaire (AXML).
void ParseAndroidManifest(Binary &out, std::span<const uint8_t> bytes);

} // namespace rea::detail
