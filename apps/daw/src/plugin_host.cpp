// plugin_host.cpp — Hôte des plugins : compilation, chargement, inscription, rechargement à chaud.
#include "daw/plugins/host.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <format>
#include <fstream>
#include <map>

#include <dataio/json.hpp>
#include <i18n/i18n.hpp>
#include <sdl3/io/loadso.hpp>

namespace daw {

namespace fs = std::filesystem;

namespace {

// ── Nœuds : du plugin au moteur ─────────────────────────────────────────────

/// Ce que l'application prête à un nœud du plugin, et le nœud lui-même.
struct Guest {
	plugin::Host host;
	std::vector<float> params;
	std::vector<std::vector<float>> values; ///< mesures
	std::vector<std::span<float>> outputs;
	std::vector<audio::SamplePtr> sounds;
	plugin::Node *node = nullptr;
	void (*destroy)(plugin::Node *) = nullptr;
	std::shared_ptr<std::atomic<uint32_t>> faults;

	Guest() = default;
	Guest(const Guest &) = delete;
	Guest &operator=(const Guest &) = delete;
	~Guest() {
		if (node)
			destroy(node);
	}

	/// Recopie les réglages effectifs, sans les `skip` premiers (ceux de l'application).
	void Load(const audio::ParamSet &set, size_t skip) noexcept {
		for (size_t i = 0; i < params.size(); ++i)
			params[i] = set.Get(i + skip);
	}
	void Publish(audio::OutputSet &set) const noexcept {
		for (size_t i = 0; i < values.size(); ++i)
			set.Write(i, values[i]);
	}
	/// Un signal non fini ou démesuré se propagerait à tout le mixage : silence, et le plugin repart à neuf.
	bool Guard(float *left, float *right, size_t frames) noexcept {
		constexpr float kLimit = 1e4f; // +80 dB
		bool sound = true;
		for (size_t i = 0; i < frames; ++i)
			sound = sound && std::fabs(left[i]) < kLimit && std::fabs(right[i]) < kLimit; // faux aussi pour un NaN
		if (sound)
			return true;
		std::fill_n(left, frames, 0.f);
		std::fill_n(right, frames, 0.f);
		node->Reset();
		faults->fetch_add(1, std::memory_order_relaxed);
		return false;
	}
};

std::unique_ptr<Guest> MakeGuest(const plugin::Type &type, float rate, std::span<const audio::SamplePtr> sounds, std::shared_ptr<std::atomic<uint32_t>> faults) {
	auto g = std::make_unique<Guest>();
	for (const audio::ParamInfo &p : type.params)
		g->params.push_back(p.def);
	for (const audio::OutputInfo &o : type.outputs)
		g->values.emplace_back(std::max<size_t>(o.size, 1), o.min);
	for (std::vector<float> &v : g->values)
		g->outputs.push_back(v);
	g->sounds.assign(sounds.begin(), sounds.end());
	g->sounds.resize(type.sounds);
	g->faults = std::move(faults);
	g->destroy = type.destroy;
	g->host = {.rate = rate, .params = g->params.data(), .outputs = g->outputs, .sounds = g->sounds, .transport = {}};
	g->node = type.effect ? static_cast<plugin::Node *>(type.effect()) : type.instrument();
	g->node->Bind(g->host);
	g->node->Prepare();
	return g;
}

class GuestEffect final : public audio::Effect {
public:
	GuestEffect(audio::EffectKind kind, std::span<const audio::ParamInfo> params, std::span<const audio::OutputInfo> outputs, float rate, std::unique_ptr<Guest> guest)
		: Effect(kind, params, rate, static_cast<plugin::Effect *>(guest->node)->Latency(), outputs), m_guest(std::move(guest)), m_effect(static_cast<plugin::Effect *>(m_guest->node)) {}

protected:
	void Run(float *left, float *right, size_t frames, const audio::Transport &transport) noexcept override {
		m_guest->Load(Params(), kFirstOwn);
		m_guest->host.transport = transport;
		m_effect->Process(left, right, frames);
		(void)m_guest->Guard(left, right, frames);
		m_guest->Publish(*Outputs());
	}
	void Clear() noexcept override {
		if (m_effect)
			m_effect->Reset();
	}

private:
	std::unique_ptr<Guest> m_guest;
	plugin::Effect *m_effect = nullptr;
};

class GuestInstrument final : public audio::Instrument {
public:
	GuestInstrument(audio::InstrumentKind kind, std::span<const audio::ParamInfo> params, std::span<const audio::OutputInfo> outputs, float rate, std::unique_ptr<Guest> guest)
		: Instrument(kind, params, rate, outputs), m_guest(std::move(guest)), m_instrument(static_cast<plugin::Instrument *>(m_guest->node)) {}
	void Reset() noexcept override { m_instrument->Reset(); }
	[[nodiscard]] size_t ActiveVoices() const noexcept override { return m_instrument->Voices(); }

protected:
	void Update(const audio::Transport &transport) noexcept override {
		m_guest->Load(Params(), 0);
		m_guest->host.transport = transport;
		m_instrument->Update();
	}
	void Handle(const audio::NoteEvent &event) noexcept override {
		switch (event.type) {
		case audio::NoteEvent::Type::On: m_instrument->NoteOn(event); break;
		case audio::NoteEvent::Type::Off: m_instrument->NoteOff(event); break;
		case audio::NoteEvent::Type::AllOff: m_instrument->AllOff(); break;
		}
	}
	void Render(float *left, float *right, size_t frames) noexcept override {
		for (size_t done = 0; done < frames;) {
			const size_t n = std::min(plugin::kBlock, frames - done);
			m_instrument->Render(left + done, right + done, n);
			if (!m_guest->Guard(left + done, right + done, n))
				break;
			if (audio::Transport &t = m_guest->host.transport; t.playing)
				t.beat += double(n) * double(t.bpm) / 60.0 / double(m_rate);
			done += n;
		}
		m_guest->Publish(*Outputs());
	}

private:
	std::unique_ptr<Guest> m_guest;
	plugin::Instrument *m_instrument;
};

// ── Fichiers ────────────────────────────────────────────────────────────────

/// Fichier le plus récent sous `path` (ou `path` lui-même) ; la plus ancienne date s'il n'existe pas.
fs::file_time_type Newest(const fs::path &path) {
	std::error_code ec;
	fs::file_time_type newest = fs::file_time_type::min();
	if (!fs::is_directory(path, ec)) {
		const auto t = fs::last_write_time(path, ec);
		return ec ? newest : t;
	}
	for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
		std::error_code fileError;
		if (const auto t = it->last_write_time(fileError); !fileError)
			newest = std::max(newest, t); // un dossier change quand un fichier disparaît
	}
	return newest;
}

fs::path ProjectRoot(const fs::path &from) {
	std::error_code ec;
	for (fs::path p = fs::weakly_canonical(from, ec); !p.empty(); p = p.parent_path()) {
		if (fs::is_regular_file(p / "project.toml", ec))
			return p;
		if (p == p.parent_path())
			break;
	}
	return {};
}

/// Ouvre une copie privée de la bibliothèque : cpp-maker peut remplacer l'original, et une version
/// recompilée se charge à côté de l'ancienne. Rien n'est jamais refermé : un nœud encore joué par le
/// thread audio, ou rendu plus tard par le moteur, peut appartenir à une version remplacée.
Result<plugin::EntryPoint, std::string> OpenLibrary(const fs::path &library, std::string_view id) {
	static uint32_t serial = 0;
	std::error_code ec;
	fs::path directory;
	const fs::path base = fs::temp_directory_path(ec);
	for (int attempt = 0; attempt < 100 && directory.empty(); ++attempt) // le dossier doit être créé ici : un autre ne peut pas l'avoir préparé
		if (const fs::path p = base / std::format("daw-{}-{:x}-{}", id, uint64_t(SDL_GetPerformanceCounter()), serial++); fs::create_directory(p, ec))
			directory = p;
	if (directory.empty())
		return Err(ec.message());
	fs::permissions(directory, fs::perms::owner_all, ec);
	const fs::path copy = directory / library.filename();
	fs::copy_file(library, copy, ec);
	if (ec) {
		const std::string message = ec.message();
		fs::remove_all(directory, ec);
		return Err(message);
	}
	auto opened = sdl3::SharedObject::Load(copy.string().c_str());
	std::string message = opened ? std::string() : std::string(StringView(opened.Error()));
	fs::remove_all(directory, ec); // la bibliothèque ouverte reste en mémoire
	if (!opened)
		return Err(std::move(message));
	const auto entry = opened->LoadFunction<plugin::EntryPoint>("daw_plugin");
	(void)opened->Release();
	if (!entry)
		return Err(i18n::Tr("daw.plugin.error.entry"));
	return Ok(*entry);
}

bool ValidId(std::string_view id) noexcept {
	return !id.empty() && std::isalpha(static_cast<unsigned char>(id.front())) &&
		   std::ranges::all_of(id, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

bool ValidType(const plugin::Type &t) noexcept {
	return ValidId(t.id) && t.destroy && (t.effect != nullptr) != (t.instrument != nullptr) && t.sounds <= kMaxSampleSlots && std::ranges::all_of(t.params, [&](const audio::ParamInfo &p) {
			   return ValidId(p.id) && p.min < p.max && p.def >= p.min && p.def <= p.max && (p.scale != audio::ParamScale::Logarithmic || p.min > 0.f) &&
					  (p.scale != audio::ParamScale::Choice || p.choices.size() == size_t(p.max) + 1) && std::ranges::count(t.params, p.id, &audio::ParamInfo::id) == 1;
		   });
}

} // namespace

std::string_view PluginStatusId(Plugin::Status status) noexcept {
	switch (status) {
	case Plugin::Status::Disabled: return "disabled";
	case Plugin::Status::Missing: return "missing";
	case Plugin::Status::Building: return "building";
	case Plugin::Status::Loaded: return "loaded";
	case Plugin::Status::Failed: return "failed";
	}
	return "missing";
}

fs::path PluginDirectory() { return i18n::LanguageDirectory().parent_path() / "plugins"; }

// ── Découverte ──────────────────────────────────────────────────────────────

PluginHost::PluginHost(fs::path root) : m_root(std::move(root)) {
	std::error_code ec;
	if (const fs::path absolute = fs::weakly_canonical(m_root, ec); !ec && !absolute.empty())
		m_root = absolute;
	m_project = ProjectRoot(m_root);
}

const Plugin *PluginHost::Find(std::string_view id) const noexcept {
	const auto it = std::ranges::find(m_plugins, id, &Plugin::id);
	return it == m_plugins.end() ? nullptr : &*it;
}
Plugin *PluginHost::Edit(std::string_view id) noexcept { return const_cast<Plugin *>(Find(id)); }

void PluginHost::Scan(const std::set<std::string> &disabled) {
	std::vector<Plugin> found;
	std::error_code ec;
	for (auto it = fs::directory_iterator(m_root, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
		std::error_code kind;
		const std::string id = it->path().filename().string();
		if (!it->is_directory(kind) || !ValidId(id) || !fs::is_regular_file(it->path() / "plugin.json", kind))
			continue;
		Plugin p;
		if (const Plugin *known = Find(id))
			p = *known;
		else
			p.enabled = !disabled.contains(id);
		p.id = id;
		p.directory = it->path();
		p.library = m_root.parent_path() / (m_root.filename().string() + "_bin") / (id + ".so");
		p.name = p.description = p.author = p.version = {};
		if (const auto root = dataio::LoadJsonFile((p.directory / "plugin.json").string()); root && *root) {
			dataio::ReadField(*root, "name", p.name);
			dataio::ReadField(*root, "description", p.description);
			dataio::ReadField(*root, "author", p.author);
			dataio::ReadField(*root, "version", p.version);
		}
		if (p.name.empty())
			p.name = id;
		if (!p.enabled)
			p.status = Plugin::Status::Disabled;
		found.push_back(std::move(p));
	}
	for (Plugin &old : m_plugins)
		if (!std::ranges::contains(found, old.id, &Plugin::id))
			Withdraw(old, {});
	std::ranges::sort(found, {}, &Plugin::id);
	m_plugins = std::move(found);
	++m_revision;
}

bool PluginHost::UpToDate(const Plugin &plugin) const {
	std::error_code ec;
	const auto stamp = fs::last_write_time(plugin.library, ec);
	if (ec)
		return false;
	if (m_project.empty()) // application installée : la bibliothèque livrée fait foi
		return true;
	const fs::path kit = m_root.parent_path() / "include" / "daw" / "plugins"; // sauf host.hpp, qui regarde l'application
	for (const fs::path &p : {plugin.directory / "plugin.toml", plugin.directory / "src", plugin.directory / "include", kit / "sdk.hpp", kit / "dsp.hpp", kit / "voice.hpp", kit / "wavetable.hpp"})
		if (Newest(p) > stamp)
			return false;
	return true;
}

// ── Chargement ──────────────────────────────────────────────────────────────

/// Retire du service les types du plugin absents de `kept`. Les projets les gardent, muets.
void PluginHost::Withdraw(Plugin &plugin, std::span<const std::string> kept) {
	for (const std::string &type : plugin.types) {
		if (std::ranges::contains(kept, type))
			continue;
		if (audio::EffectKind e{}; audio::EffectFromId(type, e))
			(void)audio::RegisterEffect({.id = type}, {});
		if (audio::InstrumentKind i{}; audio::InstrumentFromId(type, i))
			(void)audio::RegisterInstrument({.id = type}, {});
	}
	plugin.types.assign(kept.begin(), kept.end());
}

bool PluginHost::Load(Plugin &p) {
	++m_revision;
	const auto fail = [&](std::string message) {
		p.status = Plugin::Status::Failed;
		p.error = std::move(message);
		return false;
	};
	std::error_code ec;
	const auto stamp = fs::last_write_time(p.library, ec);
	if (ec)
		return fail(ec.message());
	auto entry = OpenLibrary(p.library, p.id);
	p.loaded = stamp; // même en échec : inutile de réessayer la même bibliothèque
	if (!entry)
		return fail(entry.Error());
	const plugin::Module &module = *(*entry)();
	if (module.abi != plugin::kAbi || module.layout != plugin::Module{}.layout)
		return fail(i18n::Fmt("daw.plugin.error.abi", module.abi, plugin::kAbi));
	std::vector<std::string> types;
	for (const plugin::Type &t : module.types) {
		if (!ValidType(t))
			return fail(i18n::Fmt("daw.plugin.error.type", std::string(t.id)));
		types.push_back(std::format("{}:{}", p.id, t.id));
	}
	Withdraw(p, types);
	p.faults->store(0);
	for (size_t i = 0; i < types.size(); ++i) {
		const plugin::Type &t = module.types[i];
		audio::NodeInfo info{.id = types[i], .category = t.category, .params = t.params, .outputs = t.outputs, .samples = t.sounds};
		if (t.effect) {
			const auto common = audio::CommonEffectParams(t.mix);
			std::vector<audio::ParamInfo> params(common.begin(), common.end());
			params.insert(params.end(), t.params.begin(), t.params.end());
			info.params = params;
			(void)audio::RegisterEffect(info, [&t, faults = p.faults](audio::EffectKind kind, std::span<const audio::ParamInfo> all, std::span<const audio::OutputInfo> outputs, float rate,
																	   std::span<const audio::SamplePtr> sounds) -> std::unique_ptr<audio::Effect> {
				return std::make_unique<GuestEffect>(kind, all, outputs, rate, MakeGuest(t, rate, sounds, faults));
			});
		} else {
			(void)audio::RegisterInstrument(info, [&t, faults = p.faults](audio::InstrumentKind kind, std::span<const audio::ParamInfo> all, std::span<const audio::OutputInfo> outputs, float rate,
																		   std::span<const audio::SamplePtr> sounds) -> std::unique_ptr<audio::Instrument> {
				return std::make_unique<GuestInstrument>(kind, all, outputs, rate, MakeGuest(t, rate, sounds, faults));
			});
		}
	}
	p.status = Plugin::Status::Loaded;
	p.error.clear();
	return true;
}

size_t PluginHost::LoadReady() {
	size_t count = 0;
	for (Plugin &p : m_plugins) {
		if (!p.enabled || p.status == Plugin::Status::Building)
			continue;
		std::error_code ec;
		if (!UpToDate(p)) {
			if (p.status != Plugin::Status::Loaded && p.status != Plugin::Status::Failed)
				p.status = Plugin::Status::Missing;
			continue;
		}
		const bool current = p.loaded == fs::last_write_time(p.library, ec) && (p.status == Plugin::Status::Loaded || p.status == Plugin::Status::Failed);
		if (!current && Load(p))
			++count;
	}
	return count;
}

bool PluginHost::Reload(std::string_view id) {
	Plugin *p = Edit(id);
	return p && p->enabled && Load(*p);
}

void PluginHost::SetEnabled(std::string_view id, bool enabled) {
	Plugin *p = Edit(id);
	if (!p || p->enabled == enabled)
		return;
	p->enabled = enabled;
	++m_revision;
	if (enabled) {
		p->status = Plugin::Status::Missing;
		p->loaded = {};
		(void)LoadReady();
	} else {
		Withdraw(*p, {});
		p->status = Plugin::Status::Disabled;
		p->error.clear();
	}
}

// ── Compilation ─────────────────────────────────────────────────────────────

bool PluginHost::Build(std::vector<std::string> ids, bool test) {
	if (!CanBuild() || m_runner.Running())
		return false;
	if (ids.empty())
		for (const Plugin &p : m_plugins)
			if (p.enabled && !UpToDate(p))
				ids.push_back(p.id);
	std::erase_if(ids, [&](const std::string &id) { return !Find(id); });
	if (ids.empty())
		return false;
	const char *tool = std::getenv("CPP_MAKER");
	std::string names, list;
	sdl3::ProcessOptions build;
	// Toujours optimisé, quel que soit le mode de l'application : un plugin doit tenir le temps réel.
	build.args = {tool && *tool ? tool : "cpp-maker", "--no-color", "-C", String(m_project.string()), "build", "release", "--keep-going"};
	for (const std::string &id : ids) {
		build.args.push_back(String(id));
		names += " " + id;
		list += (list.empty() ? "" : ",") + id;
	}
	std::vector<sdl3::CommandRunner::Command> commands;
	commands.push_back({"cpp-maker build release" + names, std::move(build)});
	std::error_code ec;
	if (const fs::path self = fs::read_symlink("/proc/self/exe", ec); test && !ec) {
		sdl3::ProcessOptions run;
		run.args = {String(self.string()), String("--plugins=" + m_root.string()), String("--test-plugins=" + list)};
		commands.push_back({"daw --test-plugins=" + list, std::move(run)});
	}
	if (!m_runner.Start(std::move(commands)))
		return false;
	m_building = std::move(ids);
	m_started = fs::file_time_type::clock::now();
	for (const std::string &id : m_building)
		if (Plugin *p = Edit(id); p && p->enabled)
			p->status = Plugin::Status::Building;
	++m_revision;
	return true;
}

/// Une compilation vient de finir : charge ce qui a réussi, explique le reste.
void PluginHost::Finish() {
	std::error_code ec;
	const bool ok = m_runner.Succeeded();
	for (const std::string &id : m_building) {
		Plugin *p = Edit(id);
		if (!p)
			continue;
		if (ok && !UpToDate(*p) && fs::is_regular_file(p->library, ec)) // rien à refaire selon cpp-maker : la date le retient
			fs::last_write_time(p->library, m_started, ec);
		if (!p->enabled) {
			p->status = Plugin::Status::Disabled;
		} else if (UpToDate(*p)) {
			m_attempted.erase(id);
			p->status = Plugin::Status::Missing;
		} else {
			m_attempted.insert(id);
			p->status = Plugin::Status::Failed;
			p->error = i18n::Tr("daw.plugin.error.build");
		}
	}
	m_building.clear();
	(void)LoadReady();
	++m_revision;
}

bool PluginHost::Update(double seconds, bool watch) {
	const uint64_t before = m_revision;
	if (m_runner.Poll())
		Finish();
	m_clock += seconds;
	if (watch && m_clock >= m_nextScan && !m_runner.Running()) {
		m_nextScan = m_clock + 1.0;
		std::vector<std::string> stale;
		std::error_code ec;
		for (Plugin &p : m_plugins) {
			if (!p.enabled)
				continue;
			if (UpToDate(p)) {
				if (fs::last_write_time(p.library, ec) != p.loaded && !ec) // compilé en dehors de l'application
					(void)Load(p);
				continue;
			}
			// Après un échec, on attend que les sources bougent de nouveau.
			if (!m_attempted.contains(p.id) || Newest(p.directory / "src") > m_started || Newest(p.directory / "plugin.toml") > m_started)
				stale.push_back(p.id);
		}
		if (!stale.empty() && CanBuild())
			(void)Build(std::move(stale));
	}
	return m_revision != before;
}

std::vector<fs::path> PluginHost::Catalogs() const {
	std::vector<fs::path> out;
	std::error_code ec;
	for (const Plugin &p : m_plugins) // coupé ou non : le panneau montre son nom
		if (const fs::path dir = p.directory / "i18n"; fs::is_directory(dir, ec))
			out.push_back(dir);
	return out;
}

std::vector<fs::path> PluginHost::Presets() const {
	std::vector<fs::path> out;
	std::error_code ec;
	for (const Plugin &p : m_plugins)
		if (const fs::path dir = p.directory / "presets"; p.status == Plugin::Status::Loaded && fs::is_directory(dir, ec))
			out.push_back(dir);
	return out;
}

// ── Modèle d'un plugin neuf ─────────────────────────────────────────────────

namespace {

constexpr std::string_view kEffectTemplate = R"(#include <daw/plugins/sdk.hpp>

using namespace daw::plugin;

/// Trémolo minimal : point de départ à transformer.
struct Main final : Effect {
	static constexpr std::string_view kId = "main", kCategory = "modulation";
	enum : size_t { kRate, kDepth };
	static constexpr Param kParams[] = {
		{"rate", 0.1f, 20.f, 4.f, Scale::Logarithmic, Unit::Hertz},
		{"depth", 0.f, 1.f, 0.5f, Scale::Linear, Unit::Percent},
	};

	void Process(float *left, float *right, size_t frames) noexcept override {
		m_depth.Begin(P(kDepth), frames, Rate());
		for (size_t i = 0; i < frames; ++i) {
			const float gain = 1.f - m_depth.Next() * (0.5f - 0.5f * std::cos(kTwoPi * m_phase));
			left[i] *= gain;
			right[i] *= gain;
			m_phase += P(kRate) / Rate();
			m_phase -= std::floor(m_phase);
		}
	}
	void Reset() noexcept override { m_phase = 0.f; }

private:
	Ramp m_depth;
	float m_phase = 0.f;
};

DAW_PLUGIN(Main)
)";

constexpr std::string_view kInstrumentTemplate = R"(#include <daw/plugins/sdk.hpp>

using namespace daw::plugin;

/// Synthétiseur minimal à huit voix : point de départ à transformer.
struct Main final : Instrument {
	static constexpr std::string_view kId = "main", kCategory = "synth";
	enum : size_t { kAttack, kRelease, kLevel };
	static constexpr Param kParams[] = {
		{"attack", 0.001f, 4.f, 0.005f, Scale::Logarithmic, Unit::Seconds},
		{"release", 0.005f, 4.f, 0.3f, Scale::Logarithmic, Unit::Seconds},
		{"level", 0.f, 2.f, 0.7f, Scale::Fader, Unit::Gain},
	};

	void NoteOn(const Note &note) noexcept override {
		Voice &v = m_voices.Allocate();
		v.id = note.id;
		v.gain = note.velocity * 0.4f;
		v.osc.shape = audio::Waveform::Triangle;
		v.osc.amplitude = 1.f;
		v.osc.frequency = audio::KeyFrequency(note.key);
		v.env.Configure(Rate(), P(kAttack), 0.1f, 0.8f, P(kRelease));
		v.env.NoteOn();
	}
	void NoteOff(const Note &note) noexcept override {
		for (Voice &v : m_voices)
			if (v.Active() && v.id == note.id)
				v.env.NoteOff();
	}
	void AllOff() noexcept override {
		for (Voice &v : m_voices)
			v.env.NoteOff();
	}
	void Render(float *left, float *right, size_t frames) noexcept override {
		for (Voice &v : m_voices)
			for (size_t i = 0; i < frames && v.Active(); ++i) {
				const float x = v.osc.Next(Rate()) * v.env.Next() * v.gain * P(kLevel);
				left[i] += x;
				right[i] += x;
			}
	}
	void Reset() noexcept override {
		for (Voice &v : m_voices)
			v.env.Reset();
	}
	size_t Voices() const noexcept override { return m_voices.ActiveCount(); }

private:
	struct Voice {
		audio::Oscillator osc;
		audio::Adsr env;
		uint32_t id = 0;
		float gain = 0.f;
		bool Active() const noexcept { return env.Active(); }
		bool Released() const noexcept { return env.Released(); }
	};
	audio::VoiceBank<Voice, 8> m_voices;
};

DAW_PLUGIN(Main)
)";

bool WriteText(const fs::path &file, std::string_view text) {
	std::error_code ec;
	fs::create_directories(file.parent_path(), ec);
	std::ofstream out(file, std::ios::binary);
	out << text;
	return bool(out.flush());
}

} // namespace

Result<std::string, std::string> PluginHost::Create(std::string_view id, bool instrument) {
	std::error_code ec;
	if (!ValidId(id))
		return Err(i18n::Tr("daw.plugin.error.id"));
	const fs::path dir = m_root / id;
	if (fs::exists(dir, ec) || Find(id))
		return Err(i18n::Fmt("daw.plugin.error.exists", std::string(id)));
	const fs::path bin = m_root.parent_path() / (m_root.filename().string() + "_bin");
	const std::string out = m_project.empty() ? bin.string() : bin.lexically_relative(m_project).generic_string();
	std::string title(id);
	title.front() = char(std::toupper(static_cast<unsigned char>(title.front())));
	std::ranges::replace(title, '_', ' ');
	bool ok = WriteText(dir / "plugin.toml", std::format(R"([plugin]
name = "{}"
version = "0.1.0"
language = "c++"
cxx_standard = "c++23"
out = "{}"

[sources]
dirs = ["src"]

[include]
private = ["src", "include", "../../include"]

[dependencies]
modules = ["foundation.core", "foundation.math", "engine.audio"]

[flags]
cxxflags = ["-O3", "-fno-gnu-unique"]
)",
														 id, out));
	ok = ok && WriteText(dir / "plugin.json", std::format("{{\n\t\"id\": \"{0}\",\n\t\"name\": \"plugin.{0}.name\",\n\t\"description\": \"plugin.{0}.description\",\n\t\"author\": \"\",\n\t\"version\": \"0.1.0\"\n}}\n", id));
	ok = ok && WriteText(dir / "src" / "main.cpp", instrument ? kInstrumentTemplate : kEffectTemplate);
	for (const i18n::LanguageInfo &l : i18n::Languages())
		ok = ok && WriteText(dir / "i18n" / (l.code + ".json"), std::format("{{\n\t\"plugin.{0}.name\": \"{1}\",\n\t\"plugin.{0}.description\": \"\",\n\t\"plugin.{0}.main\": \"{1}\"\n}}\n", id, title));
	if (!ok)
		return Err(i18n::Fmt("daw.plugin.error.write", dir.string()));
	Scan();
	return Ok(std::string(id));
}

