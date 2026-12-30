// Tests des extensions audio de MUTE : capture microphone, spatialisation 3D et champ acoustique.
#include <cpp-maker/test.hpp>

#include <array>
#include <algorithm>
#include <cmath>
#include <vector>

#include <audio/acoustic.hpp>
#include <audio/capture.hpp>
#include <audio/spatial.hpp>
#include <physics/world.hpp>

namespace {

constexpr float kPi = 3.14159265f;

/// Mur vertical de 4 m × 4 m dans le plan z = 0 (deux triangles).
void AddWall(physics::World &world, float z = 0.f, physics::UserId user = physics::kWorld) {
	const math::FVector3 a{-2.f, 0.f, z}, b{2.f, 0.f, z}, c{2.f, 4.f, z}, d{-2.f, 4.f, z};
	const std::array<math::FVector3, 6> tris = {a, b, c, a, c, d};
	world.AddTriangles(tris, user);
}

/// Mur avec une ouverture au centre (deux panneaux latéraux), pour tester un rayon dégagé.
void AddWallWithGap(physics::World &world, float z = 0.f) {
	for (float sx : {-1.f, 1.f}) {
		const float x0 = sx > 0 ? 0.6f : -2.5f, x1 = sx > 0 ? 2.5f : -0.6f;
		const std::array<math::FVector3, 6> tris = {
			math::FVector3{x0, 0.f, z}, math::FVector3{x1, 0.f, z}, math::FVector3{x1, 4.f, z},
			math::FVector3{x0, 0.f, z}, math::FVector3{x1, 4.f, z}, math::FVector3{x0, 4.f, z},
		};
		world.AddTriangles(tris);
	}
}

} // namespace

TEST(Capture, RingBufferDownmixAndGate) {
	audio::CaptureConfig cfg;
	cfg.sampleRate = 48000;
	cfg.gain = 1.f;
	cfg.gateThresholdDb = -30.f;
	cfg.gateAttackSeconds = 0.001f;
	cfg.gateReleaseSeconds = 0.010f;
	cfg.highPassHz = 0.f;
	audio::CaptureProcessor cap(cfg, 1024);
	CHECK_EQ(cap.Available(), size_t(0));

	// Stéréo entrelacé : (L=0.5, R=0.1) → mono 0.3.
	const std::vector<float> stereo = {0.5f, 0.1f, 0.5f, 0.1f, 0.5f, 0.1f, 0.5f, 0.1f};
	cap.PushInterleaved(stereo, 2);
	CHECK_EQ(cap.Available(), size_t(4));
	std::array<float, 4> mono{};
	CHECK_EQ(cap.Pop(mono), size_t(4));
	for (float v : mono)
		CHECK_NEAR(v, 0.3f, 1e-6f);
	(void)cap.ProcessMono(mono);

	// Silence : le gate reste fermé et atténue fortement la sortie.
	std::vector<float> quiet(480, 0.0005f); // ≈ −66 dBFS
	const audio::CaptureFrame fq = cap.ProcessMono(quiet);
	CHECK(fq.rmsDb < -50.f);
	CHECK(fq.rmsDb > -80.f);
	CHECK(!fq.voiceActive);
	CHECK(fq.gateGain < 0.05f);
	CHECK(quiet.back() < 0.001f);

	// Signal fort : ouverture du gate en quelques blocs.
	std::vector<float> loud(480);
	for (size_t i = 0; i < loud.size(); ++i)
		loud[i] = 0.25f * std::sin(2.f * kPi * 440.f * float(i) / 48000.f); // ≈ −15 dBFS
	cap.ProcessMono(loud); // premier bloc : attaque partielle
	const audio::CaptureFrame fl = cap.ProcessMono(loud);
	CHECK(fl.rmsDb > -20.f);
	CHECK(fl.voiceActive);
	CHECK(fl.gateGain > 0.95f);
	CHECK(fl.outputDb > -25.f);
	const audio::CaptureMetrics m = cap.Metrics();
	CHECK(m.gateOpen);
	CHECK(m.processedSamples == 4 + 480 + 960); // bloc pop + silence + deux blocs forts
	CHECK(m.peakDb > -20.f);
	CHECK(m.droppedSamples == 0);

	// Débordement de la file : compté, pas de crash.
	std::vector<float> flood(4096, 0.1f);
	cap.PushMono(flood);
	CHECK(cap.Metrics().droppedSamples > 0);
	CHECK(cap.Available() <= 1024);
	cap.Reset();
	CHECK_EQ(cap.Available(), size_t(0));
	CHECK_EQ(cap.Metrics().processedSamples, uint64_t(0));
}

