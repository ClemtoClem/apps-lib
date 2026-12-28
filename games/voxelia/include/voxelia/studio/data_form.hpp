#pragma once
/**
 * @file data_form.hpp
 * @brief Formulaire tiré d'un schéma : tous les champs d'une définition, à toute profondeur. Une clé sans
 *        schéma reste modifiable ; chaque champ choisit son contrôle d'après son type.
 */
#include <map>
#include <set>
#include <string>
#include <string_view>

#include <ui/form.hpp>

#include "voxelia/studio/data_store.hpp"

namespace voxelia::studio {

class Workbench;

class DataForm {
public:
	DataForm(Workbench &bench, DataStore &store) : m_bench(bench), m_store(store) {}

	/// Tous les groupes de la définition ; `filter` : seulement les champs dont le nom le contient.
	void Describe(ui::Form &f, DataDocument &doc, const KindSchema &kind, std::string_view filter);
	/// Texte JSON de la définition dans l'éditeur de code, vérifié à chaque frappe ; prend la place restante.
	void DescribeJson(ui::Form &f, DataDocument &doc);
	/// Autre document : oublie les saisies en cours et les listes dépliées.
	void Reset();
	/// Déplie les objets qui mènent à ce champ.
	void Reveal(std::string_view path);

	/// Nom affiché d'un champ : clé i18n du schéma, sinon la clé elle-même mise en mots.
	[[nodiscard]] static std::string Label(std::string_view kind, std::string_view path);
	[[nodiscard]] static std::string Help(std::string_view kind, std::string_view path);

private:
	struct Raw { // saisie qui n'est pas encore valable
		std::string text;
		uint64_t version = 0; // version du document d'où vient le texte
		bool wrong = false;
		bool tall = false; // assez long pour l'éditeur de code
		int errorLine = 0; // à partir de 1 ; 0 : aucune
		std::string error; // ce qui empêche de lire le texte
	};
	void Fields(ui::Form &f, const std::string &base, const std::vector<FieldSchema> &fields, const dataio::NodePtr &at);
	void Field(ui::Form &f, const std::string &path, const FieldSchema &declared, std::string_view label);
	/// Contrôle d'une valeur simple, sur la ligne en cours.
	void Scalar(ui::Form &f, const std::string &path, const FieldSchema &field, const dataio::NodePtr &value, std::string_view label);
	void Named(ui::Form &f, const std::string &path, const FieldSchema &field, const dataio::NodePtr &value);
	/// Texte visible : on lit et on écrit la traduction, le JSON ne contient que la clé.
	void Message(ui::Form &f, const std::string &path, const FieldSchema &field, const dataio::NodePtr &value, std::string_view label);
	void Json(ui::Form &f, const std::string &path, const dataio::NodePtr &value, std::string_view label);
	void Compound(ui::Form &f, const std::string &path, const FieldSchema &field, const dataio::NodePtr &value, std::string_view label);
	void Elements(ui::Form &f, const std::string &path, const FieldSchema &field, const dataio::NodePtr &value);
	void Picker(ui::Form &f, const std::string &path, const FieldSchema &field);
	void ElementMenu(ui::Form &f, const std::string &path, bool list, size_t index, size_t count);
	[[nodiscard]] bool Matches(std::string_view path, const FieldSchema &field) const;
	[[nodiscard]] bool Open(const std::string &path, bool initially) const;
	void Toggle(const std::string &path, bool open);
	void Set(const std::string &path, dataio::NodePtr value);
	void Remove(const std::string &path);

	Workbench &m_bench;
	DataStore &m_store;
	DataDocument *m_doc = nullptr;
	std::string m_kind, m_filter;
	std::map<std::string, bool, std::less<>> m_open;
	std::map<std::string, Raw, std::less<>> m_raw;
	std::string m_picker, m_search, m_picked;
	bool m_hasPick = false;
};

} // namespace voxelia::studio
