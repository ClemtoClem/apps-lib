// Tests du son : banque synthétisée, mixeur (niveaux, espace, musiques, voix), monde entendu, micro.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numeric>
#include <vector>

#include "mute/audio/microphone.hpp"
#include "mute/audio/sound_engine.hpp"
#include "mute/audio/world_audio.hpp"
#include "support.hpp"

using namespace mute;

namespace {

struct Level {
	double left = 0.0, right = 0.0;
	float top = 0.f;
	bool finite = true;
	[[nodiscard]] double Total() const { return left + right; }
};

Level Listen(SoundEngine &engine, float seconds) {
	std::vector<float> out(size_t(seconds * kSoundRate) * 2);
	engine.Render(out);
	Level l;
	for (size_t i = 0; i + 1 < out.size(); i += 2) {
		l.finite = l.finite && std::isfinite(out[i]) && std::isfinite(out[i + 1]);
		l.left += double(out[i]) * double(out[i]);
		l.right += double(out[i + 1]) * double(out[i + 1]);
		l.top = std::max({l.top, std::abs(out[i]), std::abs(out[i + 1])});
	}
	const double n = std::max(1.0, double(out.size() / 2));
	l.left = std::sqrt(l.left / n);
	l.right = std::sqrt(l.right / n);
	return l;
}

Settings Loud() {
	Settings s;
	s.masterVolume = s.sfxVolume = s.voiceVolume = s.musicVolume = 1.f;
	return s;
}

/// Fréquence moyenne (Hz), pondérée par l'énergie : sépare un grondement d'un crissement.
float Brightness(std::span<const float> data) {
	double slope = 0.0, energy = 1e-12;
	for (size_t i = 1; i < data.size(); ++i) {
		slope += std::pow(double(data[i] - data[i - 1]), 2.0);
		energy += double(data[i]) * double(data[i]);
	}
	return float(std::sqrt(slope / energy)) * kSoundRate / (2.f * kPi);
}

} // namespace

TEST(SoundBank, EverySoundIsCleanAndLoopsJoin) {
	const SoundBank bank;
	for (size_t i = 0; i < size_t(SoundId::Count); ++i) {
		const SoundId id = SoundId(i);
		CHECK(bank.Takes(id) > 0);
		for (size_t take = 0; take < bank.Takes(id); ++take) {
			const std::span<const float> data = bank.Take(id, take);
			ASSERT_TRUE(data.size() > 1000);
			float top = 0.f;
			double sum = 0.0;
			bool finite = true;
			for (const float v : data) {
				finite = finite && std::isfinite(v);
				top = std::max(top, std::abs(v));
				sum += double(v);
			}
			CHECK(finite);
			CHECK_LT(top, 0.92f);
			// Matières et meubles sont en plus ramenés à un niveau moyen commun.
			const bool evened = (id >= SoundId::ImpactGlass && id <= SoundId::BreakConcrete) || (id >= SoundId::SlideGlass && id <= SoundId::DrawerShutMetal);
			CHECK_GT(top, evened ? 0.2f : 0.88f);
			CHECK(std::abs(sum / double(data.size())) < 0.06); // pas de composante continue
			if (IsLoop(id)) { // le raccord ne saute pas plus que le signal lui-même
				float steepest = 0.f;
				for (size_t k = 1; k < data.size(); ++k)
					steepest = std::max(steepest, std::abs(data[k] - data[k - 1]));
				CHECK(std::abs(data.front() - data.back()) <= steepest * 1.01f);
			} else {
				CHECK(std::abs(data.back()) < 0.01f);
			}
		}
	}
	// Deux prises d'un même pas diffèrent.
	CHECK(!std::ranges::equal(bank.Take(SoundId::StepTile, 0), bank.Take(SoundId::StepTile, 1)));
	// Chaque créature a son timbre : pas lourds du Watcher, griffes du Crawler.
	CHECK(Brightness(bank.Take(PaceSound(Species::Watcher))) < 400.f);
	CHECK(Brightness(bank.Take(PaceSound(Species::Crawler))) > 1800.f);
	CHECK(Brightness(bank.Take(GrowlSound(Species::Watcher))) < Brightness(bank.Take(GrowlSound(Species::Shade))));
}

