#include "voxelia/avatar/appearance.hpp"

#include "data_io.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>

#include <archive/archive_crc.hpp>
#include <archive/archive_deflate.hpp>
#include <core/hash.hpp>
#include <dataio/base64.hpp>
#include <sdl3/render/canvas.hpp>

#include "voxelia/avatar/geometry.hpp"
#include "voxelia/avatar/piece.hpp"
#include "voxelia/avatar/voxel_io.hpp"

namespace voxelia::avatar {

using dataio::Node;
using dataio::NodePtr;

namespace {

constexpr float kPi = 3.14159265358979f;

uint64_t Mix(uint64_t x) {
	x ^= x >> 30;
	x *= 0xbf58476d1ce4e5b9ull;
	x ^= x >> 27;
	x *= 0x94d049bb133111ebull;
	x ^= x >> 31;
	return x;
}

struct Rng {
	uint64_t s;
	explicit Rng(uint64_t seed) : s(seed ? seed : 0x9e3779b97f4a7c15ull) {}
	uint64_t Next() { return s = Mix(s + 0x9e3779b97f4a7c15ull); }
	float Unit() { return float(Next() >> 40) / float(1ull << 24); }
	int Int(int lo, int hi) { return hi <= lo ? lo : lo + int(Next() % uint64_t(hi - lo + 1)); }
	template <typename T> const T &Pick(const std::vector<T> &v) { return v[size_t(Int(0, int(v.size()) - 1))]; }
};

std::string HexOf(sdl3::Color c) { return std::format("#{:02X}{:02X}{:02X}", c.r, c.g, c.b); }

int HexDigit(char c) {
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

int ToByte(float v) { return std::clamp(int(std::lround(v * 255.f)), 0, 255); }
float FromByte(uint8_t v) { return float(v) / 255.f; }

sdl3::Color HsvColor(float h, float s, float v, uint8_t a = 255) {
	h = h - std::floor(h);
	const float hh = h * 6.f;
	const float c = v * s, x = c * (1.f - std::fabs(std::fmod(hh, 2.f) - 1.f)), m = v - c;
	float r = 0, g = 0, b = 0;
	switch (int(hh)) {
	case 0: r = c, g = x; break;
	case 1: r = x, g = c; break;
	case 2: g = c, b = x; break;
	case 3: g = x, b = c; break;
	case 4: r = x, b = c; break;
	default: r = c, b = x; break;
	}
	return sdl3::Rgba(uint8_t(ToByte(r + m)), uint8_t(ToByte(g + m)), uint8_t(ToByte(b + m)), a);
}

std::string Str(const NodePtr &node, std::string_view key, std::string_view def = {}) {
	if (!node)
		return std::string(def);
	if (const NodePtr n = node->Get(std::string(key)); n && n->IsString())
		return std::string(n->AsString());
	return std::string(def);
}
bool Bool(const NodePtr &node, std::string_view key, bool def = false) {
	if (!node)
		return def;
	if (const NodePtr n = node->Get(std::string(key)); n)
		return n->AsBool(def);
	return def;
}
int Int(const NodePtr &node, std::string_view key, int def = 0) {
	if (!node)
		return def;
	if (const NodePtr n = node->Get(std::string(key)); n)
		return int(n->AsInt(def));
	return def;
}
float Float(const NodePtr &node, std::string_view key, float def = 0.f) {
	if (!node)
		return def;
	if (const NodePtr n = node->Get(std::string(key)); n)
		return n->AsFloat(def);
	return def;
}

PartDef MakePart(std::string id, Slot slot, LayerMode mode, float shell, bool physics, std::string shape, std::array<float, 4> params,
				 std::array<std::string, 2> roles, std::vector<std::string> tags) {
	PartDef p;
	p.id = std::move(id);
	p.slot = slot;
	p.defaultMode = mode;
	p.shellOffset = shell;
	p.physics = physics;
	p.shape = std::move(shape);
	p.params = params;
	p.roles = std::move(roles);
	p.tags = std::move(tags);
	return p;
}

std::vector<PartDef> BuildCatalog() {
	using enum Slot;
	std::vector<PartDef> c;
	// ── Tête / couvre-chefs ──
	c.push_back(MakePart("hat_cap", Head, LayerMode::Shell, 0.03f, false, "cap", {1, 1, 0, 0}, {"accent", "primary"}, {"hat", "casual", "cap"}));
	c.push_back(MakePart("hat_beanie", Head, LayerMode::Shell, 0.035f, false, "beanie", {1, 1, 0, 0}, {"secondary", "accent"}, {"hat", "warm", "casual"}));
	c.push_back(MakePart("hat_top", Head, LayerMode::Shell, 0.03f, false, "tophat", {1, 1, 0, 0}, {"secondary", "accent"}, {"hat", "formal", "steampunk"}));
	c.push_back(MakePart("hat_wizard", Head, LayerMode::Shell, 0.045f, false, "wizard", {1.4f, 1, 0, 0}, {"primary", "accent"}, {"hat", "medieval", "magic"}));
	c.push_back(MakePart("hat_crown", Head, LayerMode::Shell, 0.03f, false, "crown", {1, 1, 0, 0}, {"accent", "glow"}, {"hat", "royal", "medieval"}));
	c.push_back(MakePart("hat_chef", Head, LayerMode::Shell, 0.04f, false, "chef", {1, 1, 0, 0}, {"secondary", "accent"}, {"hat", "cuisine", "casual"}));
	c.push_back(MakePart("hat_straw", Head, LayerMode::Shell, 0.04f, false, "straw", {1, 1, 0, 0}, {"accent", "secondary"}, {"hat", "farmer", "summer"}));
	c.push_back(MakePart("helmet_knight", Head, LayerMode::Shell, 0.055f, false, "helmet", {1, 1, 0, 0}, {"metal", "accent"}, {"helmet", "knight", "medieval", "armor"}));
	c.push_back(MakePart("helmet_cyber", Head, LayerMode::Shell, 0.06f, false, "visor_helmet", {1, 1, 0, 0}, {"metal", "glow"}, {"helmet", "cyber", "armor", "neon"}));
	c.push_back(MakePart("hood_cloth", Head, LayerMode::Shell, 0.05f, false, "hood", {1, 1, 0, 0}, {"primary", "secondary"}, {"hood", "rogue", "medieval", "cloth"}));
	c.push_back(MakePart("halo_light", Head, LayerMode::Shell, 0.02f, false, "halo", {1, 1, 0, 0}, {"glow", "accent"}, {"halo", "magic", "neon", "angel"}));
	c.push_back(MakePart("headband", Head, LayerMode::Shell, 0.025f, false, "headband", {1, 1, 0, 0}, {"accent", "primary"}, {"band", "ninja", "sport"}));
	// ── Visage ──
	c.push_back(MakePart("glasses_round", Face, LayerMode::Shell, 0.01f, false, "glasses", {1, 0, 0, 0}, {"metal", "accent"}, {"glasses", "casual", "smart"}));
	c.push_back(MakePart("glasses_sun", Face, LayerMode::Shell, 0.01f, false, "sunglasses", {1, 0, 0, 0}, {"secondary", "accent"}, {"glasses", "cool", "cyber", "sun"}));
	c.push_back(MakePart("monocle", Face, LayerMode::Shell, 0.01f, false, "monocle", {1, 0, 0, 0}, {"accent", "metal"}, {"glasses", "steampunk", "formal"}));
	c.push_back(MakePart("visor_cyber", Face, LayerMode::Shell, 0.012f, false, "visor", {1, 0, 0, 0}, {"glow", "metal"}, {"visor", "cyber", "neon"}));
	c.push_back(MakePart("mask_respirator", Face, LayerMode::Shell, 0.025f, false, "respirator", {1, 0, 0, 0}, {"metal", "accent"}, {"mask", "cyber", "gas", "medic"}));
	c.push_back(MakePart("mask_oni", Face, LayerMode::Shell, 0.025f, false, "oni", {1, 0, 0, 0}, {"accent", "primary"}, {"mask", "festival", "oni"}));
	c.push_back(MakePart("eyepatch", Face, LayerMode::Shell, 0.012f, false, "eyepatch", {1, 0, 0, 0}, {"secondary", "primary"}, {"eye", "pirate", "rogue"}));
	c.push_back(MakePart("goggles", Face, LayerMode::Shell, 0.015f, false, "goggles", {1, 0, 0, 0}, {"metal", "glow"}, {"glasses", "steampunk", "pilot"}));
	// ── Cou ──
	c.push_back(MakePart("scarf", Neck, LayerMode::Shell, 0.035f, true, "scarf", {1, 0.6f, 0, 0}, {"accent", "primary"}, {"scarf", "warm", "casual", "cloth"}));
	c.push_back(MakePart("scarf_long", Neck, LayerMode::Shell, 0.04f, true, "scarf_long", {1.2f, 1.2f, 0, 0}, {"accent", "primary"}, {"scarf", "warm", "winter", "cloth"}));
	c.push_back(MakePart("collar", Neck, LayerMode::Shell, 0.025f, false, "collar", {1, 0, 0, 0}, {"primary", "secondary"}, {"collar", "formal", "coat"}));
	c.push_back(MakePart("necklace", Neck, LayerMode::Shell, 0.018f, false, "necklace", {1, 0, 0, 0}, {"accent", "glow"}, {"jewelry", "royal", "magic"}));
	c.push_back(MakePart("bandana_neck", Neck, LayerMode::Shell, 0.03f, false, "bandana", {1, 0, 0, 0}, {"accent", "secondary"}, {"bandana", "cowboy", "rogue"}));
	// ── Torse ──
	c.push_back(MakePart("under_tshirt", Underlay, LayerMode::Shell, 0.012f, false, "tshirt", {1, 0, 0, 0}, {"secondary", "accent"}, {"underlay", "shirt", "casual", "cloth"}));
	c.push_back(MakePart("under_sleeves", Underlay, LayerMode::Shell, 0.012f, false, "sleeves", {1, 0, 0, 0}, {"secondary", "primary"}, {"underlay", "sleeves", "cloth"}));
	c.push_back(MakePart("under_leggings", Underlay, LayerMode::Shell, 0.012f, false, "leggings", {1, 0, 0, 0}, {"secondary", "primary"}, {"underlay", "leggings", "cloth"}));
	c.push_back(MakePart("under_bandages", Underlay, LayerMode::Shell, 0.014f, false, "bandages", {1, 0, 0, 0}, {"cloth", "secondary"}, {"underlay", "bandage", "mummy", "medieval"}));
	c.push_back(MakePart("under_bodysuit", Underlay, LayerMode::Shell, 0.015f, false, "bodysuit", {1, 0, 0, 0}, {"secondary", "glow"}, {"underlay", "suit", "cyber", "neon"}));
	c.push_back(MakePart("jacket_tech", Torso, LayerMode::Shell, 0.04f, false, "jacket", {1.0f, 0.9f, 0, 0}, {"primary", "glow"}, {"jacket", "cyber", "tech", "neon"}));
	c.push_back(MakePart("jacket_leather", Torso, LayerMode::Shell, 0.045f, false, "jacket_shell", {1.0f, 1.0f, 0, 0}, {"leather", "metal"}, {"jacket", "biker", "rogue"}));
	c.push_back(MakePart("hoodie", Torso, LayerMode::Shell, 0.05f, false, "hoodie", {1.1f, 1.0f, 0, 0}, {"secondary", "accent"}, {"hoodie", "casual", "street"}));
	c.push_back(MakePart("chestplate", Torso, LayerMode::Shell, 0.055f, false, "chestplate", {1.0f, 1.0f, 0, 0}, {"metal", "accent"}, {"armor", "knight", "medieval"}));
	c.push_back(MakePart("chestplate_heavy", Torso, LayerMode::Shell, 0.075f, false, "chestplate_heavy", {1.05f, 1.05f, 0, 0}, {"metal", "accent"}, {"armor", "heavy", "tank", "medieval"}));
	c.push_back(MakePart("robe", Torso, LayerMode::Shell, 0.055f, false, "robe", {1.0f, 1.35f, 0, 0}, {"primary", "accent"}, {"robe", "mage", "medieval", "magic"}));
	c.push_back(MakePart("vest", Torso, LayerMode::Shell, 0.03f, false, "vest", {1.0f, 0.95f, 0, 0}, {"leather", "accent"}, {"vest", "formal", "steampunk"}));
	c.push_back(MakePart("tunic", Torso, LayerMode::Shell, 0.045f, false, "tunic", {1.0f, 1.1f, 0, 0}, {"primary", "accent"}, {"tunic", "medieval", "adventurer"}));
	c.push_back(MakePart("coat_long", Torso, LayerMode::Shell, 0.055f, true, "coat", {1.0f, 1.4f, 0, 0}, {"primary", "secondary"}, {"coat", "formal", "detective", "medieval"}));
	c.push_back(MakePart("overalls", Torso, LayerMode::Shell, 0.035f, false, "overalls", {1, 0, 0, 0}, {"cloth", "accent"}, {"overalls", "farmer", "casual"}));
	c.push_back(MakePart("sash", Torso, LayerMode::Shell, 0.03f, false, "sash", {1, 1, 0, 0}, {"accent", "primary"}, {"sash", "ninja", "royal"}));
	c.push_back(MakePart("harness", Torso, LayerMode::Shell, 0.03f, false, "harness", {1, 0, 0, 0}, {"leather", "metal"}, {"harness", "combat", "cyber"}));
	// ── Dos ──
	c.push_back(MakePart("cape", Back, LayerMode::Shell, 0.04f, true, "cape", {1.0f, 1.5f, 0, 0}, {"primary", "accent"}, {"cape", "hero", "royal", "cloth"}));
	c.push_back(MakePart("cape_short", Back, LayerMode::Shell, 0.035f, true, "cape_short", {1.0f, 0.75f, 0, 0}, {"secondary", "accent"}, {"cape", "rogue", "cloth"}));
	c.push_back(MakePart("wings_feather", Back, LayerMode::Shell, 0.04f, true, "wings_feather", {1.0f, 1.2f, 0, 0}, {"accent", "secondary"}, {"wings", "angel", "magic", "deployable"}));
	c.push_back(MakePart("wings_mech", Back, LayerMode::Shell, 0.045f, false, "wings_mech", {1.0f, 1.2f, 0, 0}, {"metal", "glow"}, {"wings", "cyber", "robot", "deployable"}));
	c.push_back(MakePart("wings_demon", Back, LayerMode::Shell, 0.045f, true, "wings_demon", {1.0f, 1.3f, 0, 0}, {"primary", "accent"}, {"wings", "demon", "medieval", "deployable"}));
	c.push_back(MakePart("backpack", Back, LayerMode::Shell, 0.055f, false, "backpack", {1, 1, 0, 0}, {"cloth", "leather"}, {"backpack", "explorer", "adventurer"}));
	c.push_back(MakePart("jetpack", Back, LayerMode::Shell, 0.06f, false, "jetpack", {1, 1, 0, 0}, {"metal", "glow"}, {"jetpack", "cyber", "robot"}));
	c.push_back(MakePart("quiver", Back, LayerMode::Shell, 0.045f, false, "quiver", {1, 1, 0, 0}, {"leather", "accent"}, {"quiver", "archer", "medieval"}));
	c.push_back(MakePart("banner", Back, LayerMode::Shell, 0.04f, true, "banner", {1.0f, 1.2f, 0, 0}, {"primary", "accent"}, {"banner", "royal", "medieval"}));
	c.push_back(MakePart("shell_back", Back, LayerMode::Shell, 0.055f, false, "shell", {1, 1, 0, 0}, {"accent", "primary"}, {"shell", "creature", "turtle"}));
	// ── Mains ──
	c.push_back(MakePart("gloves", Hands, LayerMode::Shell, 0.02f, false, "glove", {1, 0, 0, 0}, {"leather", "accent"}, {"gloves", "casual", "adventurer"}));
	c.push_back(MakePart("gauntlets", Hands, LayerMode::Shell, 0.03f, false, "gauntlet", {1, 0, 0, 0}, {"metal", "accent"}, {"gauntlets", "armor", "knight", "medieval"}));
	c.push_back(MakePart("fingerless", Hands, LayerMode::Shell, 0.015f, false, "fingerless", {1, 0, 0, 0}, {"leather", "primary"}, {"gloves", "rogue", "cyber"}));
	c.push_back(MakePart("claws", Hands, LayerMode::Shell, 0.02f, false, "claws", {1, 0, 0, 0}, {"accent", "metal"}, {"claws", "creature", "monster"}));
	c.push_back(MakePart("wristbands", Hands, LayerMode::Shell, 0.02f, false, "wristband", {1, 0, 0, 0}, {"accent", "secondary"}, {"wristband", "sport", "ninja"}));
	// ── Ceinture ──
	c.push_back(MakePart("belt", Belt, LayerMode::Shell, 0.025f, false, "belt", {1, 0, 0, 0}, {"leather", "metal"}, {"belt", "casual"}));
	c.push_back(MakePart("utility_belt", Belt, LayerMode::Shell, 0.035f, false, "utility_belt", {1, 0, 0, 0}, {"leather", "metal"}, {"belt", "explorer", "cyber"}));
	c.push_back(MakePart("sash_belt", Belt, LayerMode::Shell, 0.03f, false, "sash_belt", {1, 0, 0, 0}, {"accent", "primary"}, {"belt", "ninja", "royal"}));
	c.push_back(MakePart("holster", Belt, LayerMode::Shell, 0.035f, false, "holster", {1, 0, 0, 0}, {"leather", "metal"}, {"belt", "cowboy", "combat"}));
	// ── Jambes ──
	c.push_back(MakePart("pants", Legs, LayerMode::Shell, 0.02f, false, "pants", {1, 0, 0, 0}, {"primary", "secondary"}, {"pants", "casual", "cloth"}));
	c.push_back(MakePart("shorts", Legs, LayerMode::Shell, 0.025f, false, "shorts", {1, 0, 0, 0}, {"secondary", "accent"}, {"shorts", "summer", "sport"}));
	c.push_back(MakePart("skirt", Legs, LayerMode::Shell, 0.045f, true, "skirt", {1.0f, 1.0f, 0, 0}, {"primary", "accent"}, {"skirt", "casual", "medieval"}));
	c.push_back(MakePart("armored_skirt", Legs, LayerMode::Shell, 0.05f, false, "tasset", {1, 0, 0, 0}, {"metal", "accent"}, {"armor", "knight", "medieval", "tasset"}));
	c.push_back(MakePart("leggings", Legs, LayerMode::Shell, 0.015f, false, "leggings_outer", {1, 0, 0, 0}, {"secondary", "glow"}, {"leggings", "cyber", "cloth"}));
	c.push_back(MakePart("greaves", Legs, LayerMode::Shell, 0.035f, false, "greaves", {1, 0, 0, 0}, {"metal", "leather"}, {"armor", "knight", "medieval"}));
	// ── Pieds ──
	c.push_back(MakePart("boots", Feet, LayerMode::Shell, 0.03f, false, "boots", {1, 1, 0, 0}, {"leather", "secondary"}, {"boots", "adventurer"}));
	c.push_back(MakePart("boots_armored", Feet, LayerMode::Shell, 0.04f, false, "boots_armored", {1, 1, 0, 0}, {"metal", "leather"}, {"boots", "armor", "knight", "medieval"}));
	c.push_back(MakePart("sneakers", Feet, LayerMode::Shell, 0.025f, false, "sneakers", {1, 1, 0, 0}, {"secondary", "accent"}, {"shoes", "casual", "sport", "street"}));
	c.push_back(MakePart("sandals", Feet, LayerMode::Shell, 0.018f, false, "sandals", {1, 1, 0, 0}, {"leather", "accent"}, {"shoes", "summer", "adventurer"}));
	c.push_back(MakePart("tabi", Feet, LayerMode::Shell, 0.025f, false, "tabi", {1, 1, 0, 0}, {"primary", "secondary"}, {"shoes", "ninja", "japan"}));
	// ── Pièces profilées : le même dessin dans tous les styles de corps ──
	const auto add = [&](std::string id, Slot slot, float shell, bool physics, std::string shape, std::array<std::string, 2> roles, std::vector<std::string> tags) {
		c.push_back(MakePart(std::move(id), slot, LayerMode::Shell, shell, physics, std::move(shape), {1, 1, 0, 0}, std::move(roles), std::move(tags)));
		c.back().profiled = true;
	};
	add("hat_feather", Head, 0.03f, false, "feather_hat", {"leather", "accent"}, {"hat", "adventurer", "royal", "medieval"});
	add("hat_explorer", Head, 0.03f, false, "explorer", {"cloth", "leather"}, {"hat", "explorer", "adventurer"});
	add("hat_pirate", Head, 0.03f, false, "tricorn", {"leather", "metal"}, {"hat", "pirate", "rogue"});
	add("hat_fur", Head, 0.05f, false, "fur_hat", {"leather", "secondary"}, {"hat", "warm", "winter"});
	add("helmet_horned", Head, 0.05f, false, "horned_helmet", {"metal", "leather"}, {"helmet", "armor", "medieval", "combat"});
	add("bandana_head", Head, 0.03f, false, "bandana_head", {"accent", "primary"}, {"bandana", "pirate", "rogue", "cloth"});
	add("crown_leaves", Head, 0.02f, false, "leaf_crown", {"primary", "accent"}, {"crown", "nature", "magic"});
	add("crown_flowers", Head, 0.02f, false, "flower_crown", {"accent", "secondary"}, {"crown", "nature", "festival", "summer"});
	add("mask_fox", Face, 0.03f, false, "fox_mask", {"accent", "secondary"}, {"mask", "festival", "japan"});
	add("face_scarf", Face, 0.03f, true, "face_scarf", {"primary", "accent"}, {"scarf", "ninja", "rogue", "cloth"});
	add("earrings", Face, 0.01f, false, "earrings", {"metal", "accent"}, {"jewelry", "royal"});
	add("fur_collar", Neck, 0.04f, false, "fur_collar", {"secondary", "metal"}, {"collar", "warm", "winter"});
	add("amulet", Neck, 0.02f, false, "amulet", {"leather", "glow"}, {"jewelry", "magic", "adventurer"});
	add("mantle", Neck, 0.05f, false, "mantle", {"primary", "accent"}, {"cape", "medieval", "adventurer", "cloth"});
	add("sweater", Torso, 0.04f, false, "sweater", {"primary", "secondary"}, {"shirt", "warm", "winter", "casual", "cloth"});
	add("shirt_laced", Torso, 0.03f, false, "shirt_laced", {"secondary", "leather"}, {"shirt", "medieval", "adventurer", "pirate", "cloth"});
	add("leather_armor", Torso, 0.045f, false, "leather_armor", {"leather", "metal"}, {"armor", "rogue", "medieval", "adventurer"});
	add("cape_fur", Back, 0.045f, true, "cape_fur", {"primary", "secondary"}, {"cape", "warm", "royal", "medieval", "cloth"});
	add("adventurer_pack", Back, 0.055f, false, "adventurer_pack", {"cloth", "leather"}, {"backpack", "explorer", "adventurer"});
	add("bracers", Hands, 0.02f, false, "bracers", {"leather", "metal"}, {"gloves", "archer", "adventurer", "medieval"});
	add("pouch_belt", Belt, 0.03f, false, "pouch_belt", {"leather", "metal"}, {"belt", "explorer", "adventurer", "alchemy"});
	add("pants_baggy", Legs, 0.03f, false, "pants_baggy", {"cloth", "leather"}, {"pants", "adventurer", "medieval", "cloth"});
	add("boots_fur", Feet, 0.03f, false, "boots_fur", {"leather", "secondary"}, {"boots", "warm", "winter"});
	add("boots_high", Feet, 0.03f, false, "boots_high", {"leather", "accent"}, {"boots", "adventurer", "pirate"});
	return c;
}

std::vector<SocketDef> BuildSocketCatalog() {
	return {
		{"back_sword", "spine_upper", "sword", "metal", {"weapon", "sword", "back"}},
		{"back_axe", "spine_upper", "axe", "metal", {"weapon", "axe", "back"}},
		{"back_staff", "spine_upper", "staff", "accent", {"weapon", "magic", "back"}},
		{"back_shield", "spine_upper", "shield", "metal", {"shield", "combat", "back"}},
		{"belt_lantern", "belt_right", "lantern", "glow", {"lantern", "glow", "belt", "explorer"}},
		{"belt_potion", "belt_left", "potion", "accent", {"potion", "alchemy", "belt"}},
		{"shoulder_cat", "shoulder_left", "pet_cat", "primary", {"pet", "cat", "shoulder"}},
		{"shoulder_bird", "shoulder_right", "pet_bird", "accent", {"pet", "bird", "shoulder"}},
		{"shoulder_lantern", "shoulder_left", "shoulder_lantern", "glow", {"lantern", "glow", "shoulder"}},
		{"chest_badge", "chest", "badge", "accent", {"badge", "formal", "chest"}},
		{"hip_book", "belt_left", "book", "leather", {"book", "mage", "belt"}},
		{"back_lute", "spine_upper", "lute", "accent", {"music", "back", "adventurer"}},
		{"back_bedroll", "spine_upper", "bedroll", "cloth", {"explorer", "adventurer", "back"}},
		{"hip_dagger", "belt_right", "dagger", "metal", {"weapon", "rogue", "belt"}},
		{"belt_scrolls", "belt_left", "scrolls", "accent", {"mage", "alchemy", "belt"}},
		{"hair_flower", "head", "flower", "accent", {"nature", "summer", "festival"}},
	};
}

void SetDefaultPalette(Appearance &a) {
	auto set = [&](PaletteRole r, sdl3::Color c, MaterialType m, float rough = 0.65f, float emit = 0.f, PatternType pat = PatternType::None) {
		a.palette[size_t(r)] = {c, m, rough, emit, pat};
	};
	set(PaletteRole::Primary, {62, 108, 112, 255}, MaterialType::Fabric, 0.85f);
	set(PaletteRole::Secondary, {222, 206, 172, 255}, MaterialType::Fabric, 0.85f);
	set(PaletteRole::Accent, {196, 92, 50, 255}, MaterialType::Fabric, 0.8f);
	set(PaletteRole::Skin, {224, 172, 138, 255}, MaterialType::Matte, 0.65f);
	set(PaletteRole::Hair, {112, 68, 40, 255}, MaterialType::Matte, 0.75f);
	set(PaletteRole::Eyes, {78, 132, 150, 255}, MaterialType::Plastic, 0.3f);
	set(PaletteRole::Metal, {186, 190, 198, 255}, MaterialType::Metallic, 0.3f);
	set(PaletteRole::Cloth, {108, 86, 66, 255}, MaterialType::Fabric, 0.9f);
	set(PaletteRole::Leather, {122, 76, 46, 255}, MaterialType::Matte, 0.75f);
	set(PaletteRole::Glow, {255, 192, 96, 255}, MaterialType::Emissive, 0.2f, 1.6f);
}

} // namespace

// ══════════════════════════════════════════════════════════════════════════
// Identifiants et parsers
// ══════════════════════════════════════════════════════════════════════════

const char *MaterialId(MaterialType m) noexcept {
	switch (m) {
	case MaterialType::Matte: return "matte";
	case MaterialType::Plastic: return "plastic";
	case MaterialType::Metallic: return "metallic";
	case MaterialType::Glass: return "glass";
	case MaterialType::Emissive: return "emissive";
	case MaterialType::Fabric: return "fabric";
	case MaterialType::Stone: return "stone";
	default: return "matte";
	}
}
std::optional<MaterialType> ParseMaterial(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(MaterialType::Count); ++i)
		if (id == MaterialId(MaterialType(i)))
			return MaterialType(i);
	return std::nullopt;
}
const char *PatternId(PatternType p) noexcept {
	switch (p) {
	case PatternType::None: return "none";
	case PatternType::Stripes: return "stripes";
	case PatternType::Camo: return "camo";
	case PatternType::Marble: return "marble";
	case PatternType::Checker: return "checker";
	case PatternType::VerticalGradient: return "vertical_gradient";
	case PatternType::Triplanar: return "triplanar";
	case PatternType::Scales: return "scales";
	case PatternType::Spots: return "spots";
	case PatternType::Feathers: return "feathers";
	case PatternType::Fur: return "fur";
	default: return "none";
	}
}
std::optional<PatternType> ParsePattern(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(PatternType::Count); ++i)
		if (id == PatternId(PatternType(i)))
			return PatternType(i);
	return std::nullopt;
}

