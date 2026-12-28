#pragma once
// Voxelia Studio — outils propres à certains genres de définitions : nature d'un bloc, grille d'une structure.
// Aucune interface ici ; les champs eux-mêmes viennent des schémas (schema.hpp).
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <dataio/json.hpp>

namespace voxelia::studio {

/// Nature physique d'un bloc : réglage groupé de plusieurs champs.
enum class BlockNature : uint8_t { Solid, Decor, Liquid, Falling, Light, Slippery };
void ApplyNature(const dataio::NodePtr &block, BlockNature nature);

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

} // namespace voxelia::studio
