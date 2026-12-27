#pragma once
// Voxelia Studio — modèle de l'éditeur de contenu : champs d'un bloc ou d'un biome, grille d'une structure.
// Aucune interface ici : lecture et écriture du JSON des mods.
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <dataio/json.hpp>

namespace voxelia::studio {

enum class ContentKind : uint8_t { Block, Biome, Structure };

enum class FieldType : uint8_t { Text, Number, Bool, Choice, Color, List }; // List : textes séparés par des virgules
struct FieldSpec {
	std::string_view path;	  // « physics.surface.slipperiness »
	std::string_view group;	  // clé i18n du groupe
	std::string_view label;	  // clé i18n ; description facultative : « <label>.help »
	FieldType type = FieldType::Text;
	double min = 0, max = 1, step = 0.05, fallback = 0; // nombres (`fallback` : valeur du moteur si absent)
	std::string_view choices; // Choice : valeurs séparées par des virgules, la première est le défaut
};
[[nodiscard]] std::span<const FieldSpec> FieldsOf(ContentKind kind) noexcept;

/// Lit ou écrit un champ par chemin pointé ; l'écriture crée les objets intermédiaires.
[[nodiscard]] dataio::NodePtr GetField(const dataio::NodePtr &root, std::string_view path);
void SetField(const dataio::NodePtr &root, std::string_view path, dataio::NodePtr value);
/// Copie indépendante (l'annulation garde des versions entières).
[[nodiscard]] dataio::NodePtr CloneNode(const dataio::NodePtr &node);

/// Nature physique d'un bloc : réglage groupé de plusieurs champs.
enum class BlockNature : uint8_t { Solid, Decor, Liquid, Falling, Light, Slippery };
void ApplyNature(const dataio::NodePtr &block, BlockNature nature);

/// Définition de départ.
[[nodiscard]] dataio::NodePtr NewDefinition(ContentKind kind, std::string_view id);

/// Structure en grille : `y` monte (les couches du JSON descendent).
struct StructureGrid {
	int width = 1, height = 1, depth = 1; // x, y, z
	std::vector<char> cells;			  // ' ' : vide
	std::map<char, std::string> palette;
	std::array<int, 3> anchor{};

	[[nodiscard]] char At(int x, int y, int z) const noexcept { return cells[Index(x, y, z)]; }
	void Set(int x, int y, int z, char c) noexcept { cells[Index(x, y, z)] = c; }
	[[nodiscard]] bool Contains(int x, int y, int z) const noexcept { return x >= 0 && y >= 0 && z >= 0 && x < width && y < height && z < depth; }
	/// Change les dimensions ; le contenu commun reste en place.
	void Resize(int w, int h, int d);
	/// Lettre de `block` dans la palette (ajoutée si besoin) ; 0 : palette pleine.
	char LetterOf(std::string_view block);
	[[nodiscard]] static std::optional<StructureGrid> FromJson(const dataio::NodePtr &def);
	void ToJson(const dataio::NodePtr &def) const;

private:
	[[nodiscard]] size_t Index(int x, int y, int z) const noexcept { return (size_t(y) * size_t(depth) + size_t(z)) * size_t(width) + size_t(x); }
};

/// Remplace la valeur de `key` dans le texte d'un catalogue i18n, sans toucher au reste ; nul si la clé n'y est pas.
[[nodiscard]] std::optional<std::string> ReplaceCatalogText(std::string_view json, std::string_view key, std::string_view value);

/// Ajoute en tête de biome_rules.json (essayée d'abord) une règle qui place `biome` dans les plaines tempérées ;
/// texte vide : nouveau fichier. Nul si le fichier n'est pas une liste.
[[nodiscard]] std::optional<std::string> InsertBiomeRule(std::string text, std::string_view biome);

} // namespace voxelia::studio
