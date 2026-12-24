#pragma once
/**
 * @file obj_loader.hpp
 * @brief Chargement des modèles Wavefront `.obj` + `.mtl` du remake.
 *
 * Les modèles sont générés par `tools/gen_models.py` : faces triangulées ou
 * quadrilatères, normales par face et matériaux `usemtl` (couleur, métal,
 * rugosité, émission, transparence). Le chargeur fusionne les faces par
 * matériau : un modèle de personnage tient en une dizaine d'appels de dessin.
 */
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <math/math.hpp>
#include <sdl3/render/mesh3d.hpp>
#include <sdl3/render/scene3d.hpp>

namespace asterix {

struct ObjMaterialDef {
	math::FVector3 color{0.8f, 0.8f, 0.8f}; ///< sRGB 0..1 (converti en linéaire)
	float metallic = 0.f;
	float roughness = 0.55f;
	float opacity = 1.f;
	math::FVector3 emissive{};
};

using MaterialTable = std::unordered_map<std::string, ObjMaterialDef>;

struct ModelPart {
	sdl3::MeshData mesh;
	sdl3::Material material;
};

struct Model {
	std::string name;
	std::vector<ModelPart> parts;
	math::FAABB bounds{};
	[[nodiscard]] size_t TriangleCount() const noexcept {
		size_t n = 0;
		for (const ModelPart &p : parts)
			n += p.mesh.TriangleCount();
		return n;
	}
};

/// Lit un fichier `.mtl` (newmtl, Kd, Ks, Ns, d, Ke).
[[nodiscard]] MaterialTable ParseMtl(std::string_view text);

/// Lit un `.obj` et range les faces par matériau. `group`/`o` sont ignorés
/// (les modèles sont dessinés en entier). Faux si le texte est vide ou sans face.
[[nodiscard]] bool ParseObj(std::string_view text, const MaterialTable &materials, Model &out);

/// Charge un fichier `.obj` et son `.mtl` (référencé par `mtllib`).
[[nodiscard]] bool LoadModel(const std::filesystem::path &objPath, Model &out);

/// Bibliothèque des modèles du jeu, indexée par nom de fichier sans extension.
class ModelLibrary {
public:
	/// Charge les modèles demandés depuis `directory` ; les fichiers absents ou
	/// invalides sont signalés et ignorés.
	bool Load(const std::filesystem::path &directory, const std::vector<std::string> &names);
	[[nodiscard]] const Model *Find(std::string_view name) const {
		const auto it = m_models.find(std::string(name));
		return it == m_models.end() ? nullptr : &it->second;
	}
	[[nodiscard]] size_t Count() const noexcept { return m_models.size(); }
	[[nodiscard]] size_t TriangleCount() const noexcept;

private:
	std::unordered_map<std::string, Model> m_models;
};

} // namespace asterix
