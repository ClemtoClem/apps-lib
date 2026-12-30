#include "daw/audio_io.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <fstream>
#include <set>

#include <sdl3/core/hints.hpp>
#include <sdl3/input/mixer.hpp>

#include "daw/plan_builder.hpp"

namespace daw {

namespace {

/// Identifiant du périphérique `name` ; `fallback` s'il est vide ou débranché.
SDL_AudioDeviceID DeviceNamed(const std::vector<sdl3::AudioDeviceInfo> &devices, const std::string &name, SDL_AudioDeviceID fallback) {
	const auto it = std::ranges::find_if(devices, [&](const sdl3::AudioDeviceInfo &d) { return std::string(d.name) == name; });
	return name.empty() || it == devices.end() ? fallback : it->id;
}

} // namespace

// ── Sortie ──────────────────────────────────────────────────────────────────

void AudioOutput::Fill(void *user, SDL_AudioStream *stream, int needed, int) {
	auto &c = *static_cast<Context *>(user);
	if (needed <= 0)
		return;
	constexpr int kFrameBytes = 2 * int(sizeof(float));
	int frames = (needed + kFrameBytes - 1) / kFrameBytes;
	const auto now = std::chrono::steady_clock::now();
	const double rate = double(c.engine->SampleRate());
	// Le périphérique garde en général un bloc d'avance : au-delà de deux, le son a manqué.
	if (c.covered > 0.0 && std::chrono::duration<double>(now - c.last).count() > c.covered * 2.5 + 0.002)
		c.late.fetch_add(1, std::memory_order_relaxed);
	c.last = now;
	c.covered = double(frames) / rate;
	c.block.store(frames, std::memory_order_relaxed);
	while (frames > 0) {
		const int n = std::min(frames, int(c.buffer.size() / 2));
		const std::span<float> part(c.buffer.data(), size_t(n) * 2);
		c.engine->Render(part);
		SDL_PutAudioStreamData(stream, part.data(), n * kFrameBytes);
		frames -= n;
	}
}

Result<bool, std::string> AudioOutput::Open(audio::Engine &engine, const std::string &device, int bufferFrames) {
	Close();
	m_context.engine = &engine;
	m_context.covered = 0.0;
	m_context.block = bufferFrames;
	m_context.late = 0;
	sdl3::hints::Set(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, std::to_string(std::clamp(bufferFrames, 32, 8192)).c_str());
	const SDL_AudioDeviceID id = DeviceNamed(sdl3::EnumeratePlaybackDevices(), device, SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
	auto stream = sdl3::AudioStream::OpenPlayback(sdl3::AudioSpec::StereoF32(int(engine.SampleRate())), id, &AudioOutput::Fill, &m_context);
	if (!stream)
		return Err(std::string(std::string_view(stream.Error())));
	m_stream = std::move(*stream);
	if (!m_stream.Resume()) {
		m_stream = {};
		return Err(std::string(SDL_GetError()));
	}
	return Ok(true);
}

void AudioOutput::Close() { m_stream = {}; }

void AudioOutput::Drive(audio::Engine &engine, float dt) {
	if (Active())
		return;
	std::array<float, 512> scrap;
	m_silent += double(std::clamp(dt, 0.f, 0.1f)) * double(engine.SampleRate());
	while (m_silent >= 256.0) {
		engine.Render(scrap);
		m_silent -= 256.0;
	}
}

// ── Prise de son ────────────────────────────────────────────────────────────

Result<bool, std::string> AudioInput::Start(float sampleRate, const std::string &device) {
	m_data.clear();
	m_rate = sampleRate;
	const SDL_AudioDeviceID id = DeviceNamed(sdl3::EnumerateRecordingDevices(), device, SDL_AUDIO_DEVICE_DEFAULT_RECORDING);
	auto stream = sdl3::AudioStream::OpenRecording(sdl3::AudioSpec::StereoF32(int(sampleRate)), id);
	if (!stream)
		return Err(std::string(std::string_view(stream.Error())));
	m_stream = std::move(*stream);
	if (!m_stream.Resume()) {
		m_stream = {};
		return Err(std::string(SDL_GetError()));
	}
	return Ok(true);
}

float AudioInput::Poll() {
	float peak = 0.f;
	while (m_stream && m_stream.Available() > 0) {
		std::array<float, 2048> chunk;
		const int bytes = m_stream.GetData(std::span<float>(chunk));
		if (bytes <= 0)
			break;
		for (size_t i = 0; i < size_t(bytes) / sizeof(float); ++i) {
			peak = std::max(peak, std::abs(chunk[i]));
			m_data.push_back(chunk[i]);
		}
	}
	return peak;
}

audio::SampleBuffer AudioInput::Stop() {
	Poll();
	m_stream = {};
	return audio::SampleBuffer::FromInterleaved(std::exchange(m_data, {}), 2, m_rate);
}

// ── Fichiers ────────────────────────────────────────────────────────────────

bool IsAudioFile(const std::filesystem::path &path) {
	std::string ext = path.extension().string();
	std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	static const std::set<std::string> kKnown = {".wav", ".ogg", ".oga", ".opus", ".mp3", ".flac", ".aif", ".aiff", ".voc", ".au"};
	return kKnown.contains(ext);
}

Result<Sample, std::string> LoadSample(const std::filesystem::path &path) {
	auto wav = sdl3::AudioDecoder::DecodeFile(String(path.string()));
	if (!wav)
		return Err(std::string(std::string_view(wav.Error())));
	if (wav->samples.empty() || wav->spec.freq <= 0 || wav->spec.channels <= 0)
		return Err(std::string("empty file"));
	const int channels = std::min(wav->spec.channels, 2);
	const sdl3::AudioSpec from{static_cast<sdl3::AudioFormat>(wav->spec.format), wav->spec.channels, wav->spec.freq}, to{sdl3::AudioFormat::F32, channels, wav->spec.freq};
	auto convert = sdl3::AudioStream::Create(from, to);
	if (!convert)
		return Err(std::string(SDL_GetError()));
	if (!convert->PutData(std::span<const uint8_t>(wav->samples)) || !convert->Flush())
		return Err(std::string(SDL_GetError()));
	std::vector<float> data(size_t(std::max(0, convert->Available())) / sizeof(float));
	const int got = convert->GetData(std::span<float>(data));
	data.resize(size_t(std::max(0, got)) / sizeof(float));
	if (data.empty())
		return Err(std::string("empty file"));
	return Ok(MakeSample(path.stem().string(), audio::SampleBuffer::FromInterleaved(data, size_t(channels), float(wav->spec.freq))));
}

// ── Export ──────────────────────────────────────────────────────────────────

namespace {

/// Fichier provisoire renommé à la fin ; effacé si l'écriture n'aboutit pas.
class Output {
public:
	explicit Output(std::filesystem::path path) : m_path(std::move(path)), m_part(m_path.string() + ".part"), m_file(m_part, std::ios::binary | std::ios::trunc) {}
	~Output() {
		if (!m_done) {
			m_file.close();
			std::error_code ec;
			std::filesystem::remove(m_part, ec);
		}
	}
	Output(const Output &) = delete;
	Output &operator=(const Output &) = delete;
	bool Write(std::span<const std::byte> bytes) {
		m_file.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
		return bool(m_file);
	}
	bool Finish(std::span<const std::byte> header) {
		if (!header.empty()) {
			m_file.seekp(0);
			Write(header);
		}
		m_file.close();
		if (!m_file)
			return false;
		std::error_code ec;
		std::filesystem::rename(m_part, m_path, ec);
		m_done = !ec;
		return m_done;
	}

private:
	std::filesystem::path m_path, m_part;
	std::ofstream m_file;
	bool m_done = false;
};

std::string SafeName(std::string_view name) {
	std::string out;
	for (const char c : name)
		out += std::string_view("/\\:*?\"<>|").contains(c) || static_cast<unsigned char>(c) < 32 ? '_' : c;
	return out.empty() ? "track" : out;
}

} // namespace

Result<ExportReport, std::string> ExportProject(const Project &project, const ExportOptions &options, std::stop_token stop, std::atomic<float> *progress) {
	struct Job {
		std::filesystem::path path;
		Id only = 0;
	};
	std::vector<Job> jobs;
	if (options.stems) {
		std::set<std::string> names;
		for (const Track &t : project.tracks) {
			if (t.place != Place::Song || t.kind == TrackKind::Automation || t.Muted() || t.clips.empty())
				continue;
			const std::string base = std::format("{} - {}", options.path.stem().string(), SafeName(t.name));
			std::string name = base;
			for (int n = 2; !names.insert(name).second; ++n)
				name = std::format("{} ({})", base, n);
			jobs.push_back({options.path.parent_path() / (name + options.path.extension().string()), t.id});
		}
		if (jobs.empty())
			return Err(std::string("no audible track"));
	} else {
		jobs.push_back({options.path, 0});
	}

	ExportReport report;
	const auto fail = [&](std::string why) -> Result<ExportReport, std::string> {
		std::error_code ec;
		for (const std::filesystem::path &f : report.files)
			std::filesystem::remove(f, ec);
		return Err(std::move(why));
	};
	for (size_t i = 0; i < jobs.size(); ++i) {
		PlanBuilder builder(float(options.sampleRate)); // nœuds neufs : le rendu ne dépend de rien d'autre
		auto plan = builder.Build(project, {.loop = false, .only = jobs[i].only});
		if (!plan)
			return fail("invalid mixer graph");
		audio::RenderOptions render{.sampleRate = float(options.sampleRate), .tailSeconds = options.tailSeconds, .safetyLimiter = options.safetyLimiter, .stop = stop};
		if (options.loopOnly) {
			render.startTick = double(project.loopStart);
			plan->length = project.loopEnd;
		}
		if (progress)
			render.progress = [&, i](float f) { progress->store((float(i) + f) / float(jobs.size()), std::memory_order_relaxed); };
		Output out(jobs[i].path);
		if (!options.raw && !out.Write(audio::WavHeader(options.format, 2, uint32_t(options.sampleRate), 0)))
			return fail(std::format("cannot write {}", jobs[i].path.string()));
		std::vector<std::byte> bytes;
		const float gain = audio::FromDb(float(std::clamp(options.gainDb, -48.0, 48.0)));
		std::vector<float> scaled;
		const auto frames = audio::RenderOffline(std::move(plan), render, [&](std::span<const float> samples) {
			std::span<const float> toWrite = samples;
			if (gain != 1.f) {
				scaled.resize(samples.size());
				for (size_t k = 0; k < samples.size(); ++k)
					scaled[k] = samples[k] * gain;
				toWrite = scaled;
			}
			for (const float s : toWrite)
				report.peak = std::max(report.peak, std::abs(s));
			bytes.clear();
			audio::EncodeSamples(toWrite, options.format, bytes);
			return out.Write(bytes);
		});
		if (!frames)
			return fail(frames.Error());
		if (!out.Finish(options.raw ? std::vector<std::byte>{} : audio::WavHeader(options.format, 2, uint32_t(options.sampleRate), *frames)))
			return fail(std::format("cannot write {}", jobs[i].path.string()));
		report.files.push_back(jobs[i].path);
		report.seconds = std::max(report.seconds, double(*frames) / double(options.sampleRate));
	}
	return Ok(std::move(report));
}

} // namespace daw