TEST(SoundBank, MaterialsAndFurnitureAreEvenlyLoud) {
	const SoundBank bank;
	const auto loudest = [&](SoundId id) { // valeur efficace du plus fort dixième de seconde
		const auto s = bank.Take(id);
		float best = 0.f;
		for (size_t at = 0; at + 4800 <= s.size(); at += 480) {
			float sum = 0.f;
			for (size_t i = at; i < at + 4800; ++i)
				sum += s[i] * s[i];
			best = std::max(best, std::sqrt(sum / 4800.f));
		}
		return 20.f * std::log10(best + 1e-9f);
	};
	for (int i = int(SoundId::ImpactGlass); i <= int(SoundId::BreakConcrete); ++i)
		CHECK_LT(loudest(SoundId(i)), -7.5f);
	for (int i = int(SoundId::CabinetOpenWood); i <= int(SoundId::DrawerShutMetal); ++i)
		CHECK_LT(loudest(SoundId(i)), -7.5f);
	for (int i = int(SoundId::SlideGlass); i <= int(SoundId::SlideConcrete); ++i)
		if (SoundId(i) != SoundId::SlideMetal)
			CHECK_LT(loudest(SoundId(i)), loudest(SoundId::SlideMetal) - 2.f); // le métal traîné domine
	for (size_t i = 0; i < size_t(PropKind::Count); ++i)
		if (HasOpenable(PropKind(i)))
			CHECK(FurnitureSound(PropKind(i), true) != FurnitureSound(PropKind(i), false));
}

TEST(SoundEngine, PlacesSoundsAndNeverClips) {
	SoundEngine engine;
	engine.ApplySettings(Loud());
	CHECK(Listen(engine, 0.2f).top == 0.f); // rien à jouer : silence exact
	engine.SetListener({.position = {0.f, 1.6f, 0.f}, .forward = {0.f, 0.f, -1.f}});
	const PlayOptions dry{.reverb = 0.f};
	engine.Play(SoundId::ImpactMetal, {4.f, 1.6f, 0.f}, dry);
	const Level right = Listen(engine, 0.5f);
	CHECK(right.right > right.left * 2.0);
	(void)Listen(engine, 1.f);
	CHECK_EQ(engine.ActiveSounds(), size_t(0));
	engine.Play(SoundId::ImpactMetal, {0.f, 1.6f, -30.f}, dry);
	const Level far = Listen(engine, 0.5f);
	CHECK(far.Total() < right.Total() * 0.4);
	(void)Listen(engine, 1.f);
	PlayOptions walled = dry;
	walled.occlusion = 0.72f;
	engine.Play(SoundId::ImpactMetal, {4.f, 1.6f, 0.f}, walled);
	const Level muffled = Listen(engine, 0.5f);
	CHECK(muffled.Total() < right.Total() * 0.6);
	CHECK(muffled.Total() > right.Total() * 0.05); // étouffé, pas effacé

	// Vacarme : le limiteur tient, et les sons en trop sont écartés.
	for (int i = 0; i < 300; ++i)
		engine.Play(SoundId::Scream, {float(i % 7) - 3.f, 1.f, -2.f}, {.volume = 2.4f});
	const Level loud = Listen(engine, 1.f);
	CHECK(loud.finite);
	CHECK(loud.top <= 1.f);
	CHECK(loud.top > 0.5f);
	CHECK(engine.ActiveSounds() <= 64);
}

