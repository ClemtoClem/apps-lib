#pragma once
/**
 * @file binary.hpp
 * @brief Modèle unifié d'un programme compilé, tous formats confondus.
 *
 * `Binary::Load` reconnaît le format par ses octets (ELF 32/64 petit ou grand
 * boutiste, PE/COFF et .NET, Mach-O et universel, WebAssembly, classe Java,
 * DEX/APK, bytecode Python/Lua/Erlang BEAM, en-têtes de ROM console, archives)
 * et expose une vue commune : sections, segments, symboles, imports, exports,
 * dépendances, types/méthodes, métadonnées, chaînes, empreintes et durcissement.
 *
 * Le parseur travaille en mémoire sur les octets bruts, avec des bornes
 * strictes : un fichier malformé produit une erreur ou des observations
 * partielles, jamais une lecture hors limites.
 */
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <core/core.hpp>

#include "arch.hpp"
#include "elf.hpp"

namespace rea {

/// Format du conteneur détecté.
enum class BinaryFormat : uint8_t { Unknown, Raw, Elf, Pe, DotNet, MachO, Wasm, JavaClass, Jar, Dex, Apk, PythonPyc, Lua, Beam, Firmware, Archive };

/// Nom lisible du format (« ELF », « PE », « PE/.NET », « Mach-O », « WebAssembly »…).
[[nodiscard]] std::string_view FormatName(BinaryFormat format) noexcept;

/// Détection rapide à partir des premiers octets (sans analyse complète).
[[nodiscard]] BinaryFormat DetectBinaryFormat(std::span<const uint8_t> bytes);

/// Une chaîne extraite : section ou région, adresse virtuelle (0 si non mappée), offset fichier, texte.
struct StringRef {
	std::string section; ///< nom de la section (« .rodata », « .strtab »…)
	uint64_t address = 0; ///< adresse virtuelle (0 si la section n'est pas allouée)
	uint64_t offset = 0;  ///< décalage dans le fichier
	std::string text;	  ///< contenu (sans le NUL final)
};

/// Section ou région nommée d'un binaire.
struct BinarySection {
	std::string name;
	uint32_t type = 0;
	uint64_t flags = 0;
	uint64_t address = 0; ///< adresse virtuelle de départ (0 si non mappée)
	uint64_t offset = 0;  ///< décalage dans le fichier
	uint64_t size = 0;	  ///< taille virtuelle / logique
	uint64_t fileSize = 0; ///< octets présents dans le fichier
	bool executable = false;
	bool writable = false;
	bool readable = true;
	double entropy = 0.0; ///< entropie de Shannon (bits/octet) des octets de fichier
};

/// Segment / plage mémoire (PT_LOAD, IMAGE_SECTION, __TEXT, segment WASM…).
struct BinarySegment {
	std::string name;
	uint32_t type = 0;
	uint32_t flags = 0;
	uint64_t offset = 0;
	uint64_t vaddr = 0;
	uint64_t filesz = 0;
	uint64_t memsz = 0;
	bool readable = false;
	bool writable = false;
	bool executable = false;
};

/// Symbole / entrée de table de fonctions ou données.
struct BinarySymbol {
	std::string name;
	uint64_t address = 0;
	uint64_t size = 0;
	uint8_t info = 0;
	uint16_t section = 0;
	bool isFunction = false;
	bool isObject = false;
	bool isImported = false;
	bool isExported = false;
	bool isLocal = false;
};

/// Import (fonction, donnée, méthode externe, P/Invoke…).
struct BinaryImport {
	std::string library;
	std::string name;
	uint64_t address = 0;
	uint64_t ordinal = 0;
	bool byOrdinal = false;
};

/// Export (symbole défini visible, fonction WASM/DEX…).
struct BinaryExport {
	std::string name;
	uint64_t address = 0;
	uint64_t ordinal = 0;
	bool forwarded = false;
	std::string forwardTarget;
};

/// Dépendance déclarée (bibliothèque dynamique, assembly .NET, module WASM, dylib Mach-O…).
struct BinaryDependency {
	std::string name;
	std::string kind; ///< « needed », « soname », « rpath », « dylib », « assembly », « p/invoke », « import »
};

/// Note / en-tête secondaire (ELF note, UUID Mach-O, ressource…).
struct BinaryNote {
	std::string owner;
	uint32_t type = 0;
	std::string description;
	std::vector<uint8_t> desc;
};

/// Type, classe, méthode, champ, ressource, entrée d'archive : entité nommée du format.
struct BinaryEntity {
	std::string kind; ///< « class », « method », « field », « interface », « resource », « function », « file », « entry »…
	std::string name;
	uint64_t address = 0;
	uint64_t size = 0;
	std::string detail;
};

/// Couple clé/valeur rangé par groupe (« pe », « macho », « wasm », « dotnet », « apk », « firmware »…).
struct BinaryMetadata {
	std::string group;
	std::string key;
	std::string value;
};

/// Empreintes du fichier entier (hexadécimal minuscule).
struct BinaryHashes {
	std::string crc32;
	std::string md5;
	std::string sha1;
	std::string sha256;
};

/// Calcule CRC-32, MD5, SHA-1 et SHA-256 des octets.
[[nodiscard]] BinaryHashes ComputeHashes(std::span<const uint8_t> bytes);

/// Entropie de Shannon (bits/octet, 0..8).
[[nodiscard]] double ShannonEntropy(std::span<const uint8_t> bytes) noexcept;

/// Modèle unifié d'un programme compilé chargé en mémoire.
class Binary {
public:
	/// Charge et analyse un fichier (détection par magic ; format inconnu = brut).
	static Result<Binary, String> Load(const std::filesystem::path &path);

