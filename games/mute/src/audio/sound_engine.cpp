// Définitions de mute/audio/sound_engine.hpp
#include "mute/audio/sound_engine.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <vector>

#include <audio/reverb.hpp>
#include <audio/synth.hpp>
#include <sdl3/input/audio.hpp>

namespace mute {

namespace {

constexpr size_t kBlock = 512;
constexpr size_t kMaxSounds = 64;
constexpr size_t kVoiceStart = 1920; ///< échantillons d'avance avant de jouer une voix (40 ms)
constexpr size_t kVoiceLimit = 14400; ///< au-delà, on saute pour rattraper le retard (300 ms)

enum class Track : uint8_t { Theme, Lobby, Transit, Industrial, Office, Public, Lab, Tension, Chase, StingQuota, StingSpotted, StingJoin, StingLaunch, Win, Lose, Count };
constexpr std::array<const char *, size_t(Track::Count)> kFiles = {"theme", "lobby", "transit", "amb_industrial", "amb_office", "amb_public", "amb_lab", "tension", "chase",
																  "sting_quota", "sting_spotted", "sting_join", "sting_launch", "win", "lose"};
constexpr bool OneShot(Track t) { return t >= Track::StingQuota; }

Track AmbienceOf(MapId map) {
	switch (map) {
	case MapId::Offices:
	case MapId::Apartments: return Track::Office;
	case MapId::Mall:
	case MapId::Museum: return Track::Public;
	case MapId::Research: return Track::Lab;
	default: return Track::Industrial;
	}
}

using Block = std::array<float, kBlock>;

struct Sound {
	std::span<const float> data;
	double at = 0.0;
	FVector3 position{};
	PlayOptions options;
	std::unique_ptr<audio::SpatialVoice> spatial; ///< nul : son sans position
};

struct Clip {
	std::vector<int16_t> pcm; ///< stéréo entrelacé, 48 kHz
	std::atomic<bool> ready{false};
};

struct TrackState {
	float gain = 0.f, target = 0.f;
	size_t at = 0;
	bool playing = false; ///< morceau joué une fois
};

struct LoopState {
	LoopSource source;
	float gain = 0.f;
	double at = 0.0;
	bool wanted = true;
	audio::SpatialVoice spatial{kSoundRate};
};

struct VoiceStream {
	std::vector<float> queue;
	size_t at = 0;
	bool running = false, radio = false;
	float level = 0.f; ///< fondu d'entrée et de sortie
	FVector3 position{};
	float occlusion = 0.f;
	bool placed = false;
	audio::SpatialVoice spatial{kSoundRate};
};

} // namespace

struct SoundEngine::Impl {
	SoundBank bank;
	std::filesystem::path folder;
	std::array<Clip, size_t(Track::Count)> clips;
	Dice dice{0x4d555445}; ///< choix des prises, côté jeu

	/// Demandes du jeu, relevées au début de chaque bloc.
	struct Voice {
		uint16_t sender;
		bool radio;
		std::vector<float> samples;
	};
	struct Place {
		FVector3 position{};
		float occlusion = 0.f;
	};
	struct Inbox {
		Settings settings;
		audio::ListenerPose listener;
		Scene scene = Scene::Silent;
		Track ambience = Track::Industrial;
		float tension = 0.f;
		bool chase = false;
		float roomSize = 0.3f, damping = 0.45f, wet = 1.f;
		std::vector<Sound> sounds;
		std::vector<Voice> voices;
		std::map<uint16_t, Place> places;
		std::optional<std::vector<LoopSource>> loops;
		uint32_t stingers = 0; ///< bit par `Stinger`
	};
	std::mutex mutex;
	Inbox inbox;

	// État du mixeur : ne concerne que le thread qui appelle `Render`.
	Inbox now;
	Scene playing = Scene::Silent;
	std::vector<Sound> sounds;
	std::map<uint32_t, LoopState> loops;
	std::map<uint16_t, VoiceStream> voices;
	std::array<TrackState, size_t(Track::Count)> tracks;
	audio::Reverb reverbLeft{kSoundRate}, reverbRight{kSoundRate, 23.f};
	audio::Limiter limiter{0.92f, 0.22f};
	float duck = 1.f; ///< la musique s'efface sous les voix
	float wetGain = 0.f; ///< retour de la réverbération, suivi en douceur d'une pièce à l'autre
	Block left{}, right{}, send{}, mono{};
	std::atomic<size_t> active{0};
	std::atomic<float> peak{0.f};

