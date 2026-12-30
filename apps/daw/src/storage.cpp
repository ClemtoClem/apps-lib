#include "daw/storage.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <unordered_map>

#include <audio/soundfont.hpp>
#include <sql/sql.hpp>

namespace daw {

namespace {

using sql::Value;

constexpr std::string_view kSchema = R"(
CREATE TABLE meta (name TEXT, value TEXT);
CREATE TABLE tracks (id INT, position INT, kind TEXT, place TEXT, name TEXT, color TEXT, channel INT, instrument TEXT, sample INT, steps INT, step_ticks INT, step_key INT, target_kind TEXT, target_owner INT, target_extra INT, target_param TEXT);
CREATE TABLE clips (id INT, track INT, pattern INT, start INT, length INT, shift INT, name TEXT, muted INT, sample INT, sample_offset REAL, gain REAL, pitch REAL, looped INT, reversed INT, fade_in REAL, fade_out REAL, loop_from INT, loop_to INT);
CREATE TABLE notes (clip INT, start INT, length INT, pitch INT, velocity REAL, pan REAL);
CREATE TABLE points (clip INT, tick INT, value REAL, shape TEXT);
CREATE TABLE channels (id INT, position INT, name TEXT, color TEXT);
CREATE TABLE effects (id INT, channel INT, position INT, kind TEXT);
CREATE TABLE sends (channel INT, target INT, amount REAL);
CREATE TABLE params (scope TEXT, owner INT, name TEXT, value REAL);
CREATE TABLE sample_slots (scope TEXT, owner INT, slot INT, sample INT);
CREATE TABLE samples (id INT, name TEXT, rate REAL, channels INT, format TEXT, data BLOB);
)";

constexpr std::array<std::pair<math::CurveKeyKind, std::string_view>, 5> kShapes = {{{math::CurveKeyKind::Constant, "constant"},
																					 {math::CurveKeyKind::Linear, "linear"},
																					 {math::CurveKeyKind::Cubic, "cubic"},
																					 {math::CurveKeyKind::Smooth, "smooth"},
																					 {math::CurveKeyKind::Exponential, "exponential"}}};

/// Insertions préparées ; la première erreur est gardée et arrête la suite.
class Writer {
public:
	explicit Writer(sql::Database &db) : m_db(db) {
		if (auto r = db.ExecuteScript(kSchema); !r)
			m_error = r.Error();
	}
	void Insert(const std::string &table, std::vector<Value> row) {
		if (!m_error.empty())
			return;
		auto it = m_statements.find(table);
		if (it == m_statements.end()) {
			std::string marks;
			for (size_t i = 0; i < row.size(); ++i)
				marks += i ? ", ?" : "?";
			auto prepared = m_db.Prepare(std::format("INSERT INTO {} VALUES ({})", table, marks));
			if (!prepared) {
				m_error = prepared.Error();
				return;
			}
			it = m_statements.emplace(table, std::move(*prepared)).first;
		}
		if (auto r = m_db.Execute(it->second, row); !r)
			m_error = r.Error();
	}
	void Params(std::string_view scope, Id owner, const Values &values, std::span<const audio::ParamInfo> infos) {
		for (size_t i = 0; i < infos.size() && i < values.size(); ++i)
			Insert("params", {scope, owner, infos[i].id, values[i]});
	}
	/// `from` : premier emplacement écrit ici (la table des pistes porte déjà le premier son).
	void Slots(std::string_view scope, Id owner, const SampleSlots &slots, size_t from) {
		for (size_t i = from; i < slots.ids.size(); ++i)
			if (slots.ids[i] != 0)
				Insert("sample_slots", {scope, owner, uint64_t(i), slots.ids[i]});
	}
	[[nodiscard]] const std::string &Error() const noexcept { return m_error; }

private:
	sql::Database &m_db;
	std::unordered_map<std::string, sql::PreparedStatement> m_statements;
	std::string m_error;
};

/// Lignes d'une table lues par nom de colonne : une colonne absente rend une valeur nulle.
class Reader {
public:
	Reader(sql::Database &db, const std::string &table) {
		if (!db.GetTable(table))
			return;
		if (auto r = db.Execute("SELECT * FROM " + table))
			m_set = std::move(*r);
		for (size_t i = 0; i < m_set.columns.size(); ++i)
			m_columns[m_set.columns[i]] = i;
	}
	[[nodiscard]] size_t Size() const noexcept { return m_set.rows.size(); }
	[[nodiscard]] const Value &At(size_t row, const char *column) const {
		static const Value null;
		const auto it = m_columns.find(column);
		return it == m_columns.end() || it->second >= m_set.rows[row].size() ? null : m_set.At(row, it->second);
	}
	[[nodiscard]] std::string Text(size_t row, const char *column) const { return std::string(At(row, column).AsText()); }
	[[nodiscard]] float Real(size_t row, const char *column, double def = 0.0) const { return float(At(row, column).AsReal(def)); }
	/// Hors bornes : 0.
	[[nodiscard]] Id Key(size_t row, const char *column) const {
		const int64_t v = At(row, column).AsInt();
		return v > 0 && v < int64_t(UINT32_MAX) ? Id(v) : 0;
	}
	[[nodiscard]] int Int(size_t row, const char *column, int def = 0) const { return int(std::clamp<int64_t>(At(row, column).AsInt(def), INT32_MIN, INT32_MAX)); }
	[[nodiscard]] int64_t Ticks(size_t row, const char *column) const { return At(row, column).AsInt(); }

private:
	sql::ResultSet m_set;
	std::unordered_map<std::string, size_t> m_columns;
};

int ToInt(std::string_view text, int def) {
	int v = def;
	std::from_chars(text.data(), text.data() + text.size(), v);
	return v;
}

} // namespace

