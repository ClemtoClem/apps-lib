// Modèle binaire unifié : détection, empreintes, entropie, chaînes, ELF.
#include "rea/binary.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <format>
#include <map>
#include <set>

#include <archive/archive_crc.hpp>
#include <archive/archive_crypto.hpp>

#include "bin_util.hpp"

namespace rea {

namespace {

std::string ToHex(std::span<const uint8_t> bytes) {
	std::string out;
	out.reserve(bytes.size() * 2);
	for (uint8_t b : bytes)
		out += std::format("{:02x}", b);
	return out;
}

/// MD5 (RFC 1321) minimal pour l'empreinte des échantillons.
class Md5 {
public:
	void Update(std::span<const uint8_t> bytes) {
		m_total += bytes.size();
		size_t i = 0;
		if (m_used > 0) {
			const size_t take = std::min(64 - m_used, bytes.size());
			std::memcpy(m_block.data() + m_used, bytes.data(), take);
			m_used += take;
			i += take;
			if (m_used == 64) {
				Transform(m_block.data());
				m_used = 0;
			}
		}
		for (; i + 64 <= bytes.size(); i += 64)
			Transform(bytes.data() + i);
		if (i < bytes.size()) {
			m_used = bytes.size() - i;
			std::memcpy(m_block.data(), bytes.data() + i, m_used);
		}
	}

	std::array<uint8_t, 16> Final() {
		const uint64_t bits = uint64_t(m_total) * 8;
		const uint8_t pad = 0x80;
		Update(std::span<const uint8_t>(&pad, 1));
		std::array<uint8_t, 64> zeros{};
		const size_t zerosLen = m_used == 0 ? 56 : (m_used <= 56 ? 56 - m_used : 120 - m_used);
		if (zerosLen > 0)
			Update(std::span<const uint8_t>(zeros.data(), zerosLen));
		std::array<uint8_t, 8> len{};
		for (int j = 0; j < 8; ++j)
			len[size_t(j)] = uint8_t(bits >> (8 * j));
		Update(len);
		std::array<uint8_t, 16> out{};
		for (size_t j = 0; j < 4; ++j)
			for (int k = 0; k < 4; ++k)
				out[j * 4 + size_t(k)] = uint8_t(m_state[j] >> (8 * k));
		return out;
	}

private:
	static uint32_t Rotl(uint32_t x, uint32_t c) { return (x << c) | (x >> (32 - c)); }

