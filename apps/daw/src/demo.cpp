#include "daw/demo.hpp"

#include <string>

#include <i18n/i18n.hpp>

#include "daw/presets.hpp"

// Le morceau de démonstration est dans demo_song.cpp.

namespace daw {

Project MakeTemplate() {
	const auto name = [](std::string_view key) { return std::string(i18n::Tr(key)); };
	Project p;
	Track &lead = p.AddTrack(TrackKind::Instrument, Place::Song, name("daw.preset.electric_piano"));
	lead.instrument = FactoryState("electric_piano");
	(void)p.AddTrack(TrackKind::Beat, Place::Song, name("daw.track.beat"));
	for (const char *drum : {"kick", "snare", "closed_hat"}) {
		Track &t = p.AddTrack(TrackKind::Instrument, Place::Beat, name(std::string("daw.preset.") + drum));
		t.instrument = FactoryState(drum);
	}
	return p;
}

} // namespace daw
