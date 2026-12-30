#include "daw/presets.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <initializer_list>

#include <dataio/json.hpp>

#include "daw/plugins/host.hpp"

namespace daw {

namespace {

using audio::InstrumentKind;

Preset Make(const char *id, const char *category, InstrumentKind kind, int key, std::initializer_list<std::pair<const char *, float>> values) {
	Preset p;
	p.id = std::format("factory/{}", id);
	p.name = std::format("daw.preset.{}", id);
	p.category = std::format("daw.category.{}", category);
	p.state = MakeInstrumentState(kind);
	p.previewKey = key;
	const auto infos = audio::InstrumentParams(kind);
	for (const auto &[name, value] : values)
		if (const int i = FindParam(infos, name); i >= 0)
			p.state.values[size_t(i)] = audio::ClampParam(infos[size_t(i)], value);
	return p;
}

/// Un préréglage : un fichier « daw-preset », ou un élément d'un fichier « daw-preset-bank ».
bool ReadPreset(const dataio::NodePtr &node, const std::filesystem::path &directory, Preset &p) {
	std::string instrument, bank;
	dataio::ReadField(node, "instrument", instrument);
	dataio::ReadField(node, "name", p.name);
	dataio::ReadField(node, "category", p.category);
	dataio::ReadField(node, "key", p.previewKey);
	InstrumentKind kind{};
	if (p.name.empty() || !audio::InstrumentFromId(instrument, kind))
		return false;
	p.factory = false;
	p.state = MakeInstrumentState(kind);
	if (const dataio::NodePtr params = node->Get("params")) {
		const auto infos = audio::InstrumentParams(kind);
		for (size_t i = 0; i < infos.size(); ++i)
			if (const dataio::NodePtr value = params->Get(String(infos[i].id))) {
				// Un choix s'écrit par son identifiant, qui survit à un changement d'ordre, ou par son rang.
				const auto choice = value->IsString() ? std::ranges::find(infos[i].choices, std::string_view(value->AsString())) : infos[i].choices.end();
				p.state.values[i] = audio::ClampParam(infos[i], choice != infos[i].choices.end() ? float(choice - infos[i].choices.begin()) : value->AsFloat(infos[i].def));
			}
	}
	dataio::ReadField(node, "soundfont", bank);
	if (!bank.empty() && std::filesystem::path(bank).filename() == std::filesystem::path(bank)) // à côté du préréglage, jamais ailleurs
		p.soundFont = directory / bank;
	return true;
}

// Rangs des formes d'onde.
constexpr float kSine = 0.f, kTriangle = 1.f, kSaw = 2.f, kSquare = 3.f;

} // namespace

const std::vector<Preset> &FactoryPresets() {
	static const std::vector<Preset> kPresets = {
		Make("drum_kit", "drums", InstrumentKind::DrumKit, 36, {}),
		Make("kick", "drums", InstrumentKind::DrumKit, 60, {{"pad", 1.f}}),
		Make("snare", "drums", InstrumentKind::DrumKit, 60, {{"pad", 2.f}}),
		Make("clap", "drums", InstrumentKind::DrumKit, 60, {{"pad", 3.f}}),
		Make("closed_hat", "drums", InstrumentKind::DrumKit, 60, {{"pad", 4.f}}),
		Make("open_hat", "drums", InstrumentKind::DrumKit, 60, {{"pad", 5.f}}),
		Make("tom", "drums", InstrumentKind::DrumKit, 60, {{"pad", 6.f}}),
		Make("crash", "drums", InstrumentKind::DrumKit, 60, {{"pad", 7.f}}),
		Make("cowbell", "drums", InstrumentKind::DrumKit, 60, {{"pad", 8.f}}),
		Make("rim", "drums", InstrumentKind::DrumKit, 60, {{"pad", 9.f}}),
		Make("round_bass", "bass", InstrumentKind::MonoSynth, 36, {{"osc1_wave", kSaw}, {"sub_level", 0.6f}, {"cutoff", 420.f}, {"resonance", 1.1f}, {"filter_amount", 0.35f}, {"filter_decay", 0.25f}, {"glide", 0.f}}),
		Make("acid_bass", "bass", InstrumentKind::MonoSynth, 36, {{"osc1_wave", kSaw}, {"sub_level", 0.f}, {"cutoff", 300.f}, {"resonance", 9.f}, {"filter_amount", 0.7f}, {"filter_decay", 0.18f}, {"glide", 0.05f}, {"drive", 9.f}}),
		Make("sub_bass", "bass", InstrumentKind::MonoSynth, 36, {{"osc1_wave", kSine}, {"sub_level", 0.8f}, {"cutoff", 900.f}, {"filter_amount", 0.f}, {"release", 0.12f}}),
		Make("square_lead", "lead", InstrumentKind::MonoSynth, 72, {{"osc1_wave", kSquare}, {"octave", 0.f}, {"sub_level", 0.1f}, {"cutoff", 3800.f}, {"resonance", 1.5f}, {"glide", 0.06f}, {"lfo_rate", 5.5f}, {"lfo_depth", 0.12f}, {"lfo_target", 1.f}}),
		Make("saw_lead", "lead", InstrumentKind::PolySynth, 72, {{"osc1_wave", kSaw}, {"osc2_wave", kSaw}, {"osc2_detune", 14.f}, {"osc2_level", 0.7f}, {"cutoff", 6500.f}, {"filter_amount", 0.3f}, {"release", 0.18f}}),
		Make("electric_piano", "keys", InstrumentKind::PolySynth, 60, {{"osc1_wave", kSine}, {"osc2_wave", kTriangle}, {"osc2_pitch", 12.f}, {"osc2_detune", 3.f}, {"osc2_level", 0.22f}, {"cutoff", 2600.f}, {"filter_amount", 0.35f}, {"decay", 1.6f}, {"sustain", 0.15f}, {"release", 0.4f}, {"velocity", 0.9f}}),
		Make("organ", "keys", InstrumentKind::PolySynth, 60, {{"osc1_wave", kSine}, {"osc2_wave", kSine}, {"osc2_pitch", 12.f}, {"osc2_detune", 0.f}, {"osc2_level", 0.6f}, {"cutoff", 9000.f}, {"filter_amount", 0.f}, {"sustain", 1.f}, {"release", 0.06f}, {"velocity", 0.f}, {"lfo_rate", 6.f}, {"lfo_depth", 0.1f}, {"lfo_target", 3.f}}),
		Make("pluck", "keys", InstrumentKind::PolySynth, 67, {{"osc1_wave", kSaw}, {"osc2_wave", kSquare}, {"osc2_level", 0.35f}, {"cutoff", 900.f}, {"resonance", 2.f}, {"filter_amount", 0.65f}, {"filter_decay", 0.16f}, {"filter_sustain", 0.f}, {"decay", 0.3f}, {"sustain", 0.f}, {"release", 0.3f}}),
		Make("warm_pad", "pad", InstrumentKind::PolySynth, 60, {{"osc1_wave", kSaw}, {"osc2_wave", kSaw}, {"osc2_detune", 12.f}, {"osc2_level", 0.7f}, {"cutoff", 1100.f}, {"filter_amount", 0.2f}, {"filter_attack", 0.9f}, {"attack", 0.6f}, {"sustain", 0.85f}, {"release", 1.4f}, {"lfo_rate", 0.3f}, {"lfo_depth", 0.12f}, {"lfo_target", 2.f}, {"level", 0.5f}}),
		Make("glass_pad", "pad", InstrumentKind::PolySynth, 72, {{"osc1_wave", kTriangle}, {"osc2_wave", kSine}, {"osc2_pitch", 19.f}, {"osc2_level", 0.35f}, {"cutoff", 7000.f}, {"filter_amount", 0.f}, {"attack", 0.35f}, {"sustain", 0.7f}, {"release", 2.f}, {"level", 0.5f}}),
		Make("wind", "effects", InstrumentKind::PolySynth, 60, {{"osc1_level", 0.f}, {"osc2_level", 0.f}, {"noise_level", 1.f}, {"filter_type", 2.f}, {"cutoff", 900.f}, {"resonance", 3.f}, {"key_track", 1.f}, {"attack", 0.8f}, {"release", 1.2f}, {"lfo_rate", 0.4f}, {"lfo_depth", 0.3f}, {"lfo_target", 2.f}}),
		Make("sampler", "sampler", InstrumentKind::Sampler, 60, {}),
		Make("soundfont", "sampler", InstrumentKind::SoundFont, 60, {}),
	};
	return kPresets;
}

InstrumentState FactoryState(std::string_view id) {
	const std::string full = std::format("factory/{}", id);
	const auto it = std::ranges::find(FactoryPresets(), full, &Preset::id);
	return it == FactoryPresets().end() ? InstrumentState{} : it->state;
}

std::vector<Preset> LoadUserPresets(const std::filesystem::path &directory) {
	std::vector<Preset> out;
	std::error_code ec;
	for (auto it = std::filesystem::directory_iterator(directory, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
		if (it->path().extension() != ".json")
			continue;
		const auto root = dataio::LoadJsonFile(it->path().string());
		if (!root || !*root)
			continue;
		const std::string file = it->path().string();
		std::string format;
		dataio::ReadField(*root, "format", format);
		Preset p;
		if (format == "daw-preset" && ReadPreset(*root, directory, p)) {
			p.id = file;
			out.push_back(std::move(p));
		} else if (const dataio::NodePtr list = format == "daw-preset-bank" ? (*root)->Get("presets") : nullptr) {
			for (const dataio::NodePtr &node : list->AsArray())
				if (p = {}; node && ReadPreset(node, directory, p)) {
					p.id = std::format("{}#{}", file, p.name);
					out.push_back(std::move(p));
				}
		}
	}
	std::ranges::stable_sort(out, {}, &Preset::name);
	return out;
}

std::vector<Preset> PluginPresets(const PluginHost &host) {
	std::vector<Preset> out;
	const auto finish = [&](Preset p, std::string_view category) {
		p.factory = true;
		if (p.category.empty() && category == "drums")
			p.previewKey = 36;
		p.category = std::format("daw.category.{}", p.category.empty() ? category : std::string_view(p.category));
		out.push_back(std::move(p));
	};
	for (const InstrumentKind kind : audio::InstrumentKinds()) {
		const audio::NodeInfo info = audio::InstrumentInfo(kind);
		const size_t colon = info.id.find(':');
		if (colon == std::string_view::npos)
			continue;
		Preset p;
		p.id = std::format("plugin/{}", info.id);
		p.name = std::format("plugin.{}.{}", info.id.substr(0, colon), info.id.substr(colon + 1));
		p.state = MakeInstrumentState(kind);
		finish(std::move(p), info.category);
	}
	for (const std::filesystem::path &directory : host.Presets())
		for (Preset &p : LoadUserPresets(directory)) {
			const std::string category(audio::InstrumentInfo(p.state.kind).category);
			finish(std::move(p), category);
		}
	return out;
}

Result<std::filesystem::path, std::string> SaveUserPreset(const std::filesystem::path &directory, std::string_view name, const InstrumentState &state, const audio::SoundProgram *program) {
	std::string file;
	for (const char c : name)
		file += std::isalnum(static_cast<unsigned char>(c)) || (c & 0x80) ? c : '_';
	if (file.empty())
		return Err(std::string("empty name"));
	std::error_code ec;
	std::filesystem::create_directories(directory, ec);
	std::filesystem::path path = directory / (file + ".json");
	for (int n = 2; std::filesystem::exists(path, ec); ++n)
		path = directory / std::format("{}_{}.json", file, n);
	const dataio::NodePtr root = dataio::Node::MakeObject(), params = dataio::Node::MakeObject();
	root->Set("format", dataio::Node::MakeString("daw-preset"));
	root->Set("name", dataio::Node::MakeString(String(name)));
	root->Set("instrument", dataio::Node::MakeString(String(audio::InstrumentId(state.kind))));
	const auto infos = audio::InstrumentParams(state.kind);
	for (size_t i = 0; i < infos.size() && i < state.values.size(); ++i)
		params->Set(String(infos[i].id), dataio::Node::MakeFloat(double(state.values[i])));
	root->Set("params", params);
	if (program) {
		std::filesystem::path bank = path;
		bank.replace_extension(".sf2");
		const std::vector<std::byte> bytes = audio::EncodeSoundFont(*program);
		std::ofstream out(bank, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
		if (bytes.empty() || !out.flush())
			return Err(std::format("cannot write {}", bank.string()));
		root->Set("soundfont", dataio::Node::MakeString(String(bank.filename().string())));
	}
	if (!dataio::SaveJsonFile(path.string(), root))
		return Err(std::format("cannot write {}", path.string()));
	return Ok(std::move(path));
}

} // namespace daw
