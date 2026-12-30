#include "audio/sample.hpp"

#include <algorithm>
#include <cmath>

namespace audio {

SampleBuffer SampleBuffer::FromInterleaved(std::span<const float> data, size_t channels, float rate) {
	SampleBuffer out;
	out.sampleRate = rate > 0.f ? rate : 48000.f;
	if (channels == 0)
		return out;
	const size_t frames = data.size() / channels;
	out.left.resize(frames);
	out.right.resize(frames);
	for (size_t i = 0; i < frames; ++i) {
		const float l = data[i * channels], r = channels > 1 ? data[i * channels + 1] : l;
		out.left[i] = std::isfinite(l) ? l : 0.f;
		out.right[i] = std::isfinite(r) ? r : 0.f;
	}
	return out;
}

void SampleBuffer::Read(double position, float &outLeft, float &outRight) const noexcept {
	outLeft = outRight = 0.f;
	const auto frames = std::ptrdiff_t(left.size());
	if (!(position >= 0.0) || position >= double(frames))
		return;
	const auto i = std::ptrdiff_t(position);
	const float t = float(position - double(i));
	if (t == 0.f) {
		outLeft = left[size_t(i)];
		outRight = right[size_t(i)];
		return;
	}
	const auto cubic = [&](const std::vector<float> &data) {
		const auto at = [&](std::ptrdiff_t k) { return k >= 0 && k < frames ? data[size_t(k)] : 0.f; };
		const float a = at(i - 1), b = at(i), c = at(i + 1), d = at(i + 2);
		const float c1 = 0.5f * (c - a), c2 = a - 2.5f * b + 2.f * c - 0.5f * d, c3 = 0.5f * (d - a) + 1.5f * (b - c);
		return ((c3 * t + c2) * t + c1) * t + b;
	};
	outLeft = cubic(left);
	outRight = cubic(right);
}

float PitchRatio(float semitones) noexcept { return std::exp2(semitones / 12.f); }

WaveformPeaks WaveformPeaks::Build(const SampleBuffer &sample, size_t framesPerPeak) {
	WaveformPeaks out;
	out.framesPerPeak = std::max<size_t>(1, framesPerPeak);
	const size_t frames = sample.Frames(), count = (frames + out.framesPerPeak - 1) / out.framesPerPeak;
	out.low.resize(count);
	out.high.resize(count);
	for (size_t p = 0; p < count; ++p) {
		const size_t end = std::min(frames, (p + 1) * out.framesPerPeak);
		float lo = 1e9f, hi = -1e9f;
		for (size_t i = p * out.framesPerPeak; i < end; ++i) {
			lo = std::min({lo, sample.left[i], sample.right[i]});
			hi = std::max({hi, sample.left[i], sample.right[i]});
		}
		out.low[p] = lo;
		out.high[p] = hi;
	}
	return out;
}

bool SamplePlayback::Mix(double index, double total, float gain, float &left, float &right) const noexcept {
	if (!sample || end <= start || speed <= 0.0 || index < 0.0)
		return false;
	const double natural = Length();
	const double length = total > 0.0 ? (loop ? total : std::min(total, natural)) : natural;
	if ((!loop || total > 0.0) && index >= length)
		return false;
	double offset = index * speed;
	const double span = end - start;
	if (loop && offset >= span)
		offset = std::fmod(offset, span);
	if (offset >= span)
		return false;
	float l = 0.f, r = 0.f;
	sample->Read(reverse ? end - 1.0 - offset : start + offset, l, r);
	double fade = 1.0;
	if (fadeIn > 0.0 && index < fadeIn)
		fade = index / fadeIn;
	if (fadeOut > 0.0 && (!loop || total > 0.0) && length - index < fadeOut)
		fade = std::min(fade, (length - index) / fadeOut);
	const float g = gain * float(fade);
	left += l * g;
	right += r * g;
	return true;
}

} // namespace audio
