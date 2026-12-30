// Définitions de mute/app/mode_editor.hpp
#include "mute/app/mode_editor.hpp"

#include <algorithm>

namespace mute {

void ModeEditor::Open(const MissionSetup &mission) {
	if (Dirty())
		return;
	if (mission.difficulty != Difficulty::Custom)
		return Show(int(mission.difficulty));
	const int saved = library.Find(mission.custom.name);
	if (saved >= 0 && library.All()[size_t(saved)] == mission.custom)
		return Show(kPresets + saved);
	m_host = mission.custom;
	Show(kHost);
}

void ModeEditor::Show(int index) {
	const int last = kPresets + int(library.All().size()) - 1;
	m_chosen = index == kHost ? kHost : std::clamp(index, 0, last);
	if (m_chosen == kHost)
		draft = m_host;
	else if (m_chosen < kPresets)
		draft = {{}, RulesOf(Difficulty(m_chosen))};
	else
		draft = library.All()[size_t(m_chosen - kPresets)];
	m_kept = draft;
	++m_version;
}

void ModeEditor::Duplicate(std::string_view name) {
	draft.name = library.FreeName(name);
	m_chosen = kDraft;
	++m_version;
}

bool ModeEditor::Save() {
	if (!Editable())
		return false;
	const int at = library.Put(m_chosen == kDraft ? -1 : m_chosen - kPresets, draft);
	if (at < 0)
		return false;
	Show(kPresets + at);
	return true;
}

bool ModeEditor::Remove() {
	if (m_chosen < kPresets || !library.Remove(m_chosen - kPresets))
		return false;
	Show(library.All().empty() ? int(Difficulty::Standard) : std::max(kPresets, m_chosen - 1));
	return true;
}

void ModeEditor::Revert() {
	Show(m_chosen == kDraft ? int(Difficulty::Standard) : m_chosen);
}

void ModeEditor::Apply(MissionSetup &mission) const {
	const bool preset = m_chosen >= 0 && m_chosen < kPresets;
	mission.difficulty = preset ? Difficulty(m_chosen) : Difficulty::Custom;
	mission.custom = preset ? CustomMode{} : draft;
}

} // namespace mute