// ── Textes ──────────────────────────────────────────────────────────────────

namespace {

std::string_view PluginOf(std::string_view kind) noexcept {
	const size_t colon = kind.find(':');
	return colon == std::string_view::npos ? std::string_view() : kind.substr(0, colon);
}

/// `plugin.<plugin>.<family>.<id>`, puis `daw.<family>.<id>`, puis la racine d'un identifiant numéroté.
std::string Lookup(std::string_view kind, std::string_view family, std::string_view id) {
	const i18n::Translator &texts = i18n::I18n();
	const std::string_view owner = PluginOf(kind);
	const auto find = [&](std::string_view name) -> std::string {
		if (!owner.empty())
			if (const std::string key = std::format("plugin.{}.{}.{}", owner, family, name); texts.Contains(key))
				return std::string(i18n::Tr(key));
		if (const std::string key = std::format("daw.{}.{}", family, name); texts.Contains(key))
			return std::string(i18n::Tr(key));
		return {};
	};
	if (std::string text = find(id); !text.empty())
		return text;
	if (const size_t bar = id.rfind('_'); bar != std::string_view::npos && bar + 1 < id.size() && std::ranges::all_of(id.substr(bar + 1), [](char c) { return c >= '0' && c <= '9'; }))
		if (const std::string text = find(id.substr(0, bar)); !text.empty())
			return std::format("{} {}", text, id.substr(bar + 1));
	return owner.empty() ? std::string(i18n::Tr(std::format("daw.{}.{}", family, id))) : std::string(id); // plugin sans traduction : son identifiant se lit
}

std::string TypeText(std::string_view kind, std::string_view family) {
	const std::string_view owner = PluginOf(kind);
	if (owner.empty())
		return std::string(i18n::Tr(std::format("daw.{}.{}", family, kind)));
	const std::string_view type = kind.substr(owner.size() + 1);
	const std::string key = std::format("plugin.{}.{}", owner, type);
	return i18n::I18n().Contains(key) ? std::string(i18n::Tr(key)) : std::string(kind);
}

} // namespace