// ── Sons ────────────────────────────────────────────────────────────────────

EncodedSample EncodeSample(const audio::SampleBuffer &sample) {
	EncodedSample out;
	if (sample.program) {
		const std::vector<std::byte> bank = audio::EncodeSoundFont(*sample.program);
		out.format = "sf2";
		out.channels = 0;
		out.bytes.resize(bank.size());
		if (!bank.empty())
			std::memcpy(out.bytes.data(), bank.data(), bank.size());
		return out;
	}
	const size_t frames = sample.Frames();
	out.channels = sample.left == sample.right ? 1 : 2;
	const auto fits = [](float v) {
		const float scaled = v * 32768.f;
		return scaled >= -32768.f && scaled <= 32767.f && scaled == std::trunc(scaled);
	};
	const bool exact = std::ranges::all_of(sample.left, fits) && (out.channels == 1 || std::ranges::all_of(sample.right, fits));
	out.format = exact ? "s16" : "f32";
	const size_t width = exact ? 2 : 4;
	out.bytes.resize(frames * size_t(out.channels) * width);
	uint8_t *p = out.bytes.data();
	const auto put = [&](float v) {
		if (exact) {
			const auto s = int16_t(v * 32768.f);
			std::memcpy(p, &s, 2);
		} else {
			std::memcpy(p, &v, 4);
		}
		p += width;
	};
	for (size_t i = 0; i < frames; ++i) {
		put(sample.left[i]);
		if (out.channels == 2)
			put(sample.right[i]);
	}
	return out;
}

Result<audio::SampleBuffer, std::string> DecodeSample(std::string_view format, int channels, float rate, std::span<const uint8_t> bytes) {
	if (format == "sf2") {
		std::vector<std::byte> bank(bytes.size());
		if (!bytes.empty())
			std::memcpy(bank.data(), bytes.data(), bytes.size());
		const auto font = audio::SoundFont::Open(std::move(bank));
		if (!font)
			return Err(font.Error());
		auto program = font->Load(0);
		if (!program)
			return Err(program.Error());
		audio::SampleBuffer sound;
		sound.program = std::move(*program);
		return Ok(std::move(sound));
	}
	const bool exact = format == "s16";
	if ((!exact && format != "f32") || (channels != 1 && channels != 2) || !(rate >= 1000.f && rate <= 768000.f))
		return Err(std::string("unknown sample format"));
	const size_t width = exact ? 2 : 4, count = bytes.size() / width;
	std::vector<float> data(count - count % size_t(channels));
	for (size_t i = 0; i < data.size(); ++i) {
		if (exact) {
			int16_t s = 0;
			std::memcpy(&s, bytes.data() + i * 2, 2);
			data[i] = float(s) / 32768.f;
		} else {
			std::memcpy(&data[i], bytes.data() + i * 4, 4);
			if (!std::isfinite(data[i]))
				data[i] = 0.f;
		}
	}
	return Ok(audio::SampleBuffer::FromInterleaved(data, size_t(channels), rate));
}

// ── Écriture ────────────────────────────────────────────────────────────────

