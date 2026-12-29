// PNJ et créatures : corps de personnage, tirages stables et accessoires qui ne traversent rien.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

#include <cpp-maker/test.hpp>
#include <dataio/json.hpp>
#include <jobs/jobs.hpp>

#include "voxelia/avatar/clip.hpp"
#include "voxelia/avatar/mesh.hpp"
#include "voxelia/avatar/npc.hpp"
#include "voxelia/avatar/piece.hpp"
#include "voxelia/avatar/preview.hpp"
#include "voxelia/content/content.hpp"

using namespace voxelia;
using namespace voxelia::avatar;
namespace fs = std::filesystem;

namespace {
dataio::NodePtr Json(std::string_view text) { return dataio::ParseJson(text).Value(); }
/// Toutes les fiches livrées qui ont ce champ : genre → fiche entière.
std::map<std::string, dataio::NodePtr> Shipped(const char *field) {
	std::map<std::string, dataio::NodePtr> out;
	for (const auto &plugin : fs::directory_iterator(fs::path(__FILE__).parent_path().parent_path() / "plugins"))
		if (fs::is_directory(plugin.path() / "entities"))
			for (const auto &f : fs::directory_iterator(plugin.path() / "entities"))
				if (const auto def = dataio::LoadJsonFile(f.path().string()); def && def.Value()->IsObject() && def.Value()->Get(field))
					out[plugin.path().filename().string() + ":" + f.path().stem().string()] = def.Value();
	return out;
}
} // namespace

TEST(Npc, SameIndividualTwiceAndOthersDiffer) {
	const auto node = Json(R"({"species":"human","gender":["masculine","feminine"],"variants":8,"hair":["short","long","bun"],
		"palette":{"skin":["#F1C9A5","#8D5A3B"],"primary":["#7A5B3A","#4F6B45","#8A4B3A"]},"wear":["under_tshirt",["tunic","vest"],"pants",{"piece":"fedora","chance":0.5}]})");
	EXPECT_EQ(NpcVariants(node), 8);
	std::set<uint64_t> seen;
	for (int i = 0; i < 8; ++i) {
		const NpcLook a = MakeNpcLook(node, "test:man", i), b = MakeNpcLook(node, "test:man", i);
		EXPECT_TRUE(a.look && b.look && AppearanceHash(*a.look) == AppearanceHash(*b.look));
		EXPECT_TRUE(FindLayer(*a.look, "under_tshirt") && FindLayer(*a.look, "pants"));
		EXPECT_TRUE((FindLayer(*a.look, "tunic") != nullptr) != (FindLayer(*a.look, "vest") != nullptr));
		seen.insert(AppearanceHash(*a.look));
	}
	EXPECT_TRUE(seen.size() >= 6);
	EXPECT_EQ(NpcVariants(Json(R"({"wear":["tunic"],"animations":["march","idle_hero"]})")), 1); // rien à tirer
}

TEST(Npc, LookIdKeepsPluginImages) {
	EXPECT_EQ(JoinLook("vanilla:cow2", 3), "vanilla:cow2#3");
	EXPECT_TRUE(SplitLook("vanilla:cow2#3").skin == "vanilla:cow2" && SplitLook("vanilla:cow2#3").variant == 3);
	EXPECT_TRUE(SplitLook("#0").skin.empty() && SplitLook("#0").variant == 0);
	for (const char *plain : {"vanilla:cow2", "a^[colorize:#ff00ff:20", "a#", "a#x", "a#999", ""})
		EXPECT_TRUE(SplitLook(plain).skin == plain && !SplitLook(plain).variant);
}

TEST(Npc, ShippedCharactersFitAndDress) {
	const auto all = Shipped("appearance");
	EXPECT_TRUE(all.size() >= 14);
	std::vector<std::string> wrong(all.size()); // un par fiche : les vérifications restent sur le fil du test
	jobs::ParallelFor(0, all.size(), 1, [&](size_t i) {
		const auto &[kind, def] = *std::next(all.begin(), std::ptrdiff_t(i));
		const auto node = def->Get("appearance");
		for (const std::string &id : UnknownNpcPieces(node))
			wrong[i] += " " + id;
		const std::string skin = NpcWearsSkin(node) ? "x:y" : "";
		for (int v = 0; v < NpcVariants(node); ++v) {
			const NpcLook n = MakeNpcLook(node, kind, v, skin);
			if (!n.look || !FitsWorld(AvatarBounds(*n.look)) || n.look->wearSkin == skin.empty())
				wrong[i] += " individu " + std::to_string(v);
		}
		if (!wrong[i].empty())
			wrong[i] = kind + " :" + wrong[i];
	});
	for (const std::string &w : wrong)
		EXPECT_EQ(w, std::string());
}