std::string EffectText(std::string_view kind) { return TypeText(kind, "effect"); }
std::string InstrumentText(std::string_view kind) { return TypeText(kind, "instrument"); }
std::string CategoryText(std::string_view kind, std::string_view category) { return Lookup(kind, "category", category); }
std::string ParamText(std::string_view kind, std::string_view param) { return Lookup(kind, "param", param); }
std::string GroupText(std::string_view kind, std::string_view group) { return Lookup(kind, "group", group); }
std::string OutputText(std::string_view kind, std::string_view output) { return Lookup(kind, "output", output); }
std::string SlotText(std::string_view kind, size_t slot, size_t count) {
	const std::string_view owner = PluginOf(kind);
	if (!owner.empty())
		if (const std::string key = std::format("plugin.{}.slot.{}_{}", owner, kind.substr(owner.size() + 1), slot + 1); i18n::I18n().Contains(key))
			return std::string(i18n::Tr(key));
	return count > 1 ? i18n::Fmt("daw.slot.numbered", slot + 1) : std::string(i18n::Tr("daw.slot.single"));
}
std::string ChoiceText(std::string_view kind, std::string_view choice) {
	// Une division rythmique ou un rapport (« 1/8d », « 24 ») se lit tel quel.
	return !choice.empty() && std::isdigit(static_cast<unsigned char>(choice.front())) ? std::string(choice) : Lookup(kind, "choice", choice);
}

} // namespace daw
