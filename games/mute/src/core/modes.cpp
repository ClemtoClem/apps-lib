// Définitions de mute/core/modes.hpp
#include "mute/core/modes.hpp"

#include <algorithm>
#include <cmath>
#include <system_error>

#include <dataio/json.hpp>
#include <dataio/node.hpp>

namespace mute {

namespace {

using dataio::Node;
using dataio::NodePtr;

void Read(const NodePtr &from, const char *key, float &out) {
	if (from && from->IsObject())
		if (const NodePtr n = from->Get(key); n && n->IsNumber())
			out = float(n->AsNumber(double(out)));
}

NodePtr ToJson(const CustomMode &mode) {
	NodePtr root = Node::MakeObject(), rules = Node::MakeObject(), robot = Node::MakeObject(), monsters = Node::MakeObject();
	const auto set = [](const NodePtr &to, const char *key, float v) { to->Set(key, Node::MakeFloat(std::round(double(v) * 1000.0) / 1000.0)); };
	for (size_t i = 0; i < kRules; ++i)
		set(rules, SpecOf(Rule(i)).id, mode.rules.values[i]);
	for (size_t i = 0; i < kRobotTraits; ++i)
		set(robot, ScaleOf(RobotTrait(i)).id, mode.rules.robot[i]);
	for (size_t s = 0; s < kSpecies; ++s) {
		NodePtr chart = Node::MakeObject();
		for (size_t t = 0; t < kMonsterTraits; ++t)
			set(chart, ScaleOf(MonsterTrait(t)).id, mode.rules.monsters[s][t]);
		monsters->Set(SpeciesDef(Species(s)).id, chart);
	}
	root->Set("name", Node::MakeString(mode.name));
	root->Set("rules", rules);
	root->Set("robot", robot);
	root->Set("monsters", monsters);
	return root;
}

CustomMode FromJson(const NodePtr &root) {
	CustomMode mode;
	if (const NodePtr n = root->Get("name"); n && n->IsString())
		mode.name = std::string(n->AsString());
	const NodePtr rules = root->Get("rules"), robot = root->Get("robot"), monsters = root->Get("monsters");
	for (size_t i = 0; i < kRules; ++i)
		Read(rules, SpecOf(Rule(i)).id, mode.rules.values[i]);
	for (size_t i = 0; i < kRobotTraits; ++i)
		Read(robot, ScaleOf(RobotTrait(i)).id, mode.rules.robot[i]);
	if (monsters && monsters->IsObject())
		for (size_t s = 0; s < kSpecies; ++s) {
			const NodePtr chart = monsters->Get(SpeciesDef(Species(s)).id);
			for (size_t t = 0; t < kMonsterTraits; ++t)
				Read(chart, ScaleOf(MonsterTrait(t)).id, mode.rules.monsters[s][t]);
		}
	mode.rules.Snap();
	return mode;
}

} // namespace

std::filesystem::path ModeLibrary::DefaultFile() { return Settings::Folder() / "modes.json"; }

void ModeLibrary::Load() {
	m_modes.clear();
	const auto loaded = dataio::LoadJsonFile(m_file.string());
	if (!loaded || !loaded.Value() || !loaded.Value()->IsObject())
		return;
	const NodePtr list = loaded.Value()->Get("modes");
	if (!list || !list->IsArray())
		return;
	for (size_t i = 0; i < list->Size() && m_modes.size() < kMaxModes; ++i)
		if (const NodePtr n = list->At(i); n && n->IsObject()) {
			CustomMode mode = FromJson(n);
			mode.name = FreeName(mode.name);
			m_modes.push_back(std::move(mode));
		}
}

int ModeLibrary::Find(std::string_view name) const noexcept {
	const auto it = std::ranges::find(m_modes, name, &CustomMode::name);
	return it == m_modes.end() ? -1 : int(it - m_modes.begin());
}

std::string ModeLibrary::FreeName(std::string_view name, int except) const {
	std::string base = CleanModeName(name);
	if (base.empty())
		base = "Mode";
	std::string out = base;
	for (int n = 2;; ++n) {
		const int taken = Find(out);
		if (taken < 0 || taken == except)
			return out;
		const std::string tail = " " + std::to_string(n);
		out = base;
		while (out.size() + tail.size() > kMaxModeName)
			out = CleanModeName(std::string_view(out).substr(0, out.size() - 1));
		out += tail;
	}
}

int ModeLibrary::Put(int index, CustomMode mode) {
	const bool replaces = index >= 0 && size_t(index) < m_modes.size();
	if (!replaces && m_modes.size() >= kMaxModes)
		return -1;
	mode.name = FreeName(mode.name, replaces ? index : -1);
	mode.rules.Snap();
	std::vector<CustomMode> next = m_modes;
	if (replaces)
		next[size_t(index)] = std::move(mode);
	else
		next.push_back(std::move(mode));
	if (!Write(next))
		return -1;
	m_modes = std::move(next);
	return replaces ? index : int(m_modes.size()) - 1;
}

bool ModeLibrary::Remove(int index) {
	if (index < 0 || size_t(index) >= m_modes.size())
		return false;
	std::vector<CustomMode> next = m_modes;
	next.erase(next.begin() + index);
	if (!Write(next))
		return false;
	m_modes = std::move(next);
	return true;
}

bool ModeLibrary::Write(const std::vector<CustomMode> &modes) const {
	if (m_file.empty())
		return true;
	std::error_code ec;
	std::filesystem::create_directories(m_file.parent_path(), ec);
	NodePtr root = Node::MakeObject(), list = Node::MakeArray();
	for (const CustomMode &m : modes)
		list->Push(ToJson(m));
	root->Set("modes", list);
	// Fichier voisin puis renommage : une coupure n'efface pas les modes déjà enregistrés.
	const std::filesystem::path draft = m_file.string() + ".tmp";
	if (!dataio::SaveJsonFile(draft.string(), root, 1))
		return false;
	std::filesystem::rename(draft, m_file, ec);
	return !ec;
}

} // namespace mute
