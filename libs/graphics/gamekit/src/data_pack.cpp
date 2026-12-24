// Data pack JSON : arbre conservé tel quel, accesseurs de sections.
#include "gamekit/data_pack.hpp"

#include <utility>

#include <dataio/json.hpp>

namespace gamekit {

DataPack DataPack::Defaults() {
	dataio::NodePtr root = dataio::Node::MakeObject();

	dataio::NodePtr meta = dataio::Node::MakeObject();
	meta->Set("game", dataio::Node::MakeString("demo"));
	meta->Set("version", dataio::Node::MakeInt(1));
	meta->Set("source", dataio::Node::MakeString("default"));
	root->Set("meta", std::move(meta));

	for (const char *section : {"currencies", "stages", "enemies", "upgrades", "shop", "ads"})
		root->Set(section, dataio::Node::MakeArray());
	return DataPack(std::move(root));
}

Result<DataPack, String> DataPack::Load(const std::filesystem::path &path) {
	auto loaded = dataio::LoadJsonFile(path.string());
	if (!loaded)
		return Err(String::Format("{}: {}", path.string(), loaded.Error().Format()));
	dataio::NodePtr root = std::move(loaded.Value());
	if (!root || !root->IsObject())
		return Err(String::Format("{}: la racine du data pack doit être un objet JSON", path.string()));
	return Ok(DataPack(std::move(root)));
}

Result<DataPack, String> DataPack::Parse(StringView json) {
	auto parsed = dataio::ParseJson(json);
	if (!parsed)
		return Err(String::Format("data pack: {}", parsed.Error().Format()));
	dataio::NodePtr root = std::move(parsed.Value());
	if (!root || !root->IsObject())
		return Err(String("data pack: la racine doit être un objet JSON"));
	return Ok(DataPack(std::move(root)));
}

dataio::NodePtr DataPack::Section(StringView name) const { return (*m_root)[name]; }

bool DataPack::Has(StringView name) const { return m_root->Has(String(name)); }

std::vector<dataio::NodePtr> DataPack::List(StringView section) const {
	const dataio::NodePtr node = Section(section);
	return node && node->IsArray() ? node->AsArray() : std::vector<dataio::NodePtr>{};
}

dataio::NodePtr DataPack::Find(StringView section, StringView id) const {
	for (const dataio::NodePtr &item : List(section))
		if ((*item)["id"]->AsString() == id)
			return item;
	return dataio::Node::MakeNone();
}

} // namespace gamekit