TEST(SoundEngine, MusicFollowsTheScene) {
	const std::filesystem::path music = ResolveAsset("music");
	if (!std::filesystem::exists(music / "theme.wav"))
		SKIP("musiques absentes");
	SoundEngine engine(music);
	Settings s = Loud();
	engine.ApplySettings(s);
	(void)engine.Open(); // sans périphérique audio, les musiques se chargent quand même
	engine.Close();
	ASSERT_TRUE(engine.WaitForMusic(20.f));
	engine.SetScene(Scene::Menu);
	(void)Listen(engine, 3.f);
	const Level theme = Listen(engine, 6.f);
	CHECK(theme.finite);
	CHECK(theme.Total() > 0.01);
	engine.SetScene(Scene::Mission, MapId::Mall);
	(void)Listen(engine, 3.f);
	const Level calm = Listen(engine, 8.f);
	CHECK(calm.Total() > 0.0005);
	CHECK(calm.Total() < theme.Total());
	engine.SetThreat(1.f, true);
	(void)Listen(engine, 1.f);
	const Level chase = Listen(engine, 8.f);
	CHECK(chase.Total() > calm.Total() * 1.5);
	engine.SetThreat(0.f, false);
	(void)Listen(engine, 4.f);
	CHECK(Listen(engine, 8.f).Total() < chase.Total() * 0.7);
	s.musicVolume = 0.f;
	engine.ApplySettings(s);
	engine.SetScene(Scene::Silent);
	(void)Listen(engine, 3.f);
	CHECK(Listen(engine, 0.5f).top < 1e-4f);
}

TEST(SoundEngine, VoiceIsContinuousAcrossPackets) {
	SoundEngine engine;
	engine.ApplySettings(Loud());
	std::vector<float> packet(960);
	float phase = 0.f;
	const auto next = [&] {
		for (float &v : packet) {
			v = 0.3f * std::sin(phase);
			phase += 2.f * kPi * 200.f / kSoundRate;
		}
	};
	// Paquets de 20 ms livrés à temps : une sinusoïde reste une sinusoïde, sans aucun clic.
	std::vector<float> all, out(960 * 2);
	for (int i = 0; i < 3; ++i) {
		next();
		engine.PushVoice(7, packet, false);
	}
	for (int i = 0; i < 40; ++i) {
		next();
		engine.PushVoice(7, packet, false);
		engine.Render(out);
		for (size_t k = 0; k < out.size(); k += 2)
			all.push_back(out[k]);
	}
	float steepest = 0.f, top = 0.f;
	for (size_t i = 1; i < all.size(); ++i) {
		steepest = std::max(steepest, std::abs(all[i] - all[i - 1]));
		top = std::max(top, std::abs(all[i]));
	}
	CHECK(top > 0.1f);
	CHECK(steepest < top * 2.f * kPi * 200.f / kSoundRate * 1.3f);
}

TEST(WorldAudio, HearsStepsMonstersAndDanger) {
	MissionSimulation sim;
	test::StartSmall(sim);
	SoundEngine engine;
	engine.ApplySettings(Loud());
	WorldAudio world(engine);
	const auto update = [&](float seconds) {
		for (int i = 0; i < int(seconds * kSimHz); ++i) {
			sim.Step(kSimDt);
			for (const SimEvent &e : sim.TakeEvents())
				world.Hear(e, sim, 1);
			const PlayerView p = *sim.Player(1);
			world.Update(sim, 1, {.position = test::Eye(sim, 1), .forward = LookDirection(p.yaw, p.pitch)}, kSimDt);
		}
	};
	update(0.2f);
	(void)Listen(engine, 1.f);
	PlayerSimInput walk;
	walk.moveForward = 1.f;
	walk.yaw = sim.Player(1)->yaw;
	sim.SetPlayerInput(1, walk);
	update(1.f);
	CHECK(Listen(engine, 0.5f).Total() > 0.001);
	sim.SetPlayerInput(1, {});
	CHECK(world.Tension() < 0.05f);
	CHECK(!world.Chased());
	(void)sim.SpawnMonster(Species::Watcher, sim.Player(1)->feet + FVector3{0.f, 0.f, -2.5f});
	update(1.5f);
	CHECK(world.Tension() > 0.3f);
	CHECK(Listen(engine, 1.f).Total() > 0.001); // on l'entend respirer
	world.Reset();
	CHECK(world.Tension() == 0.f);
}

TEST(Microphone, ClosedDeviceStaysQuiet) {
	Microphone mic;
	VoiceSender sender;
	std::vector<VoicePacketOut> packets;
	mic.Poll({}, sender, true, false, 1000, packets);
	CHECK(!mic.IsOpen());
	CHECK(!mic.Speaking());
	CHECK(packets.empty());
	CHECK(mic.Heard().empty());
}