const char *PaletteRoleId(PaletteRole r) noexcept {
	switch (r) {
	case PaletteRole::Primary: return "primary";
	case PaletteRole::Secondary: return "secondary";
	case PaletteRole::Accent: return "accent";
	case PaletteRole::Skin: return "skin";
	case PaletteRole::Hair: return "hair";
	case PaletteRole::Eyes: return "eyes";
	case PaletteRole::Metal: return "metal";
	case PaletteRole::Cloth: return "cloth";
	case PaletteRole::Leather: return "leather";
	case PaletteRole::Glow: return "glow";
	default: return "primary";
	}
}
std::optional<PaletteRole> ParsePaletteRole(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(PaletteRole::Count); ++i)
		if (id == PaletteRoleId(PaletteRole(i)))
			return PaletteRole(i);
	return std::nullopt;
}

const char *TemplateId(RigTemplate t) noexcept {
	switch (t) {
	case RigTemplate::Humanoid: return "humanoid";
	case RigTemplate::Stocky: return "stocky";
	case RigTemplate::Slender: return "slender";
	case RigTemplate::Chibi: return "chibi";
	case RigTemplate::Monster: return "monster";
	case RigTemplate::Robot: return "robot";
	case RigTemplate::Skeleton: return "skeleton";
	case RigTemplate::Neutral: return "neutral";
	default: return "humanoid";
	}
}
std::optional<RigTemplate> ParseTemplate(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(RigTemplate::Count); ++i)
		if (id == TemplateId(RigTemplate(i)))
			return RigTemplate(i);
	return std::nullopt;
}
const char *JointStyleId(JointStyle j) noexcept {
	switch (j) {
	case JointStyle::Cubes: return "cubes";
	case JointStyle::Chamfer: return "chamfer";
	case JointStyle::Spherical: return "spherical";
	case JointStyle::Floating: return "floating";
	case JointStyle::Sculpted: return "sculpted";
	default: return "cubes";
	}
}
std::optional<JointStyle> ParseJointStyle(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(JointStyle::Count); ++i)
		if (id == JointStyleId(JointStyle(i)))
			return JointStyle(i);
	return std::nullopt;
}

const char *GenderId(Gender g) noexcept {
	switch (g) {
	case Gender::Feminine: return "feminine";
	case Gender::Masculine: return "masculine";
	case Gender::Neutral: return "neutral";
	default: return "neutral";
	}
}
std::optional<Gender> ParseGender(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(Gender::Count); ++i)
		if (id == GenderId(Gender(i)))
			return Gender(i);
	if (id == "f" || id == "femme" || id == "female")
		return Gender::Feminine;
	if (id == "m" || id == "homme" || id == "male")
		return Gender::Masculine;
	return std::nullopt;
}

const char *BodyPlanId(BodyPlan b) noexcept {
	switch (b) {
	case BodyPlan::Humanoid: return "humanoid";
	case BodyPlan::Centaur: return "centaur";
	case BodyPlan::Lamia: return "lamia";
	case BodyPlan::Arachnid: return "arachnid";
	case BodyPlan::Avian: return "avian";
	case BodyPlan::Reptilian: return "reptilian";
	case BodyPlan::Merfolk: return "merfolk";
	case BodyPlan::Satyr: return "satyr";
	case BodyPlan::Beast: return "beast";
	case BodyPlan::Quadruped: return "quadruped";
	case BodyPlan::Octopus: return "octopus";
	case BodyPlan::Scorpion: return "scorpion";
	case BodyPlan::Crab: return "crab";
	case BodyPlan::Insect: return "insect";
	case BodyPlan::Centipede: return "centipede";
	case BodyPlan::Slime: return "slime";
	case BodyPlan::Ghost: return "ghost";
	case BodyPlan::Dryad: return "dryad";
	case BodyPlan::Wheel: return "wheel";
	case BodyPlan::Tracks: return "tracks";
	case BodyPlan::Hover: return "hover";
	default: return "humanoid";
	}
}
LowerTraits LowerTraitsOf(BodyPlan plan) noexcept {
	switch (plan) {
	case BodyPlan::Centaur:
	case BodyPlan::Quadruped: return {.width = true, .length = true, .spread = true};
	case BodyPlan::Lamia:
	case BodyPlan::Merfolk: return {.width = true, .length = true, .spread = true};
	case BodyPlan::Arachnid: return {.limbs = 8, .least = 4, .most = 12, .step = 2, .width = true, .length = true, .spread = true};
	case BodyPlan::Scorpion: return {.limbs = 8, .least = 4, .most = 10, .step = 2, .width = true, .length = true, .spread = true};
	case BodyPlan::Crab: return {.limbs = 8, .least = 4, .most = 10, .step = 2, .width = true, .spread = true};
	case BodyPlan::Insect: return {.limbs = 6, .least = 4, .most = 8, .step = 2, .width = true, .length = true, .spread = true};
	case BodyPlan::Centipede: return {.limbs = 7, .least = 4, .most = 9, .width = true, .length = true, .spread = true};
	case BodyPlan::Octopus: return {.limbs = 8, .least = 3, .most = 10, .width = true, .length = true, .spread = true};
	case BodyPlan::Dryad: return {.limbs = 7, .least = 3, .most = 10, .width = true, .length = true, .spread = true};
	case BodyPlan::Slime: return {.width = true, .spread = true};
	case BodyPlan::Ghost:
	case BodyPlan::Tracks: return {.width = true, .length = true, .spread = true};
	case BodyPlan::Avian:
	case BodyPlan::Reptilian:
	case BodyPlan::Satyr:
	case BodyPlan::Beast: return {.width = true};
	case BodyPlan::Wheel: return {.width = true, .spread = true};
	case BodyPlan::Hover: return {.width = true, .length = true};
	case BodyPlan::Humanoid: return {.width = true};
	default: return {};
	}
}
int LowerLimbs(BodyPlan plan, const LowerBody &lower) noexcept {
	const LowerTraits t = LowerTraitsOf(plan);
	if (t.limbs == 0)
		return 0;
	const int n = std::clamp(lower.limbs == 0 ? t.limbs : lower.limbs, t.least, t.most);
	return n - (n - t.least) % t.step;
}

const char *OrnamentShapeId(OrnamentShape s) noexcept {
	switch (s) {
	case OrnamentShape::Ring: return "ring";
	case OrnamentShape::Stud: return "stud";
	case OrnamentShape::Chain: return "chain";
	case OrnamentShape::Cuff: return "cuff";
	case OrnamentShape::Band: return "band";
	case OrnamentShape::Gem: return "gem";
	case OrnamentShape::Flower: return "flower";
	case OrnamentShape::Feather: return "feather";
	case OrnamentShape::Bow: return "bow";
	case OrnamentShape::Bell: return "bell";
	case OrnamentShape::Spikes: return "spikes";
	case OrnamentShape::Bandage: return "bandage";
	case OrnamentShape::Blade: return "blade";
	case OrnamentShape::Light: return "light";
	default: return "ring";
	}
}
const char *OrnamentSideId(OrnamentSide s) noexcept { return s == OrnamentSide::Right ? "right" : s == OrnamentSide::Left ? "left" : "both"; }

std::optional<BodyPlan> ParseBodyPlan(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(BodyPlan::Count); ++i)
		if (id == BodyPlanId(BodyPlan(i)))
			return BodyPlan(i);
	if (id == "spider" || id == "arachne")
		return BodyPlan::Arachnid;
	if (id == "bird")
		return BodyPlan::Avian;
	if (id == "lizard" || id == "dragon")
		return BodyPlan::Reptilian;
	return std::nullopt;
}

const char *SpeciesId(Species s) noexcept {
	switch (s) {
	case Species::Human: return "human";
	case Species::Elf: return "elf";
	case Species::Cat: return "cat";
	case Species::Tiger: return "tiger";
	case Species::Wolf: return "wolf";
	case Species::Fox: return "fox";
	case Species::Centaur: return "centaur";
	case Species::Lamia: return "lamia";
	case Species::Arachne: return "arachne";
	case Species::Bird: return "bird";
	case Species::Lizard: return "lizard";
	case Species::Dragon: return "dragon";
	case Species::Rabbit: return "rabbit";
	case Species::Minotaur: return "minotaur";
	case Species::Demon: return "demon";
	case Species::Angel: return "angel";
	case Species::Fairy: return "fairy";
	case Species::Merfolk: return "merfolk";
	default: return "human";
	}
}
std::optional<Species> ParseSpecies(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(Species::Count); ++i)
		if (id == SpeciesId(Species(i)))
			return Species(i);
	return std::nullopt;
}

const char *HeadShapeId(HeadShape s) noexcept {
	switch (s) {
	case HeadShape::Cube: return "cube";
	case HeadShape::Round: return "round";
	case HeadShape::Long: return "long";
	case HeadShape::Skull: return "skull";
	case HeadShape::Crt: return "crt";
	case HeadShape::Mask: return "mask";
	case HeadShape::Circular: return "circular";
	case HeadShape::Conical: return "conical";
	case HeadShape::Triangular: return "triangular";
	case HeadShape::Spherical: return "spherical";
	default: return "cube";
	}
}
const char *EyeShapeId(EyeShape s) noexcept {
	switch (s) {
	case EyeShape::Slit: return "slit";
	case EyeShape::Round: return "round";
	case EyeShape::Anime: return "anime";
	case EyeShape::Pixel: return "pixel";
	case EyeShape::Cross: return "cross";
	case EyeShape::Heart: return "heart";
	case EyeShape::Visor: return "visor";
	case EyeShape::Natural: return "natural";
	default: return "pixel";
	}
}
const char *MouthShapeId(MouthShape s) noexcept {
	switch (s) {
	case MouthShape::None: return "none";
	case MouthShape::Line: return "line";
	case MouthShape::Smile: return "smile";
	case MouthShape::Frown: return "frown";
	case MouthShape::Open: return "open";
	case MouthShape::Fang: return "fang";
	case MouthShape::Grin: return "grin";
	default: return "line";
	}
}
const char *NoseShapeId(NoseShape s) noexcept {
	switch (s) {
	case NoseShape::None: return "none";
	case NoseShape::Dot: return "dot";
	case NoseShape::Bridge: return "bridge";
	case NoseShape::Snout: return "snout";
	case NoseShape::Beak: return "beak";
	default: return "dot";
	}
}
const char *BrowShapeId(BrowShape s) noexcept {
	switch (s) {
	case BrowShape::None: return "none";
	case BrowShape::Neutral: return "neutral";
	case BrowShape::Angry: return "angry";
	case BrowShape::Sad: return "sad";
	case BrowShape::Raised: return "raised";
	default: return "neutral";
	}
}
const char *EarShapeId(EarShape s) noexcept {
	switch (s) {
	case EarShape::None: return "none";
	case EarShape::Small: return "small";
	case EarShape::Pointed: return "pointed";
	case EarShape::Round: return "round";
	case EarShape::Finned: return "finned";
	case EarShape::Robot: return "robot";
	case EarShape::Long: return "long";
	case EarShape::Drooping: return "drooping";
	default: return "small";
	}
}
const char *ExpressionId(Expression e) noexcept {
	switch (e) {
	case Expression::Neutral: return "neutral";
	case Expression::Happy: return "happy";
	case Expression::Angry: return "angry";
	case Expression::Sad: return "sad";
	case Expression::Surprised: return "surprised";
	case Expression::Focused: return "focused";
	case Expression::Ko: return "ko";
	default: return "neutral";
	}
}
std::optional<Expression> ParseExpression(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(Expression::Count); ++i)
		if (id == ExpressionId(Expression(i)))
			return Expression(i);
	return std::nullopt;
}
const char *MicroExpressionId(MicroExpression m) noexcept {
	switch (m) {
	case MicroExpression::WinkLeft: return "wink_left";
	case MicroExpression::WinkRight: return "wink_right";
	case MicroExpression::Tongue: return "tongue";
	case MicroExpression::BrowRaise: return "brow_raise";
	default: return "none";
	}
}
std::optional<MicroExpression> ParseMicroExpression(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(MicroExpression::Count); ++i)
		if (id == MicroExpressionId(MicroExpression(i)))
			return MicroExpression(i);
	return std::nullopt;
}
const char *ShapeKindId(ShapeKind k) noexcept {
	static constexpr const char *kIds[] = {"box", "cylinder", "disc", "cone", "pyramid", "wedge", "sphere", "capsule", "ring"};
	return uint8_t(k) < uint8_t(ShapeKind::Count) ? kIds[uint8_t(k)] : "box";
}
std::optional<ShapeKind> ParseShapeKind(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(ShapeKind::Count); ++i)
		if (id == ShapeKindId(ShapeKind(i)))
			return ShapeKind(i);
	return std::nullopt;
}
const char *HairStyleId(HairStyle h) noexcept {
	switch (h) {
	case HairStyle::None: return "none";
	case HairStyle::Short: return "short";
	case HairStyle::Spiky: return "spiky";
	case HairStyle::Long: return "long";
	case HairStyle::Ponytail: return "ponytail";
	case HairStyle::Mohawk: return "mohawk";
	case HairStyle::Bob: return "bob";
	case HairStyle::Afro: return "afro";
	case HairStyle::Flame: return "flame";
	case HairStyle::Antenna: return "antenna";
	case HairStyle::Swept: return "swept";
	case HairStyle::Wavy: return "wavy";
	case HairStyle::Twintails: return "twintails";
	case HairStyle::Braids: return "braids";
	case HairStyle::Bun: return "bun";
	case HairStyle::Curly: return "curly";
	case HairStyle::Dreadlocks: return "dreadlocks";
	default: return "short";
	}
}
const char *BeardStyleId(BeardStyle b) noexcept {
	switch (b) {
	case BeardStyle::None: return "none";
	case BeardStyle::Stubble: return "stubble";
	case BeardStyle::Goatee: return "goatee";
	case BeardStyle::Full: return "full";
	case BeardStyle::Long: return "long";
	case BeardStyle::Braided: return "braided";
	default: return "none";
	}
}
const char *MustacheStyleId(MustacheStyle m) noexcept {
	switch (m) {
	case MustacheStyle::None: return "none";
	case MustacheStyle::Thin: return "thin";
	case MustacheStyle::Handlebar: return "handlebar";
	default: return "none";
	}
}

