#pragma once
/// @file registry.hpp — Registre des types d'effets et d'instruments, commun aux deux familles.
#include <algorithm>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#include "audio/node.hpp"
#include "audio/sample.hpp"

namespace audio {

/// Copie d'une fiche qui possède tous ses textes ; ni déplacée ni modifiée.
class OwnedInfo {
public:
	explicit OwnedInfo(const NodeInfo &from) {
		m_info.id = Keep(from.id);
		m_info.category = Keep(from.category);
		m_info.samples = from.samples;
		for (ParamInfo p : from.params) {
			p.id = Keep(p.id);
			p.group = Keep(p.group);
			std::vector<std::string_view> &choices = m_choices.emplace_back();
			for (const std::string_view c : p.choices)
				choices.push_back(Keep(c));
			p.choices = choices;
			m_params.push_back(p);
		}
		for (OutputInfo o : from.outputs) {
			o.id = Keep(o.id);
			m_outputs.push_back(o);
		}
		m_info.params = m_params;
		m_info.outputs = m_outputs;
	}
	OwnedInfo(const OwnedInfo &) = delete;
	OwnedInfo &operator=(const OwnedInfo &) = delete;
	[[nodiscard]] const NodeInfo &Get() const noexcept { return m_info; }

	/// Mêmes réglages, mêmes mesures : les valeurs d'un projet restent alignées.
	[[nodiscard]] bool Matches(const NodeInfo &o) const noexcept {
		return m_info.category == o.category && m_info.samples == o.samples &&
			   std::ranges::equal(m_info.params, o.params,
								  [](const ParamInfo &a, const ParamInfo &b) {
									  return a.id == b.id && a.min == b.min && a.max == b.max && a.def == b.def && a.scale == b.scale && a.unit == b.unit && a.group == b.group &&
											 std::ranges::equal(a.choices, b.choices);
								  }) &&
			   std::ranges::equal(m_info.outputs, o.outputs, [](const OutputInfo &a, const OutputInfo &b) {
				   return a.id == b.id && a.view == b.view && a.min == b.min && a.max == b.max && a.unit == b.unit && a.size == b.size;
			   });
	}

private:
	std::string_view Keep(std::string_view text) { return text.empty() ? std::string_view() : std::string_view(m_texts.emplace_back(text)); }
	std::deque<std::string> m_texts;
	std::deque<std::vector<std::string_view>> m_choices;
	std::vector<ParamInfo> m_params;
	std::vector<OutputInfo> m_outputs;
	NodeInfo m_info;
};

/// `Kind` : énumération dont les valeurs sont des rangs du registre. `Factory` vide : type absent.
template <typename Kind, typename Factory> class Registry {
public:
	Kind Register(const NodeInfo &info, Factory factory) {
		std::unique_lock lock(m_mutex);
		const size_t old = Search(info.id);
		if (old < m_entries.size() && (!factory || m_entries[old].info.Matches(info))) {
			m_entries[old].factory = std::move(factory);
			++m_entries[old].generation;
			return Kind(old);
		}
		const size_t index = m_entries.size();
		m_entries.emplace_back(info, std::move(factory));
		if (old < index)
			m_entries[old].next = index;
		return Kind(index);
	}
	[[nodiscard]] bool Find(std::string_view id, Kind &out) const {
		std::shared_lock lock(m_mutex);
		const size_t i = Search(id);
		if (i == m_entries.size())
			return false;
		out = Kind(i);
		return true;
	}
	[[nodiscard]] NodeInfo Info(Kind kind) const {
		std::shared_lock lock(m_mutex);
		const Entry &e = At(kind);
		NodeInfo info = e.info.Get();
		info.available = bool(e.factory);
		info.generation = e.generation;
		return info;
	}
	[[nodiscard]] Factory Make(Kind kind) const {
		std::shared_lock lock(m_mutex);
		return At(kind).factory;
	}
	[[nodiscard]] Kind Current(Kind kind) const {
		std::shared_lock lock(m_mutex);
		size_t i = std::min(size_t(kind), m_entries.size() - 1);
		while (m_entries[i].next != 0)
			i = m_entries[i].next;
		return Kind(i);
	}
	[[nodiscard]] std::vector<Kind> All() const {
		std::shared_lock lock(m_mutex);
		std::vector<Kind> out;
		for (size_t i = 0; i < m_entries.size(); ++i)
			if (m_entries[i].next == 0)
				out.push_back(Kind(i));
		return out;
	}

private:
	struct Entry {
		Entry(const NodeInfo &i, Factory f) : info(i), factory(std::move(f)) {}
		OwnedInfo info;
		Factory factory;
		uint32_t generation = 0;
		size_t next = 0; ///< version qui la remplace (0 : aucune, le premier type est natif)
	};
	/// Version courante du type `id` ; `size()` s'il est inconnu.
	[[nodiscard]] size_t Search(std::string_view id) const {
		for (size_t i = 0; i < m_entries.size(); ++i)
			if (m_entries[i].next == 0 && m_entries[i].info.Get().id == id)
				return i;
		return m_entries.size();
	}
	[[nodiscard]] const Entry &At(Kind kind) const { return m_entries[size_t(kind) < m_entries.size() ? size_t(kind) : 0]; }

	mutable std::shared_mutex m_mutex;
	std::deque<Entry> m_entries; ///< jamais raccourcie : fiches à adresse fixe
};

} // namespace audio