TEST(Capture, HysteresisAndGain) {
	CHECK(audio::GateShouldOpen(-40.f, -45.f, false, 6.f));
	CHECK(!audio::GateShouldOpen(-48.f, -45.f, false, 6.f));
	CHECK(audio::GateShouldOpen(-48.f, -45.f, true, 6.f));	// reste ouvert dans l'hystérésis
	CHECK(!audio::GateShouldOpen(-52.f, -45.f, true, 6.f)); // se ferme sous seuil − hystérésis

	audio::CaptureConfig cfg;
	cfg.gain = 2.f;
	cfg.gateThresholdDb = -60.f;
	cfg.highPassHz = 0.f;
	audio::CaptureProcessor cap(cfg, 1024);
	std::vector<float> block(960, 0.1f); // 20 ms : attaque (4 ms) presque terminée
	const audio::CaptureFrame f = cap.ProcessMono(block);
	CHECK_NEAR(f.peakDb, audio::ToDb(0.2f, -120.f), 0.1f);
	CHECK(f.gateGain > 0.95f);
	CHECK_NEAR(block.back(), 0.2f, 0.02f);
}

TEST(Spatial, IldItdDistanceAndOcclusion) {
	audio::Spatializer spatial(48000.f);
	audio::ListenerPose pose;
	pose.position = {0.f, 0.f, 0.f};
	pose.forward = {0.f, 0.f, -1.f};
	pose.up = {0.f, 1.f, 0.f};
	spatial.SetListener(pose);

	// Source à droite : plus fort à droite, retardée à gauche.
	audio::SpatialSource right;
	right.position = {2.f, 0.f, 0.f};
	const audio::SpatialParams pr = spatial.Evaluate(right);
	CHECK(pr.audible);
	CHECK(pr.pan > 0.95f);
	CHECK(pr.gainRight > pr.gainLeft);
	CHECK(pr.delayLeftSamples > pr.delayRightSamples);
	CHECK(pr.delayLeftSamples > 5.f && pr.delayLeftSamples < 30.f);
	CHECK_NEAR(pr.gainLeft * pr.gainLeft + pr.gainRight * pr.gainRight, pr.attenuation * pr.attenuation, 1e-4f);

	// Source devant plus loin : atténuée, centrée.
	audio::SpatialSource front;
	front.position = {0.f, 0.f, -5.f};
	const audio::SpatialParams pf = spatial.Evaluate(front);
	CHECK_NEAR(pf.pan, 0.f, 1e-5f);
	CHECK_NEAR(pf.gainLeft, pf.gainRight, 1e-5f);
	CHECK(pf.attenuation < 0.3f);
	CHECK(pf.attenuation > 0.1f);

	// Occlusion : gain et coupure réduits.
	audio::SpatialSource blocked = front;
	blocked.occlusion = 1.f;
	const audio::SpatialParams pb = spatial.Evaluate(blocked);
	CHECK(pb.cutoffHz < 500.f);
	CHECK(pb.attenuation < pf.attenuation * 0.5f);

	// Source au-delà de la distance maximale : inaudible.
	audio::SpatialSource far;
	far.position = {0.f, 0.f, -100.f};
	far.maxDistance = 20.f;
	CHECK(!spatial.Evaluate(far).audible);

	// Radio : centrée et filtrée, quelle que soit la position.
	audio::SpatialSource radio = right;
	radio.radio = true;
	const audio::SpatialParams pradio = spatial.Evaluate(radio);
	CHECK_NEAR(pradio.gainLeft, pradio.gainRight, 1e-6f);
	CHECK(pradio.cutoffHz <= 3000.f);
	CHECK_NEAR(pradio.pan, 0.f, 1e-6f);

	// Rendu par blocs : la voix spatiale produit du signal à droite puis à gauche.
	audio::SpatialVoice voice(48000.f);
	std::vector<float> in(480), left(480), rightOut(480);
	for (size_t i = 0; i < in.size(); ++i)
		in[i] = 0.25f * std::sin(2.f * kPi * 440.f * float(i) / 48000.f);
	audio::SpatialSource leftSource;
	leftSource.position = {-3.f, 0.f, 0.f};
	voice.Process(leftSource, pose, 48000.f, in, left, rightOut, false);
	double eL = 0, eR = 0;
	for (size_t i = 0; i < in.size(); ++i) {
		eL += double(left[i]) * double(left[i]);
		eR += double(rightOut[i]) * double(rightOut[i]);
	}
	CHECK(eL > eR * 4.0);
	CHECK(eL > 0.1);

	// Source qui saute de 3 m à 30 m : le gain glisse, sans marche entre deux blocs.
	audio::SpatialVoice glide(48000.f);
	std::ranges::fill(in, 0.5f);
	audio::SpatialSource source;
	source.position = {0.f, 0.f, -3.f};
	source.maxDistance = 80.f;
	for (int k = 0; k < 4; ++k)
		glide.Process(source, pose, 48000.f, in, left, rightOut, false);
	const float before = left.back();
	source.position = {0.f, 0.f, -30.f};
	float jump = 0.f, last = before;
	for (int k = 0; k < 2; ++k) {
		glide.Process(source, pose, 48000.f, in, left, rightOut, false);
		for (const float v : left) {
			jump = std::max(jump, std::abs(v - last));
			last = v;
		}
	}
	CHECK(jump < before * 0.01f);
	CHECK(last > 0.f); // au-delà de 45 m la portée propre à la source s'applique
	CHECK(last < before * 0.2f);
}