const char *SlotId(Slot s) noexcept {
	switch (s) {
	case Slot::Head: return "head";
	case Slot::Face: return "face";
	case Slot::Neck: return "neck";
	case Slot::Torso: return "torso";
	case Slot::Back: return "back";
	case Slot::Hands: return "hands";
	case Slot::Belt: return "belt";
	case Slot::Legs: return "legs";
	case Slot::Feet: return "feet";
	case Slot::Underlay: return "underlay";
	default: return "torso";
	}
}
std::optional<Slot> ParseSlot(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(Slot::Count); ++i)
		if (id == SlotId(Slot(i)))
			return Slot(i);
	return std::nullopt;
}
const char *LayerModeId(LayerMode m) noexcept {
	switch (m) {
	case LayerMode::Replace: return "replace";
	case LayerMode::Shell: return "shell";
	case LayerMode::Socket: return "socket";
	case LayerMode::Mask: return "mask";
	default: return "shell";
	}
}
std::optional<LayerMode> ParseLayerMode(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(LayerMode::Count); ++i)
		if (id == LayerModeId(LayerMode(i)))
			return LayerMode(i);
	return std::nullopt;
}
const char *BodyAnchorId(BodyAnchor a) noexcept {
	switch (a) {
	case BodyAnchor::Head: return "head";
	case BodyAnchor::Torso: return "torso";
	case BodyAnchor::Back: return "back";
	case BodyAnchor::ArmRight: return "arm_right";
	case BodyAnchor::ArmLeft: return "arm_left";
	case BodyAnchor::LegRight: return "leg_right";
	case BodyAnchor::LegLeft: return "leg_left";
	default: return "head";
	}
}
std::optional<BodyAnchor> ParseBodyAnchor(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(BodyAnchor::Count); ++i)
		if (id == BodyAnchorId(BodyAnchor(i)))
			return BodyAnchor(i);
	return std::nullopt;
}
const char *AppendixId(AppendixType t) noexcept {
	switch (t) {
	case AppendixType::Tail: return "tail";
	case AppendixType::Ears: return "ears";
	case AppendixType::Horns: return "horns";
	case AppendixType::Wings: return "wings";
	case AppendixType::Fins: return "fins";
	case AppendixType::Tentacles: return "tentacles";
	case AppendixType::Wheels: return "wheels";
	case AppendixType::Tracks: return "tracks";
	case AppendixType::RobotTail: return "robot_tail";
	case AppendixType::Spines: return "spines";
	default: return "tail";
	}
}
std::optional<AppendixType> ParseAppendix(std::string_view id) {
	for (uint8_t i = 0; i < uint8_t(AppendixType::Count); ++i)
		if (id == AppendixId(AppendixType(i)))
			return AppendixType(i);
	return std::nullopt;
}

// ══════════════════════════════════════════════════════════════════════════
// CustomVoxelGrid
// ══════════════════════════════════════════════════════════════════════════

void CustomVoxelGrid::EnsureSize() {
	sx = std::clamp(sx, 1, kMaxVoxelDim);
	sy = std::clamp(sy, 1, kMaxVoxelDim);
	sz = std::clamp(sz, 1, kMaxVoxelDim);
	const size_t want = size_t(sx) * size_t(sy) * size_t(sz);
	if (voxels.size() != want)
		voxels.resize(want);
}
void CustomVoxelGrid::Resize(int nx, int ny, int nz) {
	EnsureSize();
	CustomVoxelGrid out;
	out.anchor = anchor, out.offset = offset, out.subVoxel = subVoxel;
	out.sx = nx, out.sy = ny, out.sz = nz;
	out.EnsureSize();
	const int dx = (out.sx - sx) / 2, dy = (out.sy - sy) / 2, dz = (out.sz - sz) / 2;
	for (int z = 0; z < sz; ++z)
		for (int y = 0; y < sy; ++y)
			for (int x = 0; x < sx; ++x)
				if (const Voxel &v = At(x, y, z); !v.Empty() && out.InBounds(x + dx, y + dy, z + dz))
					out.At(x + dx, y + dy, z + dz) = v;
	*this = std::move(out);
}
bool CustomVoxelGrid::InBounds(int x, int y, int z) const noexcept { return x >= 0 && y >= 0 && z >= 0 && x < sx && y < sy && z < sz; }
size_t CustomVoxelGrid::Index(int x, int y, int z) const noexcept { return size_t(x) + size_t(sx) * (size_t(y) + size_t(sy) * size_t(z)); }
const Voxel &CustomVoxelGrid::At(int x, int y, int z) const noexcept {
	static const Voxel empty{};
	if (!InBounds(x, y, z) || voxels.empty())
		return empty;
	return voxels[Index(x, y, z)];
}
Voxel &CustomVoxelGrid::At(int x, int y, int z) noexcept {
	static Voxel dummy{};
	if (!InBounds(x, y, z))
		return dummy;
	EnsureSize();
	return voxels[Index(x, y, z)];
}
int CustomVoxelGrid::Count() const noexcept {
	int n = 0;
	for (const Voxel &v : voxels)
		n += v.Empty() ? 0 : 1;
	return n;
}
void CustomVoxelGrid::Clear() {
	EnsureSize();
	std::fill(voxels.begin(), voxels.end(), Voxel{});
}

// ══════════════════════════════════════════════════════════════════════════
// Apparence par défaut, templates et catalogue
// ══════════════════════════════════════════════════════════════════════════

Appearance DefaultAppearance() {
	Appearance a;
	a.name = "Kuro Vox";
	a.tags = {"adventurer"};
	SetDefaultPalette(a);
	a.face.hair = HairStyle::Swept;
	a.face.hairColor = a.palette[size_t(PaletteRole::Hair)].color;
	a.face.irisColor = a.palette[size_t(PaletteRole::Eyes)].color;
	// Tenue de départ : un voyageur en tissu et en cuir.
	for (const char *part : {"under_tshirt", "tunic", "scarf", "pouch_belt", "pants", "bracers", "boots_high"})
		TogglePart(a, part);
	for (AvatarLayer &l : a.layers)
		if (l.partId == "pants")
			l.mainRole = "cloth";
		else if (l.partId == "tunic")
			l.accentRole = "secondary";
	return a;
}

void ApplyTemplate(Appearance &a, RigTemplate t) {
	a.rig.baseTemplate = t;
	a.wearSkin = false;
	a.species = Species::Human;
	a.rig.bodyPlan = BodyPlan::Humanoid;
	a.appendices.clear();
	a.face.whiskers = false;
	Proportions &p = a.rig.proportions;
	// Valeurs de départ communes.
	p = Proportions{};
	a.rig.jointStyle = JointStyle::Sculpted;
	a.rig.floatingLimbs = false;
	a.face.headShape = HeadShape::Cube;
	a.face.eyeShape = EyeShape::Natural;
	a.face.ears = EarShape::Small;
	a.face.hair = HairStyle::Short;
	a.face.irisColor = {78, 132, 150, 255};
	switch (t) {
	case RigTemplate::Humanoid: break;
	case RigTemplate::Stocky:
		p.globalScale = 0.92f;
		p.shoulderWidth = 1.28f;
		p.waist = 1.22f;
		p.torsoDepth = 1.2f;
		p.headScale = 1.06f;
		p.legLength = 0.82f;
		p.armLength = 0.88f;
		p.armThickness = 1.28f;
		a.face.beard = BeardStyle::Full;
		break;
	case RigTemplate::Slender:
		p.globalScale = 1.04f;
		p.shoulderWidth = 0.88f;
		p.waist = 0.82f;
		p.torsoDepth = 0.85f;
		p.headScale = 0.96f;
		p.legLength = 1.12f;
		p.armLength = 1.12f;
		p.armThickness = 0.82f;
		a.face.ears = EarShape::Pointed;
		a.face.hair = HairStyle::Long;
		break;
	case RigTemplate::Chibi:
		p.globalScale = 0.78f;
		p.shoulderWidth = 0.92f;
		p.waist = 0.92f;
		p.headScale = 1.42f;
		p.legLength = 0.72f;
		p.armLength = 0.74f;
		p.armThickness = 1.05f;
		a.face.eyeShape = EyeShape::Anime;
		a.face.eyeSize = 1.25f;
		a.face.hair = HairStyle::Bob;
		a.face.blush = true;
		break;
	case RigTemplate::Monster:
		p.globalScale = 1.1f;
		p.shoulderWidth = 1.35f;
		p.waist = 1.15f;
		p.torsoDepth = 1.25f;
		p.headScale = 1.1f;
		p.legLength = 0.9f;
		p.armLength = 1.18f;
		p.armThickness = 1.35f;
		a.face.headShape = HeadShape::Long;
		a.face.eyeShape = EyeShape::Slit;
		a.face.mouth = MouthShape::Fang;
		a.face.ears = EarShape::Finned;
		a.face.hair = HairStyle::None;
		a.face.warPaint = true;
		a.appendices.push_back(Appendix{AppendixType::Horns, "curved", 2, 1.1f, 0.8f, 0.7f, false, false, "accent", "primary"});
		break;
	case RigTemplate::Robot:
		p.globalScale = 1.0f;
		p.shoulderWidth = 1.12f;
		p.waist = 0.92f;
		p.torsoDepth = 1.05f;
		p.headScale = 1.0f;
		p.legLength = 1.0f;
		p.armLength = 1.0f;
		p.armThickness = 1.08f;
		a.rig.floatingLimbs = false;
		a.face.headShape = HeadShape::Crt;
		a.face.eyeShape = EyeShape::Visor;
		a.face.mouth = MouthShape::Line;
		a.face.nose = NoseShape::None;
		a.face.ears = EarShape::Robot;
		a.face.hair = HairStyle::Antenna;
		a.palette[size_t(PaletteRole::Primary)] = {sdl3::Rgba(120, 130, 145), MaterialType::Metallic, 0.3f, 0, PatternType::None};
		a.palette[size_t(PaletteRole::Accent)] = {sdl3::Rgba(0, 229, 255), MaterialType::Emissive, 0.2f, 2.0f, PatternType::None};
		a.appendices.push_back(Appendix{AppendixType::RobotTail, "segmented", 1, 0.7f, 1.0f, 0.5f, false, true, "metal", "glow"});
		break;
	case RigTemplate::Skeleton:
		p.globalScale = 1.0f;
		p.shoulderWidth = 0.92f;
		p.waist = 0.72f;
		p.torsoDepth = 0.78f;
		p.headScale = 1.05f;
		p.legLength = 1.04f;
		p.armLength = 1.08f;
		p.armThickness = 0.72f;
		a.rig.floatingLimbs = true;
		a.face.headShape = HeadShape::Skull;
		a.face.eyeShape = EyeShape::Slit;
		a.face.mouth = MouthShape::Grin;
		a.face.nose = NoseShape::None;
		a.face.hair = HairStyle::None;
		a.palette[size_t(PaletteRole::Skin)] = {sdl3::Rgba(224, 222, 208), MaterialType::Stone, 0.85f, 0, PatternType::None};
		break;
	case RigTemplate::Neutral:
		p.globalScale = 1.0f;
		a.face.eyeShape = EyeShape::Round;
		a.face.hair = HairStyle::Bob;
		break;
	default: break;
	}
	// Borne les appendices par défaut du template (évite l'empilement de doublons).
	while (int(a.appendices.size()) > a.budgets.maxAppendices)
		a.appendices.pop_back();
}


namespace {
/// Espèces dont le corps (pelage, écailles, plumes) emploie les rôles primaire et secondaire.
bool CoatUsesPrimary(Species s) {
	switch (s) {
	case Species::Human:
	case Species::Elf:
	case Species::Centaur:
	case Species::Demon:
	case Species::Angel:
	case Species::Fairy: return false;
	default: return true;
	}
}
std::string ClothRole(Species s, const std::string &role) {
	if (!CoatUsesPrimary(s))
		return role;
	return role == "primary" ? "cloth" : role == "secondary" ? "leather" : role;
}
} // namespace