TEST(Npc, AccessoriesStayOutsideTheirPart) {
	voxel::Model beast;
	beast.unitsPerBlock = 16.f;
	beast.boxUv = true;
	voxel::ModelPart head;
	head.name = "head";
	head.pivot = {0, 12, 6};
	head.boxes.push_back({.from = {-4, 8, 6}, .size = {8, 8, 8}});
	head.look = true;
	beast.parts.push_back(head);
	const auto images = Accessorize(beast, Json(R"({"wear":["hat_straw",{"piece":"heart_glasses","color":"#FF0000"},"hair_flower",{"piece":"fedora","part":"tail"}]})"), "test:pig", 0);
	EXPECT_EQ(images.size(), size_t(3)); // la partie « tail » n'existe pas
	EXPECT_EQ(beast.Materials(), 4);
	for (size_t i = 1; i < beast.parts.size(); ++i) {
		const voxel::ModelPart &p = beast.parts[i];
		EXPECT_TRUE(p.name == "head" && p.look && !p.vertices.empty());
		EXPECT_EQ(images[i - 1].rgba.size(), size_t(images[i - 1].width) * size_t(images[i - 1].height) * 4);
		size_t inside = 0;
		for (const voxel::MeshVertex &v : p.vertices)
			inside += std::fabs(v.position.x) < 3.4f && std::fabs(v.position.z - 10.f) < 3.4f && std::fabs(v.position.y - 12.f) < 3.4f;
		EXPECT_TRUE(float(inside) < 0.12f * float(p.vertices.size()));
	}
}

// Planche de contrôle : VOXELIA_NPCS=/chemin.rgba écrit les individus de chaque PNJ (RGBA brut, un genre par rangée).
TEST(Npc, Sheet) {
	const char *path = std::getenv("VOXELIA_NPCS");
	if (!path)
		return;
	const auto all = Shipped("appearance");
	constexpr int kW = 190, kH = 270, kColumns = 8;
	const int rows = int(all.size()), width = kW * kColumns;
	std::vector<uint8_t> sheet(size_t(width) * size_t(kH * rows) * 4, 255);
	jobs::ParallelFor(0, all.size() * kColumns, 1, [&](size_t job) {
		const auto &[kind, def] = *std::next(all.begin(), std::ptrdiff_t(job / kColumns));
		const int v = int(job % kColumns);
		const auto node = def->Get("appearance");
		if (v >= NpcVariants(node))
			return;
		const NpcLook n = MakeNpcLook(node, kind, v);
		voxel::AvatarInput in;
		in.time = 1.3f;
		in.state = v % 2 ? voxel::AvatarState::Walk : voxel::AvatarState::Stand;
		in.speed = v % 2 ? 1.6f : 0.f;
		in.walkPhase = 1.2f;
		ClipPlayer player;
		const voxel::AvatarPose pose = player.Update(n.look.get(), in, voxel::ComputeAvatarPose(in), 0.4f);
		PreviewSettings st;
		st.custom = &pose;
		PreviewCamera cam;
		cam.zoom = 0.85f;
		const auto px = RenderAvatar(*n.look, kW, kH, cam, st);
		for (int y = 0; y < kH; ++y)
			std::copy_n(px.begin() + y * kW * 4, kW * 4, sheet.begin() + (ptrdiff_t(int(job / kColumns) * kH + y) * ptrdiff_t(width) + ptrdiff_t(v * kW)) * 4);
	});
	std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(sheet.data()), std::streamsize(sheet.size()));
	std::printf("planche %dx%d :", width, kH * rows);
	for (const auto &[kind, def] : all)
		std::printf(" %s", kind.c_str());
	std::printf("\n");
}

/// Coût d'une image par personnage et par niveau de détail : VOXELIA_COST=1, sur la version optimisée.
TEST(Npc, Cost) {
	if (!std::getenv("VOXELIA_COST"))
		return;
	using Clock = std::chrono::steady_clock;
	const auto ms = [](Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); };
	for (const auto &[kind, def] : Shipped("appearance")) {
		const NpcLook n = MakeNpcLook(def->Get("appearance"), kind, 0, "");
		const auto at = Clock::now();
		const auto model = std::make_shared<const AvatarModel>(*n.look, std::span<const uint8_t>{}, 1);
		std::printf("%-26s modèle %6.1f ms |", kind.c_str(), ms(at));
		const auto face = Clock::now();
		for (int i = 0; i < 10; ++i)
			(void)model->Face({.expression = Expression(i % 5)});
		std::printf(" visage %5.2f ms |", ms(face) / 10);
		for (int lod = 0; lod < 3; ++lod) {
			AvatarInstance one;
			one.SetModel(model);
			voxel::AvatarPose pose;
			pose.knee = {0.4f, 0.2f};
			std::vector<voxel::ModelVertex> out;
			(void)one.Build({.pose = &pose, .dt = 0.016f, .lod = lod, .simulate = true}, out);
			const size_t made = out.size();
			const auto start = Clock::now();
			for (int i = 0; i < 50; ++i) {
				out.clear();
				(void)one.Build({.pose = &pose, .dt = 0.016f, .time = float(i) * 0.016f, .lod = lod, .simulate = true}, out);
			}
			std::printf("  lod%d %5.2f ms %6zu sommets", lod, ms(start) / 50, made);
		}
		std::printf("\n");
	}
}
