#pragma once
/**
 * @file schema.hpp
 * @brief Schémas des données des plugins (`games/voxelia/schemas/`, `<plugin>/schemas/`) : genres de
 *        définitions, champs typés, contrôles. Le Studio en tire ses listes et ses formulaires ; aucune
 *        interface ici. Écriture des schémas : `schemas/README.md`.
 */
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <dataio/json.hpp>

namespace voxelia::studio {

enum class ValueType : uint8_t {
	Any, Text, LongText, Bool, Int, Float, Choice, Color, Vector, Range, Reference, Tag, Texture, Sound, File, Function, Message, List, Map, Object, OneOf,
};

struct FieldSchema {
	std::string key; // vide : élément de liste, valeur de dictionnaire, variante
	ValueType type = ValueType::Any;
	double min = -1e9, max = 1e9;
	bool whole = false;				 // nombres entiers
	int size = 0;					 // composantes d'un vecteur ; Message : 1 pour un texte de plusieurs lignes
	std::vector<std::string> args;	 // choix, genres désignés, dossier ; couleur : « unit » si de 0 à 1
	std::string fallback;			 // valeur en l'absence de la clé (vide : aucune)
	std::vector<FieldSchema> fields; // Object : champs ; OneOf : variantes ; List et Map : un seul, l'élément

	[[nodiscard]] const FieldSchema *Field(std::string_view name) const noexcept;
	[[nodiscard]] bool Compound() const noexcept { return type == ValueType::Object || type == ValueType::List || type == ValueType::Map; }
};

struct GroupSchema {
	std::string id;
	std::vector<FieldSchema> fields;
};

struct KindSchema {
	std::string id, icon, folder, single, newFile, editor, extends;
	int order = 1000;
	bool recursive = true;
	bool first = false; // une nouvelle définition se place en tête du fichier (l'ordre compte)
	std::vector<std::string> types;
	dataio::NodePtr sample;
	std::vector<GroupSchema> groups;

	/// La définition est-elle de ce genre, d'après sa clé « type » ?
	[[nodiscard]] bool Matches(const dataio::NodePtr &definition) const;
	[[nodiscard]] const FieldSchema *Field(std::string_view name) const noexcept;
};

/// Défaut relevé dans une définition.
struct SchemaIssue {
	std::string path;	 // « behaviors/2/speed »
	std::string message; // message i18n
	bool unknown = false; // clé absente du schéma (signalée, pas fautive)
};

class SchemaRegistry {
public:
	/// Ajoute ou complète un genre. Message i18n en cas de refus.
	[[nodiscard]] std::optional<std::string> Add(const dataio::NodePtr &schema);
	/// Lit tous les `*.json` de `dir` ; les erreurs rejoignent `Errors()`.
	void Load(const std::filesystem::path &dir);
	/// À appeler après les `Load` : applique `extends`, range les genres.
	void Finish();
	[[nodiscard]] const std::vector<KindSchema> &Kinds() const noexcept { return m_kinds; }
	[[nodiscard]] const KindSchema *Find(std::string_view kind) const noexcept;
	[[nodiscard]] const std::vector<std::string> &Errors() const noexcept { return m_errors; }

private:
	std::vector<KindSchema> m_kinds;
	std::vector<std::string> m_errors;
};

/// Champ écrit dans la notation des schémas (« int 0 15 =0 », [..], {..}).
[[nodiscard]] FieldSchema ParseField(std::string_view key, const dataio::NodePtr &spec);
/// Champ deviné d'après une valeur (clé absente du schéma).
[[nodiscard]] FieldSchema InferField(std::string_view key, const dataio::NodePtr &value);
/// La valeur a-t-elle la forme du champ ?
[[nodiscard]] bool Accepts(const FieldSchema &field, const dataio::NodePtr &value);
/// Variante de `field` qui convient à `value` (`field` lui-même si ce n'est pas un `oneOf`).
[[nodiscard]] const FieldSchema &VariantFor(const FieldSchema &field, const dataio::NodePtr &value);
/// Valeur de départ d'un champ qu'on ajoute.
[[nodiscard]] dataio::NodePtr DefaultValue(const FieldSchema &field);
/// Formes fausses, nombres hors bornes, choix inconnus, clés absentes du schéma.
[[nodiscard]] std::vector<SchemaIssue> Validate(const KindSchema &kind, const dataio::NodePtr &definition);

// ── Chemins : « behaviors/2/speed » ──
[[nodiscard]] dataio::NodePtr ValueAt(const dataio::NodePtr &root, std::string_view path);
/// Écrit une valeur ; les objets intermédiaires sont créés.
void SetValueAt(const dataio::NodePtr &root, std::string_view path, dataio::NodePtr value);
/// Retire une clé ou un élément ; les objets devenus vides partent avec.
void RemoveAt(const dataio::NodePtr &root, std::string_view path);
/// Remplace un élément de liste ou de dictionnaire par lui-même et sa copie, ou le déplace.
void DuplicateAt(const dataio::NodePtr &root, std::string_view path);
void MoveAt(const dataio::NodePtr &root, std::string_view path, int offset);
/// Renomme une clé en gardant sa place. Faux si le nom est déjà pris.
bool RenameAt(const dataio::NodePtr &root, std::string_view path, std::string_view name);
[[nodiscard]] std::string JoinPath(std::string_view base, std::string_view key);

} // namespace voxelia::studio