	/// Analyse un tampon en mémoire ; `nameHint` sert de nom de fichier.
	static Result<Binary, String> FromBytes(std::vector<uint8_t> raw, std::string nameHint = {});

	[[nodiscard]] BinaryFormat Format() const noexcept { return m_format; }
	[[nodiscard]] std::string_view FormatDetail() const noexcept { return m_formatDetail; }
	[[nodiscard]] Arch Architecture() const noexcept { return m_arch; }
	[[nodiscard]] unsigned Bits() const noexcept { return m_bits; }
	[[nodiscard]] bool LittleEndian() const noexcept { return m_littleEndian; }
	[[nodiscard]] bool IsFat() const noexcept { return m_fat; }
	[[nodiscard]] uint64_t EntryPoint() const noexcept { return m_entry; }
	[[nodiscard]] uint64_t BaseAddress() const noexcept { return m_base; }
	[[nodiscard]] uint64_t ImageSize() const noexcept { return m_imageSize; }
	[[nodiscard]] const std::string &Path() const noexcept { return m_path; }
	[[nodiscard]] const std::string &ArchNameString() const noexcept { return m_archName; }
	[[nodiscard]] const std::vector<uint8_t> &Raw() const noexcept { return m_raw; }
	[[nodiscard]] const std::vector<BinarySection> &Sections() const noexcept { return m_sections; }
	[[nodiscard]] const std::vector<BinarySegment> &Segments() const noexcept { return m_segments; }
	[[nodiscard]] const std::vector<BinarySymbol> &Symbols() const noexcept { return m_symbols; }
	[[nodiscard]] const std::vector<BinaryImport> &Imports() const noexcept { return m_imports; }
	[[nodiscard]] const std::vector<BinaryExport> &Exports() const noexcept { return m_exports; }
	[[nodiscard]] const std::vector<BinaryDependency> &Dependencies() const noexcept { return m_dependencies; }
	[[nodiscard]] const std::vector<BinaryNote> &Notes() const noexcept { return m_notes; }
	[[nodiscard]] const std::vector<BinaryEntity> &Entities() const noexcept { return m_entities; }
	[[nodiscard]] const std::vector<BinaryMetadata> &Metadata() const noexcept { return m_metadata; }
	[[nodiscard]] const std::vector<std::string> &Warnings() const noexcept { return m_warnings; }
	[[nodiscard]] const SecurityReport &Security() const noexcept { return m_security; }
	[[nodiscard]] bool Stripped() const noexcept { return m_stripped; }
	[[nodiscard]] bool StaticLinked() const noexcept { return m_static; }
	[[nodiscard]] const std::string &Interpreter() const noexcept { return m_interpreter; }
	[[nodiscard]] double Entropy() const noexcept { return m_entropy; }
	[[nodiscard]] const BinaryHashes &Hashes() const noexcept { return m_hashes; }

