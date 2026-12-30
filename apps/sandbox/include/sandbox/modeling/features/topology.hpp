#pragma once
/**
 * @file topology.hpp
 * @brief Noms persistants des faces et références d'arêtes d'un corps paramétrique.
 *
 * Une reconstruction renumérote tout : un `EdgeId` ne survit pas à un changement de cote. Chaque
 * face d'un corps porte donc un NOM (`Face::tag`) qui décrit d'où elle vient, pas où elle est :
 *
 *   feature créatrice · rôle (départ, arrivée, flanc, congé, coin) · courbe d'esquisse · rang
 *
 * et une arête se désigne par les noms de ses DEUX faces (`EdgeName`). Tant que les deux faces
 * existent et se touchent encore, la référence se résout, quelles que soient les dimensions.
 * Sinon c'est une erreur explicite : jamais de « l'arête la plus proche fera l'affaire ».
 */
#include <span>
#include <string_view>
#include <vector>

#include <sandbox/modeling/model.hpp>

namespace modeling::features {

/// Rôle d'une face dans la feature qui l'a créée.
enum class FaceRole : uint8_t {
	None,
	StartCap, ///< face dans le plan de l'esquisse (ou section de départ d'une révolution)
	EndCap,	  ///< face opposée
	Side,	  ///< flanc balayé par une courbe de l'esquisse
	Blend,	  ///< facette d'un congé ou d'un chanfrein
	Corner,	  ///< raccord de plusieurs congés à un sommet
};

struct FaceName {
	uint32_t feature = 0; ///< feature créatrice (0 : face sans nom)
	FaceRole role = FaceRole::None;
	uint32_t source = 0;  ///< courbe d'esquisse (flanc), rang de l'arête (congé)
	uint32_t ordinal = 0; ///< rang de la face parmi celles de la même source
	[[nodiscard]] bool operator==(const FaceName &) const = default;
};

/// Compacte un nom dans `Face::tag` (15 bits de feature, 8 de rôle, 24 de source, 16 de rang).
[[nodiscard]] uint64_t PackFaceName(const FaceName &name) noexcept;
[[nodiscard]] FaceName UnpackFaceName(uint64_t tag) noexcept;
/// Forme écrite dans les fichiers : « 1.side.3.0 ».
[[nodiscard]] String FormatFaceName(uint64_t tag);
[[nodiscard]] Option<uint64_t> ParseFaceName(std::string_view text);

/// Arête désignée par les noms de ses deux faces (`a` ≤ `b`).
struct EdgeName {
	uint64_t a = 0, b = 0;
	[[nodiscard]] auto operator<=>(const EdgeName &) const = default;
};
/// « 1.side.3.0|1.end.0.0 »
[[nodiscard]] String FormatEdgeName(const EdgeName &name);
[[nodiscard]] Option<EdgeName> ParseEdgeName(std::string_view text);

/// Nom d'une arête du modèle ; NONE si elle ne borde pas exactement deux faces nommées.
[[nodiscard]] Option<EdgeName> NameOfEdge(const Model &model, EdgeId edge);

/// Références d'une sélection, prêtes à être gardées par une feature : une seule par chaîne
/// d'arêtes tangentes (le tour d'un cercle = une référence), triées et sans doublon.
[[nodiscard]] Result<std::vector<EdgeName>, String> NameEdges(const Model &model, std::span<const EdgeId> edges);

/// Arêtes désignées par les références. Une arête coupée en plusieurs morceaux alignés les rend
/// tous ; une référence introuvable ou ambiguë (morceaux non alignés) est une erreur.
[[nodiscard]] Result<std::vector<EdgeId>, String> ResolveEdges(const Model &model, std::span<const EdgeName> names);

/// Adoucit les arêtes entre deux facettes d'une même surface courbe (flanc d'un cercle, congé),
/// que les booléens ne conservent pas.
void SoftenCurvedFaces(Model &model);

} // namespace modeling::features
