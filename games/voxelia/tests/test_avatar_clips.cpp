// Animations, sons et archives d'un personnage.
#include <cpp-maker/test.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <unistd.h>

#include <archive/archive.hpp>
#include <dataio/dataio.hpp>

#include "voxelia/avatar/bundle.hpp"
#include "voxelia/avatar/library.hpp"
#include "voxelia/avatar/preview.hpp"

using namespace voxelia::avatar;
using voxel::AvatarPart;
namespace fs = std::filesystem;

namespace {

std::vector<uint8_t> Wav(size_t samples) {
	std::vector<uint8_t> b;
	const auto tag = [&](const char *s) { b.insert(b.end(), s, s + 4); };
	const auto le = [&](uint32_t v, int n) { for (int i = 0; i < n; ++i) b.push_back(uint8_t(v >> (8 * i))); };
	tag("RIFF"), le(uint32_t(36 + samples * 2), 4), tag("WAVE"), tag("fmt "), le(16, 4), le(1, 2), le(1, 2), le(22050, 4), le(44100, 4), le(2, 2), le(16, 2), tag("data"), le(uint32_t(samples * 2), 4);
	for (size_t i = 0; i < samples; ++i)
		le(uint32_t(int(8000.0 * std::sin(double(i) * 0.12))) & 0xFFFF, 2);
	return b;
}
AvatarSound Beep(const char *name, size_t samples = 800) {
	AvatarSound s;
	s.name = name;
	s.SetData(Wav(samples));
	return s;
}
PieceImage Tiles(const char *name, int w, int h) {
	PieceImage i;
	i.name = name;
	std::vector<uint8_t> px;
	for (int k = 0; k < w * h; ++k)
		px.insert(px.end(), {uint8_t(k * 7), uint8_t(k * 13), uint8_t(k * 29), uint8_t(k % 5 ? 255 : 0)});
	i.SetPixels(w, h, std::move(px));
	return i;
}
Appearance FullLook() {
	Appearance a = DefaultAppearance();
	for (const char *id : {"bomber_jacket", "cowboy_hat", "body_head"})
		a.pieces.push_back(*MakePiece(a, id)), a.pieces.back().id = FreePieceId(a, id);
	a.images.push_back(Tiles("plaid", 32, 16));
	a.pieces.front().materials.front().image = "plaid";
	a.sounds.push_back(Beep("yeah"));
	a.clips.push_back(*MakeClip(a, "backflip"));
	a.clips.front().cues.push_back({0.2f, "yeah"});
	a.clips.push_back(*MakeClip(a, "dance_robot"));
	Sanitize(a);
	return a;
}
struct TempFolder {
	fs::path path = fs::temp_directory_path() / ("voxelia_avatar_" + std::to_string(::getpid()));
	TempFolder() { fs::remove_all(path), fs::create_directories(path); }
	~TempFolder() { std::error_code ec; fs::remove_all(path, ec); }
};

} // namespace

TEST(AvatarClips, EveryTemplateMovesAndSurvivesJson) {
	std::set<std::string> ids;
	for (const ClipTemplate &t : ClipTemplates()) {
		EXPECT_TRUE(ids.insert(t.id).second);
		Appearance a = DefaultAppearance();
		auto c = MakeClip(a, t.id);
		if (!c || c->keys.empty()) {
			std::printf("VIDE %s\n", t.id.c_str());
			EXPECT_TRUE(false);
			continue;
		}
		EXPECT_TRUE(c->use == t.use && c->duration > 0.05f && std::ranges::is_sorted(c->keys, {}, &ClipKey::time) && c->keys.back().time <= c->duration + 1e-4f);
		a.clips.push_back(*c);
		Sanitize(a);
		const auto back = FromJsonText(ToJsonText(a));
		const bool same = back && back->clips.size() == 1 && ClipsHash(*back) == ClipsHash(a);
		if (!same)
			std::printf("DIFFÈRE %s\n%s\n%s\n", t.id.c_str(), dataio::WriteJson(ClipToNode(a.clips[0]), -1).CStr(), back && !back->clips.empty() ? dataio::WriteJson(ClipToNode(back->clips[0]), -1).CStr() : "");
		EXPECT_TRUE(same);
		for (float t01 = 0.f; t01 < 1.f; t01 += 0.13f)
			for (const auto &r : SampleClip(a.clips[0], t01 * c->duration, {}).rotation)
				EXPECT_TRUE(std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.z));
	}
	EXPECT_GE(ids.size(), size_t(50));
}