	/// Section par nom (ou nullptr).
	[[nodiscard]] const BinarySection *FindSection(std::string_view name) const;
	/// Première métadonnée de ce groupe et cette clé (ou nullptr).
	[[nodiscard]] const BinaryMetadata *FindMetadata(std::string_view group, std::string_view key) const;
	/// Valeur d'une métadonnée, ou chaîne vide.
	[[nodiscard]] std::string MetadataValue(std::string_view group, std::string_view key) const;
	/// Toutes les métadonnées d'un groupe.
	[[nodiscard]] std::vector<BinaryMetadata> MetadataGroup(std::string_view group) const;
	/// Entités d'un certain type (`kind` vide = toutes).
	[[nodiscard]] std::vector<const BinaryEntity *> EntitiesOfKind(std::string_view kind) const;

	/// Octets d'une section (vide si absente ou sans contenu fichier).
	[[nodiscard]] std::string_view Bytes(const BinarySection &section) const;
	/// Octets du fichier à un offset (borné).
	[[nodiscard]] std::string_view BytesAt(uint64_t offset, size_t max = SIZE_MAX) const;
	/// Traduit une adresse virtuelle en offset fichier.
	[[nodiscard]] bool AddressToOffset(uint64_t address, uint64_t &offset) const;
	/// Traduit un offset fichier en adresse virtuelle (0 si non mappé).
	[[nodiscard]] uint64_t OffsetToAddress(uint64_t offset) const;
	/// Lit une chaîne C à un offset (bornée).
	[[nodiscard]] std::string ReadCString(uint64_t offset, size_t max = 4096) const;
	/// Chaînes ASCII (et UTF-16LE) des sections / du fichier, dédupliquées par offset.
	[[nodiscard]] std::vector<StringRef> Strings(size_t minLength = 4, size_t maxStrings = 100000) const;

	// Mutateurs de construction (utilisés par les parseurs internes et les tests).
	void SetFormat(BinaryFormat format, std::string detail = {});
	void SetArchitecture(Arch arch, std::string name = {});
	void SetBits(unsigned bits, bool littleEndian);
	void SetEntryPoint(uint64_t entry) { m_entry = entry; }
	void SetBaseAddress(uint64_t base) { m_base = base; }
	void SetImageSize(uint64_t size) { m_imageSize = size; }
	void SetPath(std::string path) { m_path = std::move(path); }
	void SetInterpreter(std::string interpreter) { m_interpreter = std::move(interpreter); }
	void SetSecurity(SecurityReport security) { m_security = std::move(security); }
	void SetStripped(bool stripped) { m_stripped = stripped; }
	void SetStatic(bool isStatic) { m_static = isStatic; }
	void SetFat(bool fat) { m_fat = fat; }
	void SetRaw(std::vector<uint8_t> raw) { m_raw = std::move(raw); }
	void AddSection(BinarySection section);
	void AddSegment(BinarySegment segment);
	void AddSymbol(BinarySymbol symbol);
	void AddImport(BinaryImport import);
	void AddExport(BinaryExport exp);
	void AddDependency(BinaryDependency dependency);
	void AddNote(BinaryNote note);
	void AddEntity(BinaryEntity entity);
	void SetMetadata(std::string group, std::string key, std::string value);
	void AddWarning(std::string warning);
	void Finalize();

private:
	std::vector<uint8_t> m_raw;
	std::string m_path;
	BinaryFormat m_format = BinaryFormat::Unknown;
	std::string m_formatDetail;
	Arch m_arch = Arch::Unknown;
	std::string m_archName;
	unsigned m_bits = 0;
	bool m_littleEndian = true;
	bool m_fat = false;
	uint64_t m_entry = 0;
	uint64_t m_base = 0;
	uint64_t m_imageSize = 0;
	std::string m_interpreter;
	bool m_stripped = false;
	bool m_static = false;
	std::vector<BinarySection> m_sections;
	std::vector<BinarySegment> m_segments;
	std::vector<BinarySymbol> m_symbols;
	std::vector<BinaryImport> m_imports;
	std::vector<BinaryExport> m_exports;
	std::vector<BinaryDependency> m_dependencies;
	std::vector<BinaryNote> m_notes;
	std::vector<BinaryEntity> m_entities;
	std::vector<BinaryMetadata> m_metadata;
	std::vector<std::string> m_warnings;
	SecurityReport m_security;
	double m_entropy = 0.0;
	BinaryHashes m_hashes;
};

} // namespace rea
