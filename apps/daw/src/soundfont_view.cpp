// soundfont_view.cpp — Banques SoundFont : recherche, écoute, choix d'un programme depuis le
// navigateur ou l'inspecteur.
#include "daw/app.hpp"

#include <algorithm>
#include <array>
#include <format>

#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <sdl3/io/dialog.hpp>

namespace daw {

namespace {

/// Touche d'écoute : caisse claire pour une batterie, grave pour les basses du standard General MIDI.
int PreviewKey(const audio::SoundProgram &p) noexcept { return p.bank == 128 ? 38 : p.bank == 0 && p.program >= 32 && p.program < 40 ? 36 : 60; }

} // namespace

// ── Bibliothèque ────────────────────────────────────────────────────────────

void DawApp::ScanSoundFonts() {
	jobs::ThreadPool::Global().Submit([inbox = m_inbox, this, imported = m_settings.soundFonts, chosen = m_settings.soundFontFolders] {
		std::vector<std::filesystem::path> paths(imported.begin(), imported.end()), folders(chosen.begin(), chosen.end());
		std::ranges::copy(SoundFontFolders(), std::back_inserter(folders));
		std::ranges::copy(FindSoundFonts(folders), std::back_inserter(paths));
		auto found = std::make_shared<std::vector<SoundFontFile>>();
		for (const std::filesystem::path &path : paths)
			if (SoundFontFile file = OpenSoundFont(path); file.font)
				found->push_back(std::move(file));
		inbox->Post([this, found] {
			for (SoundFontFile &file : *found)
				(void)KeepSoundFont(std::move(file));
		});
	});
}

const SoundFontFile *DawApp::KeepSoundFont(SoundFontFile file) {
	std::error_code ec;
	const auto same = std::ranges::find_if(m_soundFonts, [&](const SoundFontFile &f) { return f.path == file.path || std::filesystem::equivalent(f.path, file.path, ec); });
	if (same != m_soundFonts.end())
		return &*same;
	++m_libraryVersion;
	return &m_soundFonts.emplace_back(std::move(file));
}

const SoundFontFile *DawApp::FindSoundFont(std::string_view path) const {
	const auto it = std::ranges::find_if(m_soundFonts, [&](const SoundFontFile &f) { return f.path.string() == path; });
	return it == m_soundFonts.end() ? nullptr : &*it;
}

void DawApp::AddSoundFont(const std::filesystem::path &path, Id track) {
	jobs::ThreadPool::Global().Submit([inbox = m_inbox, this, path, track] {
		auto file = std::make_shared<SoundFontFile>(OpenSoundFont(path));
		inbox->Post([this, file, track] {
			const std::string name = file->path.filename().string();
			if (!file->font) {
				Say(i18n::Fmt("daw.message.import.failed", name, file->error), true);
				return;
			}
			std::error_code ec;
			const std::string full = std::filesystem::absolute(file->path, ec).string();
			if (!std::ranges::contains(m_settings.soundFonts, full)) {
				m_settings.soundFonts.push_back(full);
				SaveSettings();
			}
			const SoundFontFile *kept = KeepSoundFont(std::move(*file));
			m_openFont = kept->path.string();
			++m_libraryVersion;
			Say(i18n::Fmt("daw.message.soundfont.added", kept->Title(), kept->font->Presets().size()));
			if (track != 0) // déposée sur une piste : elle joue aussitôt le programme de même numéro
				UseProgram(m_openFont, SameProgram(*kept->font, track), track);
			else
				ShowPanel("browser");
		});
	});
}

void DawApp::RemoveSoundFont(const std::string &path) {
	std::error_code ec;
	std::erase(m_settings.soundFonts, std::filesystem::absolute(path, ec).string());
	std::erase_if(m_soundFonts, [&](const SoundFontFile &f) { return f.path.string() == path; });
	SaveSettings();
	++m_libraryVersion;
}

void DawApp::AddSoundFontFolder(const std::filesystem::path &folder) {
	jobs::ThreadPool::Global().Submit([inbox = m_inbox, this, folder] {
		const std::array<std::filesystem::path, 1> folders = {folder};
		auto found = std::make_shared<std::vector<SoundFontFile>>();
		for (const std::filesystem::path &path : FindSoundFonts(folders))
			if (SoundFontFile file = OpenSoundFont(path); file.font)
				found->push_back(std::move(file));
		inbox->Post([this, folder, found] {
			if (found->empty()) {
				Say(i18n::Fmt("daw.message.soundfont.none", folder.string()), true);
				return;
			}
			std::error_code ec;
			const std::string full = std::filesystem::absolute(folder, ec).string();
			if (!std::ranges::contains(m_settings.soundFontFolders, full)) {
				m_settings.soundFontFolders.push_back(full);
				SaveSettings();
			}
			for (SoundFontFile &file : *found)
				(void)KeepSoundFont(std::move(file));
			++m_libraryVersion;
			Say(i18n::Fmt("daw.message.soundfont.folder", folder.filename().string(), found->size()));
			ShowPanel("browser");
		});
	});
}

void DawApp::RemoveSoundFontFolder(const std::string &folder) {
	std::erase(m_settings.soundFontFolders, folder);
	std::erase_if(m_soundFonts, [&](const SoundFontFile &f) {
		std::error_code ec;
		const std::string full = std::filesystem::absolute(f.path, ec).string();
		return full.starts_with(folder + "/") && !std::ranges::contains(m_settings.soundFonts, full); // une banque ajoutée seule reste
	});
	SaveSettings();
	++m_libraryVersion;
}

void DawApp::SoundFontFolderDialog() {
	sdl3::dialog::ShowOpenFolder(
		[inbox = m_inbox, this](const sdl3::DialogResult &r, int) {
			for (const String &f : r.files)
				inbox->Post([this, path = std::filesystem::path(f.CStr())] { AddSoundFontFolder(path); });
		},
		Window(), String(m_settings.folder));
}

void DawApp::SoundFontDialog(Id track) {
	sdl3::dialog::ShowOpenFile(
		[inbox = m_inbox, this, track](const sdl3::DialogResult &r, int) {
			for (const String &f : r.files)
				inbox->Post([this, track, path = std::filesystem::path(f.CStr())] { AddSoundFont(path, track); });
		},
		Window(), {{String(T("daw.file.soundfont")), "sf2"}}, String(m_settings.folder), track == 0);
}

// ── Programmes ──────────────────────────────────────────────────────────────

size_t DawApp::SameProgram(const audio::SoundFont &font, Id track) {
	const Track *t = P().FindTrack(track);
	const Sample *s = t ? P().FindSample(t->instrument.samples.At()) : nullptr;
	if (!s || !s->data->program)
		return 0;
	const size_t at = font.Find(s->data->program->bank, s->data->program->program);
	return at < font.Presets().size() ? at : 0;
}

void DawApp::WithProgram(const std::string &path, size_t preset, std::function<void(const Sample &)> done) {
	const std::string id = std::format("{}:{}", preset, path);
	if (m_program.first == id) { // écouté juste avant d'être ajouté : inutile de relire
		done(m_program.second);
		return;
	}
	const SoundFontFile *file = FindSoundFont(path);
	jobs::ThreadPool::Global().Submit([inbox = m_inbox, this, id, path, preset, done = std::move(done), font = file ? file->font : nullptr] {
		const auto opened = font ? font : OpenSoundFont(path).font;
		auto loaded = std::make_shared<Result<Sample, std::string>>(opened ? LoadProgram(*opened, preset) : Result<Sample, std::string>(Err(std::string("cannot read the file"))));
		inbox->Post([this, id, path, done, loaded] {
			if (!*loaded) {
				Say(i18n::Fmt("daw.message.import.failed", std::filesystem::path(path).filename().string(), loaded->Error()), true);
				return;
			}
			m_program = {id, **loaded};
			done(m_program.second);
		});
	});
}

void DawApp::AuditionProgram(const std::string &path, size_t preset) {
	StopAudition();
	const std::string id = std::format("soundfont:{}:{}", preset, path);
	m_auditionId = id;
	WithProgram(path, preset, [this, id](const Sample &sample) {
		if (m_auditionId != id) // un autre son a été demandé entre-temps
			return;
		AuditionSample(sample.data);
		m_auditionId = id;
	});
}

void DawApp::UseProgram(const std::string &path, size_t preset, Id track) {
	WithProgram(path, preset, [this, track, serial = E().serial, place = m_focusPanel == "beat" ? Place::Beat : Place::Song](const Sample &sample) {
		if (E().serial == serial)
			SetProgram(track, sample, place);
	});
}

void DawApp::SetProgram(Id track, const Sample &sample, Place place) {
	Project &p = P();
	Track *t = p.FindTrack(track);
	if (track != 0 && !t) // supprimée pendant la lecture du fichier
		return;
	const Id program = p.AddSample(sample);
	++m_libraryVersion;
	if (!t || t->kind != TrackKind::Instrument) {
		const InstrumentState state = ProgramState(program);
		AddTrack(TrackKind::Instrument, place, &state, sample.name);
		return;
	}
	const Id before = t->instrument.samples.At();
	const Sample *old = p.FindSample(before);
	const bool bank = t->instrument.kind == audio::InstrumentKind::SoundFont;
	if (!bank || (old && t->name == old->name)) // le nom suit le programme tant que l'utilisateur ne l'a pas choisi
		t->name = sample.name;
	if (!bank)
		t->instrument = ProgramState(program);
	t->instrument.samples.Set(0, program);
	// Un programme remplacé ne reste pas dans le fichier ; l'annulation le retrouve.
	if (old && old->data->program && before != program && !p.SampleUsed(before))
		p.samples.erase(before);
	p.DropDangling();
	Commit("instrument");
}

/// Préréglage de l'utilisateur accompagné de son programme : le son, puis les réglages enregistrés.
void DawApp::UsePreset(const Preset &preset, Id track) {
	WithProgram(preset.soundFont.string(), 0, [this, preset, track, serial = E().serial, place = m_focusPanel == "beat" ? Place::Beat : Place::Song](const Sample &sample) {
		if (E().serial != serial)
			return;
		InstrumentState state = preset.state;
		state.samples.Set(0, P().AddSample(sample));
		++m_libraryVersion;
		const Track *t = P().FindTrack(track);
		if (t && t->kind == TrackKind::Instrument)
			SetInstrument(track, state, preset.name);
		else
			AddTrack(TrackKind::Instrument, place, &state, preset.name);
	});
}

void DawApp::AuditionInstrument(std::shared_ptr<audio::Instrument> instrument, int key) {
	m_engine->PreviewInstrument(std::move(instrument));
	m_auditionKey = key;
	m_engine->PreviewNoteOn(uint8_t(m_auditionKey), 0.85f);
	m_auditionOff = m_time + 0.7;
}

void DawApp::AuditionSample(audio::SamplePtr sample) {
	StopAudition();
	if (sample && sample->program)
		AuditionInstrument(audio::MakeInstrument(audio::InstrumentKind::SoundFont, m_engine->SampleRate(), sample), PreviewKey(*sample->program));
	else if (sample)
		m_engine->PreviewSample(std::move(sample));
}

// ── Inspecteur ──────────────────────────────────────────────────────────────

ui::WidgetBuilder DawApp::InspectSoundFont(const Track &track) {
	const Id id = track.id;
	const Sample *s = P().FindSample(track.instrument.samples.At());
	const audio::SoundProgram *program = s ? s->data->program.get() : nullptr;
	ui::WidgetBuilder box = ui::Column().Gap(4.f);
	const auto import = [this, id] { m_inbox->Post([this, id] { SoundFontDialog(id); }); };

	// Banque : celles de la bibliothèque, et celle d'origine si elle n'y est pas.
	std::vector<std::string> titles, paths;
	for (const SoundFontFile &f : m_soundFonts) {
		titles.push_back(f.Title());
		paths.push_back(f.path.string());
	}
	int current = program ? int(std::ranges::find(titles, program->font) - titles.begin()) : -1;
	const bool known = current >= 0 && size_t(current) < paths.size();
	if (program && !known) {
		titles.push_back(program->font);
		paths.emplace_back();
	}
	box.Child(ui::Row().Height(27.f).Gap(4.f).AlignItems(ui::Align::Center).Children({
		ui::ComboBox().Id("soundfont.bank").Width(40.f).Grow().Height(26.f).Placeholder(T("daw.soundfont.choose")).Options(std::move(titles)).BindIndex([current] { return current; },
			[this, id, paths](int i) {
				if (i < 0 || size_t(i) >= paths.size() || paths[size_t(i)].empty())
					return;
				m_inbox->Post([this, id, path = paths[size_t(i)]] {
					if (const SoundFontFile *file = FindSoundFont(path))
						UseProgram(path, SameProgram(*file->font, id), id);
				});
			}),
		Tool(Icon::FOLDER_OPEN, "daw.soundfont.import", import),
	}));

	if (known) {
		const std::string path = paths[size_t(current)];
		const auto font = m_soundFonts[size_t(current)].font;
		const int count = int(font->Presets().size()), at = int(font->Find(program->bank, program->program));
		std::vector<std::string> labels;
		for (const audio::SoundFontPreset &p : font->Presets())
			labels.push_back(ProgramLabel(p));
		const auto choose = [this, id, path, count](int i) {
			if (i >= 0 && i < count)
				m_inbox->Post([this, id, path, i] { UseProgram(path, size_t(i), id); });
		};
		box.Child(ui::Row().Height(27.f).Gap(4.f).AlignItems(ui::Align::Center).Children({
			ui::ComboBox().Id("soundfont.program").Width(40.f).Grow().Height(26.f).Options(std::move(labels)).BindIndex([at] { return at; }, choose),
			Tool(Icon::CHEVRON_LEFT, "daw.soundfont.previous", [choose, at] { choose(at - 1); }),
			Tool(Icon::CHEVRON_RIGHT, "daw.soundfont.next", [choose, at] { choose(at + 1); }),
		}));
	} else if (program) {
		box.Child(ui::Text(ProgramLabel({program->name, program->bank, program->program})).Ellipsis());
		box.Child(ui::Label(T("daw.soundfont.embedded")).Class("hint").WordWrap());
	} else {
		box.Child(ui::Label(T("daw.soundfont.empty")).Class("hint").WordWrap());
		box.Child(ui::Button(T("daw.soundfont.import")).Icon(Glyph(Icon::LIBRARY_MUSIC)).Height(28.f).OnClick(import));
	}
	return box;
}

} // namespace daw
