#include "audio/offline.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace audio {

Result<uint64_t, std::string> RenderOffline(std::unique_ptr<Plan> plan, const RenderOptions &options, const RenderSink &sink) {
	if (!plan || !sink)
		return Err(std::string("rendu sans plan ou sans destination"));
	if (double(plan->length) <= options.startTick)
		return Err(std::string("rien à rendre"));
	plan->loop = false;
	plan->stopAtEnd = true;
	const double length = double(plan->length) - options.startTick;
	Engine engine(options.sampleRate);
	engine.SetSafetyLimiter(options.safetyLimiter);
	const std::shared_ptr<MixGraph> graph = plan->graph;
	if (!engine.Publish(std::move(plan)))
		return Err(std::string("plan refusé par le moteur"));
	engine.Seek(options.startTick);
	engine.Play();

	std::array<float, kBlockFrames * 2> block{};
	size_t skip = graph ? graph->Latency() : 0; // le signal sort en retard d'autant
	const size_t latency = skip;
	uint64_t rendered = 0, written = 0, songFrames = 0;
	bool ended = false;
	const auto quiet = uint64_t(options.sampleRate * 0.25f), tail = uint64_t(std::max(options.tailSeconds, 0.0) * double(options.sampleRate));
	uint64_t silent = 0;
	for (;;) {
		if (options.stop.stop_requested())
			return Err(std::string("rendu annulé"));
		engine.Render(block);
		rendered += kBlockFrames;
		if (!ended && !engine.Playing()) {
			ended = true;
			songFrames = engine.PlayedFrames();
		}
		const float peak = Peak(block);
		silent = peak < 1e-4f ? silent + kBlockFrames : 0;
		const size_t from = std::min(skip, kBlockFrames);
		skip -= from;
		uint64_t count = kBlockFrames - from;
		if (ended) // borne exacte : durée du morceau, plus la fin autorisée
			count = std::min(count, songFrames + tail - std::min(written, songFrames + tail));
		if (count > 0 && !sink({block.data() + from * 2, size_t(count) * 2}))
			return Err(std::string("écriture interrompue"));
		written += count;
		if (ended && (written >= songFrames + tail || (written >= songFrames && silent >= quiet + latency)))
			break;
		if (options.progress && rendered % (kBlockFrames * 256) == 0)
			options.progress(ended ? 1.f : float(std::clamp((engine.Tick() - options.startTick) / length, 0.0, 1.0)));
	}
	if (options.progress)
		options.progress(1.f);
	return Ok(written);
}

Result<std::vector<float>, std::string> RenderToBuffer(std::unique_ptr<Plan> plan, const RenderOptions &options) {
	std::vector<float> out;
	const auto done = RenderOffline(std::move(plan), options, [&](std::span<const float> frames) {
		out.insert(out.end(), frames.begin(), frames.end());
		return true;
	});
	if (!done)
		return Err(done.Error());
	return Ok(std::move(out));
}

namespace {
void PutInt(std::vector<std::byte> &out, uint32_t value, size_t bytes) {
	for (size_t i = 0; i < bytes; ++i)
		out.push_back(std::byte((value >> (8 * i)) & 0xFFu));
}
void PutTag(std::vector<std::byte> &out, const char (&tag)[5]) {
	for (size_t i = 0; i < 4; ++i)
		out.push_back(std::byte(tag[i]));
}
} // namespace

void EncodeSamples(std::span<const float> samples, SampleFormat format, std::vector<std::byte> &out) {
	out.reserve(out.size() + samples.size() * BytesPerSample(format));
	for (const float sample : samples) {
		if (format == SampleFormat::Float32) {
			PutInt(out, std::bit_cast<uint32_t>(sample), 4);
			continue;
		}
		const double scale = format == SampleFormat::Pcm16 ? 32767.0 : 8388607.0;
		const double value = std::isfinite(sample) ? std::clamp(double(sample), -1.0, 1.0) : 0.0;
		PutInt(out, uint32_t(int32_t(std::lround(value * scale))), BytesPerSample(format));
	}
}

std::vector<std::byte> WavHeader(SampleFormat format, uint16_t channels, uint32_t sampleRate, uint64_t frames) {
	const bool floating = format == SampleFormat::Float32;
	const auto bytes = uint32_t(BytesPerSample(format)), block = bytes * channels;
	const uint32_t headerRest = floating ? 50 : 36;
	// Le format RIFF compte sur 32 bits : au-delà de 4 Gio la taille annoncée sature.
	const auto data = uint32_t(std::min<uint64_t>(frames * block, std::numeric_limits<uint32_t>::max() - headerRest));
	std::vector<std::byte> out;
	PutTag(out, "RIFF");
	PutInt(out, data + headerRest, 4);
	PutTag(out, "WAVE");
	PutTag(out, "fmt ");
	PutInt(out, floating ? 18 : 16, 4);
	PutInt(out, floating ? 3 : 1, 2);
	PutInt(out, channels, 2);
	PutInt(out, sampleRate, 4);
	PutInt(out, sampleRate * block, 4);
	PutInt(out, block, 2);
	PutInt(out, bytes * 8, 2);
	if (floating) {
		PutInt(out, 0, 2);
		PutTag(out, "fact");
		PutInt(out, 4, 4);
		PutInt(out, uint32_t(std::min<uint64_t>(frames, std::numeric_limits<uint32_t>::max())), 4);
	}
	PutTag(out, "data");
	PutInt(out, data, 4);
	return out;
}

} // namespace audio