void ApplySpecies(Appearance &a, Species species, Gender gender) {
	a.rig.gender = gender;
	a.species = species;
	a.wearSkin = false;
	auto setPal = [&](PaletteRole role, sdl3::Color color, MaterialType mat = MaterialType::Matte, float rough = 0.65f, float emit = 0.f,
					  PatternType pat = PatternType::None) {
		a.palette[size_t(role)] = {color, mat, rough, emit, pat};
	};
	auto addApp = [&](AppendixType type, std::string variant, int count, float size, float length, float spread, bool deployable, bool physics,
					  std::string color, std::string accent) {
		Appendix ap;
		ap.type = type;
		ap.variant = std::move(variant);
		ap.count = count;
		ap.size = size;
		ap.length = length;
		ap.spread = spread;
		ap.deployable = deployable;
		ap.physics = physics;
		ap.colorRole = std::move(color);
		ap.accentRole = std::move(accent);
		a.appendices.push_back(std::move(ap));
	};
	const bool fem = gender == Gender::Feminine;
	const bool masc = gender == Gender::Masculine;
	auto applyBaseTemplate = [&](RigTemplate t) {
		ApplyTemplate(a, t);
		SetDefaultPalette(a);
		a.rig.gender = gender;
		a.species = species;
		a.face.whiskers = false;
	};
	Face &f = a.face;
	Proportions &p = a.rig.proportions;

	switch (species) {
	case Species::Human:
		applyBaseTemplate(fem ? RigTemplate::Slender : (masc ? RigTemplate::Humanoid : RigTemplate::Neutral));
		f.headShape = HeadShape::Cube;
		f.hair = fem ? HairStyle::Long : (masc ? HairStyle::Short : HairStyle::Bob);
		f.eyeShape = EyeShape::Pixel;
		f.mouth = MouthShape::Line;
		f.nose = NoseShape::Dot;
		f.ears = EarShape::Small;
		break;
	case Species::Elf:
		applyBaseTemplate(RigTemplate::Slender);
		p.globalScale = 1.04f;
		p.legLength = 1.1f;
		f.headShape = HeadShape::Long;
		f.eyeShape = fem ? EyeShape::Anime : EyeShape::Round;
		f.eyeEmission = 0.6f;
		f.irisColor = {86, 220, 150, 255};
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Long : (masc ? HairStyle::Ponytail : HairStyle::Long);
		f.hairLength = 0.85f;
		f.hairColor = {215, 200, 150, 255};
		f.mouth = MouthShape::Line;
		setPal(PaletteRole::Accent, {130, 230, 170, 255}, MaterialType::Emissive, 0.3f, 1.2f);
		setPal(PaletteRole::Primary, {48, 96, 72, 255}, MaterialType::Fabric, 0.8f);
		setPal(PaletteRole::Secondary, {196, 210, 190, 255}, MaterialType::Fabric, 0.85f);
		setPal(PaletteRole::Skin, {236, 214, 196, 255}, MaterialType::Matte, 0.65f);
		setPal(PaletteRole::Hair, {225, 210, 165, 255}, MaterialType::Matte, 0.7f);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Emissive, 0.3f, 0.6f);
		addApp(AppendixType::Ears, "elf", 2, 1.05f, 1.15f, 0.8f, false, false, "skin", "accent");
		break;
	case Species::Cat: {
		applyBaseTemplate(fem ? RigTemplate::Slender : RigTemplate::Neutral);
		p.headScale = 1.04f;
		const sdl3::Color coat = fem ? sdl3::Rgba(206, 164, 126) : sdl3::Rgba(150, 150, 160);
		const sdl3::Color pale = fem ? sdl3::Rgba(246, 232, 214) : sdl3::Rgba(226, 228, 236);
		f.headShape = HeadShape::Round;
		f.eyeShape = EyeShape::Slit;
		f.eyeSize = 1.05f;
		f.irisColor = {120, 230, 110, 255};
		f.mouth = MouthShape::Fang;
		f.nose = NoseShape::Dot;
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Bob : HairStyle::Short;
		f.hairColor = sdl3::MixColor(coat, sdl3::Rgba(40, 30, 25), 0.45f);
		f.whiskers = true;
		f.blush = fem;
		setPal(PaletteRole::Skin, coat, MaterialType::Fabric, 0.85f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Primary, sdl3::MixColor(coat, pale, 0.25f), MaterialType::Fabric, 0.85f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Secondary, pale, MaterialType::Fabric, 0.85f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Accent, {255, 152, 170, 255}, MaterialType::Plastic, 0.45f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Fabric, 0.8f);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Plastic, 0.3f, 0.4f);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		addApp(AppendixType::Ears, "feline", 2, 1.0f, 0.95f, 0.8f, false, false, "hair", "accent");
		addApp(AppendixType::Tail, "feline", 1, 0.85f, 1.05f, 0.7f, false, true, "hair", "accent");
		break;
	}
	case Species::Tiger: {
		applyBaseTemplate(fem ? RigTemplate::Slender : RigTemplate::Stocky);
		const sdl3::Color orange{226, 128, 42, 255};
		const sdl3::Color black{34, 28, 26, 255};
		const sdl3::Color cream{250, 236, 214, 255};
		f.headShape = HeadShape::Round;
		f.eyeShape = EyeShape::Slit;
		f.eyeSize = 1.05f;
		f.eyeEmission = 0.4f;
		f.irisColor = {242, 214, 84, 255};
		f.mouth = MouthShape::Fang;
		f.nose = NoseShape::Dot;
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Ponytail : HairStyle::Spiky;
		f.hairColor = {190, 96, 34, 255};
		f.whiskers = true;
		f.brow = BrowShape::Angry;
		f.browTilt = 0.15f;
		setPal(PaletteRole::Skin, orange, MaterialType::Fabric, 0.85f, 0.f, PatternType::Stripes);
		setPal(PaletteRole::Primary, orange, MaterialType::Fabric, 0.85f, 0.f, PatternType::Stripes);
		setPal(PaletteRole::Secondary, black, MaterialType::Fabric, 0.85f);
		setPal(PaletteRole::Accent, cream, MaterialType::Fabric, 0.85f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Fabric, 0.8f, 0.f, PatternType::Stripes);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Plastic, 0.3f, 0.4f);
		setPal(PaletteRole::Leather, black, MaterialType::Matte);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		addApp(AppendixType::Ears, "tiger", 2, 1.05f, 0.9f, 0.85f, false, false, "hair", "accent");
		addApp(AppendixType::Tail, "tiger", 1, 0.9f, 1.15f, 0.75f, false, true, "hair", "secondary");
		break;
	}
	case Species::Wolf: {
		applyBaseTemplate(masc ? RigTemplate::Stocky : RigTemplate::Slender);
		const sdl3::Color grey{132, 140, 154, 255};
		const sdl3::Color light{214, 216, 222, 255};
		f.headShape = HeadShape::Long;
		f.eyeShape = EyeShape::Slit;
		f.irisColor = {244, 206, 72, 255};
		f.eyeEmission = 0.7f;
		f.mouth = MouthShape::Fang;
		f.ears = EarShape::None;
		f.hair = masc ? HairStyle::Spiky : HairStyle::Long;
		f.hairLength = 0.6f;
		f.hairColor = {70, 74, 84, 255};
		f.whiskers = false;
		f.brow = BrowShape::Angry;
		setPal(PaletteRole::Skin, grey, MaterialType::Fabric, 0.88f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Primary, sdl3::MixColor(grey, sdl3::Rgba(45, 50, 60), 0.35f), MaterialType::Fabric, 0.88f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Secondary, light, MaterialType::Fabric, 0.88f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Accent, {150, 190, 230, 255}, MaterialType::Plastic, 0.5f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Fabric, 0.85f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Emissive, 0.3f, 0.7f);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		addApp(AppendixType::Ears, "fox", 2, 1.05f, 0.95f, 0.8f, false, false, "hair", "secondary");
		addApp(AppendixType::Tail, "canine", 1, 0.95f, 1.15f, 0.75f, false, true, "hair", "secondary");
		break;
	}
	case Species::Fox: {
		applyBaseTemplate(fem ? RigTemplate::Slender : RigTemplate::Neutral);
		const sdl3::Color orange{226, 112, 38, 255};
		const sdl3::Color white{248, 240, 226, 255};
		f.headShape = HeadShape::Triangular;
		f.eyeShape = EyeShape::Slit;
		f.irisColor = {244, 190, 60, 255};
		f.mouth = MouthShape::Fang;
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Bob : HairStyle::Short;
		f.hairColor = {210, 100, 40, 255};
		f.whiskers = true;
		setPal(PaletteRole::Skin, orange, MaterialType::Fabric, 0.86f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Primary, orange, MaterialType::Fabric, 0.86f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Secondary, white, MaterialType::Fabric, 0.86f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Accent, {255, 204, 120, 255}, MaterialType::Plastic, 0.45f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Fabric, 0.84f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Plastic, 0.3f, 0.3f);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		addApp(AppendixType::Ears, "fox", 2, 1.05f, 1.0f, 0.8f, false, false, "hair", "secondary");
		addApp(AppendixType::Tail, "canine", 1, 1.0f, 1.25f, 0.8f, false, true, "hair", "secondary");
		break;
	}
	case Species::Centaur: {
		applyBaseTemplate(fem ? RigTemplate::Slender : RigTemplate::Humanoid);
		a.rig.bodyPlan = BodyPlan::Centaur;
		p.globalScale = 0.96f;
		p.headScale = 1.0f;
		f.headShape = HeadShape::Cube;
		f.eyeShape = EyeShape::Round;
		f.hair = fem ? HairStyle::Long : HairStyle::Short;
		f.ears = EarShape::Small;
		const sdl3::Color coat{146, 98, 58, 255};
		const sdl3::Color mane{74, 48, 34, 255};
		setPal(PaletteRole::Secondary, coat, MaterialType::Fabric, 0.86f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Hair, mane, MaterialType::Fabric, 0.84f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Accent, {214, 168, 80, 255}, MaterialType::Metallic, 0.35f);
		setPal(PaletteRole::Primary, {76, 102, 68, 255}, MaterialType::Fabric, 0.85f);
		f.hairColor = mane;
		addApp(AppendixType::Tail, "horse", 1, 0.95f, 1.25f, 0.8f, false, true, "hair", "accent");
		break;
	}
	case Species::Lamia: {
		applyBaseTemplate(RigTemplate::Slender);
		a.rig.bodyPlan = BodyPlan::Lamia;
		p.globalScale = 1.08f;
		f.headShape = HeadShape::Round;
		f.eyeShape = EyeShape::Slit;
		f.eyeEmission = 0.5f;
		f.irisColor = {248, 214, 76, 255};
		f.mouth = MouthShape::Fang;
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Long : HairStyle::Ponytail;
		f.hairLength = 0.9f;
		f.whiskers = false;
		const sdl3::Color green{58, 148, 92, 255};
		const sdl3::Color gold{214, 202, 120, 255};
		setPal(PaletteRole::Primary, green, MaterialType::Plastic, 0.45f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Secondary, gold, MaterialType::Plastic, 0.5f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Accent, {244, 196, 72, 255}, MaterialType::Emissive, 0.3f, 0.8f);
		setPal(PaletteRole::Hair, {42, 64, 48, 255}, MaterialType::Matte, 0.75f);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Emissive, 0.3f, 0.6f);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		break;
	}
	case Species::Arachne: {
		applyBaseTemplate(RigTemplate::Slender);
		a.rig.bodyPlan = BodyPlan::Arachnid;
		p.globalScale = 1.02f;
		p.legLength = 1.0f;
		f.headShape = HeadShape::Round;
		f.eyeShape = EyeShape::Slit;
		f.eyeSize = 0.95f;
		f.irisColor = {238, 74, 130, 255};
		f.eyeEmission = 1.2f;
		f.mouth = MouthShape::Fang;
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Bob : HairStyle::Short;
		f.whiskers = false;
		const sdl3::Color violet{62, 42, 84, 255};
		const sdl3::Color plum{122, 66, 150, 255};
		const sdl3::Color crimson{214, 54, 96, 255};
		setPal(PaletteRole::Primary, violet, MaterialType::Plastic, 0.4f, 0.f, PatternType::Spots);
		setPal(PaletteRole::Secondary, plum, MaterialType::Plastic, 0.45f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Accent, crimson, MaterialType::Emissive, 0.3f, 1.2f);
		setPal(PaletteRole::Hair, {28, 24, 34, 255}, MaterialType::Matte, 0.75f);
		setPal(PaletteRole::Skin, {214, 204, 214, 255}, MaterialType::Matte, 0.65f);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Emissive, 0.25f, 1.2f);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		break;
	}
	case Species::Bird: {
		applyBaseTemplate(RigTemplate::Slender);
		a.rig.bodyPlan = BodyPlan::Avian;
		p.globalScale = 1.0f;
		p.legLength = 1.0f;
		f.headShape = HeadShape::Circular;
		f.eyeShape = EyeShape::Round;
		f.eyeSize = 1.1f;
		f.irisColor = {250, 198, 70, 255};
		f.nose = NoseShape::Beak;
		f.mouth = MouthShape::Line;
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Ponytail : HairStyle::Spiky;
		f.hairColor = {70, 116, 178, 255};
		f.hairPhysics = true;
		const sdl3::Color blue{64, 116, 184, 255};
		const sdl3::Color sky{228, 238, 248, 255};
		const sdl3::Color gold{236, 178, 64, 255};
		setPal(PaletteRole::Primary, blue, MaterialType::Fabric, 0.85f, 0.f, PatternType::Feathers);
		setPal(PaletteRole::Secondary, sky, MaterialType::Fabric, 0.85f, 0.f, PatternType::Feathers);
		setPal(PaletteRole::Accent, gold, MaterialType::Plastic, 0.35f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Fabric, 0.82f, 0.f, PatternType::Feathers);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Plastic, 0.3f, 0.3f);
		setPal(PaletteRole::Skin, {236, 210, 186, 255}, MaterialType::Matte, 0.65f);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		addApp(AppendixType::Wings, "feather", 1, 1.0f, 1.2f, 1.0f, true, true, "primary", "secondary");
		addApp(AppendixType::Tail, "feather", 1, 0.8f, 1.0f, 0.8f, false, true, "primary", "secondary");
		break;
	}
	case Species::Lizard: {
		applyBaseTemplate(RigTemplate::Humanoid);
		a.rig.bodyPlan = BodyPlan::Reptilian;
		const sdl3::Color green{86, 148, 72, 255};
		const sdl3::Color sand{196, 178, 112, 255};
		const sdl3::Color ember{226, 118, 54, 255};
		f.headShape = HeadShape::Long;
		f.eyeShape = EyeShape::Slit;
		f.irisColor = {238, 206, 72, 255};
		f.nose = NoseShape::Snout;
		f.mouth = MouthShape::Fang;
		f.ears = EarShape::None;
		f.hair = HairStyle::None;
		f.whiskers = false;
		setPal(PaletteRole::Skin, sdl3::MixColor(green, sand, 0.35f), MaterialType::Plastic, 0.5f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Primary, green, MaterialType::Plastic, 0.45f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Secondary, sand, MaterialType::Plastic, 0.55f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Accent, ember, MaterialType::Matte, 0.5f);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Emissive, 0.3f, 0.5f);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		addApp(AppendixType::Tail, "lizard", 1, 0.95f, 1.35f, 0.8f, false, true, "primary", "secondary");
		addApp(AppendixType::Spines, "dorsal", 1, 0.8f, 1.0f, 0.7f, false, true, "accent", "secondary");
		break;
	}
	case Species::Dragon: {
		applyBaseTemplate(masc ? RigTemplate::Stocky : RigTemplate::Slender);
		a.rig.bodyPlan = BodyPlan::Reptilian;
		const sdl3::Color emerald{38, 126, 98, 255};
		const sdl3::Color gold{224, 186, 82, 255};
		const sdl3::Color fire{255, 112, 48, 255};
		f.headShape = HeadShape::Triangular;
		f.eyeShape = EyeShape::Slit;
		f.eyeEmission = 1.6f;
		f.irisColor = {255, 190, 60, 255};
		f.nose = NoseShape::Snout;
		f.mouth = MouthShape::Fang;
		f.ears = EarShape::None;
		f.hair = HairStyle::None;
		f.whiskers = false;
		f.brow = BrowShape::Angry;
		f.browTilt = 0.25f;
		setPal(PaletteRole::Skin, emerald, MaterialType::Metallic, 0.4f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Primary, emerald, MaterialType::Metallic, 0.4f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Secondary, gold, MaterialType::Metallic, 0.35f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Accent, fire, MaterialType::Emissive, 0.3f, 1.8f);
		setPal(PaletteRole::Glow, fire, MaterialType::Emissive, 0.2f, 2.2f);
		setPal(PaletteRole::Eyes, f.irisColor, MaterialType::Emissive, 0.2f, 1.6f);
		f.irisColor = PaletteAt(a, PaletteRole::Eyes).color;
		addApp(AppendixType::Horns, "curved", 2, 1.1f, 1.0f, 0.8f, false, false, "secondary", "accent");
		addApp(AppendixType::Wings, "bat", 1, 1.1f, 1.35f, 1.1f, true, true, "primary", "secondary");
		addApp(AppendixType::Tail, "lizard", 1, 1.05f, 1.45f, 0.85f, false, true, "primary", "accent");
		addApp(AppendixType::Spines, "dorsal", 1, 1.0f, 1.2f, 0.8f, false, true, "accent", "secondary");
		break;
	}
	case Species::Rabbit: {
		applyBaseTemplate(fem ? RigTemplate::Slender : RigTemplate::Neutral);
		const sdl3::Color coat = fem ? sdl3::Rgba(240, 226, 214) : sdl3::Rgba(168, 138, 112);
		p.globalScale = 0.94f;
		f.headShape = HeadShape::Round;
		f.eyeShape = EyeShape::Anime;
		f.irisColor = {196, 62, 88, 255};
		f.mouth = MouthShape::Smile;
		f.nose = NoseShape::Dot;
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Bob : HairStyle::Short;
		f.hairColor = sdl3::MixColor(coat, sdl3::Rgba(255, 255, 255), 0.35f);
		f.whiskers = true;
		f.blush = true;
		setPal(PaletteRole::Skin, coat, MaterialType::Fabric, 0.9f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Primary, coat, MaterialType::Fabric, 0.9f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Secondary, {250, 246, 240, 255}, MaterialType::Fabric, 0.9f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Accent, {246, 164, 180, 255}, MaterialType::Matte);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Fabric, 0.9f, 0.f, PatternType::Fur);
		addApp(AppendixType::Ears, "rabbit", 2, 1.0f, 1.0f, 0.7f, false, false, "skin", "accent");
		addApp(AppendixType::Tail, "canine", 1, 0.8f, 0.35f, 0.5f, false, true, "secondary", "secondary");
		break;
	}
	case Species::Minotaur: {
		applyBaseTemplate(fem ? RigTemplate::Humanoid : RigTemplate::Stocky);
		const sdl3::Color hide{112, 72, 50, 255};
		p.globalScale = fem ? 1.08f : 1.18f;
		p.legLength = 0.95f;
		f.beard = BeardStyle::None;
		f.headShape = HeadShape::Long;
		f.eyeShape = EyeShape::Round;
		f.irisColor = {226, 150, 52, 255};
		f.mouth = MouthShape::Line;
		f.nose = NoseShape::Snout;
		f.ears = EarShape::Pointed;
		f.hair = fem ? HairStyle::Long : HairStyle::Mohawk;
		f.hairColor = {48, 32, 26, 255};
		setPal(PaletteRole::Skin, hide, MaterialType::Fabric, 0.9f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Primary, hide, MaterialType::Fabric, 0.9f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Secondary, {68, 44, 34, 255}, MaterialType::Fabric, 0.9f, 0.f, PatternType::Fur);
		setPal(PaletteRole::Accent, {226, 212, 178, 255}, MaterialType::Matte, 0.5f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Fabric, 0.9f);
		addApp(AppendixType::Horns, "curved", 2, 1.35f, 1.0f, 1.25f, false, false, "accent", "secondary");
		addApp(AppendixType::Tail, "horse", 1, 0.8f, 1.0f, 0.5f, false, true, "hair", "hair");
		break;
	}
	case Species::Demon: {
		applyBaseTemplate(fem ? RigTemplate::Slender : RigTemplate::Humanoid);
		const sdl3::Color skin{186, 62, 66, 255};
		f.eyeShape = EyeShape::Slit;
		f.irisColor = {255, 206, 70, 255};
		f.eyeEmission = 1.6f;
		f.mouth = MouthShape::Fang;
		f.ears = EarShape::Pointed;
		f.hair = fem ? HairStyle::Long : HairStyle::Spiky;
		f.hairLength = 0.6f;
		f.hairColor = {34, 26, 40, 255};
		setPal(PaletteRole::Skin, skin, MaterialType::Matte, 0.6f);
		setPal(PaletteRole::Primary, {76, 30, 48, 255}, MaterialType::Fabric, 0.7f);
		setPal(PaletteRole::Secondary, {46, 36, 56, 255}, MaterialType::Matte, 0.6f);
		setPal(PaletteRole::Accent, {150, 40, 60, 255}, MaterialType::Matte, 0.5f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Matte, 0.6f);
		setPal(PaletteRole::Glow, {255, 120, 50, 255}, MaterialType::Emissive, 0.2f, 2.f);
		addApp(AppendixType::Horns, "ram", 2, 1.0f, 1.0f, 1.0f, false, false, "secondary", "accent");
		addApp(AppendixType::Wings, "bat", 1, 0.95f, 1.0f, 1.0f, true, true, "secondary", "accent");
		addApp(AppendixType::Tail, "feline", 1, 0.9f, 1.2f, 0.7f, false, true, "skin", "secondary");
		break;
	}
	case Species::Angel: {
		applyBaseTemplate(fem ? RigTemplate::Slender : RigTemplate::Humanoid);
		f.eyeShape = EyeShape::Round;
		f.irisColor = {110, 180, 240, 255};
		f.eyeEmission = 0.4f;
		f.mouth = MouthShape::Smile;
		f.hair = fem ? HairStyle::Long : HairStyle::Short;
		f.hairLength = 0.7f;
		f.hairColor = {246, 224, 160, 255};
		setPal(PaletteRole::Skin, {244, 216, 194, 255});
		setPal(PaletteRole::Primary, {240, 240, 246, 255}, MaterialType::Fabric, 0.85f);
		setPal(PaletteRole::Secondary, {214, 222, 238, 255}, MaterialType::Fabric, 0.85f);
		setPal(PaletteRole::Accent, {236, 200, 104, 255}, MaterialType::Metallic, 0.3f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Matte, 0.7f);
		setPal(PaletteRole::Glow, {255, 232, 150, 255}, MaterialType::Emissive, 0.2f, 2.2f);
		addApp(AppendixType::Wings, "feather", 1, 1.1f, 1.1f, 1.05f, true, true, "primary", "secondary");
		if (!FindLayer(a, "halo_light"))
			TogglePart(a, "halo_light");
		break;
	}
	case Species::Fairy: {
		applyBaseTemplate(RigTemplate::Slender);
		p.globalScale = 0.7f;
		p.headScale = 1.2f;
		f.eyeShape = EyeShape::Anime;
		f.eyeSize = 1.15f;
		f.irisColor = {150, 110, 230, 255};
		f.mouth = MouthShape::Smile;
		f.ears = EarShape::Pointed;
		f.hair = fem ? HairStyle::Ponytail : HairStyle::Spiky;
		f.hairColor = {236, 150, 200, 255};
		f.blush = true;
		setPal(PaletteRole::Skin, {248, 222, 210, 255});
		setPal(PaletteRole::Primary, {120, 196, 140, 255}, MaterialType::Fabric, 0.8f);
		setPal(PaletteRole::Secondary, {230, 240, 200, 255}, MaterialType::Fabric, 0.8f);
		setPal(PaletteRole::Accent, {176, 226, 250, 255}, MaterialType::Glass, 0.15f);
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Matte, 0.7f);
		addApp(AppendixType::Wings, "insect", 1, 1.1f, 1.1f, 1.0f, true, true, "secondary", "accent");
		addApp(AppendixType::Horns, "antennae", 2, 0.9f, 0.9f, 0.8f, false, true, "hair", "glow");
		break;
	}
	case Species::Merfolk: {
		applyBaseTemplate(fem ? RigTemplate::Slender : RigTemplate::Humanoid);
		a.rig.bodyPlan = BodyPlan::Merfolk;
		f.eyeShape = EyeShape::Anime;
		f.irisColor = {70, 210, 214, 255};
		f.mouth = MouthShape::Smile;
		f.ears = EarShape::None;
		f.hair = fem ? HairStyle::Long : HairStyle::Ponytail;
		f.hairLength = 1.0f;
		f.hairColor = {214, 84, 92, 255};
		setPal(PaletteRole::Primary, {40, 150, 160, 255}, MaterialType::Metallic, 0.4f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Secondary, {92, 200, 180, 255}, MaterialType::Metallic, 0.4f, 0.f, PatternType::Scales);
		setPal(PaletteRole::Accent, {250, 190, 130, 255}, MaterialType::Matte, 0.5f);
		setPal(PaletteRole::Skin, {240, 206, 184, 255});
		setPal(PaletteRole::Hair, f.hairColor, MaterialType::Matte, 0.7f);
		addApp(AppendixType::Ears, "fin", 2, 1.0f, 1.0f, 0.8f, false, false, "secondary", "accent");
		addApp(AppendixType::Fins, "side", 2, 0.9f, 1.0f, 0.8f, false, false, "accent", "secondary");
		break;
	}
	default: break;
	}
	// Pelage et écailles occupent les deux premiers rôles : les vêtements prennent ceux du tissu et du cuir.
	const sdl3::Color coat = PaletteAt(a, PaletteRole::Primary).color;
	if (CoatUsesPrimary(species)) {
		const bool warm = coat.r > coat.b;
		setPal(PaletteRole::Cloth, warm ? sdl3::Rgba(58, 82, 104) : sdl3::Rgba(122, 70, 58), MaterialType::Fabric, 0.9f);
		setPal(PaletteRole::Leather, {88, 58, 40, 255}, MaterialType::Matte, 0.75f);
	}
	for (AvatarLayer &l : a.layers)
		if (const PartDef *def = FindPart(l.partId)) {
			l.mainRole = ClothRole(species, def->roles[0]);
			l.accentRole = ClothRole(species, def->roles[1]);
		}
	if (int(a.appendices.size()) > a.budgets.maxAppendices)
		a.appendices.resize(size_t(a.budgets.maxAppendices));
	FitToWorld(a);
}