	std::unique_ptr<sdl3::AudioStream> stream;
	std::jthread loader; ///< en dernier : s'arrête avant que le reste ne soit détruit

	void Load(const std::stop_token &stop);
	void Collect();
	void MixMusic(size_t frames);
	void MixSounds(size_t frames);
	void MixLoops(size_t frames);
	void MixVoices(size_t frames);
	void Place(audio::SpatialVoice &voice, const FVector3 &position, const PlayOptions &options, float gain, size_t frames);
	void RenderBlock(float *stereo, size_t frames);
};

void SoundEngine::Impl::Load(const std::stop_token &stop) {
	// Par ordre d'écoute : le thème du menu d'abord.
	for (size_t i = 0; i < clips.size() && !stop.stop_requested(); ++i) {
		const std::string name = std::string(kFiles[i]) + ".wav";
		const std::filesystem::path path = folder.empty() ? ResolveAsset("music/" + name) : folder / name;
		auto wav = sdl3::LoadWav(String(path.string()));
		if (wav.IsOk() && wav.Value().spec.format == SDL_AUDIO_S16 && wav.Value().spec.channels == 2 && wav.Value().spec.freq == int(kSoundRate)) {
			const std::vector<uint8_t> &bytes = wav.Value().samples;
			clips[i].pcm.resize(bytes.size() / sizeof(int16_t));
			std::memcpy(clips[i].pcm.data(), bytes.data(), clips[i].pcm.size() * sizeof(int16_t));
		}
		clips[i].ready.store(true, std::memory_order_release);
	}
}

void SoundEngine::Impl::Collect() {
	std::optional<std::vector<LoopSource>> fresh;
	std::vector<Voice> spoken;
	uint32_t stingers = 0;
	{
		std::scoped_lock lock(mutex);
		std::ranges::move(inbox.sounds, std::back_inserter(sounds));
		inbox.sounds.clear();
		spoken.swap(inbox.voices);
		fresh.swap(inbox.loops);
		stingers = std::exchange(inbox.stingers, 0u);
		now.settings = inbox.settings;
		now.listener = inbox.listener;
		now.scene = inbox.scene;
		now.ambience = inbox.ambience;
		now.tension = inbox.tension;
		now.chase = inbox.chase;
		now.roomSize = inbox.roomSize;
		now.damping = inbox.damping;
		now.wet = inbox.wet;
		for (const auto &[sender, place] : inbox.places)
			if (const auto it = voices.find(sender); it != voices.end()) {
				it->second.position = place.position;
				it->second.occlusion = place.occlusion;
				it->second.placed = true;
			}
	}
	// Trop de sons à la fois : les plus anciens cèdent la place.
	if (sounds.size() > kMaxSounds)
		sounds.erase(sounds.begin(), sounds.begin() + std::ptrdiff_t(sounds.size() - kMaxSounds));
	if (fresh) {
		for (auto &[key, loop] : loops)
			loop.wanted = false;
		for (const LoopSource &source : *fresh) {
			LoopState &loop = loops[source.key];
			loop.wanted = true;
			loop.source = source;
		}
	}
	for (Voice &v : spoken) {
		VoiceStream &s = voices[v.sender];
		s.radio = v.radio;
		s.queue.erase(s.queue.begin(), s.queue.begin() + std::ptrdiff_t(s.at));
		s.at = 0;
		s.queue.insert(s.queue.end(), v.samples.begin(), v.samples.end());
		if (s.queue.size() > kVoiceLimit)
			s.queue.erase(s.queue.begin(), s.queue.end() - std::ptrdiff_t(kVoiceStart));
	}
	const auto start = [&](Track t) { tracks[size_t(t)] = {.gain = 1.f, .target = 1.f, .at = 0, .playing = true}; };
	for (uint32_t i = 0; i < 4; ++i) // même ordre que `Stinger`
		if ((stingers & (1u << i)) != 0)
			start(Track(uint32_t(Track::StingQuota) + i));
	if (now.scene != playing) {
		playing = now.scene;
		for (const Track t : {Track::Win, Track::Lose, Track::StingQuota, Track::StingSpotted})
			if (tracks[size_t(t)].playing)
				tracks[size_t(t)].target = 0.f;
		if (playing == Scene::Won)
			start(Track::Win);
		if (playing == Scene::Lost)
			start(Track::Lose);
	}
}

void SoundEngine::Impl::MixMusic(size_t frames) {
	const bool mission = playing == Scene::Mission;
	const auto want = [&](Track t) -> float {
		if (OneShot(t))
			return tracks[size_t(t)].target;
		if (t == Track::Theme)
			return playing == Scene::Menu ? 1.f : 0.f;
		if (t == Track::Lobby)
			return playing == Scene::Lobby ? 1.f : 0.f;
		if (t == Track::Transit)
			return playing == Scene::Transit ? 1.f : 0.f;
		if (t == Track::Tension)
			return mission && !now.chase ? now.tension : 0.f;
		if (t == Track::Chase)
			return mission && now.chase ? 1.f : 0.f;
		return mission && t == now.ambience ? (now.chase ? 0.6f : 1.f) : 0.f;
	};
	const float volume = now.settings.musicVolume * duck;
	for (size_t i = 0; i < tracks.size(); ++i) {
		TrackState &s = tracks[i];
		const Track t = Track(i);
		const Clip &clip = clips[i];
		s.target = want(t);
		if (!clip.ready.load(std::memory_order_acquire) || clip.pcm.empty() || (OneShot(t) && !s.playing))
			continue;
		const float seconds = t == Track::Chase ? (s.target > s.gain ? 0.35f : 2.5f) : OneShot(t) ? 0.4f : 1.8f;
		const float step = 1.f / (seconds * kSoundRate);
		if (s.gain <= 0.f && s.target <= 0.f) {
			s.playing = false;
			if (t == Track::Chase || t <= Track::Transit)
				s.at = 0; // reprendra par son attaque
			continue;
		}
		const size_t total = clip.pcm.size() / 2;
		for (size_t k = 0; k < frames; ++k) {
			s.gain = s.gain < s.target ? std::min(s.target, s.gain + step) : std::max(s.target, s.gain - step);
			const float g = s.gain * s.gain * volume / 32768.f;
			left[k] += float(clip.pcm[s.at * 2]) * g;
			right[k] += float(clip.pcm[s.at * 2 + 1]) * g;
			if (++s.at >= total) {
				s.at = 0;
				if (OneShot(t)) {
					s = {};
					break;
				}
			}
		}
	}
}

void SoundEngine::Impl::Place(audio::SpatialVoice &voice, const FVector3 &position, const PlayOptions &options, float gain, size_t frames) {
	audio::SpatialSource source;
	source.position = position;
	source.gain = gain;
	source.referenceDistance = options.reference;
	source.maxDistance = options.reach;
	source.rolloff = 1.f / std::max(options.reference, 0.5f);
	source.occlusion = options.occlusion;
	source.lowPassHz = options.lowPassHz;
	if (!now.settings.spatialAudio) // écoute centrée : la distance reste, la direction disparaît
		source.position = now.listener.position + now.listener.Forward() * position.Distance(now.listener.position);
	voice.Process(source, now.listener, kSoundRate, std::span<const float>(mono.data(), frames), std::span<float>(left.data(), frames), std::span<float>(right.data(), frames), true);
	// Le champ réverbéré décroît moins vite que le son direct : au loin, on n'entend plus que lui.
	const float distance = position.Distance(now.listener.position);
	const float far = std::clamp(1.f - distance / std::max(options.reach, 1.f), 0.f, 1.f);
	const float wet = gain * options.reverb * far * far * (1.f - 0.6f * options.occlusion) / (1.f + 0.06f * distance);
	for (size_t i = 0; i < frames; ++i)
		send[i] += mono[i] * wet;
}

/// Lit `frames` échantillons à la vitesse `pitch` ; faux quand un son non bouclé est fini.
static bool Read(std::span<const float> data, double &at, float pitch, bool loop, std::span<float> out) {
	const double size = double(data.size());
	for (float &v : out) {
		if (at >= size - 1.0) {
			if (!loop) {
				v = 0.f;
				continue;
			}
			if (at >= size)
				at -= size;
		}
		const size_t i = size_t(at), next = i + 1 < data.size() ? i + 1 : 0;
		const float k = float(at - double(i));
		v = data[i] + (data[next] - data[i]) * k;
		at += double(pitch);
	}
	return loop || at < size - 1.0;
}

void SoundEngine::Impl::MixSounds(size_t frames) {
	const float volume = now.settings.sfxVolume;
	std::erase_if(sounds, [&](Sound &s) {
		if (s.data.size() < 2)
			return true;
		const bool more = Read(s.data, s.at, s.options.pitch, false, std::span<float>(mono.data(), frames));
		const float gain = s.options.volume * volume;
		if (s.spatial)
			Place(*s.spatial, s.position, s.options, gain, frames);
		else
			for (size_t i = 0; i < frames; ++i) {
				left[i] += mono[i] * gain * 0.7071f;
				right[i] += mono[i] * gain * 0.7071f;
			}
		return !more;
	});
}

void SoundEngine::Impl::MixLoops(size_t frames) {
	const float k = 1.f - std::exp(-float(frames) / (0.35f * kSoundRate));
	std::erase_if(loops, [&](auto &entry) {
		LoopState &loop = entry.second;
		loop.gain += ((loop.wanted ? loop.source.options.volume : 0.f) - loop.gain) * k;
		if (!loop.wanted && loop.gain < 0.002f)
			return true;
		const std::span<const float> data = bank.Take(loop.source.sound);
		if (data.size() < 2)
			return true;
		(void)Read(data, loop.at, loop.source.options.pitch, true, std::span<float>(mono.data(), frames));
		Place(loop.spatial, loop.source.position, loop.source.options, loop.gain * now.settings.sfxVolume, frames);
		return false;
	});
}

void SoundEngine::Impl::MixVoices(size_t frames) {
	bool heard = false;
	for (auto &[sender, s] : voices) {
		const size_t ready = s.queue.size() - s.at;
		if (!s.running && ready >= kVoiceStart)
			s.running = true;
		if (!s.running)
			continue;
		const size_t take = std::min(ready, frames);
		for (size_t i = 0; i < frames; ++i) {
			s.level = i < take ? std::min(1.f, s.level + 1.f / 240.f) : std::max(0.f, s.level - 1.f / 240.f);
			mono[i] = i < take ? s.queue[s.at + i] * s.level : 0.f;
		}
		s.at += take;
		if (take < frames) { // file à sec : on reconstitue l'avance avant de reprendre
			s.running = false;
			s.level = 0.f;
		}
		heard = true;
		const float gain = now.settings.voiceVolume;
		if (s.radio) {
			audio::SpatialSource source;
			source.gain = gain * 1.1f;
			source.radio = true;
			s.spatial.Process(source, now.listener, kSoundRate, std::span<const float>(mono.data(), frames), std::span<float>(left.data(), frames), std::span<float>(right.data(), frames), true);
		} else if (s.placed) {
			Place(s.spatial, s.position, {.occlusion = s.occlusion, .reverb = 0.2f, .reference = 2.f, .reach = 28.f}, gain * 1.4f, frames);
		} else { // son propre micro, à l'essai
			for (size_t i = 0; i < frames; ++i) {
				left[i] += mono[i] * gain * 0.7f;
				right[i] += mono[i] * gain * 0.7f;
			}
		}
	}
	const float k = 1.f - std::exp(-float(frames) / ((heard ? 0.08f : 0.8f) * kSoundRate));
	duck += ((heard ? 0.55f : 1.f) - duck) * k;
}

void SoundEngine::Impl::RenderBlock(float *stereo, size_t frames) {
	Collect();
	left.fill(0.f);
	right.fill(0.f);
	send.fill(0.f);
	MixMusic(frames);
	MixSounds(frames);
	MixLoops(frames);
	MixVoices(frames);

	for (audio::Reverb *r : {&reverbLeft, &reverbRight}) {
		r->SetRoomSize(now.roomSize);
		r->SetDamping(now.damping);
	}
	// Les peignes de la réverbération amplifient de 25 dB : ramenée à 1, la queue reste sous le son.
	const float wetTarget = now.wet / reverbLeft.WetGain(), glide = 1.f - std::exp(-1.f / (0.15f * kSoundRate));
	Block wetRight = send;
	reverbLeft.Process(send.data(), frames);
	reverbRight.Process(wetRight.data(), frames);
	float top = 0.f;
	for (size_t i = 0; i < frames; ++i) {
		wetGain += (wetTarget - wetGain) * glide;
		float l = (left[i] + send[i] * wetGain) * now.settings.masterVolume, r = (right[i] + wetRight[i] * wetGain) * now.settings.masterVolume;
		limiter.Process(l, r, kSoundRate);
		stereo[i * 2] = std::clamp(l, -1.f, 1.f);
		stereo[i * 2 + 1] = std::clamp(r, -1.f, 1.f);
		top = std::max({top, std::abs(l), std::abs(r)});
	}
	peak.store(std::max(top, peak.load(std::memory_order_relaxed) * 0.9f), std::memory_order_relaxed);
	active.store(sounds.size(), std::memory_order_relaxed);
}

SoundEngine::SoundEngine(std::filesystem::path music) : m_impl(std::make_unique<Impl>()) {
	m_impl->folder = std::move(music);
	m_impl->reverbLeft.SetMix(1.f);
	m_impl->reverbRight.SetMix(1.f);
}

SoundEngine::~SoundEngine() { Close(); }

bool SoundEngine::Open() {
	Impl &im = *m_impl;
	if (!im.loader.joinable())
		im.loader = std::jthread([&im](const std::stop_token &stop) { im.Load(stop); });
	if (im.stream)
		return true;
	const auto fill = [](void *user, SDL_AudioStream *out, int missing, int) {
		std::array<float, kBlock * 2> block;
		for (int left = missing; left > 0;) {
			const size_t frames = std::min(kBlock, size_t(left) / (2 * sizeof(float)) + 1);
			static_cast<SoundEngine *>(user)->Render(std::span<float>(block.data(), frames * 2));
			const int bytes = int(frames * 2 * sizeof(float));
			if (!SDL_PutAudioStreamData(out, block.data(), bytes))
				return;
			left -= bytes;
		}
	};
	auto stream = sdl3::AudioStream::OpenPlayback({sdl3::AudioFormat::F32, 2, int(kSoundRate)}, SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, fill, this);
	if (stream.IsError())
		return false;
	im.stream = std::make_unique<sdl3::AudioStream>(std::move(stream.Value()));
	return im.stream->Resume();
}

void SoundEngine::Close() {
	m_impl->stream.reset(); // SDL attend la fin du rappel en cours
}

bool SoundEngine::IsOpen() const noexcept { return m_impl->stream != nullptr; }

void SoundEngine::ApplySettings(const Settings &settings) {
	std::scoped_lock lock(m_impl->mutex);
	m_impl->inbox.settings = settings;
	for (float *v : {&m_impl->inbox.settings.masterVolume, &m_impl->inbox.settings.sfxVolume, &m_impl->inbox.settings.voiceVolume, &m_impl->inbox.settings.musicVolume})
		*v = std::clamp(*v, 0.f, 1.5f);
}

void SoundEngine::SetScene(Scene scene, MapId map) {
	std::scoped_lock lock(m_impl->mutex);
	m_impl->inbox.scene = scene;
	m_impl->inbox.ambience = AmbienceOf(map);
	if (scene != Scene::Mission) {
		m_impl->inbox.tension = 0.f;
		m_impl->inbox.chase = false;
		m_impl->inbox.loops.emplace();
	}
}

void SoundEngine::SetThreat(float tension, bool chase) {
	std::scoped_lock lock(m_impl->mutex);
	m_impl->inbox.tension = std::clamp(tension, 0.f, 1.f);
	m_impl->inbox.chase = chase;
}

void SoundEngine::PlayStinger(Stinger stinger) {
	std::scoped_lock lock(m_impl->mutex);
	m_impl->inbox.stingers |= 1u << uint32_t(stinger);
}

void SoundEngine::SetRoom(float volume, float softness) {
	// Durée de la queue : 0,6 s dans un placard de 20 m³, 1,4 s dans un hall de 5000 m³.
	const float seconds = std::clamp(0.6f + 0.8f * std::log(std::max(volume, 20.f) / 20.f) / std::log(250.f), 0.6f, 1.4f);
	const float soft = std::clamp(softness, 0.f, 1.f);
	std::scoped_lock lock(m_impl->mutex);
	m_impl->inbox.roomSize = audio::Reverb::RoomSizeFor(seconds * (1.f - 0.45f * soft));
	m_impl->inbox.damping = 0.35f + 0.5f * soft;
	m_impl->inbox.wet = 1.f - 0.4f * soft;
}

void SoundEngine::SetListener(const audio::ListenerPose &pose) {
	std::scoped_lock lock(m_impl->mutex);
	m_impl->inbox.listener = pose;
}

void SoundEngine::Play(SoundId id, const FVector3 &position, const PlayOptions &options) {
	Impl &im = *m_impl;
	Sound s;
	s.data = im.bank.Take(id, size_t(im.dice.Next() & 0xffff));
	s.position = position;
	s.options = options;
	s.options.pitch = std::clamp(options.pitch * im.dice.Range(0.96f, 1.04f), 0.25f, 4.f);
	s.spatial = std::make_unique<audio::SpatialVoice>(kSoundRate);
	std::scoped_lock lock(im.mutex);
	if (im.inbox.sounds.size() < kMaxSounds)
		im.inbox.sounds.push_back(std::move(s));
}

void SoundEngine::PlayLocal(SoundId id, float volume, float pitch) {
	Impl &im = *m_impl;
	Sound s;
	s.data = im.bank.Take(id, size_t(im.dice.Next() & 0xffff));
	s.options.volume = volume;
	s.options.pitch = std::clamp(pitch, 0.25f, 4.f);
	std::scoped_lock lock(im.mutex);
	if (im.inbox.sounds.size() < kMaxSounds)
		im.inbox.sounds.push_back(std::move(s));
}

void SoundEngine::SetLoops(std::span<const LoopSource> loops) {
	std::vector<LoopSource> copy(loops.begin(), loops.end());
	std::scoped_lock lock(m_impl->mutex);
	m_impl->inbox.loops = std::move(copy);
}

void SoundEngine::PushVoice(uint16_t sender, std::span<const float> samples, bool radio) {
	std::vector<float> copy(samples.begin(), samples.end());
	std::scoped_lock lock(m_impl->mutex);
	if (m_impl->inbox.voices.size() < 256)
		m_impl->inbox.voices.push_back({sender, radio, std::move(copy)});
}

void SoundEngine::SetVoiceSource(uint16_t sender, const FVector3 &position, float occlusion) {
	std::scoped_lock lock(m_impl->mutex);
	m_impl->inbox.places[sender] = {position, occlusion};
}

void SoundEngine::Render(std::span<float> stereo) {
	for (size_t at = 0; at + 1 < stereo.size();) {
		const size_t frames = std::min(kBlock, (stereo.size() - at) / 2);
		m_impl->RenderBlock(stereo.data() + at, frames);
		at += frames * 2;
	}
}

size_t SoundEngine::ActiveSounds() const noexcept { return m_impl->active.load(std::memory_order_relaxed); }
float SoundEngine::Peak() const noexcept { return std::min(1.f, m_impl->peak.load(std::memory_order_relaxed)); }

bool SoundEngine::WaitForMusic(float seconds) const {
	const auto limit = std::chrono::steady_clock::now() + std::chrono::duration<float>(seconds);
	const auto loaded = [&] { return std::ranges::all_of(m_impl->clips, [](const Clip &c) { return c.ready.load(std::memory_order_acquire); }); };
	while (!loaded() && std::chrono::steady_clock::now() < limit)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	return loaded() && std::ranges::all_of(m_impl->clips, [](const Clip &c) { return !c.pcm.empty(); });
}

} // namespace mute
