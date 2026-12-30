#pragma once
#include <daw/plugins/dsp.hpp>
#include <daw/plugins/wavetable.hpp>

using namespace daw::plugin;

namespace {

/// Avance une phase en tours et la ramène dans [0, 1).
[[nodiscard]] inline float Wrap(float phase) noexcept { return phase - std::floor(phase); }

} // namespace