Appearance SkinAppearance(std::string_view skin) {
	Appearance a = DefaultAppearance();
	a.baseSkin = skin;
	a.wearSkin = true;
	a.layers.clear();
	a.appendices.clear();
	a.sockets.clear();
	a.customLayers.clear();
	a.shapes.clear();
	a.face.hair = HairStyle::None;
	a.face.ears = EarShape::None;
	return a;
}

const std::vector<PartDef> &PartCatalog() {
	static const std::vector<PartDef> catalog = BuildCatalog();
	return catalog;
}
const PartDef *FindPart(std::string_view id) {
	for (const PartDef &p : PartCatalog())
		if (p.id == id)
			return &p;
	return nullptr;
}
const std::vector<SocketDef> &SocketCatalog() {
	static const std::vector<SocketDef> catalog = BuildSocketCatalog();
	return catalog;
}
const SocketDef *FindSocket(std::string_view id) {
	for (const SocketDef &p : SocketCatalog())
		if (p.id == id)
			return &p;
	return nullptr;
}
std::vector<std::string> AppendixVariants(AppendixType type) {
	switch (type) {
	case AppendixType::Tail: return {"feline", "tiger", "lion", "canine", "fox", "rabbit", "horse", "monkey", "pig", "beaver", "lizard", "dragon", "demon", "scorpion", "fish", "feather", "peacock", "robot"};
	case AppendixType::Ears: return {"feline", "tiger", "canine", "fox", "rabbit", "lop", "mouse", "round", "bat", "horse", "cow", "elephant", "elf", "fin", "robot"};
	case AppendixType::Horns: return {"straight", "curved", "ram", "antlers", "antennae", "unicorn", "rhino", "bull", "demon", "ibex", "twisted", "crown", "broken", "crystal"};
	case AppendixType::Wings: return {"feather", "angel", "phoenix", "bat", "dragon", "skeletal", "insect", "butterfly", "leaf", "crystal", "mech"};
	case AppendixType::Fins: return {"dorsal", "side", "crest"};
	case AppendixType::Tentacles: return {"smooth", "spotted"};
	case AppendixType::Wheels: return {"standard"};
	case AppendixType::Tracks: return {"standard"};
	case AppendixType::RobotTail: return {"segmented"};
	case AppendixType::Spines: return {"dorsal", "crest"};
	default: return {"standard"};
	}
}

std::string DefaultAppendixVariant(AppendixType type) {
	switch (type) {
	case AppendixType::Tail: return "feline";
	case AppendixType::Ears: return "feline";
	case AppendixType::Horns: return "straight";
	case AppendixType::Wings: return "feather";
	case AppendixType::Fins: return "dorsal";
	case AppendixType::Tentacles: return "smooth";
	case AppendixType::Spines: return "dorsal";
	default: return "standard";
	}
}

std::vector<Appendix> DefaultAppendixSet() {
	std::vector<Appendix> out;
	auto add = [&](AppendixType type, int count, float size, float length, float spread, bool deployable, bool physics, std::string color,
				   std::string accent) {
		Appendix ap;
		ap.type = type;
		ap.variant = DefaultAppendixVariant(type);
		ap.count = count;
		ap.size = size;
		ap.length = length;
		ap.spread = spread;
		ap.deployable = deployable;
		ap.physics = physics;
		ap.colorRole = std::move(color);
		ap.accentRole = std::move(accent);
		out.push_back(std::move(ap));
	};
	add(AppendixType::Tail, 1, 0.65f, 0.9f, 0.6f, false, true, "primary", "accent");
	add(AppendixType::Ears, 2, 0.8f, 0.7f, 0.7f, false, false, "hair", "skin");
	add(AppendixType::Horns, 2, 0.9f, 0.8f, 0.6f, false, false, "accent", "secondary");
	add(AppendixType::Wings, 1, 1.0f, 1.2f, 1.0f, true, true, "primary", "accent");
	add(AppendixType::Fins, 2, 0.8f, 1.0f, 0.8f, false, true, "accent", "primary");
	add(AppendixType::Tentacles, 4, 0.8f, 1.0f, 0.8f, false, true, "primary", "glow");
	add(AppendixType::Wheels, 1, 0.9f, 1.0f, 1.0f, false, false, "metal", "accent");
	add(AppendixType::Tracks, 1, 0.9f, 1.0f, 1.0f, false, false, "metal", "secondary");
	add(AppendixType::RobotTail, 1, 0.7f, 1.0f, 0.5f, false, true, "metal", "glow");
	add(AppendixType::Spines, 1, 0.8f, 0.9f, 0.7f, false, true, "accent", "secondary");
	return out;
}

std::pair<int, int> AppendixCounts(AppendixType type) noexcept {
	switch (type) {
	case AppendixType::Tail:
	case AppendixType::RobotTail:
	case AppendixType::Spines: return {1, 9};
	case AppendixType::Tentacles: return {1, 8};
	case AppendixType::Horns: return {1, 6};
	case AppendixType::Wings: return {1, 3};
	case AppendixType::Ears:
	case AppendixType::Wheels: return {1, 2};
	default: return {1, 1};
	}
}

Appendix MakeAppendix(AppendixType type, std::string_view variant) {
	Appendix ap;
	ap.type = type;
	ap.variant = variant.empty() ? DefaultAppendixVariant(type) : std::string(variant);
	const std::string_view v = ap.variant;
	switch (type) {
	case AppendixType::Tail:
		ap.colorRole = "hair", ap.accentRole = "secondary";
		if (v == "lizard" || v == "dragon" || v == "demon" || v == "scorpion" || v == "fish" || v == "feather" || v == "peacock")
			ap.colorRole = "primary", ap.accentRole = "accent";
		else if (v == "robot")
			ap.colorRole = "metal", ap.accentRole = "glow";
		break;
	case AppendixType::RobotTail:
	case AppendixType::Wheels:
	case AppendixType::Tracks: ap.colorRole = "metal", ap.accentRole = type == AppendixType::RobotTail ? "glow" : "accent", ap.physics = type == AppendixType::RobotTail; break;
	case AppendixType::Ears:
		ap.count = 2, ap.physics = false;
		ap.colorRole = v == "elf" || v == "elephant" ? "skin" : v == "robot" ? "metal" : v == "fin" ? "accent" : "hair";
		ap.accentRole = v == "robot" ? "glow" : v == "fin" ? "primary" : "skin";
		break;
	case AppendixType::Horns:
		ap.count = v == "unicorn" || v == "rhino" ? 1 : 2, ap.physics = v == "antennae";
		ap.colorRole = v == "crystal" ? "glow" : v == "antennae" ? "hair" : "leather", ap.accentRole = v == "crystal" || v == "antennae" ? "accent" : "secondary";
		break;
	case AppendixType::Wings:
		ap.deployable = true;
		if (v == "skeletal")
			ap.colorRole = "secondary";
		else if (v == "crystal" || v == "phoenix")
			ap.colorRole = "accent", ap.accentRole = "glow";
		else if (v == "mech")
			ap.colorRole = "metal", ap.accentRole = "glow";
		break;
	default: break;
	}
	return ap;
}

PaletteRole RoleFromName(std::string_view name) {
	if (auto r = ParsePaletteRole(name))
		return *r;
	return PaletteRole::Primary;
}
const PaletteEntry &PaletteAt(const Appearance &a, PaletteRole role) { return a.palette[size_t(role) % kPaletteRoles]; }
const PaletteEntry &PaletteAt(const Appearance &a, std::string_view roleName) {
	if (roleName.size() == 5 && roleName.starts_with("gear") && roleName[4] >= '0' && roleName[4] < '4')
		return a.gear[size_t(roleName[4] - '0')];
	return a.palette[size_t(RoleFromName(roleName))];
}

void WearArmor(Appearance &a, size_t piece, sdl3::Color color) {
	static constexpr const char *kPieces[] = {"helmet_knight", "chestplate", "greaves", "boots_armored"};
	static constexpr const char *kRoles[] = {"gear0", "gear1", "gear2", "gear3"};
	if (piece >= std::size(kPieces))
		return;
	if (piece == 0) // un masque ou des lunettes traverseraient la visière
		std::erase_if(a.layers, [](const AvatarLayer &l) { return l.slot == Slot::Face; });
	std::erase_if(a.layers, [&](const AvatarLayer &l) { return l.partId == kPieces[piece]; });
	TogglePart(a, kPieces[piece]);
	if (AvatarLayer *l = FindLayer(a, kPieces[piece])) {
		l->mode = LayerMode::Replace;
		l->priority = 999;
		l->mainRole = kRoles[piece];
		l->accentRole = "leather";
	}
	color.a = 255;
	a.gear[piece] = {color, MaterialType::Metallic, 0.35f, 0.f, PatternType::None};
}

bool TogglePart(Appearance &a, std::string_view partId) {
	const auto it = std::find_if(a.layers.begin(), a.layers.end(), [&](const AvatarLayer &l) { return l.partId == partId; });
	if (it != a.layers.end()) {
		a.layers.erase(it);
		return false;
	}
	const PartDef *def = FindPart(partId);
	if (!def)
		return false;
	int priority = int(def->slot) * 10 + 10;
	for (const AvatarLayer &l : a.layers)
		priority = std::max(priority, l.priority + 1);
	AvatarLayer l;
	l.partId = def->id;
	l.slot = def->slot;
	l.priority = std::clamp(priority, 1, 99);
	l.mode = def->defaultMode;
	l.shellOffset = def->shellOffset;
	l.physics = def->physics;
	l.mainRole = ClothRole(a.species, def->roles[0]);
	l.accentRole = ClothRole(a.species, def->roles[1]);
	l.hideBodyVoxels = def->slot == Slot::Torso || def->slot == Slot::Legs || def->slot == Slot::Feet;
	a.layers.push_back(std::move(l));
	std::ranges::sort(a.layers, [](const AvatarLayer &x, const AvatarLayer &y) { return x.priority < y.priority; });
	return true;
}
const AvatarLayer *FindLayer(const Appearance &a, std::string_view partId) {
	for (const AvatarLayer &l : a.layers)
		if (l.partId == partId)
			return &l;
	return nullptr;
}
AvatarLayer *FindLayer(Appearance &a, std::string_view partId) {
	for (AvatarLayer &l : a.layers)
		if (l.partId == partId)
			return &l;
	return nullptr;
}
bool ToggleSocket(Appearance &a, std::string_view socketId) {
	const SocketDef *def = FindSocket(socketId);
	if (!def)
		return false;
	const auto it = std::find_if(a.sockets.begin(), a.sockets.end(), [&](const SocketAttachment &s) { return s.id == socketId; });
	if (it != a.sockets.end()) {
		a.sockets.erase(it);
		return false;
	}
	a.sockets.push_back(SocketAttachment{def->id, def->socket, def->shape, def->defaultRole, true});
	return true;
}

const std::vector<PalettePreset> &PalettePresets() {
	static const std::vector<PalettePreset> presets = [] {
		auto P = [](std::string id, std::array<const char *, 10> hex, std::array<MaterialType, 4> mats) {
			PalettePreset p;
			p.id = std::move(id);
			p.materials = mats;
			for (size_t i = 0; i < 10; ++i) {
				const char *h = hex[i];
				const int v = int(std::strtol(h + 1, nullptr, 16));
				p.colors[i] = sdl3::Rgba(uint8_t((v >> 16) & 0xff), uint8_t((v >> 8) & 0xff), uint8_t(v & 0xff), 255);
			}
			return p;
		};
		using enum MaterialType;
		std::vector<PalettePreset> out;
		out.push_back(P("pastel", {"#F3A6C8", "#B8D8F0", "#FFF0A8", "#FFE0CC", "#C8A6D8", "#7CC8D8", "#D8DEE8", "#A8D8C0", "#D8B8A8", "#FFD0E8"},
								 {Fabric, Fabric, Plastic, Metallic}));
		out.push_back(P("cyber", {"#1E2430", "#2D3A55", "#00E5FF", "#D8B8A0", "#202030", "#FF3B6B", "#B8C4D0", "#3A4A6A", "#4A3228", "#FF3BC8"},
								 {Plastic, Fabric, Emissive, Metallic}));
		out.push_back(P("medieval", {"#5A3A28", "#8A6A4A", "#C8A050", "#D8A888", "#3A2A20", "#5A8A6A", "#9AA4AC", "#B8A890", "#6A4A32", "#E8C860"},
									 {Fabric, Fabric, Metallic, Metallic}));
		out.push_back(P("mono", {"#26282C", "#5C6068", "#E8ECF0", "#C8C8C8", "#18191C", "#F0F0F0", "#B8BCC4", "#70747C", "#404248", "#FFFFFF"},
								{Matte, Fabric, Plastic, Metallic}));
		out.push_back(P("gameboy", {"#0F380F", "#306230", "#9BBC0F", "#8BAC0F", "#0F380F", "#306230", "#9BBC0F", "#306230", "#0F380F", "#C4CFA1"},
								   {Matte, Matte, Matte, Stone}));
		out.push_back(P("nature", {"#4A7A44", "#7AA85C", "#E0C060", "#D8A078", "#5A4030", "#6AAA58", "#8A8A80", "#A8B888", "#7A5A3A", "#D8E890"},
								  {Matte, Fabric, Emissive, Stone}));
		out.push_back(P("ocean", {"#1E4A78", "#3A7CA8", "#7AE0E8", "#D8B090", "#202838", "#40C8D8", "#A8C0D0", "#2A5A8A", "#4A3A30", "#80F0FF"},
								  {Plastic, Fabric, Emissive, Metallic}));
		out.push_back(P("fire", {"#5A1E1E", "#A83A20", "#FFB02E", "#D8A080", "#2A1A18", "#FF5A20", "#8A7A70", "#6A2A20", "#4A2A1A", "#FFD060"},
								 {Matte, Fabric, Emissive, Metallic}));
		return out;
	}();
	return presets;
}

void ApplyPalettePreset(Appearance &a, std::string_view presetId) {
	for (const PalettePreset &p : PalettePresets()) {
		if (p.id != presetId)
			continue;
		for (size_t i = 0; i < kPaletteRoles; ++i) {
			PaletteEntry &e = a.palette[i];
			e.color = p.colors[i];
			e.material = (i == 0) ? p.materials[0]
								  : (i == 1) ? p.materials[1]
											 : (i == 2 || i == 9) ? p.materials[2]
																 : (i == 6) ? p.materials[3]
																			: (i == 7 || i == 3) ? MaterialType::Fabric
																								 : (i == 4) ? MaterialType::Matte
																											: MaterialType::Matte;
			e.emission = e.material == MaterialType::Emissive ? 1.8f : 0.f;
			e.roughness = e.material == MaterialType::Metallic ? 0.25f : (e.material == MaterialType::Matte ? 0.65f : 0.85f);
			e.pattern = PatternType::None;
		}
		a.face.irisColor = p.colors[size_t(PaletteRole::Eyes)];
		a.face.hairColor = p.colors[size_t(PaletteRole::Hair)];
		a.face.mouthColor = sdl3::MixColor(p.colors[size_t(PaletteRole::Skin)], sdl3::Rgba(110, 40, 45), 0.45f);
		return;
	}
}

// ══════════════════════════════════════════════════════════════════════════
// Expressions et intégration texture
// ══════════════════════════════════════════════════════════════════════════

ExpressionState ResolveExpression(const Face &face, const ExpressionInputs &in) {
	ExpressionState out;
	Expression e = face.defaultExpression;
	if (in.dead)
		e = Expression::Ko;
	else if (in.damage > 0.f)
		e = Expression::Angry;
	else if (in.manualOverride)
		e = in.manual;
	else if (in.emote > 0.f)
		e = Expression::Happy;
	else if (in.fall > 0.f || in.jump > 0.f)
		e = Expression::Surprised;
	else if (in.attack > 0.f)
		e = Expression::Angry;
	else if (in.sprinting)
		e = Expression::Focused;
	else if (in.cold > 0.f || in.rain > 0.f)
		e = Expression::Sad;
	else if (in.inventoryFull)
		e = Expression::Focused;
	else if (in.heal > 0.f)
		e = Expression::Happy;
	out.expression = e;
	out.micro = in.dead ? MicroExpression::None : in.micro;

	// Clignement périodique déterministe (varie selon la plage réglée).
	if (face.autoBlink && e != Expression::Ko) {
		const float lo = std::clamp(std::min(face.blinkMin, face.blinkMax), 0.6f, 12.f);
		const float hi = std::clamp(std::max(face.blinkMin, face.blinkMax), lo, 12.f);
		// Un clignement par période ; son instant varie, donc l'intervalle aussi, entre les deux bornes.
		const float period = (lo + hi) * 0.5f, slack = std::max(0.f, (hi - lo) * 0.5f);
		const float t = std::max(0.f, in.time);
		const uint64_t cycle = uint64_t(t / period);
		const float local = t - float(cycle) * period;
		const float closeStart = std::min(slack, period - 0.22f) * (float(Mix(cycle * 7919ull + 13ull) >> 40) / float(1ull << 24));
		if (local > closeStart && local < closeStart + 0.20f) {
			const float k = (local - closeStart) / 0.20f;
			out.blink = std::sin(k * kPi);
		}
	}
	if (e == Expression::Happy)
		out.blink = std::max(out.blink, 0.25f);
	if (e == Expression::Focused)
		out.blink = std::max(out.blink, 0.12f);
	if (e == Expression::Ko)
		out.blink = 1.f;

	if (face.eyeTracking) {
		const float microX = 0.06f * std::sin(in.time * 1.7f) + 0.03f * std::sin(in.time * 4.1f);
		const float microY = 0.04f * std::sin(in.time * 1.3f + 1.f);
		out.lookX = std::clamp(in.lookX + microX, -1.f, 1.f);
		out.lookY = std::clamp(in.lookY + microY, -1.f, 1.f);
	}
	if (face.pupilDilation) {
		out.pupil = 1.f;
		if (e == Expression::Surprised)
			out.pupil = 1.3f;
		else if (e == Expression::Focused)
			out.pupil = 0.82f;
		else if (e == Expression::Angry)
			out.pupil = 0.86f;
		else if (e == Expression::Happy)
			out.pupil = 1.08f;
		if (in.manualOverride && in.manual == Expression::Surprised)
			out.pupil = 1.3f;
	}
	return out;
}

sdl3::Color RoleColor(const Appearance &a, std::string_view roleName) { return PaletteAt(a, roleName).color; }

// ══════════════════════════════════════════════════════════════════════════
// Stats, validation, randomisation
// ══════════════════════════════════════════════════════════════════════════

