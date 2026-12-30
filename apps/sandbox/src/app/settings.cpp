// Réglages généraux persistés du sandbox, au format INI (dataio::IniDocument) dans le dossier de
// configuration (« ~/.config/apps-lib/sandbox/settings.ini ») : fractionnement des fichiers
// volumineux, disposition de l'interface, raccourcis clavier. L'ancien fichier TOML du dossier
// des données est relu tant que le fichier INI n'existe pas (il n'est ni modifié ni supprimé).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include <dataio/documents/ini.hpp>
#include <dataio/documents/toml.hpp>
#include <sdl3/io/filesystem.hpp>

#include "sandbox/app/sandbox_app.hpp"

namespace sandbox {

namespace {

namespace fs = std::filesystem;

fs::path SettingsFile() { return fs::path(sdl3::filesystem::AppConfigFile("sandbox", "settings.ini").c_str()); }
fs::path LegacySettingsFile() { return fs::path(sdl3::filesystem::AppDataDir("sandbox").c_str()) / "settings.toml"; }

} // namespace

void SandboxApp::LoadSettings() {
	dataio::IniDocument ini;
	dataio::TomlDocument legacy;
	std::error_code ec;
	dataio::Document *doc = &ini;
	if (!fs::exists(SettingsFile(), ec) && fs::exists(LegacySettingsFile(), ec))
		doc = &legacy; // réglages d'une version précédente : réécrits en INI à la fermeture
	if (doc->DecodeFile(String((doc == &ini ? SettingsFile() : LegacySettingsFile()).string())).IsSome())
		return; // absent ou illisible : réglages par défaut
	const dataio::NodePtr root = doc->GetRoot();
	if (!root || !root->IsObject())
		return;
	m_language = std::string((*root)["language"]->AsString());
	// Fractionnement automatique des fichiers volumineux.
	m_splitFiles = (*root)["split_files"]->AsBool(false);
	m_splitMaxMb = uint64_t(std::max<int64_t>(1, (*root)["split_max_mb"]->AsInt(100)));
	// Disposition de l'interface : espaces de travail du dock (workspaces.json, voir `LoadWorkspaces`).
	// Raccourcis clavier : table [keys], « action » = « combinaison ».
	if (const dataio::NodePtr keys = (*root)["keys"]; keys->IsObject())
		for (const auto &[action, chord] : keys->AsObject()) {
			// INI auto-typé : une touche seule (« 1 ») est relue comme un entier.
			const std::string text = chord->IsString() ? std::string(chord->AsString()) : chord->IsInt() ? std::to_string(chord->AsInt()) : std::string();
			if (const auto parsed = ui::KeyChord::FromString(text))
				(void)m_keys.Set(CurrentActionId(action.c_str()), *parsed); // identifiants français des versions précédentes
		}
}

void SandboxApp::SaveSettings() {
	CaptureLayout(); // lit les ratios actuels des séparateurs avant d'écrire
	dataio::NodePtr root = dataio::Node::MakeObject();
	if (!m_language.empty())
		root->Set("language", dataio::Node::MakeString(String(m_language.c_str())));
	root->Set("split_files", dataio::Node::MakeBool(m_splitFiles));
	root->Set("split_max_mb", dataio::Node::MakeInt(int64_t(m_splitMaxMb)));
	// Disposition du dock : enregistrée à part (`CaptureLayout` → workspaces.json).
	dataio::NodePtr keys = dataio::Node::MakeObject();
	for (const ui::KeyMap::Binding &b : m_keys.Bindings())
		if (b.chord != b.defaultChord) // seules les combinaisons modifiées sont écrites
			keys->Set(String(b.action), dataio::Node::MakeString(String(b.chord.ToString())));
	root->Set("keys", std::move(keys));
	dataio::IniDocument doc;
	doc.SetRoot(std::move(root));
	(void)doc.EncodeFile(String(SettingsFile().string()));
}

dataio::FileOptions SandboxApp::SplitOptions() const noexcept {
	dataio::FileOptions o;
	o.split = m_splitFiles;
	o.maxSize = std::max<uint64_t>(1, m_splitMaxMb) * 1024 * 1024;
	return o;
}

} // namespace sandbox
