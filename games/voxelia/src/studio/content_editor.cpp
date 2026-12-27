// Éditeur de contenu du Studio (voir content_editor.hpp).
#include "voxelia/studio/content_editor.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>

#include <core/string.hpp>
#include <i18n/i18n.hpp>
#include <jobs/jobs.hpp>
#include <ui/icons.hpp>
#include <ui/i18n.hpp>

#include "voxelia/ui/style.hpp"

namespace voxelia::studio {

namespace {

using MI = ui::icons::MaterialIcons;
using Rect = sdl3::FRect;
using dataio::Node;
using dataio::NodePtr;
using sdl3::Rgba;

[[nodiscard]] char32_t Ico(MI i) { return ui::icons::Codepoint(i); }

std::string ReadText(const fs::path &p) {
	std::ifstream in(p, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
bool WriteText(const fs::path &p, std::string_view text) {
	std::error_code ec;
	fs::create_directories(p.parent_path(), ec);
	std::ofstream out(p, std::ios::binary | std::ios::trunc);
	out.write(text.data(), std::streamsize(text.size()));
	return bool(out);
}

struct Entry {
	ContentKind kind = ContentKind::Block;
	std::string id, mod; // « core:stone »
	fs::path file;
	size_t index = 0; // rang dans le tableau du fichier
};

/// Définitions de tous les mods (thread de fond : lecture de fichiers seulement).
std::vector<Entry> Scan(const std::vector<std::pair<std::string, fs::path>> &mods, const std::stop_token &stop) {
	std::vector<Entry> out;
	const auto read = [&](const std::string &mod, const fs::path &file, bool block) {
		auto doc = dataio::LoadJsonFile(file.string());
		if (!doc || !doc.Value()->IsArray())
			return;
		const auto &list = doc.Value()->AsArray();
		for (size_t i = 0; i < list.size(); ++i) {
			const std::string_view id = (*list[i])["id"]->AsString(), type = (*list[i])["type"]->AsString();
			if (id.empty() || (!block && type != "biome" && type != "structure") || type == "texture")
				continue;
			if (!block && type == "structure" && !list[i]->Get("layers"))
				continue;
			out.push_back({block ? ContentKind::Block : type == "biome" ? ContentKind::Biome : ContentKind::Structure, voxel::BlockRegistry::Qualify(id, mod), mod, file, i});
		}
	};
	for (const auto &[mod, dir] : mods) {
		std::error_code ec;
		if (stop.stop_requested())
			return out;
		if (fs::exists(dir / "blocks.json", ec))
			read(mod, dir / "blocks.json", true);
		for (const auto &f : fs::directory_iterator(dir / "blocks", ec))
			if (f.path().extension() == ".json")
				read(mod, f.path(), true);
		for (const auto &f : fs::directory_iterator(dir / "world", ec))
			if (f.path().extension() == ".json")
				read(mod, f.path(), false);
	}
	std::ranges::sort(out, {}, &Entry::id);
	return out;
}

std::vector<std::string> Split(std::string_view list) {
	std::vector<std::string> out;
	for (size_t p = 0; p <= list.size();) {
		const size_t e = std::min(list.find(',', p), list.size());
		out.emplace_back(StringView(std::string(list.substr(p, e - p))).Trim());
		p = e + 1;
	}
	return out;
}

std::string ColorText(const NodePtr &n) {
	if (!n || !n->IsArray() || n->Size() < 3)
		return {};
	const auto &a = n->AsArray();
	return std::format("#{:02x}{:02x}{:02x}", uint8_t(a[0]->AsInt()), uint8_t(a[1]->AsInt()), uint8_t(a[2]->AsInt()));
}

/// Valeur d'un champ, à une adresse stable pour les widgets liés.
struct FieldValue {
	const FieldSpec *spec = nullptr;
	std::string text;
	float number = 0;
	bool flag = false;
	int choice = 0;
	std::vector<std::string> choices;
};

struct Decoration {
	std::string what, on;
	float chance = 0;
};

} // namespace

struct ContentEditor::Impl {
	App &app;
	jobs::AsyncValue<std::vector<Entry>> entries;
	bool requested = false;
	ContentKind kind = ContentKind::Block;
	std::string search, newId, status, blockSearch;
	int newMod = 0;
	bool focused = false;
	uint64_t revision = 1; // structure de l'interface
	std::optional<std::pair<ContentKind, std::string>> wanted;
	std::optional<std::pair<fs::path, int>> openFile;
	std::vector<std::function<void()>> deferred; // actions qui détruisent le widget d'où elles viennent

	struct Doc {
		Entry entry;
		NodePtr def;
		std::vector<NodePtr> undo;
		bool dirty = false;
	};
	std::map<std::string, Doc> docs; // définitions modifiées ou ouvertes (« 0 core:stone »)
	std::string current;
	std::deque<FieldValue> fields;
	std::deque<Decoration> decorations;
	std::string lastPath; // frappe regroupée : une étape d'annulation par champ
	uint64_t lastTicks = 0;

	// Structure.
	StructureGrid grid;
	bool gridValid = false, onion = true, erase = false, painting = false;
	float sizeX = 1, sizeY = 1, sizeZ = 1, layer = 0;
	char letter = 0;
	std::map<std::string, sdl3::Color, std::less<>> colors;

	explicit Impl(App &a) : app(a) {}

	static std::string KeyOf(ContentKind k, std::string_view id) { return std::format("{} {}", int(k), id); }
	Doc *Current() {
		const auto it = docs.find(current);
		return it == docs.end() ? nullptr : &it->second;
	}
	std::vector<std::string> ModIds() const {
		std::vector<std::string> out;
		for (const voxel::ModInfo &m : app.content.mods.Mods())
			out.push_back(m.id);
		return out;
	}

	void Request() {
		requested = true;
		std::vector<std::pair<std::string, fs::path>> mods;
		for (const voxel::ModInfo &m : app.content.mods.Mods())
			mods.emplace_back(m.id, m.directory);
		entries.Request(jobs::ThreadPool::Global(), [mods = std::move(mods)](std::stop_token stop) { return Scan(mods, stop); });
	}

	void Select(const Entry &e) {
		kind = e.kind;
		const std::string key = KeyOf(e.kind, e.id);
		if (!docs.contains(key)) {
			std::erase_if(docs, [](const auto &d) { return !d.second.dirty; }); // garde seulement les modifiées
			auto parsed = dataio::LoadJsonFile(e.file.string());
			if (!parsed || e.index >= parsed.Value()->Size()) {
				status = i18n::Msg("studio.content.error.read", e.file.string());
				return;
			}
			docs.emplace(key, Doc{e, parsed.Value()->AsArray()[e.index], {}, false});
		}
		current = key;
		layer = 0;
		letter = 0;
		ReadDoc();
	}

	/// Relit les champs depuis le JSON (sélection, annulation, réglage groupé).
	void ReadDoc() {
		++revision;
		fields.clear();
		decorations.clear();
		gridValid = false;
		Doc *d = Current();
		if (!d)
			return;
		for (const FieldSpec &spec : FieldsOf(d->entry.kind)) {
			FieldValue v;
			v.spec = &spec;
			const NodePtr n = GetField(d->def, spec.path);
			switch (spec.type) {
			case FieldType::Text: v.text = n ? std::string(n->AsString()) : std::string(); break;
			case FieldType::Number: v.number = n && n->IsNumber() ? n->AsFloat() : float(spec.fallback); break;
			case FieldType::Bool: v.flag = n && n->IsBool() ? n->AsBool() : spec.fallback != 0; break;
			case FieldType::Color: v.text = ColorText(n); break;
			case FieldType::Choice: {
				v.choices = Split(spec.choices);
				const std::string_view now = n ? n->AsString() : std::string_view(v.choices[0]);
				const auto it = std::ranges::find(v.choices, now);
				if (it == v.choices.end()) {
					v.choices.emplace_back(now);
					v.choice = int(v.choices.size()) - 1;
				} else {
					v.choice = int(it - v.choices.begin());
				}
				break;
			}
			case FieldType::List:
				if (n && n->IsArray())
					for (const NodePtr &t : n->AsArray())
						v.text += (v.text.empty() ? "" : ", ") + std::string(t->AsString());
				break;
			}
			fields.push_back(std::move(v));
		}
		if (d->entry.kind == ContentKind::Biome)
			if (const NodePtr list = d->def->Get("decorations"); list && list->IsArray())
				for (const NodePtr &o : list->AsArray()) {
					Decoration deco;
					deco.what = std::string((*o)["structure"]->AsString((*o)["block"]->AsString()));
					deco.chance = (*o)["chance"]->AsFloat() * 100.f;
					for (const NodePtr &b : (*o)["on"]->AsArray())
						deco.on += (deco.on.empty() ? "" : ", ") + std::string(b->AsString());
					decorations.push_back(std::move(deco));
				}
		if (d->entry.kind == ContentKind::Structure)
			if (auto g = StructureGrid::FromJson(d->def)) {
				grid = std::move(*g);
				gridValid = true;
				sizeX = float(grid.width);
				sizeY = float(grid.height);
				sizeZ = float(grid.depth);
				layer = std::min(layer, float(grid.height - 1));
				if (!grid.palette.contains(letter))
					letter = grid.palette.empty() ? '\0' : grid.palette.begin()->first;
			}
	}

	/// À appeler avant une modification ; les changements rapprochés du même champ forment une seule étape.
	void BeginEdit(std::string_view path) {
		Doc *d = Current();
		if (!d)
			return;
		const uint64_t now = sdl3::GetTicksMS();
		if (path != lastPath || now - lastTicks > 1500 || !d->dirty) {
			d->undo.push_back(CloneNode(d->def));
			if (d->undo.size() > 100)
				d->undo.erase(d->undo.begin());
		}
		lastPath = std::string(path);
		lastTicks = now;
		if (!d->dirty)
			++revision; // boutons Enregistrer et Annuler
		d->dirty = true;
	}

	void WriteField(const FieldValue &v) {
		Doc *d = Current();
		if (!d)
			return;
		BeginEdit(v.spec->path);
		const bool whole = v.spec->step >= 1;
		switch (v.spec->type) {
		case FieldType::Text: SetField(d->def, v.spec->path, Node::MakeString(v.text)); break;
		case FieldType::Number:
			SetField(d->def, v.spec->path, whole ? Node::MakeInt(int64_t(std::lround(v.number))) : Node::MakeFloat(std::round(double(v.number) * 1000.0) / 1000.0));
			break;
		case FieldType::Bool: SetField(d->def, v.spec->path, Node::MakeBool(v.flag)); break;
		case FieldType::Choice: SetField(d->def, v.spec->path, Node::MakeString(v.choices[size_t(std::clamp(v.choice, 0, int(v.choices.size()) - 1))])); break;
		case FieldType::List: SetField(d->def, v.spec->path, TextList(v.text)); break;
		case FieldType::Color:
			if (const auto c = sdl3::Color::FromName(v.text)) {
				NodePtr list = Node::MakeArray();
				for (const uint8_t k : {c->r, c->g, c->b})
					list->Push(Node::MakeInt(k));
				SetField(d->def, v.spec->path, std::move(list));
			}
			break;
		}
	}
	static NodePtr TextList(std::string_view text) {
		NodePtr list = Node::MakeArray();
		for (const std::string &t : Split(text))
			if (!t.empty())
				list->Push(Node::MakeString(t));
		return list;
	}
	void WriteDecorations() {
		Doc *d = Current();
		if (!d)
			return;
		BeginEdit("decorations");
		NodePtr list = Node::MakeArray();
		for (const Decoration &deco : decorations) {
			NodePtr o = Node::MakeObject();
			const bool structure = app.content.mods.FindStructure(voxel::BlockRegistry::Qualify(deco.what, d->entry.mod)) != nullptr;
			o->Set(structure ? "structure" : "block", Node::MakeString(deco.what));
			o->Set("chance", Node::MakeFloat(std::round(double(deco.chance) * 1000.0) / 100000.0));
			o->Set("on", TextList(deco.on));
			list->Push(std::move(o));
		}
		d->def->Set("decorations", std::move(list));
	}
	void WriteGrid(std::string_view step) {
		if (Doc *d = Current(); d && gridValid) {
			BeginEdit(step);
			grid.ToJson(d->def);
		}
	}

	bool SaveDoc(Doc &d) {
		const std::string text = ReadText(d.entry.file);
		// Le fichier a pu changer : la définition est retrouvée par son nom.
		size_t index = SIZE_MAX;
		if (auto parsed = dataio::ParseJson(text); parsed && parsed.Value()->IsArray())
			for (size_t i = 0; i < parsed.Value()->Size(); ++i)
				if (voxel::BlockRegistry::Qualify((*parsed.Value()->AsArray()[i])["id"]->AsString(), d.entry.mod) == d.entry.id && (index == SIZE_MAX || i == d.entry.index))
					index = i;
		const auto out = index == SIZE_MAX ? std::nullopt : dataio::ReplaceJsonArrayElement(text, index, d.def);
		if (!out || !WriteText(d.entry.file, std::string_view(*out))) {
			status = i18n::Msg("studio.content.error.write", d.entry.file.string());
			return false;
		}
		d.entry.index = index;
		SaveTranslations(d);
		d.dirty = false;
		++revision;
		status = i18n::Msg("studio.content.saved", d.entry.id);
		return true;
	}
	/// Le nom affiché vient du catalogue i18n du mod quand il y figure : le texte saisi y est reporté.
	void SaveTranslations(const Doc &d) {
		const voxel::ModInfo *mod = app.content.mods.Find(d.entry.mod);
		if (!mod || d.entry.kind == ContentKind::Structure)
			return;
		const fs::path file = mod->directory / "i18n" / (std::string(i18n::CurrentLanguage()) + ".json");
		std::string text = ReadText(file);
		if (text.empty())
			return;
		std::string id = d.entry.id;
		std::ranges::replace(id, ':', '.');
		bool changed = false;
		for (const auto &[field, suffix] : {std::pair{"displayName", "name"}, std::pair{"description", "description"}})
			if (const NodePtr n = d.def->Get(field); n && n->IsString())
				if (auto next = ReplaceCatalogText(text, std::format("{}.{}.{}", d.entry.kind == ContentKind::Block ? "block" : "biome", id, suffix), n->AsString()); next && *next != text) {
					text = std::move(*next);
					changed = true;
				}
		if (changed)
			(void)WriteText(file, text);
	}

	void Create() {
		const auto &mods = app.content.mods.Mods();
		if (newMod < 0 || size_t(newMod) >= mods.size())
			return;
		std::string id;
		for (const char c : newId)
			id += std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? char(std::tolower(static_cast<unsigned char>(c))) : '_';
		const voxel::ModInfo &mod = mods[size_t(newMod)];
		const std::string full = mod.id + ":" + id;
		if (id.empty())
			return;
		if (const auto *list = entries.Get(); list && std::ranges::any_of(*list, [&](const Entry &e) { return e.kind == kind && e.id == full; })) {
			status = i18n::Msg("studio.content.error.exists", full);
			return;
		}
		const fs::path file = kind == ContentKind::Block ? mod.directory / "blocks" / "studio_blocks.json"
							  : kind == ContentKind::Biome ? mod.directory / "world" / "biomes.json"
														   : mod.directory / "world" / "structures.json";
		std::string text = ReadText(file);
		if (text.empty())
			text = "[\n]\n";
		const auto out = dataio::AppendJsonArrayElement(text, NewDefinition(kind, id));
		if (!out || !WriteText(file, std::string_view(*out))) {
			status = i18n::Msg("studio.content.error.write", file.string());
			return;
		}
		if (kind == ContentKind::Biome)
			AddBiomeRule(mod, full);
		newId.clear();
		status = i18n::Msg("studio.content.created", full, file.string());
		wanted = {kind, full};
		Request();
	}
	/// Un biome n'apparaît dans le monde qu'avec une règle (climat et milieu) : elle est placée en tête, donc essayée d'abord.
	void AddBiomeRule(const voxel::ModInfo &mod, const std::string &id) {
		const fs::path file = mod.directory / "world" / "biome_rules.json";
		if (const auto text = InsertBiomeRule(ReadText(file), id))
			(void)WriteText(file, *text);
	}

	/// Couleur moyenne de la face du dessus d'un bloc.
	sdl3::Color BlockColor(std::string_view name) {
		if (const auto it = colors.find(name); it != colors.end())
			return it->second;
		sdl3::Color out = Rgba(150, 110, 190);
		const voxel::BlockId id = app.content.blocks.Find(name);
		if (id != voxel::kAir) {
			const size_t bytes = size_t(voxel::kTextureSize) * voxel::kTextureSize * 4, at = size_t(app.content.blocks.Get(id).layers[size_t(voxel::Face::PosY)]) * bytes;
			if (at + bytes <= app.content.textureLayers.size()) {
				float sum[4] = {};
				for (size_t p = at; p < at + bytes; p += 4) {
					const float a = float(app.content.textureLayers[p + 3]);
					for (size_t k = 0; k < 3; ++k)
						sum[k] += float(app.content.textureLayers[p + k]) * a;
					sum[3] += a;
				}
				if (sum[3] > 0)
					out = Rgba(uint8_t(sum[0] / sum[3]), uint8_t(sum[1] / sum[3]), uint8_t(sum[2] / sum[3]));
			}
		}
		colors.emplace(name, out);
		return out;
	}

	// ── Interface ──
	ui::WidgetBuilder BuildList(const ui::Theme &th) {
		static constexpr std::array<std::string_view, 3> kKinds = {"studio.content.kind.blocks", "studio.content.kind.biomes", "studio.content.kind.structures"};
		ui::WidgetBuilder col = ui::Column().Width(250.f).Shrink(0.f).Gap(6.f).Padding(8.f).Background(style::kSurface);
		ui::WidgetBuilder tabs = ui::Row().Gap(3.f).Shrink(0.f);
		for (size_t k = 0; k < kKinds.size(); ++k)
			tabs.Child(ui::Button(ui::Tr(kKinds[k])).Class("small").Class(int(kind) == int(k) ? "primary" : "neutral").Grow().OnClick([this, k] {
				deferred.push_back([this, k] {
					kind = ContentKind(k);
					current.clear();
					ReadDoc();
				});
			}));
		col.Child(std::move(tabs));
		col.Child(ui::LineEdit().Id("content.search").Bind(search).Placeholder(ui::Tr("studio.content.search")).OnEdited([this] { ++revision; }));
		auto rows = std::make_shared<std::vector<Entry>>();
		if (const auto *all = entries.Get()) {
			const std::string query = String(search).ToLower().CStr();
			for (const Entry &e : *all)
				if (e.kind == kind && (query.empty() || e.id.find(query) != std::string::npos))
					rows->push_back(e);
		}
		ui::CellGridOptions grid2;
		grid2.count = rows->size();
		grid2.cellHeight = 24.f;
		grid2.gap = 1.f;
		grid2.paint = [this, rows, th](sdl3::Canvas &c, const Rect &cell, size_t i, bool hovered) {
			const Entry &e = (*rows)[i];
			const std::string key = KeyOf(e.kind, e.id);
			if (key == current || hovered)
				c.FillRoundRect(cell, 4, key == current ? style::kSelection : th.widgetHover);
			if (e.kind == ContentKind::Block)
				c.FillRoundRect({cell.x + 5, cell.y + 5, 14, 14}, 3, BlockColor(e.id));
			const float x = cell.x + (e.kind == ContentKind::Block ? 25.f : 8.f);
			const auto doc = docs.find(key);
			const std::string label = e.id + (doc != docs.end() && doc->second.dirty ? " •" : "");
			c.Text(x, cell.y + 4, c.Ellipsize(label, cell.Right() - x - 4, 13), th.text, 13);
		};
		grid2.onClick = [this, rows](size_t i, const ui::PointerEvent &) {
			if (i < rows->size())
				deferred.push_back([this, e = (*rows)[i]] { Select(e); });
		};
		col.Child(ui::Scroll().Id(std::format("content.list.{}", int(kind))).Grow().Child(ui::CellGrid(std::move(grid2))));
		col.Child(ui::Label(ui::Tr("studio.content.new")).Bold().FontSize(12.f));
		col.Child(ui::LineEdit().Id("content.newid").Bind(newId).Placeholder(ui::Tr("studio.content.new.id")).OnSubmit([this] { deferred.push_back([this] { Create(); }); }));
		col.Child(ui::Row().Gap(4.f).Shrink(0.f).Children({ui::ComboBox().Options(ModIds()).Bind(newMod).Grow(), ui::PrimaryButton(ui::Tr("studio.content.new.create")).OnClick([this] {
															   deferred.push_back([this] { Create(); });
														   })}));
		return col;
	}

	ui::WidgetBuilder BuildField(FieldValue &v, const ui::Theme &th) {
		FieldValue *f = &v;
		const auto changed = [this, f] { WriteField(*f); };
		ui::WidgetBuilder control = ui::Row();
		switch (v.spec->type) {
		case FieldType::Text:
		case FieldType::List: control = ui::LineEdit().Bind(v.text).Width(260.f).OnEdited(changed); break;
		case FieldType::Number: {
			const int decimals = v.spec->step >= 1 ? 0 : v.spec->step >= 0.1 ? 1 : 2;
			const float lo = float(v.spec->min), hi = float(v.spec->max);
			control = hi - lo <= 16.f ? ui::Slider(lo, hi).Bind(v.number).Step(float(v.spec->step)).ShowValue(decimals).Width(260.f)
									  : ui::SpinBox(lo, hi, float(v.spec->step)).Bind(v.number).ShowValue(decimals).Width(260.f);
			control.OnChange([changed](float) { changed(); });
			break;
		}
		case FieldType::Bool: control = ui::Switch().Bind(v.flag).OnClick(changed); break;
		case FieldType::Choice: {
			std::vector<std::string> labels = v.choices;
			for (std::string &l : labels)
				if (l.empty())
					l = std::string(ui::Tr("ui.none"));
			control = ui::ComboBox().Options(std::move(labels)).Bind(v.choice).Width(260.f).OnIndexChanged([changed](int) { changed(); });
			break;
		}
		case FieldType::Color:
			control = ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children({ui::Custom([f](sdl3::Canvas &c, const Rect &r) {
																					 c.FillRoundRect(r, 4, sdl3::Color::FromName(f->text).value_or(Rgba(60, 64, 72)));
																				 }).Width(26.f).Height(24.f),
																				 ui::LineEdit().Bind(v.text).Placeholder("#rrggbb").Width(228.f).OnEdited(changed)});
			break;
		}
		const std::string help = std::string(v.spec->label) + ".help";
		ui::WidgetBuilder row = ui::PropertyRow(ui::Tr(v.spec->label), std::move(control));
		if (const std::string *text = i18n::I18n().Find(help))
			row.Tooltip(*text);
		(void)th;
		return row;
	}

	ui::WidgetBuilder BuildForm(Doc &d, const ui::Theme &th) {
		ui::WidgetBuilder page = ui::Column().Gap(10.f).Padding(12.f);
		if (d.entry.kind == ContentKind::Block) {
			static constexpr std::pair<std::string_view, MI> kNatures[] = {
				{"studio.content.nature.solid", MI::VIEW_IN_AR},	{"studio.content.nature.decor", MI::LOCAL_FLORIST}, {"studio.content.nature.liquid", MI::WATER_DROP},
				{"studio.content.nature.falling", MI::ARROW_DOWNWARD}, {"studio.content.nature.light", MI::LIGHTBULB},	 {"studio.content.nature.slippery", MI::AC_UNIT}};
			ui::WidgetBuilder natures = ui::Flow().Gap(6.f);
			for (size_t k = 0; k < std::size(kNatures); ++k)
				natures.Child(ui::Button(ui::Tr(kNatures[k].first)).Icon(Ico(kNatures[k].second)).Class("small").OnClick([this, k] {
					deferred.push_back([this, k] {
						if (Doc *doc = Current()) {
							BeginEdit(std::format("nature{}", k));
							ApplyNature(doc->def, BlockNature(k));
							ReadDoc();
						}
					});
				}));
			page.Child(ui::Section(ui::Tr("studio.content.nature"), Ico(MI::BUILD)));
			page.Child(std::move(natures));
		}
		std::string_view group;
		ui::WidgetBuilder card = ui::Column();
		const auto flush = [&] {
			if (!group.empty())
				page.Child(ui::Column().Gap(6.f).Children({ui::Section(ui::Tr(group)), std::move(card).Class("card").Padding(10.f).Gap(6.f)}));
		};
		for (FieldValue &v : fields) {
			if (v.spec->group != group) {
				flush();
				group = v.spec->group;
				card = ui::Column();
			}
			card.Child(BuildField(v, th));
		}
		flush();
		if (d.entry.kind == ContentKind::Biome) {
			ui::WidgetBuilder list = ui::Column().Class("card").Padding(10.f).Gap(6.f);
			list.Child(ui::Row().Gap(6.f).Children({ui::Label(ui::Tr("studio.content.decoration.what")).FontSize(12.f).Color(th.textDim).Grow(3.f),
													ui::Label(ui::Tr("studio.content.decoration.chance")).FontSize(12.f).Color(th.textDim).Width(96.f),
													ui::Label(ui::Tr("studio.content.decoration.on")).FontSize(12.f).Color(th.textDim).Grow(3.f), ui::Box().Width(28.f)}));
			for (size_t i = 0; i < decorations.size(); ++i) {
				Decoration &deco = decorations[i];
				const auto changed = [this] { WriteDecorations(); };
				list.Child(ui::Row().Gap(6.f).AlignItems(ui::Align::Center).Children(
					{ui::LineEdit().Bind(deco.what).Grow(3.f).OnEdited(changed),
					 ui::SpinBox(0.f, 100.f, 0.1f).Bind(deco.chance).ShowValue(2, " %").Width(96.f).OnChange([changed](float) { changed(); }),
					 ui::LineEdit().Bind(deco.on).Grow(3.f).OnEdited(changed), ui::ToolButton(Ico(MI::CLOSE)).Tooltip(ui::Tr("ui.action.delete")).OnClick([this, i] {
						 deferred.push_back([this, i] {
							 if (i < decorations.size()) {
								 decorations.erase(decorations.begin() + std::ptrdiff_t(i));
								 WriteDecorations();
								 ++revision;
							 }
						 });
					 })}));
			}
			list.Child(ui::Button(ui::Tr("studio.content.decoration.add")).Icon(Ico(MI::ADD)).Class("small").OnClick([this] {
				deferred.push_back([this] {
					decorations.push_back({"core:tall_grass", "core:grass", 5.f});
					WriteDecorations();
					++revision;
				});
			}));
			page.Child(ui::Column().Gap(6.f).Children({ui::Section(ui::Tr("studio.content.group.decorations")), std::move(list)}));
		}
		return ui::Scroll().Id("content.form." + current).Grow().Child(std::move(page));
	}

	/// Couche courante : une case par bloc, couche du dessous en transparence.
	void DrawGrid(ui::Context &u) {
		sdl3::Canvas &c = u.Canvas();
		const ui::Theme &th = u.Style();
		const Rect area = u.Remaining();
		c.FillRect(area, style::kCanvas);
		const int y = std::clamp(int(std::lround(layer)), 0, grid.height - 1);
		const float cell = std::floor(std::clamp(std::min((area.w - 24) / float(grid.width), (area.h - 44) / float(grid.depth)), 4.f, 48.f));
		const Rect board{std::floor(area.x + (area.w - cell * float(grid.width)) * 0.5f), std::floor(area.y + (area.h - 20 - cell * float(grid.depth)) * 0.5f), cell * float(grid.width),
						 cell * float(grid.depth)};
		const auto colorOf = [&](char letter2) {
			const auto it = grid.palette.find(letter2);
			return it == grid.palette.end() ? Rgba(150, 110, 190) : BlockColor(voxel::BlockRegistry::Qualify(it->second, Current() ? Current()->entry.mod : "core"));
		};
		for (int z = 0; z < grid.depth; ++z)
			for (int x = 0; x < grid.width; ++x) {
				const Rect r{board.x + float(x) * cell, board.y + float(z) * cell, cell, cell};
				c.FillRect(r, (x + z) % 2 ? Rgba(34, 38, 47) : Rgba(29, 32, 40));
				if (onion && y > 0 && grid.At(x, y - 1, z) != ' ') {
					sdl3::Color below = colorOf(grid.At(x, y - 1, z));
					below.a = 60;
					c.FillRect(r, below);
				}
				if (const char at = grid.At(x, y, z); at != ' ') {
					c.FillRect({r.x + 1, r.y + 1, r.w - 2, r.h - 2}, colorOf(at));
					if (cell >= 18)
						c.TextCentered(r, std::string(1, at), Rgba(0, 0, 0, 150), 12);
				}
				if (grid.anchor[0] == x && grid.anchor[2] == z && grid.anchor[1] == y)
					c.StrokeRect(r, th.warning, 2.f);
			}
		c.StrokeRect(board, th.panelBorder);
		c.Text(area.x + 8, area.Bottom() - 18, ui::Tr("studio.content.structure.hint"), th.textDim, 12);
		const auto it = u.Interact(u.MakeId("##grid"), area);
		const int hx = int(std::floor((u.MouseX() - board.x) / cell)), hz = int(std::floor((u.MouseY() - board.y) / cell));
		const bool inside = it.hovered && grid.Contains(hx, y, hz);
		if (inside) {
			c.StrokeRect({board.x + float(hx) * cell, board.y + float(hz) * cell, cell, cell}, th.accentHover, 2.f);
			const char at = grid.At(hx, y, hz);
			c.Text(board.x, board.y - 20, std::format("{} {} {}   {}", hx, y, hz, at == ' ' ? std::string() : grid.palette[at]), th.text, 12);
		}
		if (it.hovered && u.WheelY() != 0) // molette : couche suivante
			layer = std::clamp(float(y) + (u.WheelY() > 0 ? 1.f : -1.f), 0.f, float(grid.height - 1));
		const bool left = u.MouseDown(sdl3::MouseButton::Left), right = u.MouseDown(sdl3::MouseButton::Right);
		if (!left && !right) {
			painting = false;
			return;
		}
		if (!inside)
			return;
		if (u.Shift() && left) { // Maj+clic : point d'ancrage
			grid.anchor = {hx, y, hz};
			WriteGrid("anchor");
			return;
		}
		const char put = right || erase ? ' ' : letter;
		if (put && grid.At(hx, y, hz) != put) {
			if (!painting)
				lastPath.clear(); // un trait : une étape d'annulation
			painting = true;
			grid.Set(hx, y, hz, put);
			WriteGrid("paint");
		}
	}

	ui::WidgetBuilder BuildStructure(const ui::Theme &th) {
		if (!gridValid)
			return ui::EmptyState(Ico(MI::WARNING), ui::Tr("studio.content.structure.unsupported")).Grow();
		ui::WidgetBuilder side = ui::Column().Width(250.f).Shrink(0.f).Gap(6.f).Padding(8.f).Background(style::kSurface);
		const auto size = [this](std::string_view key, float &value) {
			return ui::PropertyRow(ui::Tr(key), ui::SpinBox(1.f, 64.f, 1.f).Bind(value).ShowValue(0).Width(110.f).OnChange([this](float) {
				grid.Resize(int(std::lround(sizeX)), int(std::lround(sizeY)), int(std::lround(sizeZ)));
				WriteGrid("size");
				deferred.push_back([this] {
					layer = std::min(layer, float(grid.height - 1));
					++revision;
				});
			}));
		};
		side.Child(size("studio.content.structure.width", sizeX)).Child(size("studio.content.structure.height", sizeY)).Child(size("studio.content.structure.depth", sizeZ));
		side.Child(ui::PropertyRow(ui::Tr("studio.content.structure.layer"), ui::Slider(0.f, float(std::max(1, grid.height - 1))).Bind(layer).Step(1.f).ShowValue(0).Width(110.f)));
		side.Child(ui::PropertyRow(ui::Tr("studio.content.structure.onion"), ui::Switch().Bind(onion)));
		side.Child(ui::PropertyRow(ui::Tr("studio.content.structure.erase"), ui::Switch().Bind(erase)));
		side.Child(ui::Row().Gap(4.f).Children(
			{ui::Button(ui::Tr("studio.content.structure.fill")).Class("small").Grow().OnClick([this] {
				 lastPath.clear();
				 for (int z = 0; z < grid.depth; ++z)
					 for (int x = 0; x < grid.width; ++x)
						 grid.Set(x, int(std::lround(layer)), z, erase || !letter ? ' ' : letter);
				 WriteGrid("fill");
			 }),
			 ui::Button(ui::Tr("studio.content.structure.copy_below")).Class("small").Grow().OnClick([this] {
				 const int y = int(std::lround(layer));
				 if (y <= 0)
					 return;
				 lastPath.clear();
				 for (int z = 0; z < grid.depth; ++z)
					 for (int x = 0; x < grid.width; ++x)
						 grid.Set(x, y, z, grid.At(x, y - 1, z));
				 WriteGrid("copy");
			 })}));
		side.Child(ui::Label(ui::Tr("studio.content.structure.palette")).Bold().FontSize(12.f));
		auto letters = std::make_shared<std::vector<std::pair<char, std::string>>>(grid.palette.begin(), grid.palette.end());
		ui::CellGridOptions palette;
		palette.count = letters->size();
		palette.cellHeight = 24.f;
		palette.gap = 1.f;
		palette.paint = [this, letters, th](sdl3::Canvas &c, const Rect &r, size_t i, bool hovered) {
			const auto &[key, block] = (*letters)[i];
			if (key == letter || hovered)
				c.FillRoundRect(r, 4, key == letter ? style::kSelection : th.widgetHover);
			c.FillRoundRect({r.x + 5, r.y + 5, 14, 14}, 3, BlockColor(voxel::BlockRegistry::Qualify(block, "core")));
			c.Text(r.x + 25, r.y + 4, c.Ellipsize(std::format("{}  {}", key, block), r.w - 30, 13), th.text, 13);
		};
		palette.onClick = [this, letters](size_t i, const ui::PointerEvent &) {
			if (i < letters->size()) {
				letter = (*letters)[i].first;
				erase = false;
			}
		};
		side.Child(ui::Scroll().Id("content.palette").Height(150.f).Shrink(0.f).Child(ui::CellGrid(std::move(palette))));
		side.Child(ui::LineEdit().Id("content.blocksearch").Bind(blockSearch).Placeholder(ui::Tr("studio.content.structure.add_block")).OnEdited([this] { ++revision; }));
		auto found = std::make_shared<std::vector<std::string>>();
		const std::string query = String(blockSearch).ToLower().CStr();
		for (size_t id = 1; id < app.content.blocks.Count(); ++id)
			if (const std::string &name = app.content.blocks.Get(voxel::BlockId(id)).name; query.empty() || name.find(query) != std::string::npos)
				found->push_back(name);
		ui::CellGridOptions all;
		all.count = found->size();
		all.cellHeight = 22.f;
		all.gap = 1.f;
		all.paint = [this, found, th](sdl3::Canvas &c, const Rect &r, size_t i, bool hovered) {
			if (hovered)
				c.FillRoundRect(r, 4, th.widgetHover);
			c.FillRoundRect({r.x + 5, r.y + 4, 14, 14}, 3, BlockColor((*found)[i]));
			c.Text(r.x + 25, r.y + 3, c.Ellipsize((*found)[i], r.w - 30, 12), th.text, 12);
		};
		all.onClick = [this, found](size_t i, const ui::PointerEvent &) {
			if (i < found->size())
				deferred.push_back([this, name = (*found)[i]] {
					letter = grid.LetterOf(name);
					erase = false;
					++revision;
				});
		};
		side.Child(ui::Scroll().Id("content.blocks").Grow().Child(ui::CellGrid(std::move(all))));
		return ui::Row().Grow().Children({ui::Custom([this](ui::Context &u) { DrawGrid(u); }).Id("content.grid").Grow(), std::move(side)});
	}

	ui::WidgetBuilder Build(const ui::Theme &th) {
		ui::WidgetBuilder root = ui::Row().Grow().Background(style::kCanvas);
		root.Child(BuildList(th));
		Doc *d = Current();
		if (!d) {
			root.Child(ui::EmptyState(Ico(MI::CATEGORY), ui::Tr("studio.content.empty"), ui::Tr("studio.content.empty.hint")).Grow());
			return root;
		}
		ui::WidgetBuilder head = ui::Row().Shrink(0.f).Gap(6.f).Padding(8.f).AlignItems(ui::Align::Center).Background(style::kSurface);
		head.Child(ui::Label(d->entry.id + (d->dirty ? " •" : "")).Bold().FontSize(15.f).Ellipsis().Grow());
		head.Child(ui::Button(ui::Tr("studio.content.undo")).Class("small").Icon(Ico(MI::UNDO)).Disabled(d->undo.empty()).OnClick([this] { deferred.push_back([this] { UndoDoc(); }); }));
		head.Child(ui::Button(ui::Tr("studio.content.json")).Class("small").Icon(Ico(MI::CODE)).OnClick([this] {
			if (Doc *doc = Current())
				openFile = {doc->entry.file, LineOf(*doc)};
		}));
		head.Child(ui::PrimaryButton(ui::Tr("ui.action.save")).Disabled(!d->dirty).OnClick([this] {
			deferred.push_back([this] {
				if (Doc *doc = Current())
					(void)SaveDoc(*doc);
			});
		}));
		root.Child(ui::Column().Grow().Children({std::move(head), d->entry.kind == ContentKind::Structure ? BuildStructure(th) : BuildForm(*d, th)}));
		return root;
	}
	void UndoDoc() {
		Doc *d = Current();
		if (!d || d->undo.empty())
			return;
		d->def = std::move(d->undo.back());
		d->undo.pop_back();
		d->dirty = true;
		lastPath.clear();
		ReadDoc();
	}
	/// Ligne de la définition dans son fichier.
	static int LineOf(const Doc &d) {
		const std::string text = ReadText(d.entry.file), id = d.entry.id.substr(d.entry.id.find(':') + 1);
		size_t at = text.find(std::format("\"id\": \"{}\"", id));
		if (at == std::string::npos)
			at = text.find(std::format("\"id\": \"{}\"", d.entry.id));
		return at == std::string::npos ? 1 : 1 + int(std::count(text.begin(), text.begin() + std::ptrdiff_t(at), '\n'));
	}
};

ContentEditor::ContentEditor(App &app) : m_impl(std::make_unique<Impl>(app)) {}
ContentEditor::~ContentEditor() = default;

void ContentEditor::Open(ContentKind kind, std::string id) { m_impl->wanted = {kind, std::move(id)}; }
void ContentEditor::Reload() {
	Impl &s = *m_impl;
	s.requested = false;
	s.colors.clear();
	if (const Impl::Doc *d = s.Current(); d && !d->dirty && !s.wanted) { // relue : le fichier a pu changer ailleurs
		s.wanted = {d->entry.kind, d->entry.id};
		s.docs.erase(s.current);
	}
}
bool ContentEditor::Focused() const noexcept { return m_impl->focused; }
void ContentEditor::SetFocused(bool focused) noexcept { m_impl->focused = focused; }
std::string ContentEditor::TakeStatus() { return std::exchange(m_impl->status, {}); }
std::optional<std::pair<fs::path, int>> ContentEditor::TakeOpenFile() { return std::exchange(m_impl->openFile, std::nullopt); }
void ContentEditor::Save() {
	if (Impl::Doc *d = m_impl->Current(); d && d->dirty)
		(void)m_impl->SaveDoc(*d);
}
void ContentEditor::Undo() { m_impl->UndoDoc(); }

void ContentEditor::Present(ui::Ui &ui, const Rect &r, float dt) {
	Impl &s = *m_impl;
	if (!s.requested)
		s.Request();
	if (s.entries.Poll())
		++s.revision;
	if (s.wanted)
		if (const auto *list = s.entries.Get(); list && !s.entries.Loading()) {
			const auto it = std::ranges::find_if(*list, [&](const Entry &e) { return e.kind == s.wanted->first && e.id == s.wanted->second; });
			if (it != list->end())
				s.Select(*it);
			s.wanted.reset();
		}
	const uint64_t key = ui::Signature{}.Add(s.revision).Add(i18n::I18n().Version()).Add(s.app.content.revision).value;
	ui.Rebuild(key, [&] { return s.Build(ui.GetTheme()); });
	ui.Present(dt, r);
	for (const auto &action : std::exchange(s.deferred, {}))
		action();
}

} // namespace voxelia::studio