BudgetStats ComputeStats(const Appearance &a) {
	BudgetStats s;
	s.layers = int(a.layers.size());
	s.appendices = int(a.appendices.size());
	s.shapes = int(a.shapes.size());
	GeometryOptions noPieces;
	noPieces.noPieces = true;
	for (const Quad &q : BuildGeometry(a, noPieces).quads)
		s.triangles += q.p[2] == q.p[3] ? 1 : 2;
	s.pieces = int(a.pieces.size());
	for (const MeshPiece &p : a.pieces)
		s.pieceTriangles += int(p.Mesh().TriangleCount()) * (p.mirror ? 2 : 1);
	const math::FAABB box = AvatarBounds(a);
	s.size = box.max - box.min;
	for (const CustomVoxelLayer &cl : a.customLayers) {
		if (!cl.visible)
			continue;
		const CustomVoxelGrid &g = cl.grid;
		s.activeVoxels += g.Count();
		for (int z = 0; z < g.sz; ++z)
			for (int y = 0; y < g.sy; ++y)
				for (int x = 0; x < g.sx; ++x) {
					if (g.At(x, y, z).Empty())
						continue;
					for (int face = 0; face < 6; ++face) {
						static constexpr int dx[6] = {1, -1, 0, 0, 0, 0}, dy[6] = {0, 0, 1, -1, 0, 0}, dz[6] = {0, 0, 0, 0, 1, -1};
						if (g.At(x + dx[face], y + dy[face], z + dz[face]).Empty())
							++s.exposedFaces;
					}
				}
	}
	for (const AvatarLayer &l : a.layers)
		if (l.visible && PaletteAt(a, l.mainRole).material == MaterialType::Emissive)
			++s.emitters;
	for (const CustomVoxelLayer &cl : a.customLayers)
		if (cl.visible) {
			bool emits = false;
			for (const Voxel &v : cl.grid.voxels)
				if (!v.Empty() && v.material == uint8_t(MaterialType::Emissive)) {
					emits = true;
					break;
				}
			s.emitters += emits ? 1 : 0;
		}
	for (const Appendix &ap : a.appendices)
		if (PaletteAt(a, ap.colorRole).material == MaterialType::Emissive)
			++s.emitters;
	for (const SocketAttachment &sock : a.sockets)
		if (sock.visible && PaletteAt(a, sock.role).material == MaterialType::Emissive)
			++s.emitters;
	return s;
}

Validation Validate(const Appearance &a, const BudgetLimits &limits) {
	Validation v;
	v.stats = ComputeStats(a);
	auto err = [&](std::string key) { v.errors.push_back(std::move(key)); };
	auto warn = [&](std::string key) { v.warnings.push_back(std::move(key)); };
	const Proportions &p = a.rig.proportions;
	const auto inRange = [](float x, float lo, float hi) { return x >= lo && x <= hi; };
	if (!inRange(p.globalScale, parameters::body::kGlobalScale.min, limits.maxGlobalScale))
		err("avatar.error.scale");
	if (!inRange(p.shoulderWidth, 0.7f, 1.6f) || !inRange(p.waist, 0.65f, 1.6f) || !inRange(p.torsoDepth, 0.65f, 1.6f) ||
		!inRange(p.torsoLength, 0.75f, 1.35f) || !inRange(p.headScale, 0.75f, 1.55f) || !inRange(p.legLength, 0.65f, 1.45f) ||
		!inRange(p.armLength, 0.65f, 1.45f) || !inRange(p.armThickness, 0.65f, 1.6f) || !inRange(p.bust, 0.f, 2.f))
		err("avatar.error.proportions");
	if (int(a.layers.size()) > limits.maxLayers)
		err("avatar.error.layers");
	if (int(a.appendices.size()) > limits.maxAppendices)
		err("avatar.error.appendices");
	if (a.customLayers.size() > 8)
		err("avatar.error.voxel_layers");
	if (v.stats.activeVoxels > limits.maxActiveVoxels)
		err("avatar.error.voxels");
	if (int(a.shapes.size()) > limits.maxShapes)
		err("avatar.error.shapes");
	if (v.stats.triangles > limits.maxTriangles)
		err("avatar.error.triangles");
	if (v.stats.pieces > int(PieceLimits{}.pieces) || v.stats.pieceTriangles > int(PieceLimits{}.allTriangles))
		err("avatar.error.pieces");
	if (!FitsWorld({{}, v.stats.size}))
		err("avatar.error.size");
	if (v.stats.emitters > limits.maxEmitters)
		warn("avatar.warning.emitters"); // les suivantes brillent sans éclairer le décor
	for (const AvatarLayer &l : a.layers) {
		if (!FindPart(l.partId)) {
			err("avatar.error.unknown_part");
			break;
		}
		if (!inRange(l.shellOffset, 0.0f, 0.25f))
			err("avatar.error.shell");
	}
	for (const SocketAttachment &s : a.sockets)
		if (!FindSocket(s.id)) {
			err("avatar.error.unknown_socket");
			break;
		}
	if (a.name.empty() || a.name.size() > 40)
		warn("avatar.warning.name");
	if (a.customLayers.size() > 0 && v.stats.activeVoxels == 0)
		warn("avatar.warning.empty_voxels");
	return v;
}

Appearance RandomizeAppearance(const Appearance &base, uint64_t seed, std::string_view theme) {
	Rng rng(seed ^ core::HashString(theme));
	Appearance a = base;
	if (a.baseSkin.empty())
		a.baseSkin = base.baseSkin;
	const std::string th(theme);
	a.rig = Rig{};
	a.layers.clear();
	a.appendices.clear();
	a.sockets.clear();
	a.customLayers.clear();
	a.shapes.clear();
	a.name = base.name.empty() ? std::string("Avatar") : base.name;
	// Template : selon le thème ou libre.
	const std::array<RigTemplate, 8> templates{RigTemplate::Humanoid, RigTemplate::Stocky, RigTemplate::Slender, RigTemplate::Chibi,
												RigTemplate::Monster,  RigTemplate::Robot,   RigTemplate::Skeleton, RigTemplate::Neutral};
	RigTemplate tpl = templates[size_t(rng.Int(0, 7))];
	if (th == "cyber")
		tpl = rng.Int(0, 1) ? RigTemplate::Humanoid : RigTemplate::Robot;
	else if (th == "medieval")
		tpl = rng.Int(0, 2) == 0 ? RigTemplate::Stocky : (rng.Int(0, 1) ? RigTemplate::Humanoid : RigTemplate::Slender);
	else if (th == "pastel")
		tpl = rng.Int(0, 1) ? RigTemplate::Chibi : RigTemplate::Neutral;
	else if (th == "creature")
		tpl = rng.Int(0, 1) ? RigTemplate::Monster : RigTemplate::Chibi;
	const Gender gender = Gender(rng.Int(0, int(Gender::Count) - 1));
	if (th == "hybrid") { // demi-humain : l'espèce fixe la silhouette, le hasard habille et nuance
		const Species species = Species(rng.Int(1, int(Species::Count) - 1));
		ApplySpecies(a, species, gender);
		const float hue = rng.Unit() * 0.16f - 0.08f;
		for (PaletteRole role : {PaletteRole::Primary, PaletteRole::Secondary, PaletteRole::Hair, PaletteRole::Accent, PaletteRole::Cloth}) {
			sdl3::Color &c = a.palette[size_t(role)].color;
			c = sdl3::MixColor(c, HsvColor(rng.Unit() + hue, 0.55f, 0.75f), 0.18f + 0.14f * rng.Unit());
		}
		a.face.hairColor = a.palette[size_t(PaletteRole::Hair)].color;
		a.rig.proportions.shoulderWidth *= 0.94f + rng.Unit() * 0.12f;
		a.rig.proportions.legLength *= 0.94f + rng.Unit() * 0.12f;
		a.face.eyeSize = 0.9f + rng.Unit() * 0.3f;
		for (Slot slot : {Slot::Torso, Slot::Neck, Slot::Belt, Slot::Hands, Slot::Legs, Slot::Feet}) {
			if (slot != Slot::Torso && rng.Int(0, 1))
				continue;
			std::vector<const PartDef *> fit;
			for (const PartDef &part : PartCatalog())
				if (part.slot == slot)
					fit.push_back(&part);
			TogglePart(a, rng.Pick(fit)->id);
		}
		Sanitize(a);
		return a;
	}
	ApplyTemplate(a, tpl);
	a.rig.gender = gender;
	a.rig.proportions.globalScale = std::clamp(rng.Unit() * 0.3f + 0.85f, 0.75f, 1.2f);
	a.rig.proportions.shoulderWidth = 0.85f + rng.Unit() * 0.35f;
	a.rig.proportions.waist = 0.8f + rng.Unit() * 0.3f;
	a.rig.proportions.torsoDepth = 0.85f + rng.Unit() * 0.3f;
	a.rig.proportions.torsoLength = 0.9f + rng.Unit() * 0.2f;
	a.rig.proportions.headScale = 0.9f + rng.Unit() * 0.2f;
	a.rig.proportions.legLength = 0.85f + rng.Unit() * 0.3f;
	a.rig.proportions.armLength = 0.85f + rng.Unit() * 0.25f;
	a.rig.proportions.armThickness = 0.85f + rng.Unit() * 0.25f;
	a.rig.jointStyle = rng.Int(0, 4) ? JointStyle::Sculpted : JointStyle(rng.Int(0, int(JointStyle::Count) - 1));
	a.rig.floatingLimbs = a.rig.jointStyle == JointStyle::Floating || (rng.Int(0, 6) == 0);
	a.rig.symmetry.mirrorX = rng.Int(0, 4) != 0;
	a.rig.symmetry.mirrorY = rng.Int(0, 6) == 0;
	a.rig.symmetry.mirrorZ = rng.Int(0, 8) == 0;
	a.rig.symmetry.asymmetric = rng.Int(0, 2) == 0;

	// Palette : preset du thème ou harmonie chromatique générée.
	std::string preset = th == "cyber" ? "cyber" : th == "medieval" ? "medieval" : th == "pastel" ? "pastel" : th == "mono" ? "mono"
								  : th == "creature" ? (rng.Int(0, 1) ? "nature" : "fire") : "";
	if (preset.empty()) {
		const std::vector<PalettePreset> &ps = PalettePresets();
		preset = ps[size_t(rng.Int(0, int(ps.size()) - 1))].id;
	}
	ApplyPalettePreset(a, preset);
	if (th != "mono" && th != "gameboy" && rng.Int(0, 2) == 0) {
		// Harmonie : teinte décalée (analogue ou complémentaire) pour l'accent.
		const float baseH = rng.Unit();
		const float accentH = baseH + (rng.Int(0, 1) ? 0.08f : 0.5f);
		a.palette[size_t(PaletteRole::Primary)].color = HsvColor(baseH, 0.35f + rng.Unit() * 0.3f, 0.3f + rng.Unit() * 0.25f);
		a.palette[size_t(PaletteRole::Accent)].color = HsvColor(accentH, 0.65f + rng.Unit() * 0.3f, 0.95f);
		a.palette[size_t(PaletteRole::Secondary)].color =
			HsvColor(baseH + 0.04f, 0.25f + rng.Unit() * 0.25f, 0.55f + rng.Unit() * 0.2f);
		a.palette[size_t(PaletteRole::Glow)].color = HsvColor(accentH + 0.12f, 0.85f, 1.f);
	}
	if (rng.Int(0, 2) == 0) {
		PatternType pat = PatternType(rng.Int(1, int(PatternType::Count) - 1));
		a.palette[size_t(PaletteRole::Secondary)].pattern = pat;
	}
	if (rng.Int(0, 3) == 0)
		a.palette[size_t(PaletteRole::Primary)].pattern = PatternType(rng.Int(1, int(PatternType::Count) - 1));

	// Visage.
	a.face = Face{};
	static constexpr std::array kHeads{HeadShape::Cube, HeadShape::Cube, HeadShape::Round, HeadShape::Long, HeadShape::Spherical, HeadShape::Triangular, HeadShape::Circular};
	a.face.headShape = kHeads[size_t(rng.Int(0, int(kHeads.size()) - 1))];
	if (th == "cyber" && rng.Int(0, 1))
		a.face.headShape = HeadShape::Crt;
	a.face.eyeShape = rng.Int(0, 2) ? EyeShape::Natural : EyeShape(rng.Int(0, int(EyeShape::Count) - 1));
	a.face.eyeSize = 0.85f + rng.Unit() * 0.35f;
	a.face.eyeSpacing = 0.9f + rng.Unit() * 0.2f;
	a.face.eyeTracking = true;
	a.face.eyeEmission = rng.Unit() > 0.5f ? 0.8f + rng.Unit() * 1.2f : 0.f;
	a.face.irisColor = a.palette[size_t(PaletteRole::Eyes)].color;
	a.face.mouth = MouthShape(rng.Int(1, int(MouthShape::Count) - 1));
	a.face.nose = NoseShape(rng.Int(0, int(NoseShape::Bridge)));
	a.face.brow = BrowShape(rng.Int(0, int(BrowShape::Count) - 1));
	a.face.ears = EarShape(rng.Int(0, int(EarShape::Count) - 1));
	a.face.hair = HairStyle(rng.Int(0, int(HairStyle::Count) - 1));
	a.face.hairColor = a.palette[size_t(PaletteRole::Hair)].color;
	if (a.face.hair == HairStyle::Long)
		a.face.hairLength = 0.7f + rng.Unit() * 0.5f;
	a.face.beard = rng.Unit() > 0.7f ? BeardStyle(rng.Int(1, int(BeardStyle::Count) - 1)) : BeardStyle::None;
	a.face.mustache = rng.Unit() > 0.8f ? MustacheStyle(rng.Int(1, int(MustacheStyle::Count) - 1)) : MustacheStyle::None;
	a.face.scar = rng.Int(0, 5) == 0;
	a.face.makeup = rng.Int(0, 4) == 0;
	a.face.warPaint = th == "creature" || rng.Int(0, 6) == 0;
	a.face.blush = rng.Int(0, 4) == 0;
	a.face.defaultExpression = Expression::Neutral;

	// Tenue : 2 à 5 pièces avec contraintes de thème.
	std::vector<const PartDef *> candidates;
	for (const PartDef &p : PartCatalog()) {
		bool ok = true;
		if (th == "cyber" && std::ranges::find(p.tags, "cyber") == p.tags.end() && std::ranges::find(p.tags, "neon") == p.tags.end() &&
			std::ranges::find(p.tags, "tech") == p.tags.end() && !p.tags.empty() && p.slot != Slot::Underlay)
			ok = rng.Int(0, 5) == 0; // quelques pièces hors thème
		if (th == "medieval" && std::ranges::find(p.tags, "medieval") == p.tags.end() && std::ranges::find(p.tags, "knight") == p.tags.end() &&
			std::ranges::find(p.tags, "royal") == p.tags.end() && !p.tags.empty() && p.slot != Slot::Underlay)
			ok = rng.Int(0, 5) == 0;
		if (th == "pastel" && (p.slot == Slot::Back && rng.Int(0, 1)))
			ok = false;
		if (ok)
			candidates.push_back(&p);
	}
	// Une couche par slot prioritaire, sauf underlay + torse.
	std::vector<Slot> chosenSlots;
	const int want = 3 + rng.Int(0, 2);
	for (int i = 0; i < 40 && int(a.layers.size()) < want && !candidates.empty(); ++i) {
		const PartDef *p = candidates[size_t(rng.Int(0, int(candidates.size()) - 1))];
		if (p->slot == Slot::Underlay && FindLayer(a, p->id))
			continue;
		if (std::ranges::find(chosenSlots, p->slot) != chosenSlots.end())
			continue;
		if (FindLayer(a, p->id))
			continue;
		TogglePart(a, p->id);
		chosenSlots.push_back(p->slot);
	}
	// Toujours un vêtement de torse pour éviter un avatar nu.
	bool hasTorso = false;
	for (const AvatarLayer &l : a.layers)
		hasTorso = hasTorso || l.slot == Slot::Torso;
	if (!hasTorso) {
		std::vector<const PartDef *> torso;
		for (const PartDef &p : PartCatalog())
			if (p.slot == Slot::Torso && (th != "cyber" || std::ranges::find(p.tags, "cyber") != p.tags.end() ||
										  std::ranges::find(p.tags, "tech") != p.tags.end()))
				torso.push_back(&p);
		if (!torso.empty())
			TogglePart(a, torso[size_t(rng.Int(0, int(torso.size()) - 1))]->id);
	}
	// Accessoires de silhouette.
	const std::vector<Appendix> appendices = DefaultAppendixSet();
	if (rng.Int(0, 2) == 0) {
		const Appendix &ap = appendices[size_t(rng.Int(0, int(appendices.size()) - 1))];
		Appendix x = ap;
		x.size = 0.8f + rng.Unit() * 0.5f;
		x.length = 0.8f + rng.Unit() * 0.6f;
		x.variant = rng.Pick(AppendixVariants(x.type));
		x.deployable = (x.type == AppendixType::Wings) && rng.Int(0, 1) == 0;
		a.appendices.push_back(x);
	}
	if (rng.Int(0, 1) == 0) {
		const SocketDef &s = SocketCatalog()[size_t(rng.Int(0, int(SocketCatalog().size()) - 1))];
		ToggleSocket(a, s.id);
	}
	a.layers.resize(std::min<size_t>(a.layers.size(), size_t(a.budgets.maxLayers)));
	a.appendices.resize(std::min<size_t>(a.appendices.size(), size_t(a.budgets.maxAppendices)));
	// Effets discrets.
	a.fx.outline = rng.Int(0, 3) == 0;
	a.fx.celShading = rng.Int(0, 2) == 0;
	a.fx.dithering = rng.Int(0, 4) == 0;
	a.fx.wear = rng.Int(0, 3) == 0 ? rng.Unit() * 0.5f : 0.f;
	a.fx.mud = rng.Int(0, 5) == 0;
	a.fx.snow = rng.Int(0, 5) == 0;
	a.fx.dust = rng.Int(0, 5) == 0;
	Sanitize(a);
	return a;
}

std::optional<Appearance> RandomAppearance(uint64_t seed, std::string_view theme) {
	Appearance base = DefaultAppearance();
	return RandomizeAppearance(base, seed, theme);
}

// ══════════════════════════════════════════════════════════════════════════
// JSON, partage, fichiers
// ══════════════════════════════════════════════════════════════════════════

std::string ColorToHex(sdl3::Color c) { return HexOf(c); }

std::optional<sdl3::Color> ParseHexColor(std::string_view text) {
	if (text.empty())
		return std::nullopt;
	if (text.front() == '#')
		text.remove_prefix(1);
	if (text.size() == 3) {
		const int r = HexDigit(text[0]), g = HexDigit(text[1]), b = HexDigit(text[2]);
		if (r < 0 || g < 0 || b < 0)
			return std::nullopt;
		return sdl3::Rgba(uint8_t(r * 17), uint8_t(g * 17), uint8_t(b * 17), 255);
	}
	if (text.size() == 6 || text.size() == 8) {
		int d[8];
		for (size_t i = 0; i < text.size(); ++i) {
			d[i] = HexDigit(text[i]);
			if (d[i] < 0)
				return std::nullopt;
		}
		return sdl3::Rgba(uint8_t(d[0] * 16 + d[1]), uint8_t(d[2] * 16 + d[3]), uint8_t(d[4] * 16 + d[5]),
						  text.size() == 8 ? uint8_t(d[6] * 16 + d[7]) : uint8_t(255));
	}
	return std::nullopt;
}

// ══════════════════════════════════════════════════════════════════════════
// Description des champs : une seule liste sert à écrire, lire et borner
// ══════════════════════════════════════════════════════════════════════════

