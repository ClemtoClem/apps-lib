// Voxelia — registre des fonctionnalités du jeu (déclarées par les plugins, réglables par monde).
#include "voxelia/core/features.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include <i18n/i18n.hpp>

namespace voxelia {

namespace {

bool SameValue(const dataio::NodePtr &a, const dataio::NodePtr &b) {
	if (!a || !b)
		return !a && !b;
	if (a->IsNumber() && b->IsNumber())
		return std::fabs(a->AsNumber() - b->AsNumber()) < 1e-9;
	if (a->IsBool() && b->IsBool())
		return a->AsBool() == b->AsBool();
	if (a->IsString() && b->IsString())
		return std::string_view(a->AsString()) == std::string_view(b->AsString());
	return false;
}

dataio::NodePtr Copy(const dataio::NodePtr &v) {
	if (!v)
		return nullptr;
	if (v->IsBool())
		return dataio::Node::MakeBool(v->AsBool());
	if (v->IsInt())
		return dataio::Node::MakeInt(v->AsInt());
	if (v->IsFloat())
		return dataio::Node::MakeFloat(v->AsNumber());
	if (v->IsString())
		return dataio::Node::MakeString(std::string(v->AsString()));
	return nullptr;
}

/// Paramètre depuis sa déclaration : objet `{value, min, max, step, label, options}` ou valeur nue.
FeatureParam ParseParam(std::string_view key, const dataio::NodePtr &j) {
	FeatureParam p;
	p.key = std::string(key);
	p.label = p.key;
	if (j && j->IsObject()) {
		p.defaultValue = Copy(j->Get("value"));
		if (const auto l = j->Get("label"); l && l->IsString())
			p.label = std::string(l->AsString());
		if (const auto d = j->Get("description"); d && d->IsString())
			p.description = std::string(d->AsString());
		if (const auto v = j->Get("min"); v && v->IsNumber())
			p.min = v->AsNumber();
		if (const auto v = j->Get("max"); v && v->IsNumber())
			p.max = v->AsNumber();
		if (const auto v = j->Get("step"); v && v->IsNumber())
			p.step = std::max(0.0, v->AsNumber());
		if (const auto o = j->Get("options"); o && o->IsArray())
			for (const auto &x : o->AsArray())
				if (x && x->IsString())
					p.options.emplace_back(x->AsString());
	} else {
		p.defaultValue = Copy(j);
	}
	if (!p.defaultValue)
		p.defaultValue = dataio::Node::MakeFloat(0);
	p.value = Copy(p.defaultValue);
	return p;
}

} // namespace

std::string QualifyFeature(std::string_view id, std::string_view plugin) {
	if (id.find(':') != std::string_view::npos || plugin.empty())
		return std::string(id);
	return std::format("{}:{}", plugin, id);
}

bool FeatureParam::Modified() const { return !SameValue(value, defaultValue); }

const FeatureParam *Feature::Param(std::string_view key) const noexcept {
	for (const FeatureParam &p : params)
		if (p.key == key)
			return &p;
	return nullptr;
}

FeatureParam *Feature::Param(std::string_view key) noexcept {
	for (FeatureParam &p : params)
		if (p.key == key)
			return &p;
	return nullptr;
}

bool Feature::Modified() const {
	return enabled != defaultEnabled || std::ranges::any_of(params, [](const FeatureParam &p) { return p.Modified(); });
}

void FeatureRegistry::Clear() {
	// Les surcharges en vigueur sont gardées en attente : un rechargement des plugins les retrouve.
	const dataio::NodePtr overrides = OverridesJson();
	m_features.clear();
	m_index.clear();
	m_pending = overrides;
	++m_revision;
}

Result<std::string, std::string> FeatureRegistry::Declare(const dataio::NodePtr &def, std::string_view plugin) {
	if (!def || !def->IsObject())
		return Err(i18n::Msg("game.feature.error.not_object"));
	const std::string_view rawId = (*def)["id"]->AsString();
	if (rawId.empty())
		return Err(i18n::Msg("game.feature.error.no_id"));
	Feature f;
	f.id = QualifyFeature(rawId, plugin);
	f.plugin = std::string(plugin);
	f.name = std::string((*def)["name"]->AsString(rawId));
	f.description = std::string((*def)["description"]->AsString());
	if (const auto c = def->Get("category"); c && c->IsString())
		f.category = std::string(c->AsString());
	f.defaultEnabled = (*def)["enabled"]->AsBool(true);
	f.enabled = f.defaultEnabled;
	f.hidden = (*def)["hidden"]->AsBool(false);
	if (const auto r = def->Get("requires"); r && r->IsArray())
		for (const auto &x : r->AsArray())
			if (x && x->IsString())
				f.dependencies.push_back(QualifyFeature(x->AsString(), plugin));
	if (const auto ps = def->Get("params"); ps && ps->IsObject())
		for (const auto &[key, j] : ps->AsObject())
			f.params.push_back(ParseParam(std::string_view(key), j));

	if (const auto it = m_index.find(f.id); it != m_index.end()) {
		// Redéclaration (plugin plus tardif, ou rechargement à chaud) : les réglages du joueur restent.
		Feature &old = m_features[it->second];
		if (old.enabled != old.defaultEnabled)
			f.enabled = old.enabled;
		for (FeatureParam &p : f.params)
			if (const FeatureParam *prev = old.Param(p.key); prev && prev->Modified() && prev->value->type == p.defaultValue->type)
				p.value = Copy(prev->value);
		old = std::move(f);
		ApplyPending(old);
		++m_revision;
		return Ok(old.id);
	}
	m_index.emplace(f.id, m_features.size());
	m_features.push_back(std::move(f));
	ApplyPending(m_features.back());
	++m_revision;
	return Ok(m_features.back().id);
}

const Feature *FeatureRegistry::Find(std::string_view id, std::string_view plugin) const {
	if (const auto it = m_index.find(id); it != m_index.end())
		return &m_features[it->second];
	if (id.find(':') == std::string_view::npos) {
		for (std::string_view m : {plugin, std::string_view("vanilla")})
			if (!m.empty())
				if (const auto it = m_index.find(QualifyFeature(id, m)); it != m_index.end())
					return &m_features[it->second];
	}
	return nullptr;
}

Feature *FeatureRegistry::Find(std::string_view id, std::string_view plugin) {
	return const_cast<Feature *>(static_cast<const FeatureRegistry *>(this)->Find(id, plugin));
}

bool FeatureRegistry::Enabled(std::string_view id, bool fallback, std::string_view plugin) const {
	const Feature *f = Find(id, plugin);
	if (!f)
		return fallback;
	if (!f->enabled)
		return false;
	// Dépendances (profondeur bornée : un cycle de déclarations ne boucle pas).
	std::vector<const Feature *> stack{f};
	for (size_t guard = 0; !stack.empty() && guard < 64; ++guard) {
		const Feature *cur = stack.back();
		stack.pop_back();
		for (const std::string &r : cur->dependencies) {
			const Feature *dep = Find(r);
			if (!dep || !dep->enabled)
				return false;
			stack.push_back(dep);
		}
	}
	return true;
}

std::vector<std::string> FeatureRegistry::Blockers(std::string_view id) const {
	std::vector<std::string> out;
	if (const Feature *f = Find(id))
		for (const std::string &r : f->dependencies)
			if (!Enabled(r))
				out.push_back(r);
	return out;
}

bool FeatureRegistry::SetEnabled(std::string_view id, bool on, std::string_view plugin) {
	Feature *f = Find(id, plugin);
	if (!f)
		return false;
	if (f->enabled != on) {
		f->enabled = on;
		++m_revision;
	}
	return true;
}

dataio::NodePtr FeatureRegistry::Param(std::string_view id, std::string_view key, std::string_view plugin) const {
	const Feature *f = Find(id, plugin);
	const FeatureParam *p = f ? f->Param(key) : nullptr;
	return p ? p->value : nullptr;
}

double FeatureRegistry::Number(std::string_view id, std::string_view key, double fallback, std::string_view plugin) const {
	const dataio::NodePtr v = Param(id, key, plugin);
	return v && v->IsNumber() ? v->AsNumber() : fallback;
}

bool FeatureRegistry::Flag(std::string_view id, std::string_view key, bool fallback, std::string_view plugin) const {
	const dataio::NodePtr v = Param(id, key, plugin);
	return v && v->IsBool() ? v->AsBool() : fallback;
}

Result<dataio::NodePtr, std::string> FeatureRegistry::SetParam(std::string_view id, std::string_view key, const dataio::NodePtr &value,
															   std::string_view plugin) {
	Feature *f = Find(id, plugin);
	if (!f)
		return Err(i18n::Msg("game.feature.error.unknown", id));
	FeatureParam *p = f->Param(key);
	if (!p)
		return Err(i18n::Msg("game.feature.error.unknown_param", f->id, key));
	if (!value)
		return Err(i18n::Msg("game.feature.error.missing_value", f->id, key));
	dataio::NodePtr v;
	if (p->defaultValue->IsNumber()) {
		double d = 0;
		if (value->IsNumber())
			d = value->AsNumber();
		else if (value->IsString()) {
			const std::string text(value->AsString());
			char *end = nullptr;
			d = std::strtod(text.c_str(), &end);
			if (end == text.c_str())
				return Err(i18n::Msg("game.feature.error.expected_number", f->id, key));
		} else
			return Err(i18n::Msg("game.feature.error.expected_number", f->id, key));
		if (!std::isfinite(d))
			return Err(i18n::Msg("game.feature.error.invalid_number", f->id, key));
		if (p->step > 0)
			d = std::round(d / p->step) * p->step;
		d = std::clamp(d, p->min, p->max);
		v = p->defaultValue->IsInt() && d == std::floor(d) ? dataio::Node::MakeInt(int64_t(d)) : dataio::Node::MakeFloat(d);
	} else if (p->defaultValue->IsBool()) {
		if (value->IsBool())
			v = dataio::Node::MakeBool(value->AsBool());
		else if (value->IsNumber())
			v = dataio::Node::MakeBool(value->AsNumber() != 0);
		else if (value->IsString()) {
			const std::string_view t = value->AsString();
			if (t == "true" || t == "on" || t == "oui" || t == "1")
				v = dataio::Node::MakeBool(true);
			else if (t == "false" || t == "off" || t == "non" || t == "0")
				v = dataio::Node::MakeBool(false);
			else
				return Err(i18n::Msg("game.feature.error.expected_bool", f->id, key));
		} else
			return Err(i18n::Msg("game.feature.error.expected_bool", f->id, key));
	} else {
		if (!value->IsScalar())
			return Err(i18n::Msg("game.feature.error.expected_text", f->id, key));
		std::string text = value->IsString() ? std::string(value->AsString()) : (value->IsBool() ? (value->AsBool() ? "true" : "false") : std::format("{}", value->AsNumber()));
		if (!p->options.empty() && std::ranges::find(p->options, text) == p->options.end())
			return Err(i18n::Msg("game.feature.error.expected_choice", f->id, key, [&] {
				std::string s;
				for (const std::string &o : p->options)
					s += (s.empty() ? "" : ", ") + o;
				return s;
			}()));
		v = dataio::Node::MakeString(std::move(text));
	}
	if (!SameValue(p->value, v)) {
		p->value = v;
		++m_revision;
	}
	return Ok(p->value);
}

void FeatureRegistry::Reset(std::string_view id) {
	for (Feature &f : m_features) {
		if (!id.empty() && f.id != id && !(id.find(':') == std::string_view::npos && f.id == QualifyFeature(id, "vanilla")))
			continue;
		f.enabled = f.defaultEnabled;
		for (FeatureParam &p : f.params)
			p.value = Copy(p.defaultValue);
	}
	if (id.empty())
		m_pending = nullptr;
	++m_revision;
}

std::vector<std::string> FeatureRegistry::Categories() const {
	std::vector<std::string> out;
	for (const Feature &f : m_features)
		if (!f.hidden && std::ranges::find(out, f.category) == out.end())
			out.push_back(f.category);
	return out;
}

dataio::NodePtr FeatureRegistry::OverridesJson() const {
	dataio::NodePtr root = dataio::Node::MakeObject();
	for (const Feature &f : m_features) {
		if (!f.Modified())
			continue;
		dataio::NodePtr o = dataio::Node::MakeObject();
		if (f.enabled != f.defaultEnabled)
			o->Set("enabled", dataio::Node::MakeBool(f.enabled));
		dataio::NodePtr ps = dataio::Node::MakeObject();
		for (const FeatureParam &p : f.params)
			if (p.Modified())
				ps->Set(p.key, Copy(p.value));
		if (ps->GetSize() > 0)
			o->Set("params", ps);
		root->Set(f.id, o);
	}
	// Surcharges en attente (plugin désactivé) : conservées telles quelles.
	if (m_pending && m_pending->IsObject())
		for (const auto &[id, o] : m_pending->AsObject())
			if (!m_index.contains(std::string_view(id)) && !root->Has(id))
				root->Set(id, o);
	return root;
}

void FeatureRegistry::ApplyOverrides(const dataio::NodePtr &overrides) {
	if (!overrides || !overrides->IsObject())
		return;
	if (!m_pending || !m_pending->IsObject())
		m_pending = dataio::Node::MakeObject();
	for (const auto &[id, o] : overrides->AsObject())
		m_pending->Set(id, o);
	for (Feature &f : m_features)
		ApplyPending(f);
	++m_revision;
}

void FeatureRegistry::ApplyPending(Feature &f) {
	if (!m_pending || !m_pending->IsObject())
		return;
	const dataio::NodePtr o = m_pending->Get(f.id);
	if (!o || !o->IsObject())
		return;
	if (const auto e = o->Get("enabled"); e && e->IsBool())
		f.enabled = e->AsBool();
	if (const auto ps = o->Get("params"); ps && ps->IsObject())
		for (const auto &[key, v] : ps->AsObject())
			(void)SetParam(f.id, std::string_view(key), v);
	m_pending->Remove(f.id);
}

} // namespace voxelia