	void Transform(const uint8_t *p) {
		static constexpr uint32_t k[64] = {
			0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
			0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
			0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
			0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
			0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
			0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
			0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
			0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
		static constexpr uint32_t s[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9,
										  14, 20, 5, 9, 14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21,
										  6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
		uint32_t w[16]{};
		for (size_t i = 0; i < 16; ++i)
			w[i] = uint32_t(p[i * 4]) | (uint32_t(p[i * 4 + 1]) << 8) | (uint32_t(p[i * 4 + 2]) << 16) | (uint32_t(p[i * 4 + 3]) << 24);
		uint32_t a = m_state[0], b = m_state[1], c = m_state[2], d = m_state[3];
		for (uint32_t i = 0; i < 64; ++i) {
			uint32_t f = 0;
			uint32_t g = 0;
			if (i < 16) {
				f = (b & c) | (~b & d);
				g = i;
			} else if (i < 32) {
				f = (d & b) | (~d & c);
				g = (5 * i + 1) % 16;
			} else if (i < 48) {
				f = b ^ c ^ d;
				g = (3 * i + 5) % 16;
			} else {
				f = c ^ (b | ~d);
				g = (7 * i) % 16;
			}
			const uint32_t tmp = d;
			d = c;
			c = b;
			b = b + Rotl(a + f + k[i] + w[g], s[i]);
			a = tmp;
		}
		m_state[0] += a;
		m_state[1] += b;
		m_state[2] += c;
		m_state[3] += d;
	}

	uint32_t m_state[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
	std::array<uint8_t, 64> m_block{};
	size_t m_used = 0;
	uint64_t m_total = 0;
};

const char *SectionNameForBinaryFormat(BinaryFormat format) {
	switch (format) {
	case BinaryFormat::Elf: return "ELF";
	case BinaryFormat::Pe: return "PE";
	case BinaryFormat::DotNet: return "PE/.NET";
	case BinaryFormat::MachO: return "Mach-O";
	case BinaryFormat::Wasm: return "WebAssembly";
	case BinaryFormat::JavaClass: return "Java class";
	case BinaryFormat::Jar: return "JAR";
	case BinaryFormat::Dex: return "DEX";
	case BinaryFormat::Apk: return "APK";
	case BinaryFormat::PythonPyc: return "Python bytecode";
	case BinaryFormat::Lua: return "Lua bytecode";
	case BinaryFormat::Beam: return "Erlang BEAM";
	case BinaryFormat::Firmware: return "Firmware";
	case BinaryFormat::Archive: return "Archive";
	case BinaryFormat::Raw: return "Raw";
	case BinaryFormat::Unknown: return "Unknown";
	}
	return "Unknown";
}

bool EndsWithNoCase(std::string_view text, std::string_view suffix) {
	if (text.size() < suffix.size())
		return false;
	const size_t off = text.size() - suffix.size();
	for (size_t i = 0; i < suffix.size(); ++i) {
		char a = text[off + i];
		char b = suffix[i];
		if (a >= 'A' && a <= 'Z')
			a = char(a + 32);
		if (b >= 'A' && b <= 'Z')
			b = char(b + 32);
		if (a != b)
			return false;
	}
	return true;
}

} // namespace

namespace detail {

std::string HexString(std::span<const uint8_t> bytes, std::string_view separator) {
	std::string out;
	for (size_t i = 0; i < bytes.size(); ++i) {
		if (i && !separator.empty())
			out += separator;
		out += std::format("{:02x}", bytes[i]);
	}
	return out;
}

std::string U16StringToString(std::string_view bytes) {
	std::string out;
	for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
		const uint16_t c = uint16_t(uint8_t(bytes[i])) | uint16_t(uint16_t(uint8_t(bytes[i + 1])) << 8);
		if (c == 0)
			break;
		// UTF-16LE → UTF-8 (BMP uniquement, substitution pour les paires).
		if (c < 0x80)
			out += char(c);
		else if (c < 0x800) {
			out += char(0xc0 | (c >> 6));
			out += char(0x80 | (c & 0x3f));
		} else {
			out += char(0xe0 | (c >> 12));
			out += char(0x80 | ((c >> 6) & 0x3f));
			out += char(0x80 | (c & 0x3f));
		}
	}
	return out;
}

bool IsPrintableAscii(uint8_t c) noexcept { return c >= 0x20 && c <= 0x7e; }

std::string PrintableName(std::string_view raw) {
	std::string out;
	for (char c : raw) {
		const uint8_t b = uint8_t(c);
		out += IsPrintableAscii(b) || c == '\t' ? c : '?';
	}
	return out;
}

} // namespace detail

std::string_view FormatName(BinaryFormat format) noexcept {
	switch (format) {
	case BinaryFormat::Raw: return "raw";
	case BinaryFormat::Elf: return "ELF";
	case BinaryFormat::Pe: return "PE";
	case BinaryFormat::DotNet: return "PE/.NET";
	case BinaryFormat::MachO: return "Mach-O";
	case BinaryFormat::Wasm: return "WebAssembly";
	case BinaryFormat::JavaClass: return "Java class";
	case BinaryFormat::Jar: return "JAR";
	case BinaryFormat::Dex: return "DEX";
	case BinaryFormat::Apk: return "APK";
	case BinaryFormat::PythonPyc: return "Python bytecode";
	case BinaryFormat::Lua: return "Lua bytecode";
	case BinaryFormat::Beam: return "Erlang BEAM";
	case BinaryFormat::Firmware: return "Firmware";
	case BinaryFormat::Archive: return "Archive";
	case BinaryFormat::Unknown: return "unknown";
	}
	return "unknown";
}

BinaryFormat DetectBinaryFormat(std::span<const uint8_t> b) {
	const auto at = [&](size_t i) { return i < b.size() ? b[i] : uint8_t(0); };
	const auto u32be = [&](size_t i) {
		return (uint32_t(at(i)) << 24) | (uint32_t(at(i + 1)) << 16) | (uint32_t(at(i + 2)) << 8) | uint32_t(at(i + 3));
	};
	const auto u32le = [&](size_t i) {
		return uint32_t(at(i)) | (uint32_t(at(i + 1)) << 8) | (uint32_t(at(i + 2)) << 16) | (uint32_t(at(i + 3)) << 24);
	};
	if (b.size() >= 4 && at(0) == 0x7f && at(1) == 'E' && at(2) == 'L' && at(3) == 'F')
		return BinaryFormat::Elf;
	if (b.size() >= 8 && at(0) == 0 && at(1) == 'a' && at(2) == 's' && at(3) == 'm' && at(4) == 1 && at(5) == 0 && at(6) == 0 && at(7) == 0)
		return BinaryFormat::Wasm;
	if (b.size() >= 8 && at(0) == 'd' && at(1) == 'e' && at(2) == 'x' && at(3) == '\n')
		return BinaryFormat::Dex;
	if (b.size() >= 4 && at(0) == 0x1b && at(1) == 'L' && at(2) == 'u' && at(3) == 'a')
		return BinaryFormat::Lua;
	if (b.size() >= 12 && at(0) == 'F' && at(1) == 'O' && at(2) == 'R' && at(3) == '1' && at(8) == 'B' && at(9) == 'E' && at(10) == 'A' && at(11) == 'M')
		return BinaryFormat::Beam;
	if (b.size() >= 16 && at(2) == 0x0d && at(3) == 0x0a)
		return BinaryFormat::PythonPyc;
	if (b.size() >= 2 && at(0) == 'M' && at(1) == 'Z') {
		if (b.size() >= 0x40) {
			const uint32_t pe = u32le(0x3c);
			if (pe <= b.size() && b.size() - pe >= 4 && at(pe) == 'P' && at(pe + 1) == 'E' && at(pe + 2) == 0 && at(pe + 3) == 0)
				return BinaryFormat::Pe;
		}
	}
	// Mach-O (magic dans les deux boutismes) et fat/universel.
	if (b.size() >= 4) {
		const uint32_t m = u32be(0);
		if (m == 0xfeedfaceu || m == 0xfeedfacfu || m == 0xcefaedfeu || m == 0xcffaedfeu)
			return BinaryFormat::MachO;
		if (m == 0xcafebabeu || m == 0xbebafecau || m == 0xcafebabfu || m == 0xbfbafecau) {
			// CAFEBABE est aussi le magic d'une classe Java : le numéro de version majeur (offset 6, BE) départage.
			const uint16_t major = uint16_t((at(6) << 8) | at(7));
			if (m == 0xcafebabeu && major >= 45 && major <= 100)
				return BinaryFormat::JavaClass;
			return BinaryFormat::MachO;
		}
		if (m == 0xcafed00du) // Mach-O fat 64? jamais rencontré ici, ignoré
			return BinaryFormat::MachO;
	}
	if (b.size() >= 4 && at(0) == 'P' && at(1) == 'K' && (at(2) == 3 || at(2) == 5 || at(2) == 7) && (at(3) == 4 || at(3) == 6 || at(3) == 8))
		return BinaryFormat::Archive;
	if (b.size() >= 4 && at(0) == 'N' && at(1) == 'E' && at(2) == 'S' && at(3) == 0x1a)
		return BinaryFormat::Firmware;
	if (b.size() >= 8 && std::memcmp(b.data(), "PS-X EXE", 8) == 0)
		return BinaryFormat::Firmware;
	if (b.size() >= 4) {
		const uint32_t m = u32be(0);
		if (m == 0x80371240u || m == 0x37804012u || m == 0x40123780u)
			return BinaryFormat::Firmware;
	}
	if (b.size() >= 0x108) {
		static constexpr uint8_t kGbLogo[8] = {0xce, 0xed, 0x66, 0x66, 0xcc, 0x0d, 0x00, 0x0b};
		static constexpr uint8_t kNinLogo[8] = {0x24, 0xff, 0xae, 0x51, 0x69, 0x9a, 0xa2, 0x21};
		if (std::memcmp(b.data() + 0x104, kGbLogo, 8) == 0)
			return BinaryFormat::Firmware;
		if (b.size() >= 0x0c && std::memcmp(b.data() + 0x04, kNinLogo, 8) == 0)
			return BinaryFormat::Firmware;
	}
	if (b.size() >= 0xc8) {
		static constexpr uint8_t kNdsLogo[8] = {0x24, 0xff, 0xae, 0x51, 0x69, 0x9a, 0xa2, 0x21};
		if (std::memcmp(b.data() + 0xc0, kNdsLogo, 8) == 0)
			return BinaryFormat::Firmware;
	}
	if (b.size() >= 0x110 && (std::memcmp(b.data() + 0x100, "SEGA", 4) == 0))
		return BinaryFormat::Firmware;
	if (b.size() >= 0x200 && std::memcmp(b.data() + 0x100, "SEGA MEGA DRIVE", 15) == 0)
		return BinaryFormat::Firmware;
	return BinaryFormat::Unknown;
}

BinaryHashes ComputeHashes(std::span<const uint8_t> bytes) {
	BinaryHashes h;
	h.crc32 = std::format("{:08x}", archive::Crc32(bytes));
	Md5 md5;
	md5.Update(bytes);
	h.md5 = ToHex(md5.Final());
	archive::Sha1 sha1;
	sha1.Update(bytes);
	const auto d1 = sha1.Final();
	h.sha1 = ToHex(d1);
	archive::Sha256 sha256;
	sha256.Update(bytes);
	const auto d2 = sha256.Final();
	h.sha256 = ToHex(d2);
	return h;
}

double ShannonEntropy(std::span<const uint8_t> bytes) noexcept {
	if (bytes.empty())
		return 0.0;
	std::array<uint64_t, 256> counts{};
	for (uint8_t b : bytes)
		++counts[b];
	const double total = double(bytes.size());
	double entropy = 0.0;
	for (uint64_t c : counts)
		if (c != 0) {
			const double p = double(c) / total;
			entropy -= p * std::log2(p);
		}
	return entropy;
}

void Binary::SetFormat(BinaryFormat format, std::string detail) {
	m_format = format;
	m_formatDetail = std::move(detail);
}

void Binary::SetArchitecture(Arch arch, std::string name) {
	m_arch = arch;
	m_archName = name.empty() ? std::string(ArchName(arch)) : std::move(name);
}

void Binary::SetBits(unsigned bits, bool littleEndian) {
	m_bits = bits;
	m_littleEndian = littleEndian;
}

void Binary::AddSection(BinarySection section) { m_sections.push_back(std::move(section)); }
void Binary::AddSegment(BinarySegment segment) { m_segments.push_back(std::move(segment)); }
void Binary::AddSymbol(BinarySymbol symbol) { m_symbols.push_back(std::move(symbol)); }
void Binary::AddImport(BinaryImport import) { m_imports.push_back(std::move(import)); }
void Binary::AddExport(BinaryExport exp) { m_exports.push_back(std::move(exp)); }
void Binary::AddDependency(BinaryDependency dependency) { m_dependencies.push_back(std::move(dependency)); }
void Binary::AddNote(BinaryNote note) { m_notes.push_back(std::move(note)); }
void Binary::AddEntity(BinaryEntity entity) { m_entities.push_back(std::move(entity)); }
void Binary::SetMetadata(std::string group, std::string key, std::string value) {
	for (BinaryMetadata &m : m_metadata)
		if (m.group == group && m.key == key) {
			m.value = std::move(value);
			return;
		}
	m_metadata.push_back({std::move(group), std::move(key), std::move(value)});
}
void Binary::AddWarning(std::string warning) { m_warnings.push_back(std::move(warning)); }

void Binary::Finalize() {
	m_entropy = ShannonEntropy(m_raw);
	m_hashes = ComputeHashes(m_raw);
	for (BinarySection &s : m_sections) {
		if (s.fileSize > 0 && s.offset < m_raw.size()) {
			const size_t n = size_t(std::min<uint64_t>(s.fileSize, m_raw.size() - s.offset));
			s.entropy = ShannonEntropy(std::span<const uint8_t>(m_raw.data() + s.offset, n));
		}
	}
}

const BinarySection *Binary::FindSection(std::string_view name) const {
	for (const BinarySection &s : m_sections)
		if (s.name == name)
			return &s;
	return nullptr;
}

const BinaryMetadata *Binary::FindMetadata(std::string_view group, std::string_view key) const {
	for (const BinaryMetadata &m : m_metadata)
		if (m.group == group && m.key == key)
			return &m;
	return nullptr;
}

std::string Binary::MetadataValue(std::string_view group, std::string_view key) const {
	if (const BinaryMetadata *m = FindMetadata(group, key))
		return m->value;
	return {};
}

std::vector<BinaryMetadata> Binary::MetadataGroup(std::string_view group) const {
	std::vector<BinaryMetadata> out;
	for (const BinaryMetadata &m : m_metadata)
		if (m.group == group)
			out.push_back(m);
	return out;
}

std::vector<const BinaryEntity *> Binary::EntitiesOfKind(std::string_view kind) const {
	std::vector<const BinaryEntity *> out;
	for (const BinaryEntity &e : m_entities)
		if (kind.empty() || e.kind == kind)
			out.push_back(&e);
	return out;
}

std::string_view Binary::Bytes(const BinarySection &section) const {
	if (section.fileSize == 0 || section.offset >= m_raw.size())
		return {};
	const size_t n = std::min<size_t>(size_t(section.fileSize), m_raw.size() - size_t(section.offset));
	return {reinterpret_cast<const char *>(m_raw.data() + section.offset), n};
}

std::string_view Binary::BytesAt(uint64_t offset, size_t max) const {
	if (offset >= m_raw.size())
		return {};
	const size_t avail = m_raw.size() - size_t(offset);
	const size_t n = std::min(avail, max);
	return {reinterpret_cast<const char *>(m_raw.data() + offset), n};
}

std::string Binary::ReadCString(uint64_t offset, size_t max) const {
	const std::string_view view = BytesAt(offset, max);
	if (view.empty())
		return {};
	const size_t n = strnlen(view.data(), view.size());
	return std::string(view.data(), n);
}

bool Binary::AddressToOffset(uint64_t address, uint64_t &offset) const {
	if (m_format == BinaryFormat::Elf) {
		// Recalcul léger via sections/segments (mêmes règles que Elf).
		for (const BinarySegment &s : m_segments)
			if (s.type == 1 && address >= s.vaddr && address < s.vaddr + s.filesz) {
				offset = s.offset + (address - s.vaddr);
				return true;
			}
		for (const BinarySection &s : m_sections)
			if (s.fileSize > 0 && (s.flags & 0x2u) && address >= s.address && address < s.address + s.size) {
				offset = s.offset + (address - s.address);
				return true;
			}
		return false;
	}
	for (const BinarySegment &s : m_segments) {
		if (s.filesz == 0)
			continue;
		if (address >= s.vaddr && address < s.vaddr + s.filesz) {
			offset = s.offset + (address - s.vaddr);
			return true;
		}
	}
	for (const BinarySection &s : m_sections)
		if (s.fileSize > 0 && s.address != 0 && address >= s.address && address < s.address + s.size) {
			offset = s.offset + (address - s.address);
			return true;
		}
	return false;
}

uint64_t Binary::OffsetToAddress(uint64_t offset) const {
	for (const BinarySegment &s : m_segments)
		if (s.filesz > 0 && offset >= s.offset && offset < s.offset + s.filesz)
			return s.vaddr + (offset - s.offset);
	for (const BinarySection &s : m_sections)
		if (s.fileSize > 0 && s.address != 0 && offset >= s.offset && offset < s.offset + s.fileSize)
			return s.address + (offset - s.offset);
	return 0;
}

std::vector<StringRef> Binary::Strings(size_t minLength, size_t maxStrings) const {
	std::vector<StringRef> out;
	std::set<std::pair<uint64_t, uint64_t>> seen;
	auto scan = [&](const std::string &section, uint64_t baseAddr, uint64_t baseOff, std::string_view bytes) {
		if (bytes.empty())
			return;
		size_t i = 0;
		while (i < bytes.size() && out.size() < maxStrings) {
			if (!detail::IsPrintableAscii(uint8_t(bytes[i]))) {
				++i;
				continue;
			}
			const size_t start = i;
			while (i < bytes.size() && detail::IsPrintableAscii(uint8_t(bytes[i])))
				++i;
			if (i - start >= minLength) {
				const uint64_t off = baseOff + start;
				if (seen.insert({baseOff, start}).second) {
					StringRef ref;
					ref.section = section;
					ref.offset = off;
					ref.address = baseAddr != 0 ? baseAddr + start : 0;
					ref.text.assign(bytes.substr(start, i - start));
					out.push_back(std::move(ref));
				}
			}
		}
	};
	if (!m_sections.empty()) {
		bool any = false;
		for (const BinarySection &s : m_sections) {
			if (s.fileSize == 0 || s.offset >= m_raw.size())
				continue;
			const size_t n = size_t(std::min<uint64_t>(s.size ? s.size : s.fileSize, std::min<uint64_t>(s.fileSize, m_raw.size() - s.offset)));
			if (n == 0)
				continue;
			any = true;
			const std::string_view bytes(reinterpret_cast<const char *>(m_raw.data() + s.offset), n);
			scan(s.name, s.address, s.offset, bytes);
		}
		if (any)
			return out;
	}
	scan({}, 0, 0, std::string_view(reinterpret_cast<const char *>(m_raw.data()), m_raw.size()));
	return out;
}

Result<Binary, String> Binary::Load(const std::filesystem::path &path) {
	std::ifstream in(path, std::ios::binary);
	if (!in)
		return Err(String(std::format("impossible d'ouvrir « {} »", path.string())));
	std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	auto result = FromBytes(std::move(raw), path.filename().string());
	if (result.IsOk())
		result.Value().SetPath(path.string());
	return result;
}

Result<Binary, String> Binary::FromBytes(std::vector<uint8_t> raw, std::string nameHint) {
	if (raw.empty())
		return Err("fichier vide");
	Binary out;
	out.m_raw = std::move(raw);
	out.m_path = std::move(nameHint);
	const BinaryFormat detected = DetectBinaryFormat(out.m_raw);
	out.m_format = detected;

	const auto fallbackFirmwareByExtension = [&]() {
		return EndsWithNoCase(out.m_path, ".gb") || EndsWithNoCase(out.m_path, ".gbc") || EndsWithNoCase(out.m_path, ".gba") || EndsWithNoCase(out.m_path, ".nds") ||
			   EndsWithNoCase(out.m_path, ".n64") || EndsWithNoCase(out.m_path, ".z64") || EndsWithNoCase(out.m_path, ".v64") || EndsWithNoCase(out.m_path, ".nes") ||
			   EndsWithNoCase(out.m_path, ".smc") || EndsWithNoCase(out.m_path, ".sfc") || EndsWithNoCase(out.m_path, ".md") || EndsWithNoCase(out.m_path, ".gen");
	};

	switch (detected) {
	case BinaryFormat::Elf: detail::ParseElfBinary(out); break;
	case BinaryFormat::Pe:
	case BinaryFormat::DotNet: detail::ParsePe(out); break;
	case BinaryFormat::MachO: detail::ParseMachO(out); break;
	case BinaryFormat::Wasm: detail::ParseWasm(out); break;
	case BinaryFormat::JavaClass: detail::ParseJavaClass(out); break;
	case BinaryFormat::Dex: detail::ParseDex(out); break;
	case BinaryFormat::Apk:
	case BinaryFormat::Jar:
	case BinaryFormat::Archive:
	case BinaryFormat::Unknown:
		if (detected == BinaryFormat::Archive)
			detail::ParseArchive(out);
		else if (fallbackFirmwareByExtension())
			detail::ParseFirmware(out);
		else {
			out.SetFormat(BinaryFormat::Raw, "données brutes");
			out.SetArchitecture(Arch::Unknown, "raw");
			out.SetBits(8, true);
		}
		break;
	case BinaryFormat::PythonPyc: detail::ParsePythonPyc(out); break;
	case BinaryFormat::Lua: detail::ParseLua(out); break;
	case BinaryFormat::Beam: detail::ParseBeam(out); break;
	case BinaryFormat::Firmware: detail::ParseFirmware(out); break;
	case BinaryFormat::Raw: break;
	}

	if (out.m_format == BinaryFormat::Unknown)
		out.SetFormat(BinaryFormat::Unknown, SectionNameForBinaryFormat(BinaryFormat::Unknown));
	out.Finalize();
	return Ok(std::move(out));
}

namespace detail {

void ParseElfBinary(Binary &out) {
	auto parsed = Elf::LoadBytes(out.Raw());
	if (parsed.IsError()) {
		out.AddWarning(std::string(parsed.Error().View()));
		out.SetFormat(BinaryFormat::Raw, "ELF illisible");
		return;
	}
	const Elf &elf = parsed.Value();
	out.SetFormat(BinaryFormat::Elf, std::format("ELF{} {}", elf.Bits(), elf.LittleEndian() ? "LE" : "BE"));
	out.SetArchitecture(elf.Architecture());
	if (elf.Architecture() == Arch::Unknown)
		out.SetArchitecture(Arch::Unknown, std::string(elf.MachineName()));
	out.SetMetadata("elf", "machine_name", std::string(elf.MachineName()));
	out.SetBits(elf.Bits(), elf.LittleEndian());
	out.SetEntryPoint(elf.EntryPoint());
	out.SetBaseAddress(elf.BaseAddress());
	out.SetInterpreter(elf.Interpreter());
	out.SetStripped(elf.FindSection(".symtab") == nullptr);
	out.SetStatic(elf.Interpreter().empty());

	for (const ElfSection &s : elf.Sections()) {
		BinarySection bs;
		bs.name = s.name;
		bs.type = s.type;
		bs.flags = s.flags;
		bs.address = s.address;
		bs.offset = s.offset;
		bs.size = s.size;
		bs.fileSize = (s.HasFileBytes() && s.offset < elf.Raw().size()) ? std::min<uint64_t>(s.size, elf.Raw().size() - s.offset) : 0;
		bs.readable = (s.flags & 0x2u) != 0;
		bs.writable = (s.flags & 0x1u) != 0;
		bs.executable = s.IsExecutable();
		out.AddSection(std::move(bs));
	}
	for (const ElfSegment &p : elf.Segments()) {
		BinarySegment bs;
		bs.type = p.type;
		bs.flags = p.flags;
		bs.offset = p.offset;
		bs.vaddr = p.vaddr;
		bs.filesz = p.filesz;
		bs.memsz = p.memsz;
		bs.readable = (p.flags & 4u) != 0;
		bs.writable = (p.flags & 2u) != 0;
		bs.executable = (p.flags & 1u) != 0;
		bs.name = p.type == 1 ? "LOAD" : p.type == 2 ? "DYNAMIC" : p.type == 3 ? "INTERP" : p.type == 4 ? "NOTE" : std::format("PT_{}", p.type);
		out.AddSegment(std::move(bs));
	}
	for (const ElfSymbol &s : elf.Symbols()) {
		BinarySymbol bs;
		bs.name = s.name;
		bs.address = s.value;
		bs.size = s.size;
		bs.info = s.info;
		bs.section = s.section;
		bs.isFunction = s.IsFunction();
		bs.isObject = s.IsObject();
		bs.isImported = s.section == 0 && !s.name.empty();
		bs.isExported = s.section != 0 && s.Bind() != 0 && s.value != 0 && !s.name.empty();
		bs.isLocal = s.Bind() == 0;
		out.AddSymbol(bs);
	}
	std::set<std::string> importSeen;
	for (const ElfSymbol *s : elf.Imports()) {
		if (!importSeen.insert(s->name).second)
			continue;
		BinaryImport imp;
		imp.name = s->name;
		out.AddImport(std::move(imp));
	}
	std::set<std::string> exportSeen;
	for (const ElfSymbol &s : elf.Symbols()) {
		if (s.section == 0 || s.value == 0 || s.name.empty() || s.Bind() == 0)
			continue;
		if (!s.IsFunction() && !s.IsObject())
			continue;
		if (!exportSeen.insert(s.name).second)
			continue;
		BinaryExport e;
		e.name = s.name;
		e.address = s.value;
		out.AddExport(std::move(e));
	}
	for (const ElfDependency &d : elf.Dependencies())
		out.AddDependency({d.name, d.kind});
	for (const ElfNote &n : elf.Notes()) {
		BinaryNote bn;
		bn.owner = n.owner;
		bn.type = n.type;
		bn.description = HexString(n.desc);
		bn.desc = n.desc;
		out.AddNote(std::move(bn));
	}
	out.SetSecurity(elf.Security());
	if (const ElfSection *c = elf.FindSection(".comment"); c && c->HasFileBytes() && !elf.Bytes(*c).empty()) {
		std::string comment;
		for (char ch : elf.Bytes(*c))
			comment += ch == '\0' ? ' ' : ch;
		while (!comment.empty() && comment.back() == ' ')
			comment.pop_back();
		out.SetMetadata("elf", "comment", std::move(comment));
	}
	if (const ElfSection *d = elf.FindSection(".debug_info"); d)
		out.SetMetadata("dwarf", "debug_info", std::to_string(d->size));
	if (const ElfSection *go = elf.FindSection(".go.buildinfo"); go)
		out.SetMetadata("go", "buildinfo_section", std::to_string(go->size));
	out.SetMetadata("elf", "type", elf.Type() == 1 ? "REL" : elf.Type() == 2 ? "EXEC" : elf.Type() == 3 ? "DYN" : "CORE");
	out.SetMetadata("elf", "machine", std::to_string(elf.Machine()));
	out.SetMetadata("elf", "osabi", std::to_string(elf.Raw().size() > 7 ? elf.Raw()[7] : 0));
	if (!elf.Interpreter().empty())
		out.SetMetadata("elf", "interpreter", elf.Interpreter());
}

} // namespace detail

} // namespace rea
