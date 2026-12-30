#pragma once
/**
 * @file model_library.hpp
 * @brief Modèles de MUTE exportés par Sandbox (`assets/models/<jeu>.gltf` et son index `.json`).
 *
 * Les nœuds s'appellent `Modèle[.partie].Matière`. Une partie a un pivot : c'est autour de lui que
 * l'animation la tourne. Les normales sont recalculées ici : lissées sous 50°, franches au-delà.
 */
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <sdl3/render/renderer3d.hpp>

namespace mute {

struct ModelMesh {
	sdl3::MeshId mesh = 0;
	sdl3::Material material;
	bool accent = false; ///< teintée à la couleur du joueur
	bool glow = false;	 ///< s'éteint avec la machine ou la lampe
	uint32_t index = 0;	 ///< rang unique dans la bibliothèque (regroupement des instances)
};

struct ModelPart {
	std::string name;
	math::FVector3 pivot{};
	std::vector<ModelMesh> meshes; ///< sommets relatifs au pivot
};

struct Model {
	std::string name;
	math::FAABB box{};
	std::vector<ModelPart> parts;
};

class ModelLibrary {
public:
	/// Ajoute les modèles de `assets/models/<set>.gltf` ; vide en cas de succès, sinon le message.
	[[nodiscard]] std::string Load(sdl3::Renderer3D &renderer, std::string_view set);
	[[nodiscard]] const Model *Find(std::string_view name) const;
	[[nodiscard]] uint32_t MeshCount() const noexcept { return m_meshes; }
	[[nodiscard]] size_t ModelCount() const noexcept { return m_models.size(); }

private:
	[[nodiscard]] sdl3::TextureId Texture(sdl3::Renderer3D &renderer, const std::string &path);

	std::map<std::string, Model, std::less<>> m_models;
	std::map<std::string, sdl3::TextureId> m_textures; ///< les jeux partagent leurs images
	uint32_t m_meshes = 0;
};

/// Normales lissées entre faces voisines faisant moins de `degrees` ; les sommets sont dédoublés aux
/// arêtes franches.
void SmoothNormals(sdl3::MeshData &mesh, float degrees);

} // namespace mute
