#pragma once
// Voxelia Studio — éditeur de contenu : blocs (aspect, physique, liquide), biomes (climat, relief, sols,
// végétation, couleurs) et structures (couches peintes case par case).
//
//  - Liste des définitions des mods, lue en arrière-plan ; recherche ; création dans le mod choisi.
//  - Interface retenue : les champs sont liés au JSON, l'arbre n'est reconstruit qu'au changement de structure.
//  - Enregistrement : seule la définition modifiée est remplacée dans son fichier ; un nom ou une description
//    traduits sont aussi mis à jour dans le catalogue i18n du mod. Le jeu recharge à chaud.
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include <ui/ui.hpp>

#include "voxelia/app/app.hpp"
#include "voxelia/studio/content_model.hpp"

namespace voxelia::studio {

class ContentEditor {
public:
	explicit ContentEditor(App &app);
	~ContentEditor();

	void Present(ui::Ui &ui, const sdl3::FRect &r, float dt);
	/// Ouvre une définition (« core:stone ») ; vrai si le catalogue la contient (sinon : à la fin de sa lecture).
	void Open(ContentKind kind, std::string id);
	/// Fichiers des mods changés : relit le catalogue (les modifications en cours sont gardées).
	void Reload();
	void Save();
	void Undo();
	/// Dernier clic dans le panneau : Ctrl+S et Ctrl+Z s'y appliquent.
	[[nodiscard]] bool Focused() const noexcept;
	void SetFocused(bool focused) noexcept;
	[[nodiscard]] std::string TakeStatus();
	/// Fichier JSON à montrer dans l'éditeur de code, avec sa ligne (à partir de 1).
	[[nodiscard]] std::optional<std::pair<std::filesystem::path, int>> TakeOpenFile();

	struct Impl;

private:
	std::unique_ptr<Impl> m_impl;
};

} // namespace voxelia::studio