namespace {

constexpr size_t kMaxText = 40;

/// Coupe un texte à `max` octets sans casser un caractère UTF-8 et retire les caractères de contrôle.
void TrimText(std::string &s, size_t max) {
	std::erase_if(s, [](char c) { return uint8_t(c) < 32 || uint8_t(c) == 127; });
	if (s.size() <= max)
		return;
	size_t end = max;
	while (end > 0 && (uint8_t(s[end]) & 0xC0) == 0x80)
		--end;
	s.resize(end);
}

using math::F32Parameter;
using math::I32Parameter;

struct Writer {
	static constexpr bool kReads = false;
	NodePtr n = Node::MakeObject();
	void F(const char *k, float &v, const F32Parameter &) { n->Set(k, Node::MakeFloat(std::round(double(v) * 1000.) / 1000.)); }
	void I(const char *k, int &v, const I32Parameter &) { I(k, v, 0, 0); }
	void I(const char *k, int &v, int, int) { n->Set(k, Node::MakeInt(v)); }
	void B(const char *k, bool &v) { n->Set(k, Node::MakeBool(v)); }
	void S(const char *k, std::string &v, size_t = kMaxText) { n->Set(k, Node::MakeString(v)); }
	void Role(const char *k, std::string &v) { S(k, v); }
	void C(const char *k, sdl3::Color &v) { n->Set(k, Node::MakeString(HexOf(v))); }
	template <typename T> void E(const char *k, T &v, const char *(*id)(T) noexcept) { n->Set(k, Node::MakeString(id(v))); }
	void V3(const char *k, std::array<float, 3> &v, const F32Parameter &) {
		NodePtr arr = Node::MakeArray();
		for (float f : v)
			arr->Push(Node::MakeFloat(std::round(double(f) * 1000.) / 1000.));
		n->Set(k, arr);
	}
	template <typename Fn> void Obj(const char *k, Fn &&fn) {
		Writer w;
		fn(w);
		n->Set(k, w.n);
	}
	template <typename T, typename Fn> void Arr(const char *k, std::vector<T> &items, size_t, Fn &&fn) {
		NodePtr arr = Node::MakeArray();
		for (T &t : items) {
			Writer w;
			fn(w, t);
			arr->Push(w.n);
		}
		n->Set(k, arr);
	}
	void Strings(const char *k, std::vector<std::string> &v, size_t, size_t) {
		NodePtr arr = Node::MakeArray();
		for (const std::string &s : v)
			arr->Push(Node::MakeString(s));
		n->Set(k, arr);
	}
};

/// Lecture tolérante : un champ absent ou illisible garde la valeur en place.
struct Reader {
	static constexpr bool kReads = true;
	NodePtr n;
	[[nodiscard]] NodePtr At(const char *k) const { return n && n->IsObject() ? n->Get(k) : nullptr; }
	void F(const char *k, float &v, const F32Parameter &p) {
		if (const NodePtr f = At(k); f && f->IsNumber())
			v = p.WithDefault(v).Clamp(f->AsFloat(v));
	}
	void I(const char *k, int &v, const I32Parameter &p) { I(k, v, p.min, p.max); }
	void I(const char *k, int &v, int lo, int hi) {
		if (const NodePtr f = At(k); f && f->IsNumber())
			v = int(std::clamp<int64_t>(f->AsInt(v), lo, hi));
	}
	void B(const char *k, bool &v) {
		if (const NodePtr f = At(k))
			v = f->AsBool(v);
	}
	void S(const char *k, std::string &v, size_t max = kMaxText) {
		if (const NodePtr f = At(k); f && f->IsString()) {
			v = std::string(f->AsString());
			TrimText(v, max);
		}
	}
	void Role(const char *k, std::string &v) { S(k, v); }
	void C(const char *k, sdl3::Color &v) {
		if (const NodePtr f = At(k); f && f->IsString())
			if (const auto c = ParseHexColor(std::string_view(std::string(f->AsString()))))
				v = *c;
	}
	template <typename T> void E(const char *k, T &v, const char *(*id)(T) noexcept) {
		const NodePtr f = At(k);
		if (!f || !f->IsString())
			return;
		const std::string s(f->AsString());
		for (uint8_t i = 0; i < uint8_t(T::Count); ++i)
			if (s == id(T(i)))
				v = T(i);
	}
	void V3(const char *k, std::array<float, 3> &v, const F32Parameter &p) {
		if (const NodePtr f = At(k); f && f->IsArray())
			for (size_t i = 0; i < 3 && i < f->Size(); ++i)
				v[i] = p.WithDefault(v[i]).Clamp(f->At(i)->AsFloat(v[i]));
	}
	template <typename Fn> void Obj(const char *k, Fn &&fn) {
		if (const NodePtr f = At(k); f && f->IsObject()) {
			Reader r{f};
			fn(r);
		}
	}
	template <typename T, typename Fn> void Arr(const char *k, std::vector<T> &items, size_t max, Fn &&fn) {
		const NodePtr f = At(k);
		if (!f || !f->IsArray())
			return;
		items.clear();
		for (const NodePtr &e : f->AsArray()) {
			if (items.size() >= max)
				break;
			Reader r{e};
			fn(r, items.emplace_back());
		}
	}
	void Strings(const char *k, std::vector<std::string> &v, size_t maxCount, size_t maxText) {
		const NodePtr f = At(k);
		if (!f || !f->IsArray())
			return;
		v.clear();
		for (const NodePtr &e : f->AsArray())
			if (e->IsString() && v.size() < maxCount) {
				v.emplace_back(e->AsString());
				TrimText(v.back(), maxText);
			}
	}
};

/// Ramène chaque champ dans ses bornes, d'où qu'il vienne.
struct Clamper {
	static constexpr bool kReads = false;
	void F(const char *, float &v, const F32Parameter &p) { v = p.Clamp(v); }
	void I(const char *, int &v, const I32Parameter &p) { v = p.Clamp(v); }
	void I(const char *, int &v, int lo, int hi) { v = std::clamp(v, lo, hi); }
	void B(const char *, bool &) {}
	void S(const char *, std::string &v, size_t max = kMaxText) { TrimText(v, max); }
	void Role(const char *, std::string &v) {
		if (!v.empty() && !ParsePaletteRole(v))
			v = "primary";
	}
	void C(const char *, sdl3::Color &v) { v.a = 255; }
	template <typename T> void E(const char *, T &v, const char *(*)(T) noexcept) {
		if (uint8_t(v) >= uint8_t(T::Count))
			v = T(0);
	}
	void V3(const char *, std::array<float, 3> &v, const F32Parameter &p) {
		for (float &f : v)
			f = p.Clamp(f);
	}
	template <typename Fn> void Obj(const char *, Fn &&fn) { fn(*this); }
	template <typename T, typename Fn> void Arr(const char *, std::vector<T> &items, size_t max, Fn &&fn) {
		if (items.size() > max)
			items.resize(max);
		for (T &t : items)
			fn(*this, t);
	}
	void Strings(const char *, std::vector<std::string> &v, size_t maxCount, size_t maxText) {
		if (v.size() > maxCount)
			v.resize(maxCount);
		for (std::string &s : v)
			TrimText(s, maxText);
	}
};

/// Empreinte des champs visibles, sans allocation : l'aperçu la recalcule à chaque image.
struct Hasher {
	static constexpr bool kReads = false;
	uint64_t h = 0x9E3779B97F4A7C15ull;
	void Add(uint64_t v) {
		h = (h ^ v) * 0xD6E8FEB86659FD93ull;
		h ^= h >> 32;
	}
	void Text(std::string_view s) { Add(core::HashString(s) ^ s.size()); }
	void F(const char *, float &v, const F32Parameter &) { Add(uint64_t(int64_t(std::lround(v * 1000.f)))); }
	void I(const char *, int &v, const I32Parameter &) { Add(uint64_t(v)); }
	void I(const char *, int &v, int, int) { Add(uint64_t(v)); }
	void B(const char *, bool &v) { Add(v ? 1 : 2); }
	void S(const char *k, std::string &v, size_t = 0) {
		if (const std::string_view key = k; key != "name" && key != "avatarId" && key != "baseSkin")
			Text(v);
	}
	void Role(const char *, std::string &v) { Text(v); }
	void C(const char *, sdl3::Color &v) { Add(uint64_t(v.r) | uint64_t(v.g) << 8 | uint64_t(v.b) << 16); }
	template <typename T> void E(const char *, T &v, const char *(*)(T) noexcept) { Add(uint64_t(v)); }
	void V3(const char *k, std::array<float, 3> &v, const F32Parameter &p) {
		for (float &f : v)
			F(k, f, p);
	}
	template <typename Fn> void Obj(const char *, Fn &&fn) { fn(*this); }
	template <typename T, typename Fn> void Arr(const char *, std::vector<T> &items, size_t, Fn &&fn) {
		Add(items.size());
		for (T &t : items)
			fn(*this, t);
	}
	void Strings(const char *, std::vector<std::string> &, size_t, size_t) {}
};

template <typename V> void VisitOrnaments(V &v, const char *key, std::vector<Ornament> &list) {
	v.Arr(key, list, kMaxOrnaments, [](auto &o, Ornament &x) {
		o.E("shape", x.shape, OrnamentShapeId);
		o.E("side", x.side, OrnamentSideId);
		o.F("at", x.at, parameters::ornament::kAt);
		o.F("size", x.size, parameters::ornament::kSize);
		o.Role("role", x.role);
		o.B("ownColor", x.ownColor);
		o.C("color", x.color);
	});
}

template <typename V> void VisitFace(V &v, Face &f) {
	v.E("headShape", f.headShape, HeadShapeId);
	v.E("eyeShape", f.eyeShape, EyeShapeId);
	v.F("eyeSize", f.eyeSize, parameters::face::kEyeSize);
	v.F("eyeSpacing", f.eyeSpacing, parameters::face::kEyeSpacing);
	v.F("eyeHeight", f.eyeHeight, parameters::face::kEyeHeight);
	v.F("eyeTilt", f.eyeTilt, parameters::face::kEyeTilt);
	v.B("eyeTracking", f.eyeTracking);
	v.B("autoBlink", f.autoBlink);
	v.B("pupilDilation", f.pupilDilation);
	v.F("blinkIntervalSec", f.blinkMin, parameters::face::kBlinkMin);
	v.F("blinkMin", f.blinkMin, parameters::face::kBlinkMin);
	v.F("blinkMax", f.blinkMax, parameters::face::kBlinkMax);
	v.F("eyeEmission", f.eyeEmission, parameters::face::kEyeEmission);
	v.C("irisColor", f.irisColor);
	v.B("heterochromia", f.heterochromia);
	v.Obj("overrides", [&](auto &o) {
		o.C("eyeRightColor", f.irisColor);
		o.C("eyeLeftColor", f.irisLeftColor);
	});
	v.C("scleraColor", f.scleraColor);
	v.E("mouth", f.mouth, MouthShapeId);
	v.F("mouthScale", f.mouthScale, parameters::face::kMouthScale);
	v.F("mouthOffsetX", f.mouthOffsetX, parameters::face::kMouthOffsetX);
	v.F("mouthOffsetY", f.mouthOffsetY, parameters::face::kMouthOffsetY);
	v.F("mouthTilt", f.mouthTilt, parameters::face::kMouthTilt);
	v.C("mouthColor", f.mouthColor);
	v.E("nose", f.nose, NoseShapeId);
	v.F("noseScale", f.noseScale, parameters::face::kNoseScale);
	v.F("noseOffsetY", f.noseOffsetY, parameters::face::kNoseOffsetY);
	v.E("brow", f.brow, BrowShapeId);
	v.F("browTilt", f.browTilt, parameters::face::kBrowTilt);
	v.E("ears", f.ears, EarShapeId);
	v.F("earScale", f.earScale, parameters::face::kEarScale);
	v.V3("earOffset", f.earOffset, parameters::face::kEarOffset);
	v.V3("earRotation", f.earRotation, parameters::kTilt);
	v.B("earOwnColor", f.earOwnColor);
	v.C("earColor", f.earColor);
	VisitOrnaments(v, "earOrnaments", f.earOrnaments);
	v.E("defaultExpression", f.defaultExpression, ExpressionId);
	v.E("hair", f.hair, HairStyleId);
	v.F("hairLength", f.hairLength, parameters::face::kHairLength);
	v.B("hairPhysics", f.hairPhysics);
	v.C("hairColor", f.hairColor);
	v.E("beard", f.beard, BeardStyleId);
	v.E("mustache", f.mustache, MustacheStyleId);
	v.B("scar", f.scar);
	v.C("scarColor", f.scarColor);
	v.B("makeup", f.makeup);
	v.C("makeupColor", f.makeupColor);
	v.B("warPaint", f.warPaint);
	v.C("warPaintColor", f.warPaintColor);
	v.B("blush", f.blush);
	v.C("blushColor", f.blushColor);
	v.B("whiskers", f.whiskers);
}

template <typename V> void VisitRig(V &v, Rig &r) {
	v.E("template", r.baseTemplate, TemplateId);
	v.E("gender", r.gender, GenderId);
	v.E("bodyPlan", r.bodyPlan, BodyPlanId);
	v.E("jointStyle", r.jointStyle, JointStyleId);
	v.B("floatingLimbs", r.floatingLimbs);
	v.Obj("symmetry", [&](auto &o) {
		o.B("x", r.symmetry.mirrorX);
		o.B("y", r.symmetry.mirrorY);
		o.B("z", r.symmetry.mirrorZ);
		o.B("asymmetric", r.symmetry.asymmetric);
	});
	v.Obj("proportions", [&](auto &o) {
		Proportions &p = r.proportions;
		o.F("globalScale", p.globalScale, parameters::body::kGlobalScale);
		o.F("shoulderWidth", p.shoulderWidth, parameters::body::kShoulderWidth);
		o.F("waist", p.waist, parameters::body::kWaist);
		o.F("torsoDepth", p.torsoDepth, parameters::body::kTorsoDepth);
		o.F("torsoLength", p.torsoLength, parameters::body::kTorsoLength);
		o.F("headScale", p.headScale, parameters::body::kHeadScale);
		o.F("legLength", p.legLength, parameters::body::kLegLength);
		o.F("armLength", p.armLength, parameters::body::kArmLength);
		o.F("armThickness", p.armThickness, parameters::body::kArmThickness);
		o.F("bust", p.bust, parameters::body::kBust);
	});
	v.Obj("lower", [&](auto &o) {
		LowerBody &l = r.lower;
		o.F("width", l.width, parameters::body::kLowerWidth);
		o.F("length", l.length, parameters::body::kLowerLength);
		o.F("spread", l.spread, parameters::body::kLowerSpread);
		o.I("limbs", l.limbs, parameters::body::kLowerLimbs);
		o.Role("colorRole", l.colorRole);
		o.Role("accentRole", l.accentRole);
		o.B("ownColors", l.ownColors);
		o.C("color", l.color);
		o.C("accentColor", l.accentColor);
		VisitOrnaments(o, "ornaments", l.ornaments);
	});
	v.Obj("limbRoles", [&](auto &o) {
		static constexpr const char *kLimbs[4] = {"armRight", "armLeft", "legRight", "legLeft"};
		for (size_t i = 0; i < 4; ++i)
			o.Role(kLimbs[i], r.limbRoles[i]);
	});
}

template <typename V> void VisitLayer(V &v, AvatarLayer &l) {
	v.E("slot", l.slot, SlotId);
	v.I("priority", l.priority, parameters::layer::kPriority);
	v.E("mode", l.mode, LayerModeId);
	v.F("shellOffset", l.shellOffset, parameters::layer::kShellOffset);
	v.B("visible", l.visible);
	if constexpr (V::kReads) { // première version du format
		v.B("hideBodyVoxels", l.hideBodyVoxels);
		v.S("id", l.partId);
	}
	v.Obj("masks", [&](auto &o) { o.B("hideBodyVoxels", l.hideBodyVoxels); });
	v.Obj("source", [&](auto &o) {
		std::string type = "part";
		o.S("type", type);
		o.S("id", l.partId);
	});
	v.Obj("colorRefs", [&](auto &o) {
		o.Role("main", l.mainRole);
		o.Role("accent", l.accentRole);
	});
	v.Obj("physics", [&](auto &o) {
		std::string type = "verlet";
		o.S("type", type);
		o.B("enabled", l.physics);
		o.F("stiffness", l.stiffness, parameters::layer::kStiffness);
		o.F("damping", l.damping, parameters::layer::kDamping);
	});
}

template <typename V> void VisitAppearance(V &v, Appearance &a, const BudgetLimits &limits) {
	v.I("schemaVersion", a.schemaVersion, Appearance::kSchemaVersion, Appearance::kSchemaVersion);
	v.S("avatarId", a.avatarId, 64);
	v.S("name", a.name);
	v.S("baseSkin", a.baseSkin, 160);
	v.B("wearSkin", a.wearSkin);
	v.B("skinFace", a.skinFace);
	v.E("species", a.species, SpeciesId);
	v.Obj("meta", [&](auto &o) {
		o.S("name", a.name);
		o.F("worldVoxelScale", a.fx.worldVoxelScale, parameters::surface::kWorldVoxelScale);
		o.I("subVoxelResolution", a.fx.subVoxelResolution, parameters::surface::kSubVoxelResolution);
		o.Strings("tags", a.tags, 12, 24);
	});
	v.Obj("rig", [&](auto &o) { VisitRig(o, a.rig); });
	v.Obj("palette", [&](auto &o) {
		for (size_t i = 0; i < kPaletteRoles; ++i)
			o.Obj(PaletteRoleId(PaletteRole(i)), [&](auto &e) {
				PaletteEntry &p = a.palette[i];
				e.C("hex", p.color);
				e.E("mat", p.material, MaterialId);
				e.F("roughness", p.roughness, parameters::surface::kRoughness);
				e.F("emission", p.emission, parameters::surface::kEmission);
				e.E("pattern", p.pattern, PatternId);
			});
	});
	v.Obj("face", [&](auto &o) { VisitFace(o, a.face); });
	v.Arr("layers", a.layers, size_t(limits.maxLayers), [](auto &o, AvatarLayer &l) { VisitLayer(o, l); });
	v.Arr("appendices", a.appendices, size_t(limits.maxAppendices), [](auto &o, Appendix &ap) {
		o.E("type", ap.type, AppendixId);
		o.S("variant", ap.variant, 24);
		o.I("count", ap.count, 1, AppendixCounts(ap.type).second);
		o.F("size", ap.size, parameters::appendix::kSize);
		o.F("length", ap.length, parameters::appendix::kLength);
		o.F("spread", ap.spread, parameters::appendix::kSpread);
		o.B("deployable", ap.deployable);
		o.B("physics", ap.physics);
		o.Role("colorRole", ap.colorRole);
		o.Role("accentRole", ap.accentRole);
		o.V3("offset", ap.offset, parameters::appendix::kOffset);
		o.V3("rotation", ap.rotation, parameters::kTilt);
		o.B("ownColors", ap.ownColors);
		o.C("color", ap.color);
		o.C("accentColor", ap.accentColor);
		VisitOrnaments(o, "ornaments", ap.ornaments);
	});
	v.Arr("shapes", a.shapes, size_t(limits.maxShapes), [](auto &o, ShapePiece &s) {
		o.E("kind", s.kind, ShapeKindId);
		o.E("anchor", s.anchor, BodyAnchorId);
		o.V3("offset", s.offset, parameters::shape::kOffset);
		o.V3("size", s.size, parameters::shape::kSize);
		o.V3("rotation", s.rotation, parameters::kTilt);
		o.Role("role", s.role);
		o.B("mirror", s.mirror);
		o.B("visible", s.visible);
	});
	v.Arr("sockets", a.sockets, 12, [](auto &o, SocketAttachment &s) {
		o.S("id", s.id);
		o.S("socket", s.socket);
		o.S("shape", s.shape);
		o.Role("role", s.role);
		o.B("visible", s.visible);
	});
	v.Obj("fx", [&](auto &o) {
		o.B("dithering", a.fx.dithering);
		o.B("outline", a.fx.outline);
		o.B("celShading", a.fx.celShading);
		o.F("wear", a.fx.wear, parameters::surface::kWear);
		o.B("mud", a.fx.mud);
		o.B("dust", a.fx.dust);
		o.B("snow", a.fx.snow);
		o.B("dynamicDirt", a.fx.dynamicDirt);
	});
}

constexpr size_t kMaxCustomLayers = parameters::avatarLimits::kCustomLayers;

} // namespace