TEST(Acoustic, DistanceSourcesAndPowerSum) {
	audio::AcousticField field;
	field.ClearSources();
	audio::AcousticSource a;
	a.id = 1;
	a.position = {1.f, 0.f, 0.f};
	a.levelDb = 80.f;
	a.kind = audio::NoiseSourceKind::Impact;
	field.SetSource(a);
	const float near1 = field.TotalDbAt({0.f, 0.f, 0.f});
	CHECK_NEAR(near1, 80.f, 0.05f);
	const float near2 = field.TotalDbAt({0.f, 0.f, 0.f}); // déterministe
	CHECK_NEAR(near2, near1, 1e-4f);
	// À 10 m de la source (ref 1 m) : −20 log10(10) = −20 dB.
	const float farDb = field.TotalDbAt({11.f, 0.f, 0.f});
	CHECK_NEAR(farDb, 80.f - 20.f * std::log10(10.f), 0.05f);

	// Deux sources égales : +3.01 dB.
	audio::AcousticSource b = a;
	b.id = 2;
	b.position = {-1.f, 0.f, 0.f};
	field.SetSource(b);
	const float both = field.TotalDbAt({0.f, 0.f, 0.f});
	CHECK_NEAR(both, 80.f + 10.f * std::log10(2.f), 0.05f);
	CHECK_NEAR(field.KindDbAt({0.f, 0.f, 0.f}, audio::NoiseSourceKind::Impact), both, 0.05f);
	CHECK(field.KindDbAt({0.f, 0.f, 0.f}, audio::NoiseSourceKind::Voice) < -100.f);

	// Retrait / inactivité.
	b.active = false;
	field.SetSource(b);
	CHECK_NEAR(field.TotalDbAt({0.f, 0.f, 0.f}), 80.f, 0.05f);
	field.RemoveSource(1);
	CHECK_EQ(field.SourceCount(), size_t(0));
}