// Régression : la réverbération sortait 20 dB au-dessus du son direct et l'eau saturait la sortie.
TEST(SoundEngine, ReverbStaysUnderTheSound) {
	for (const float volume : {60.f, 300.f, 3000.f})
		for (const SoundId id : {SoundId::StepTile, SoundId::StepWater, SoundId::ImpactMetal, SoundId::DoorSlam}) {
			double level[2] = {};
			float tail = 0.f, top = 0.f;
			for (const bool wet : {false, true}) {
				SoundEngine engine;
				engine.ApplySettings(Loud());
				engine.SetRoom(volume, 0.12f);
				engine.SetListener({.position = {0.f, 1.6f, 0.f}, .forward = {0.f, 0.f, -1.f}});
				(void)Listen(engine, 1.f); // la pièce est en place
				PlayOptions o{.volume = 0.3f};
				if (!wet)
					o.reverb = 0.f;
				engine.Play(id, {0.f, 0.f, -0.5f}, o);
				const Level near = Listen(engine, 1.5f);
				level[wet] = near.Total();
				if (wet) {
					top = near.top;
					(void)Listen(engine, 1.f);
					tail = Listen(engine, 0.5f).top;
				}
			}
			CHECK(level[1] > level[0] * 1.002); // la pièce s'entend…
			CHECK(level[1] < level[0] * 1.35);	// … sans couvrir le son
			CHECK(tail < top * 0.02f);			// et se tait en 2,5 s, même dans un hall
		}
}

TEST(WorldAudio, WaterIsNotDeafening) {
	LevelData level = BuiltinFacilityLevel();
	for (Room &room : level.rooms)
		room.wear = Wear::Flooded;
	level.machines.clear();
	MissionSimulation sim;
	sim.Reset(level, {}, GameMode::Solo);
	sim.SetDirector(false);
	(void)sim.AddPlayer(1, "robot");
	sim.BeginMission();
	test::Run(sim, 0.6f);
	(void)sim.TakeEvents();
	const FVector3 feet = sim.Player(1)->feet;
	// Marche (48 dB, celle du Cauchemar) puis course (60 dB), avec le bruit propre à chaque sol.
	const auto walk = [&](FloorKind floor, float db) {
		SoundEngine engine;
		engine.ApplySettings(Loud());
		WorldAudio world(engine);
		world.Update(sim, 1, {.position = test::Eye(sim, 1), .forward = {0.f, 0.f, -1.f}}, kSimDt);
		Level loudest;
		for (int i = 0; i < 8; ++i) {
			SimEvent e;
			e.type = SimEvent::Type::Footstep;
			e.player = 1;
			e.detail = uint8_t(floor);
			e.position = feet;
			e.intensity = db + FloorNoiseDb(floor);
			world.Hear(e, sim, 1);
			const Level heard = Listen(engine, 0.45f);
			if (heard.Total() > loudest.Total())
				loudest = heard;
		}
		return loudest;
	};
	const Level water = walk(FloorKind::Water, 48.f), tile = walk(FloorKind::Tile, 48.f), splash = walk(FloorKind::Water, 60.f);
	CHECK(tile.Total() > 0.008); // les pas restent audibles
	CHECK(water.Total() < tile.Total() * 1.6);
	CHECK(water.top < 0.25f);
	CHECK(splash.top < 0.4f);
	CHECK(splash.Total() > water.Total());
	// À l'arrêt, tout le lieu sous l'eau : quelques gouttes, pas une averse.
	SoundEngine engine;
	engine.ApplySettings(Loud());
	WorldAudio world(engine);
	Level still;
	for (int i = 0; i < 40; ++i) {
		world.Update(sim, 1, {.position = test::Eye(sim, 1), .forward = {0.f, 0.f, -1.f}}, 0.1f);
		const Level heard = Listen(engine, 0.2f);
		still.top = std::max(still.top, heard.top);
		still.left = std::max(still.left, heard.left);
	}
	CHECK(still.top > 0.f);
	CHECK(still.top < 0.15f);
	CHECK(still.left < 0.04);
}