TEST(AvatarClips, KeysOnlyMoveTheirOwnParts) {
	AvatarClip c;
	c.duration = 1.f;
	ClipKey k;
	k.parts = 1u << unsigned(AvatarPart::Head), k.ease = KeyEase::Linear;
	k.rotation[0] = {0.f, 0.f, 0.f}, c.keys.push_back(k);
	k.time = 1.f, k.rotation[0] = {90.f, 0.f, 0.f}, c.keys.push_back(k);
	voxel::AvatarPose base;
	base.rotation[size_t(AvatarPart::ArmLeft)].x = 0.7f;
	const auto half = SampleClip(c, 0.5f, base);
	EXPECT_TRUE(std::fabs(half.rotation[0].x - 0.7854f) < 1e-3f && half.rotation[size_t(AvatarPart::ArmLeft)].x == 0.7f);
	// Une boucle relie la dernière clé à la première.
	c.keys[1].time = 0.5f, c.loop = true;
	EXPECT_TRUE(std::fabs(SampleClip(c, 0.75f, base).rotation[0].x - 0.7854f) < 1e-3f && std::fabs(SampleClip(c, 1.25f, base).rotation[0].x - 0.7854f) < 1e-3f);
	c.keys[0].ease = KeyEase::Hold;
	EXPECT_TRUE(SampleClip(c, 0.4f, base).rotation[0].x == 0.f);
	// Un tour complet s'enchaîne sans revenir en arrière.
	voxel::AvatarPose turned;
	turned.rootRotation.x = 6.2832f;
	EXPECT_LT(std::fabs(std::remainder(BlendShortest(turned, {}, 0.5f).rootRotation.x, 6.2832f)), 1e-3f);
}

TEST(AvatarClips, CuesPlayOnceAndEmotesEnd) {
	Appearance a = DefaultAppearance();
	AvatarClip once, loop;
	once.id = "once", once.duration = 1.f, once.keys = {ClipKey{}}, once.cues = {{0.f, "a"}, {0.5f, "b"}};
	loop.id = "loop", loop.duration = 0.5f, loop.loop = true, loop.keys = {ClipKey{}}, loop.cues = {{0.25f, "c"}};
	a.clips = {once, loop};
	ClipPlayer p;
	voxel::AvatarInput in;
	std::vector<std::string> cues;
	p.Play(0);
	for (int i = 0; i < 90; ++i)
		(void)p.Update(&a, in, {}, 1.f / 60.f, &cues);
	EXPECT_TRUE(!p.Playing() && std::ranges::count(cues, "a") == 1 && std::ranges::count(cues, "b") == 1);
	cues.clear();
	p.Play(1);
	for (int i = 0; i < 121; ++i)
		(void)p.Update(&a, in, {}, 1.f / 60.f, &cues);
	EXPECT_TRUE(p.Playing() && std::ranges::count(cues, "c") == 4);
	in.state = voxel::AvatarState::Walk; // marcher arrête une boucle
	(void)p.Update(&a, in, {}, 1.f / 60.f, &cues);
	EXPECT_TRUE(!p.Playing());
}

TEST(AvatarClips, SoundsOutsideTheLimitsAreRefused) {
	Appearance a = DefaultAppearance();
	a.sounds = {Beep("ok"), Beep("ok"), Beep("../evil"), Beep("huge", 400000)};
	AvatarSound text;
	text.name = "text", text.SetData({'h', 'e', 'l', 'l', 'o'});
	a.sounds.push_back(text);
	AvatarClip c;
	c.id = "c", c.duration = 1e9f, c.keys.resize(500), c.cues.resize(100);
	c.keys[3].rotation[0][0] = NAN, c.keys[4].time = -5.f;
	a.clips.assign(60, c);
	Sanitize(a);
	EXPECT_TRUE(a.sounds.size() == 2 && a.sounds[0].name == "ok" && a.sounds[1].name == "evil");
	EXPECT_TRUE(a.clips.size() == ClipLimits{}.clips && a.clips[0].keys.size() <= ClipLimits{}.keys && a.clips[0].cues.size() <= ClipLimits{}.cues && a.clips[0].duration <= ClipLimits{}.duration);
	std::set<std::string> ids;
	for (const AvatarClip &x : a.clips) {
		EXPECT_TRUE(ids.insert(x.id).second);
		for (const ClipKey &k : x.keys)
			EXPECT_TRUE(std::isfinite(k.rotation[0][0]) && k.time >= 0.f);
	}
}

TEST(AvatarBundle, ArchiveCarriesEverything) {
	const TempFolder tmp;
	const Appearance a = FullLook();
	const fs::path file = tmp.path / "me.voxavatar";
	EXPECT_EQ(ExportBundle(a, file), std::string());
	const BundleResult r = ImportBundle(file, tmp.path / "avatars");
	EXPECT_TRUE(r.look && r.error.empty() && r.skipped.empty());
	if (!r.look)
		return;
	EXPECT_EQ(ContentHash(*r.look), ContentHash(a));
	EXPECT_TRUE(fs::exists(r.folder / "images" / "plaid.png") && fs::exists(r.folder / "sounds" / "yeah.wav") && fs::exists(r.folder / "models" / (a.pieces[0].id + ".obj")) &&
				fs::exists(r.folder / "animations" / (a.clips[0].id + ".json")));
	// Un second import ne remplace pas le premier.
	const BundleResult again = ImportBundle(file, tmp.path / "avatars");
	EXPECT_TRUE(again.look && again.folder != r.folder);
}