Result<bool, std::string> SaveProject(const Project &p, const std::filesystem::path &path) {
	sql::Database db;
	Writer w(db);
	const auto meta = [&](const char *name, std::string value) { w.Insert("meta", {name, std::move(value)}); };
	meta("format", "sounddb");
	meta("version", std::to_string(kFormatVersion));
	meta("title", p.title);
	meta("next_id", std::to_string(p.nextId));
	meta("beats_per_bar", std::to_string(p.beatsPerBar));
	meta("beat_unit", std::to_string(p.beatUnit));
	meta("loop", p.loop ? "1" : "0");
	meta("loop_start", std::to_string(p.loopStart));
	meta("loop_end", std::to_string(p.loopEnd));
	w.Params("transport", 0, p.transport, audio::Plan::TransportInfos());

	for (size_t i = 0; i < p.tracks.size(); ++i) {
		const Track &t = p.tracks[i];
		w.Insert("tracks", {t.id, uint64_t(i), TrackKindId(t.kind), t.place == Place::Beat ? "beat" : "song", t.name, t.color, t.channel,
							audio::InstrumentId(t.instrument.kind), t.instrument.samples.At(), t.steps, t.stepTicks, t.stepKey, TargetKindId(t.target.kind),
							t.target.owner, t.target.extra, t.target.param});
		w.Params("track", t.id, t.strip, audio::Strip::Infos());
		if (t.kind == TrackKind::Instrument) {
			w.Params("instrument", t.id, t.instrument.values, audio::InstrumentParams(t.instrument.kind));
			w.Slots("instrument", t.id, t.instrument.samples, 1);
		}
		for (const Clip &c : t.clips) {
			w.Insert("clips", {c.id, t.id, c.group, c.start, c.length, c.shift, c.name, c.muted, c.sample, c.offset, c.gain, c.pitch, c.loop, c.reverse, c.fadeIn, c.fadeOut, c.loopFrom, c.loopTo});
			for (const Note &n : c.notes)
				w.Insert("notes", {c.id, n.start, n.length, n.key, n.velocity, n.pan});
			for (const Point &q : c.points)
				w.Insert("points", {c.id, q.tick, q.value, std::ranges::find(kShapes, q.kind, &decltype(kShapes)::value_type::first)->second});
		}
	}
	for (size_t i = 0; i < p.channels.size(); ++i) {
		const ChannelState &c = p.channels[i];
		w.Insert("channels", {c.id, uint64_t(i), c.name, c.color});
		w.Params("channel", c.id, c.strip, audio::Strip::Infos());
		for (size_t k = 0; k < c.effects.size(); ++k) {
			const EffectState &e = c.effects[k];
			w.Insert("effects", {e.id, c.id, uint64_t(k), audio::EffectId(e.kind)});
			w.Params("effect", e.id, e.values, audio::EffectParams(e.kind));
			w.Slots("effect", e.id, e.samples, 0);
		}
		for (const SendState &s : c.sends)
			w.Insert("sends", {c.id, s.target, s.amount});
	}
	for (const auto &[id, s] : p.samples) {
		if (!s.data)
			continue;
		EncodedSample e = EncodeSample(*s.data);
		w.Insert("samples", {id, s.name, s.data->sampleRate, e.channels, std::move(e.format), sql::Blob(std::move(e.bytes))});
	}
	if (!w.Error().empty())
		return Err(w.Error());
	if (!db.SaveSnapshot(path.string()))
		return Err(std::format("cannot write {}", path.string()));
	return Ok(true);
}

// ── Lecture ─────────────────────────────────────────────────────────────────