TEST(Acoustic, OcclusionWithPhysicsWall) {
	physics::World world;
	AddWall(world);
	audio::AcousticField field;
	field.SetConfig({.occlusionRays = 3, .wallTransmissionDb = 18.f});
	field.SetWorld(&world);

	audio::AcousticSource src;
	src.id = 10;
	src.position = {0.f, 1.5f, 3.f};
	src.levelDb = 90.f;
	src.kind = audio::NoiseSourceKind::Alarm;
	field.SetSource(src);

	// Même côté du mur : aucune occlusion, niveau exact.
	const audio::AcousticProbe clear = field.Probe(src, {0.f, 1.5f, 2.f});
	CHECK_NEAR(clear.pathLossDb, 0.f, 1e-4f);
	CHECK_NEAR(clear.direction.x, 0.f, 1e-5f);
	CHECK(clear.direction.z > 0.9f);
	CHECK_NEAR(clear.effectiveDb, 90.f, 0.05f);

	// De l'autre côté du mur : tous les rayons traversent le mur.
	const audio::AcousticProbe hidden = field.Probe(src, {0.f, 1.5f, -2.f});
	CHECK(hidden.distance > 4.9f);
	CHECK(hidden.pathLossDb > 10.f);
	CHECK(hidden.occlusion > 0.9f);
	CHECK(hidden.lowPassHz < 1500.f);
	CHECK(hidden.effectiveDb < clear.effectiveDb - 10.f);

	// Une mince fente au centre laisse passer le rayon central : moins de perte.
	physics::World gapWorld;
	AddWallWithGap(gapWorld);
	field.SetWorld(&gapWorld);
	const audio::AcousticProbe throughGap = field.Probe(src, {0.f, 1.5f, -2.f});
	CHECK(throughGap.pathLossDb < hidden.pathLossDb * 0.7f);
	CHECK(field.QueryOcclusion(src.position, {0.f, 1.5f, -2.f}).blockedRays < 3);

	// Perte propre à un propriétaire de mur (béton armé).
	field.SetWorld(&world);
	field.SetSurfaceLoss(42, 36.f);
	physics::World thick;
	AddWall(thick, 0.f, 42);
	field.SetWorld(&thick);
	const audio::AcousticProbe heavy = field.Probe(src, {0.f, 1.5f, -2.f});
	CHECK(heavy.pathLossDb > hidden.pathLossDb + 5.f);
	CHECK(heavy.effectiveDb < hidden.effectiveDb - 5.f);

	// Dominance : l'alarme derrière le mur reste la source la plus forte perçue.
	const audio::AcousticEvaluation ev = field.Evaluate({0.f, 1.5f, -2.f});
	CHECK_EQ(ev.dominantId, uint32_t(10));
	CHECK_EQ(ev.audibleSources, 1);
	CHECK(ev.dominantDirection.z > 0.9f);
	CHECK_NEAR(ev.totalDb, heavy.effectiveDb, 0.05f);
	CHECK_NEAR(ev.totalDb, ev.kindDb[size_t(audio::NoiseSourceKind::Alarm)], 0.05f);

	// Sans monde physique, aucune occlusion n'est calculée.
	field.SetWorld(nullptr);
	const audio::AcousticProbe noWorld = field.Probe(src, {0.f, 1.5f, -2.f});
	CHECK_NEAR(noWorld.pathLossDb, 0.f, 1e-4f);
	CHECK(noWorld.effectiveDb > heavy.effectiveDb + 5.f);
}

TEST(Acoustic, VoiceAndLoudestPoint) {
	audio::AcousticField field;
	field.SetConfig({.ambientFloorDb = 25.f});
	audio::AcousticSource voice;
	voice.id = 3;
	voice.position = {0.f, 1.f, 0.f};
	voice.levelDb = 72.f;
	voice.kind = audio::NoiseSourceKind::Voice;
	voice.maxDistance = 12.f;
	field.SetSource(voice);
	const audio::AcousticEvaluation ev = field.Evaluate({3.f, 1.f, 0.f});
	CHECK_EQ(ev.audibleSources, 1);
	CHECK_NEAR(ev.kindDb[size_t(audio::NoiseSourceKind::Voice)], 72.f - 20.f * std::log10(3.f), 0.05f);
	CHECK(ev.totalDb >= ev.ambientFloorDb);
	const math::FVector3 loud = field.LoudestPoint({4.f, 1.f, 0.f}, 2.f, 12);
	CHECK(loud.Distance(math::FVector3{0.f, 1.f, 0.f}) < 3.f); // plus proche de la voix
	CHECK(field.LoudestAt({3.f, 1.f, 0.f}).kind == audio::NoiseSourceKind::Voice);
}