TEST(AvatarBundle, FolderFollowsOutsideEditsAndForgetsRemovedFiles) {
	const TempFolder tmp;
	Appearance a = FullLook();
	EXPECT_TRUE(WriteFolder(a, tmp.path));
	const uint64_t before = FolderStamp(tmp.path);
	EXPECT_TRUE(WriteFolder(a, tmp.path) && FolderStamp(tmp.path) == before); // rien n'a changé : rien n'est récrit
	// Un fichier ajouté à la main rejoint le personnage.
	std::ofstream(tmp.path / "models" / "slab.obj") << "v 0 0 0\nv 0.1 0 0\nv 0.1 0.1 0\nv 0 0.1 0\nf 1 2 3 4\n";
	std::ofstream(tmp.path / "images" / "broken.png") << "pas une image";
	std::ofstream(tmp.path / "images" / "note.txt") << "ignoré";
	EXPECT_TRUE(FolderStamp(tmp.path) != before);
	BundleResult r = ReadFolder(tmp.path);
	EXPECT_TRUE(r.look && r.look->pieces.size() == a.pieces.size() + 1 && r.skipped == std::vector<std::string>{"images/broken.png"});
	// Une pièce retirée emporte son fichier, jamais ceux de l'utilisateur.
	const std::string gone = a.pieces.back().id;
	a.pieces.pop_back();
	EXPECT_TRUE(WriteFolder(a, tmp.path) && !fs::exists(tmp.path / "models" / (gone + ".obj")) && fs::exists(tmp.path / "images" / "note.txt") && fs::exists(tmp.path / "images" / "broken.png"));
}

TEST(AvatarBundle, HostileArchivesWriteNothingOutside) {
	const TempFolder tmp;
	const auto bytes = [](std::string_view s) { return std::vector<uint8_t>{s.begin(), s.end()}; };
	BundleFiles files = PackLook(FullLook());
	files["images/../../escape.png"] = bytes("x");
	files["run.sh"] = bytes("rm");
	files["models/sub/dir.obj"] = bytes("v 0 0 0");
	const BundleResult r = UnpackLook(files);
	EXPECT_TRUE(r.look.has_value());
	archive::VirtualFs zip;
	for (const auto &[path, b] : files)
		(void)zip.AddFile(String("pack/" + path), b); // un dossier autour, comme après une archive refaite à la main
	EXPECT_TRUE(bool(archive::WriteArchiveFile(String((tmp.path / "a.zip").string()), archive::Format::ZIP, zip)));
	const BundleResult in = ImportBundle(tmp.path / "a.zip", tmp.path / "avatars");
	EXPECT_TRUE(in.look && ContentHash(*in.look) == ContentHash(FullLook()));
	for (const auto &e : fs::recursive_directory_iterator(tmp.path))
		EXPECT_TRUE(e.path().filename() != "run.sh" && e.path().filename() != "escape.png" && e.path().filename() != "dir.obj");
	std::ofstream(tmp.path / "b.zip") << "pas une archive";
	EXPECT_TRUE(!ReadBundle(tmp.path / "b.zip").look && !ReadBundle(tmp.path / "absent.zip").error.empty());
	EXPECT_TRUE(!ReadBundle(tmp.path / "a.zip", {.fileBytes = 64, .allBytes = 1u << 20}).look);
}

// Planche de contrôle : VOXELIA_CLIPS=/chemin.rgba écrit quatre instants de chaque animation (RGBA brut, 10 modèles par rangée).
TEST(AvatarClips, Sheet) {
	const char *path = std::getenv("VOXELIA_CLIPS");
	if (!path)
		return;
	constexpr int kW = 110, kH = 170, kAcross = 4;
	const Appearance a = DefaultAppearance();
	const auto &all = ClipTemplates();
	const int columns = 16, rows = int(all.size() * 4 + size_t(columns) - 1) / columns;
	std::vector<uint8_t> sheet(size_t(kW * columns) * size_t(kH * rows) * 4, 255);
	for (size_t n = 0; n < all.size(); ++n)
		for (int s = 0; s < kAcross; ++s) {
			const AvatarClip c = *MakeClip(a, all[n].id);
			PreviewSettings st;
			const voxel::AvatarPose pose = SampleClip(c, c.duration * (0.1f + 0.25f * float(s)), {});
			st.custom = &pose;
			PreviewCamera cam;
			cam.zoom = 0.72f;
			const auto px = RenderAvatar(a, kW, kH, cam, st);
			const int at = int(n) * 4 + s, x0 = at % columns * kW, y0 = at / columns * kH;
			for (int y = 0; y < kH; ++y)
				std::copy_n(px.begin() + y * kW * 4, kW * 4, sheet.begin() + (size_t(y0 + y) * size_t(kW * columns) + size_t(x0)) * 4);
		}
	std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(sheet.data()), std::streamsize(sheet.size()));
	std::printf("planche %dx%d\n", kW * columns, kH * rows);
}