Result<Project, std::string> LoadProject(const std::filesystem::path &path) {
	sql::Database db;
	if (auto loaded = db.LoadSnapshot(path.string()); !loaded)
		return Err(loaded.Error());
	std::unordered_map<std::string, std::string> meta;
	const Reader metaRows(db, "meta");
	for (size_t i = 0; i < metaRows.Size(); ++i)
		meta[metaRows.Text(i, "name")] = metaRows.Text(i, "value");
	if (meta["format"] != "sounddb")
		return Err(std::string("not a .sounddb project"));
	if (const int version = ToInt(meta["version"], 0); version < 1 || version > kFormatVersion)
		return Err(std::format("unsupported project version {}", version));

	Project p;
	p.title = meta["title"];
	p.beatsPerBar = ToInt(meta["beats_per_bar"], 4);
	p.beatUnit = ToInt(meta["beat_unit"], 4);
	p.loop = meta["loop"] == "1";
	p.loopStart = ToInt(meta["loop_start"], 0);
	p.loopEnd = ToInt(meta["loop_end"], int(kBeat * 16));
	p.nextId = Id(std::max(1, ToInt(meta["next_id"], 1)));

	// Réglages rangés par portée et propriétaire.
	std::unordered_map<std::string, std::vector<std::pair<std::string, float>>> params;
	const Reader paramRows(db, "params");
	for (size_t i = 0; i < paramRows.Size(); ++i)
		params[std::format("{}/{}", paramRows.At(i, "scope").AsText(), paramRows.Key(i, "owner"))].emplace_back(paramRows.Text(i, "name"), paramRows.Real(i, "value"));
	const auto fill = [&](std::string_view scope, Id owner, std::span<const audio::ParamInfo> infos) {
		Values values = DefaultValues(infos);
		if (const auto it = params.find(std::format("{}/{}", scope, owner)); it != params.end())
			for (const auto &[name, value] : it->second)
				if (const int k = FindParam(infos, name); k >= 0)
					values[size_t(k)] = value;
		return values;
	};
	const auto names = [&](std::string_view scope, Id owner) {
		std::vector<std::string> out;
		if (const auto it = params.find(std::format("{}/{}", scope, owner)); it != params.end())
			for (const auto &[name, value] : it->second)
				out.push_back(name);
		return out;
	};
	const Reader slotRows(db, "sample_slots");
	const auto slots = [&](std::string_view scope, Id owner, SampleSlots &out) {
		for (size_t i = 0; i < slotRows.Size(); ++i)
			if (slotRows.Key(i, "owner") == owner && slotRows.At(i, "scope").AsText() == scope)
				out.Set(size_t(std::max(slotRows.Int(i, "slot"), 0)), slotRows.Key(i, "sample"));
	};
	const auto order = [](const Reader &rows) {
		std::vector<size_t> index(rows.Size());
		for (size_t i = 0; i < index.size(); ++i)
			index[i] = i;
		std::ranges::stable_sort(index, {}, [&](size_t i) { return rows.Ticks(i, "position"); });
		return index;
	};
	p.transport = fill("transport", 0, audio::Plan::TransportInfos());

	const Reader sampleRows(db, "samples");
	for (size_t i = 0; i < sampleRows.Size(); ++i) {
		auto data = DecodeSample(sampleRows.At(i, "format").AsText(), sampleRows.Int(i, "channels"), sampleRows.Real(i, "rate"), sampleRows.At(i, "data").AsBlob());
		if (data)
			p.samples.emplace(sampleRows.Key(i, "id"), MakeSample(sampleRows.Text(i, "name"), std::move(*data)));
	}

	p.channels.clear();
	const Reader channelRows(db, "channels"), effectRows(db, "effects"), sendRows(db, "sends");
	for (const size_t i : order(channelRows)) {
		ChannelState c;
		c.id = channelRows.Key(i, "id");
		c.name = channelRows.Text(i, "name");
		c.color = channelRows.Text(i, "color");
		c.strip = fill("channel", c.id, audio::Strip::Infos());
		p.channels.push_back(std::move(c));
	}
	for (const size_t i : order(effectRows)) {
		EffectState e;
		ChannelState *c = p.FindChannel(effectRows.Key(i, "channel"));
		if (!c || effectRows.At(i, "kind").AsText().empty())
			continue;
		e.id = effectRows.Key(i, "id");
		e.kind = EffectOrPlaceholder(effectRows.At(i, "kind").AsText(), names("effect", e.id));
		slots("effect", e.id, e.samples);
		e.values = fill("effect", e.id, audio::EffectParams(e.kind));
		c->effects.push_back(std::move(e));
	}
	for (size_t i = 0; i < sendRows.Size(); ++i)
		if (ChannelState *c = p.FindChannel(sendRows.Key(i, "channel")))
			c->sends.push_back({sendRows.Key(i, "target"), sendRows.Real(i, "amount", 1.0)});

	const Reader trackRows(db, "tracks"), clipRows(db, "clips"), noteRows(db, "notes"), pointRows(db, "points");
	for (const size_t i : order(trackRows)) {
		Track t;
		t.id = trackRows.Key(i, "id");
		const std::string kind = trackRows.Text(i, "kind");
		bool known = false;
		for (const TrackKind k : {TrackKind::Instrument, TrackKind::Audio, TrackKind::Automation, TrackKind::Beat})
			if (TrackKindId(k) == kind)
				t.kind = k, known = true;
		if (!known)
			continue;
		t.place = trackRows.At(i, "place").AsText() == "beat" ? Place::Beat : Place::Song;
		t.name = trackRows.Text(i, "name");
		t.color = trackRows.Text(i, "color");
		t.channel = trackRows.Key(i, "channel");
		t.instrument.samples.Set(0, trackRows.Key(i, "sample"));
		slots("instrument", t.id, t.instrument.samples);
		if (const std::string_view instrument = trackRows.At(i, "instrument").AsText(); t.kind == TrackKind::Instrument && !instrument.empty())
			t.instrument.kind = InstrumentOrPlaceholder(instrument, names("instrument", t.id));
		t.instrument.values = fill("instrument", t.id, audio::InstrumentParams(t.instrument.kind));
		t.strip = fill("track", t.id, audio::Strip::Infos());
		t.steps = trackRows.Int(i, "steps", 16);
		t.stepTicks = trackRows.At(i, "step_ticks").AsInt(kBeat / 4);
		t.stepKey = trackRows.Int(i, "step_key", 60);
		const std::string target = trackRows.Text(i, "target_kind");
		for (int k = 0; k <= int(Target::Kind::Send); ++k)
			if (TargetKindId(Target::Kind(k)) == target)
				t.target = {Target::Kind(k), trackRows.Key(i, "target_owner"), trackRows.Key(i, "target_extra"), trackRows.Text(i, "target_param")};
		p.tracks.push_back(std::move(t));
	}
	std::unordered_map<Id, std::pair<size_t, size_t>> where; ///< extrait → (piste, rang)
	std::unordered_map<Id, size_t> trackIndex;
	for (size_t i = 0; i < p.tracks.size(); ++i)
		trackIndex.emplace(p.tracks[i].id, i);
	for (size_t i = 0; i < clipRows.Size(); ++i) {
		const auto owner = trackIndex.find(clipRows.Key(i, "track"));
		if (owner == trackIndex.end())
			continue;
		Clip c;
		c.id = clipRows.Key(i, "id");
		c.group = clipRows.Key(i, "pattern");
		c.start = clipRows.Ticks(i, "start");
		c.length = clipRows.Ticks(i, "length");
		c.shift = clipRows.Ticks(i, "shift");
		c.name = clipRows.Text(i, "name");
		c.muted = clipRows.At(i, "muted").AsBool();
		c.sample = clipRows.Key(i, "sample");
		c.offset = clipRows.At(i, "sample_offset").AsReal();
		c.gain = clipRows.Real(i, "gain", 1.0);
		c.pitch = clipRows.Real(i, "pitch");
		c.loop = clipRows.At(i, "looped").AsBool();
		c.reverse = clipRows.At(i, "reversed").AsBool();
		c.fadeIn = clipRows.Real(i, "fade_in");
		c.fadeOut = clipRows.Real(i, "fade_out");
		c.loopFrom = clipRows.Ticks(i, "loop_from");
		c.loopTo = clipRows.Ticks(i, "loop_to");
		std::vector<Clip> &clips = p.tracks[owner->second].clips;
		where.emplace(c.id, std::pair(owner->second, clips.size()));
		clips.push_back(std::move(c));
	}
	const auto clipOf = [&](Id id) -> Clip * {
		const auto it = where.find(id);
		return it == where.end() ? nullptr : &p.tracks[it->second.first].clips[it->second.second];
	};
	for (size_t i = 0; i < noteRows.Size(); ++i)
		if (Clip *c = clipOf(noteRows.Key(i, "clip")))
			c->notes.push_back({noteRows.Ticks(i, "start"), noteRows.Ticks(i, "length"), noteRows.Int(i, "pitch", 60), noteRows.Real(i, "velocity", 0.8), noteRows.Real(i, "pan")});
	for (size_t i = 0; i < pointRows.Size(); ++i)
		if (Clip *c = clipOf(pointRows.Key(i, "clip"))) {
			const auto shape = std::ranges::find(kShapes, pointRows.At(i, "shape").AsText(), &decltype(kShapes)::value_type::second);
			c->points.push_back({pointRows.Ticks(i, "tick"), pointRows.Real(i, "value"), shape == kShapes.end() ? math::CurveKeyKind::Linear : shape->first});
		}
	Sanitize(p);
	return Ok(std::move(p));
}

} // namespace daw