void Sanitize(Appearance &a, const BudgetLimits &limits) {
	std::erase_if(a.layers, [](const AvatarLayer &l) { return !FindPart(l.partId); });
	std::erase_if(a.sockets, [](const SocketAttachment &s) { return !FindSocket(s.id); });
	Clamper c;
	VisitAppearance(c, a, limits);
	if (a.face.blinkMax < a.face.blinkMin)
		std::swap(a.face.blinkMin, a.face.blinkMax);
	for (AvatarLayer &l : a.layers)
		l.slot = FindPart(l.partId)->slot;
	for (Appendix &ap : a.appendices) {
		const std::vector<std::string> variants = AppendixVariants(ap.type);
		if (std::ranges::find(variants, ap.variant) == variants.end())
			ap.variant = DefaultAppendixVariant(ap.type);
	}
	for (SocketAttachment &s : a.sockets) { // la forme et le point d'attache viennent du catalogue
		const SocketDef *def = FindSocket(s.id);
		s.socket = def->socket;
		s.shape = def->shape;
	}
	if (a.customLayers.size() > kMaxCustomLayers)
		a.customLayers.resize(kMaxCustomLayers);
	int left = limits.maxActiveVoxels;
	for (CustomVoxelLayer &l : a.customLayers) {
		TrimText(l.name, kMaxText);
		CustomVoxelGrid &g = l.grid;
		g.EnsureSize();
		g.subVoxel = g.subVoxel >= 4 ? 4 : g.subVoxel >= 2 ? 2 : 1;
		if (uint8_t(g.anchor) >= uint8_t(BodyAnchor::Count))
			g.anchor = BodyAnchor::Head;
		c.V3("offset", g.offset, parameters::voxels::kOffset);
		for (Voxel &v : g.voxels) {
			if (v.Empty())
				continue;
			if (--left < 0)
				v = Voxel{};
			else if (v.material >= uint8_t(MaterialType::Count))
				v.material = 0;
		}
	}
	SanitizePieces(a);
	SanitizeClips(a);
	a.budgets = limits; // les plafonds ne viennent jamais d'un fichier
	a.fx.liveMud = std::min<uint8_t>(a.fx.liveMud, 3);
	a.fx.liveDust = std::min<uint8_t>(a.fx.liveDust, 3);
	a.fx.liveSnow = std::min<uint8_t>(a.fx.liveSnow, 3);
	FitToWorld(a);
}

uint64_t ContentHash(const Appearance &a) {
	return AppearanceHash(a) ^ (a.clips.empty() && a.sounds.empty() ? 0ull : ClipsHash(a));
}

uint64_t AppearanceHash(const Appearance &a) {
	Hasher v;
	VisitAppearance(v, const_cast<Appearance &>(a), BudgetLimits{}); // `Hasher` ne modifie rien
	if (a.wearSkin)
		v.Text(a.baseSkin);
	for (const CustomVoxelLayer &l : a.customLayers) {
		const CustomVoxelGrid &g = l.grid;
		v.Add(uint64_t(g.anchor) | uint64_t(g.sx) << 8 | uint64_t(g.sy) << 16 | uint64_t(g.sz) << 24 | uint64_t(g.subVoxel) << 32 | uint64_t(l.visible) << 40 | uint64_t(l.hideBody) << 41);
		for (float f : g.offset)
			v.F("", f, parameters::kUnit);
		size_t empty = 0;
		for (const Voxel &x : g.voxels) {
			if (x.Empty()) {
				++empty;
				continue;
			}
			v.Add(uint64_t(x.r) | uint64_t(x.g) << 8 | uint64_t(x.b) << 16 | uint64_t(x.material) << 24 | uint64_t(empty) << 32);
			empty = 0;
		}
	}
	if (!a.pieces.empty()) {
		v.Add(PiecesHash(a));
	}
	for (const PaletteEntry &e : a.gear)
		v.Add(uint64_t(e.color.r) | uint64_t(e.color.g) << 8 | uint64_t(e.color.b) << 16 | uint64_t(e.material) << 24);
	v.Add(uint64_t(a.fx.liveMud) | uint64_t(a.fx.liveDust) << 8 | uint64_t(a.fx.liveSnow) << 16);
	return v.h;
}

NodePtr ToNode(const Appearance &a) {
	Writer w;
	Appearance copy = a; // l'énumération des champs travaille sur des références modifiables
	VisitAppearance(w, copy, BudgetLimits{1 << 20, 1 << 20, 1 << 20, 1 << 20, 100.f, 1 << 20, 1 << 20});
	NodePtr custom = Node::MakeArray();
	for (const CustomVoxelLayer &cl : a.customLayers) {
		NodePtr n = Node::MakeObject();
		n->Set("name", Node::MakeString(cl.name));
		n->Set("visible", Node::MakeBool(cl.visible));
		n->Set("hideBody", Node::MakeBool(cl.hideBody));
		n->Set("color", Node::MakeString(HexOf(cl.color)));
		n->Set("anchor", Node::MakeString(BodyAnchorId(cl.grid.anchor)));
		n->Set("data", Node::MakeString(EncodeGridRle(cl.grid)));
		custom->Push(n);
	}
	w.n->Set("custom_vox", custom);
	NodePtr pieces = Node::MakeArray(), images = Node::MakeArray();
	for (const MeshPiece &p : a.pieces)
		pieces->Push(PieceToNode(p));
	for (const PieceImage &i : a.images)
		images->Push(ImageToNode(i));
	w.n->Set("pieces", pieces);
	w.n->Set("images", images);
	NodePtr clips = Node::MakeArray(), sounds = Node::MakeArray();
	for (const AvatarClip &c : a.clips)
		clips->Push(ClipToNode(c));
	for (const AvatarSound &s : a.sounds)
		sounds->Push(SoundToNode(s));
	w.n->Set("clips", clips);
	w.n->Set("sounds", sounds);
	NodePtr budgets = Node::MakeObject(); // à titre d'information pour les autres outils
	budgets->Set("maxActiveVoxels", Node::MakeInt(a.budgets.maxActiveVoxels));
	budgets->Set("maxEmitters", Node::MakeInt(a.budgets.maxEmitters));
	w.n->Set("budgets", budgets);
	return w.n;
}

std::optional<Appearance> FromNode(const NodePtr &j) {
	if (!j || !j->IsObject())
		return std::nullopt;
	const BudgetLimits limits;
	Appearance a = DefaultAppearance();
	a.appendices.clear();
	if (const NodePtr l = j->Get("layers"); l && l->IsArray())
		a.layers.clear();
	Reader r{j};
	VisitAppearance(r, a, limits);
	if (Int(j, "schemaVersion", 1) < 2) { // le corps en boîtes et l'œil en pixels étaient les valeurs de départ
		if (a.rig.jointStyle != JointStyle::Floating)
			a.rig.jointStyle = JointStyle::Sculpted;
		if (a.face.eyeShape == EyeShape::Pixel)
			a.face.eyeShape = EyeShape::Natural;
	}
	if (const NodePtr face = j->Get("face"); face && face->IsObject() && !face->Get("heterochromia"))
		if (const NodePtr o = face->Get("overrides"); o && o->IsObject()) // format d'échange : une couleur par œil
			a.face.heterochromia = Str(o, "eyeLeftColor", "") != Str(o, "eyeRightColor", "");
	if (const NodePtr arr = j->Get("custom_vox"); arr && arr->IsArray()) {
		a.customLayers.clear();
		for (const NodePtr &n : arr->AsArray()) {
			if (a.customLayers.size() >= kMaxCustomLayers)
				break;
			CustomVoxelLayer cl;
			cl.name = Str(n, "name", "");
			cl.visible = Bool(n, "visible", true);
			cl.hideBody = Bool(n, "hideBody", false);
			if (auto c = ParseHexColor(Str(n, "color", "#00E5FF")))
				cl.color = *c;
			if (const std::string data = Str(n, "data", ""); data.empty() || !DecodeGridRle(data, cl.grid))
				cl.grid.EnsureSize();
			cl.grid.anchor = ParseBodyAnchor(Str(n, "anchor", BodyAnchorId(cl.grid.anchor))).value_or(cl.grid.anchor);
			a.customLayers.push_back(std::move(cl));
		}
	}
	if (const NodePtr arr = j->Get("images"); arr && arr->IsArray())
		for (const NodePtr &n : arr->AsArray())
			if (a.images.size() < PieceLimits{}.images)
				if (auto i = ImageFromNode(n))
					a.images.push_back(std::move(*i));
	if (const NodePtr arr = j->Get("pieces"); arr && arr->IsArray())
		for (const NodePtr &n : arr->AsArray())
			if (a.pieces.size() < PieceLimits{}.pieces)
				if (auto p = PieceFromNode(n))
					a.pieces.push_back(std::move(*p));
	if (const NodePtr arr = j->Get("clips"); arr && arr->IsArray())
		for (const NodePtr &n : arr->AsArray())
			if (a.clips.size() < ClipLimits{}.clips)
				if (auto c = ClipFromNode(n))
					a.clips.push_back(std::move(*c));
	if (const NodePtr arr = j->Get("sounds"); arr && arr->IsArray())
		for (const NodePtr &n : arr->AsArray())
			if (a.sounds.size() < ClipLimits{}.sounds)
				if (auto s = SoundFromNode(n))
					a.sounds.push_back(std::move(*s));
	Sanitize(a, limits);
	return a;
}

std::string ToJsonText(const Appearance &a, bool pretty) {
	return std::string(dataio::WriteJson(ToNode(a), pretty ? 2 : -1).CStr());
}

std::optional<Appearance> FromJsonText(std::string_view text) {
	auto parsed = dataio::ParseJson(StringView(text));
	if (!parsed)
		return std::nullopt;
	return FromNode(parsed.Value());
}

// ── Partage : code compact et image ──────────────────────────────────────────

namespace {
constexpr std::string_view kSharePrefix = "VXA2:", kSharePrefixV1 = "VXA1:";
constexpr size_t kMaxShareJson = 8u << 20; // plafond de décompression : une bombe est refusée
constexpr std::string_view kPngKeyword = "voxelia-avatar";

void PutBe32(std::vector<uint8_t> &b, uint32_t v) {
	for (int s = 24; s >= 0; s -= 8)
		b.push_back(uint8_t(v >> s));
}
uint32_t GetBe32(const std::vector<uint8_t> &b, size_t at) {
	return uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | uint32_t(b[at + 3]);
}
void PutPngChunk(std::vector<uint8_t> &out, std::string_view type, std::span<const uint8_t> data) {
	PutBe32(out, uint32_t(data.size()));
	const size_t start = out.size();
	out.insert(out.end(), type.begin(), type.end());
	out.insert(out.end(), data.begin(), data.end());
	PutBe32(out, archive::Crc32(std::span<const uint8_t>(out).subspan(start)));
}
constexpr std::array<uint8_t, 8> kPngMagic{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
} // namespace

std::string EncodeShareCode(const Appearance &a) {
	const std::string json = ToJsonText(a, false);
	const auto packed = archive::ZlibCompress({reinterpret_cast<const uint8_t *>(json.data()), json.size()}, 9);
	return std::string(kSharePrefix) + dataio::Base64Encode({packed.data(), packed.size()});
}

std::optional<Appearance> DecodeShareCode(std::string_view code) {
	const std::string trimmed = std::string(StringView(code).Trim());
	std::string_view payload = trimmed;
	if (payload.starts_with(kSharePrefix)) {
		const auto bytes = dataio::Base64Decode(payload.substr(kSharePrefix.size()));
		if (!bytes)
			return std::nullopt;
		const auto json = archive::ZlibDecompress(*bytes, kMaxShareJson);
		if (!json)
			return std::nullopt;
		return FromJsonText({reinterpret_cast<const char *>(json.Value().data()), json.Value().size()});
	}
	if (payload.starts_with(kSharePrefixV1))
		payload.remove_prefix(kSharePrefixV1.size());
	const auto bytes = dataio::Base64Decode(payload);
	if (!bytes || bytes->empty())
		return std::nullopt;
	return FromJsonText({reinterpret_cast<const char *>(bytes->data()), bytes->size()});
}

std::vector<uint8_t> data::EncodePng(std::span<const uint8_t> rgba, int width, int height, std::string_view text) {
	if (width <= 0 || height <= 0 || rgba.size() < size_t(width) * size_t(height) * 4)
		return {};
	std::vector<uint8_t> out(kPngMagic.begin(), kPngMagic.end()), chunk;
	PutBe32(chunk, uint32_t(width));
	PutBe32(chunk, uint32_t(height));
	chunk.insert(chunk.end(), {8, 6, 0, 0, 0}); // 8 bits, RGBA
	PutPngChunk(out, "IHDR", chunk);
	if (!text.empty()) {
		chunk.assign(kPngKeyword.begin(), kPngKeyword.end());
		chunk.push_back(0);
		chunk.insert(chunk.end(), text.begin(), text.end());
		PutPngChunk(out, "tEXt", chunk);
	}
	std::vector<uint8_t> raw;
	raw.reserve(size_t(height) * (size_t(width) * 4 + 1));
	for (int y = 0; y < height; ++y) {
		raw.push_back(0); // ligne sans filtre
		const auto row = rgba.subspan(size_t(y) * size_t(width) * 4, size_t(width) * 4);
		raw.insert(raw.end(), row.begin(), row.end());
	}
	const auto packed = archive::ZlibCompress(raw, 6);
	PutPngChunk(out, "IDAT", {packed.data(), packed.size()});
	PutPngChunk(out, "IEND", {});
	return out;
}

bool SaveSharePng(const std::string &path, std::span<const uint8_t> rgba, int width, int height, const Appearance &a) {
	const std::vector<uint8_t> out = data::EncodePng(rgba, width, height, EncodeShareCode(a));
	std::ofstream f(path, std::ios::binary);
	f.write(reinterpret_cast<const char *>(out.data()), std::streamsize(out.size()));
	return !out.empty() && bool(f);
}

std::optional<Appearance> LoadSharePng(const std::string &path) {
	std::ifstream f(path, std::ios::binary);
	const std::vector<uint8_t> b{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
	if (b.size() < 8 || !std::equal(kPngMagic.begin(), kPngMagic.end(), b.begin()))
		return std::nullopt;
	for (size_t at = 8; at + 12 <= b.size();) {
		const size_t size = GetBe32(b, at);
		if (size > b.size() - at - 12)
			return std::nullopt;
		const std::string_view type(reinterpret_cast<const char *>(b.data() + at + 4), 4), data(reinterpret_cast<const char *>(b.data() + at + 8), size);
		if (type == "tEXt" && data.starts_with(kPngKeyword) && data.size() > kPngKeyword.size() + 1)
			return DecodeShareCode(data.substr(kPngKeyword.size() + 1));
		at += size + 12;
	}
	return std::nullopt;
}

// ══════════════════════════════════════════════════════════════════════════
// Garde-robe et persistance
// ══════════════════════════════════════════════════════════════════════════

void EnsureDefaultLibrary(Library &lib) {
	if (lib.outfits.empty()) {
		auto make = [&](const char *name, const char *theme, uint64_t seed) {
			OutfitData o;
			o.name = name;
			Appearance a = RandomAppearance(seed, theme).value_or(lib.active);
			// Tenues emblématiques stables et lisibles.
			a.layers.clear();
			a.appendices.clear();
			a.sockets.clear();
			a.customLayers.clear();
			a.name = name;
			if (std::string_view(theme) == "cyber") {
				ApplyTemplate(a, RigTemplate::Humanoid);
				ApplyPalettePreset(a, "cyber");
				TogglePart(a, "jacket_tech");
				TogglePart(a, "under_bodysuit");
				TogglePart(a, "visor_cyber");
				TogglePart(a, "boots");
				a.face.headShape = HeadShape::Crt;
				a.face.eyeShape = EyeShape::Visor;
				a.face.eyeTracking = true;
				ToggleSocket(a, "back_sword");
				a.fx.celShading = true;
			} else if (std::string_view(theme) == "medieval") {
				ApplyTemplate(a, RigTemplate::Humanoid);
				ApplyPalettePreset(a, "medieval");
				TogglePart(a, "tunic");
				TogglePart(a, "cape");
				TogglePart(a, "boots");
				TogglePart(a, "belt");
				a.face.hair = HairStyle::Long;
				ToggleSocket(a, "belt_lantern");
			} else if (std::string_view(theme) == "city") {
				ApplyTemplate(a, RigTemplate::Neutral);
				ApplyPalettePreset(a, "pastel");
				TogglePart(a, "hoodie");
				TogglePart(a, "sneakers");
				TogglePart(a, "glasses_sun");
				a.face.hair = HairStyle::Bob;
			} else { // party
				ApplyTemplate(a, RigTemplate::Chibi);
				ApplyPalettePreset(a, "pastel");
				TogglePart(a, "hat_wizard");
				TogglePart(a, "robe");
				TogglePart(a, "cape_short");
				a.face.hair = HairStyle::Ponytail;
				a.face.blush = true;
				a.fx.snow = false;
				a.appendices.push_back(Appendix{AppendixType::Wings, "feather", 1, 0.9f, 1.0f, 1.f, true, true, "accent", "primary"});
			}
			a.rig.jointStyle = JointStyle::Sculpted; // le tirage peut donner des membres flottants
			a.rig.floatingLimbs = false;
			o.appearance = std::move(a);
			return o;
		};
		// Noms affichés : `ui.avatar.outfit.<id>` ; ceux que le joueur choisit restent tels quels.
		lib.outfits.push_back(make("exploration", "medieval", 17));
		lib.outfits.push_back(make("combat", "cyber", 23));
		lib.outfits.push_back(make("city", "city", 31));
		lib.outfits.push_back(make("party", "party", 47));
	}
	if (lib.favoriteColors.empty())
		lib.favoriteColors = {"#00E5FF", "#FF3BC8", "#FFD060", "#A8D8C0", "#E8ECF0"};
}

bool LoadLibrary(const std::string &path, Library &lib) {
	auto parsed = dataio::LoadJsonFile(path);
	if (!parsed) {
		lib = Library{};
		lib.active = DefaultAppearance();
		EnsureDefaultLibrary(lib);
		return false;
	}
	const NodePtr j = parsed.Value();
	Library loaded;
	loaded.active = FromNode(j->Get("active")).value_or(DefaultAppearance());
	if (const NodePtr arr = j->Get("outfits"); arr && arr->IsArray()) {
		for (const NodePtr &n : arr->AsArray()) {
			OutfitData o;
			o.name = Str(n, "name", "Tenue");
			if (auto ap = FromNode(n->Get("appearance"))) {
				o.appearance = *ap;
				loaded.outfits.push_back(std::move(o));
			}
		}
	}
	if (const NodePtr fav = j->Get("favorites"); fav && fav->IsArray())
		for (const NodePtr &n : fav->AsArray())
			if (n->IsString())
				loaded.favoriteColors.emplace_back(n->AsString());
	loaded.folder = data::SafeName(Str(j, "folder", ""));
	EnsureDefaultLibrary(loaded);
	lib = std::move(loaded);
	return true;
}

bool SaveLibrary(const std::string &path, const Library &lib) {
	NodePtr j = Node::MakeObject();
	j->Set("schemaVersion", Node::MakeInt(1));
	j->Set("active", ToNode(lib.active));
	NodePtr arr = Node::MakeArray();
	for (const OutfitData &o : lib.outfits) {
		NodePtr n = Node::MakeObject();
		n->Set("name", Node::MakeString(o.name));
		n->Set("appearance", ToNode(o.appearance));
		arr->Push(n);
	}
	j->Set("outfits", arr);
	NodePtr fav = Node::MakeArray();
	for (const std::string &c : lib.favoriteColors)
		fav->Push(Node::MakeString(c));
	j->Set("favorites", fav);
	j->Set("folder", Node::MakeString(lib.folder));
	const std::filesystem::path p(path);
	std::error_code ec;
	std::filesystem::create_directories(p.parent_path(), ec);
	return dataio::SaveJsonFile(path, j);
}

} // namespace voxelia::avatar
