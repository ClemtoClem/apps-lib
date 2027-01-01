#pragma once
/**
 * @file sound_bank.hpp
 * @brief Effets sonores de MUTE, synthétisés au démarrage : pas selon le sol, chocs selon la
 *        matière, portes, gravats, et la voix de chaque créature.
 *
 * Chaque créature se reconnaît à l'oreille : souffle (boucle entendue de près), grognement, pas et
 * cri d'alerte lui sont propres. Un son existe en plusieurs prises pour ne jamais se répéter à
 * l'identique. Tout est mono, 48 kHz, crête à 0,9 ; le mixeur règle les niveaux.
 */
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "mute/core/items.hpp"
#include "mute/core/level.hpp"
#include "mute/core/monsters.hpp"

namespace mute {

inline constexpr float kSoundRate = 48000.f;

enum class SoundId : uint8_t {
	// Pas, dans l'ordre de `FloorKind`.
	StepHard, StepTile, StepCarpet, StepWood, StepMetal, StepWater,
	// Chocs puis bris, dans l'ordre de `SurfaceMaterial`.
	ImpactGlass, ImpactCeramic, ImpactMetal, ImpactElectronics, ImpactWood, ImpactPlastic, ImpactFabric, ImpactConcrete,
	BreakGlass, BreakCeramic, BreakMetal, BreakElectronics, BreakWood, BreakPlastic, BreakFabric, BreakConcrete,
	ImpactPaper, BreakPaper,
	Crack,
	DoorCreakWood, DoorCreakSteel, DoorClose, DoorSlam, RubbleHit, RubbleFall,
	// Créatures, dans l'ordre de `Species`.
	GrowlListener, GrowlMoth, GrowlWatcher, GrowlCrawler, GrowlHowler, GrowlShade, GrowlSerpent,
	GrowlSkeleton, GrowlDoll, GrowlReaper, GrowlFleshMass, GrowlBanshee, GrowlGargoyle, GrowlGhoul, GrowlSpectre, GrowlAnimatedArmor, GrowlZombie, GrowlFleshHead,
	AlertListener, AlertMoth, AlertWatcher, AlertCrawler, AlertHowler, AlertShade, AlertSerpent,
	AlertSkeleton, AlertDoll, AlertReaper, AlertFleshMass, AlertBanshee, AlertGargoyle, AlertGhoul, AlertSpectre, AlertAnimatedArmor, AlertZombie, AlertFleshHead,
	PaceListener, PaceMoth, PaceWatcher, PaceCrawler, PaceHowler, PaceShade, PaceSerpent,
	PaceSkeleton, PaceDoll, PaceReaper, PaceFleshMass, PaceBanshee, PaceGargoyle, PaceGhoul, PaceSpectre, PaceAnimatedArmor, PaceZombie, PaceFleshHead,
	BreathListener, BreathMoth, BreathWatcher, BreathCrawler, BreathHowler, BreathShade, BreathSerpent,
	BreathSkeleton, BreathDoll, BreathReaper, BreathFleshMass, BreathBanshee, BreathGargoyle, BreathGhoul, BreathSpectre, BreathAnimatedArmor, BreathZombie, BreathFleshHead, ///< boucles
	Scream, Swing, Hit,
	LampClick, Grab, Drop, Extract, Alarm, Downed, Revived, RadioOn, RadioOff,
	UiMove, UiConfirm, UiDeny,
	Machine, Hum, Drip, Engine, ///< boucles ; `Engine` : le camion, entendu de la caisse
	FarGroan, FarBang, FarCreak, ///< vie lointaine du bâtiment
	Rattle, ///< cahot : la caisse et son chargement tressautent
	SlideGlass, SlideCeramic, SlideMetal, SlideElectronics, SlideWood, SlidePlastic, SlideFabric, SlideConcrete, SlidePaper,
	PhoneTone, PhoneHangup, PhoneRing,
	FireAlarm, Sprinkler, ///< alarme incendie et sprinklers (boucles)
	// Meubles : ouverture puis fermeture, dans l'ordre de `FurnitureSound`.
	CabinetOpenWood, CabinetOpenMetal, CabinetOpenGlass, FridgeOpen, DrawerOpenWood, DrawerOpenMetal,
	CabinetShutWood, CabinetShutMetal, CabinetShutGlass, FridgeShut, DrawerShutWood, DrawerShutMetal,
	// Installations : geste de réparation dans l'ordre de `SystemKind`, remise en marche, verrou, grille du monte-charge.
	RepairHydraulic, RepairElectrical, RepairElectronic, PowerUp, Bolt, LiftGate,
	PlatformStart, PlatformBeam, ///< plateforme du camion ; `PlatformBeam` : boucle
	FleshBurst, ///< éclatement d'une tête de la masse de chair
	Count,
};

[[nodiscard]] constexpr SoundId StepSound(FloorKind floor) noexcept { return SoundId(uint8_t(SoundId::StepHard) + uint8_t(floor)); }
[[nodiscard]] constexpr SoundId ImpactSound(SurfaceMaterial material) noexcept;
[[nodiscard]] constexpr SoundId BreakSound(SurfaceMaterial material) noexcept;
[[nodiscard]] constexpr SoundId SlideSound(SurfaceMaterial material) noexcept;
[[nodiscard]] constexpr SoundId GrowlSound(Species species) noexcept { return SoundId(uint8_t(SoundId::GrowlListener) + uint8_t(species)); }
[[nodiscard]] constexpr SoundId AlertSound(Species species) noexcept { return SoundId(uint8_t(SoundId::AlertListener) + uint8_t(species)); }
[[nodiscard]] constexpr SoundId PaceSound(Species species) noexcept { return SoundId(uint8_t(SoundId::PaceListener) + uint8_t(species)); }
[[nodiscard]] constexpr SoundId BreathSound(Species species) noexcept { return SoundId(uint8_t(SoundId::BreathListener) + uint8_t(species)); }

constexpr SoundId ImpactSound(SurfaceMaterial material) noexcept {
	switch (material) {
	case SurfaceMaterial::Glass: return SoundId::ImpactGlass;
	case SurfaceMaterial::Ceramic: return SoundId::ImpactCeramic;
	case SurfaceMaterial::Metal: return SoundId::ImpactMetal;
	case SurfaceMaterial::Electronics: return SoundId::ImpactElectronics;
	case SurfaceMaterial::Wood: return SoundId::ImpactWood;
	case SurfaceMaterial::Plastic: return SoundId::ImpactPlastic;
	case SurfaceMaterial::Fabric: return SoundId::ImpactFabric;
	case SurfaceMaterial::Concrete: return SoundId::ImpactConcrete;
	case SurfaceMaterial::Paper: return SoundId::ImpactPaper;
	default: return SoundId::ImpactCeramic;
	}
}
constexpr SoundId BreakSound(SurfaceMaterial material) noexcept {
	if (material == SurfaceMaterial::Paper)
		return SoundId::BreakPaper;
	return SoundId(uint8_t(ImpactSound(material)) + uint8_t(SoundId::BreakGlass) - uint8_t(SoundId::ImpactGlass));
}
constexpr SoundId SlideSound(SurfaceMaterial material) noexcept {
	switch (material) {
	case SurfaceMaterial::Glass: return SoundId::SlideGlass;
	case SurfaceMaterial::Ceramic: return SoundId::SlideCeramic;
	case SurfaceMaterial::Metal: return SoundId::SlideMetal;
	case SurfaceMaterial::Electronics: return SoundId::SlideElectronics;
	case SurfaceMaterial::Wood: return SoundId::SlideWood;
	case SurfaceMaterial::Plastic: return SoundId::SlidePlastic;
	case SurfaceMaterial::Fabric: return SoundId::SlideFabric;
	case SurfaceMaterial::Concrete: return SoundId::SlideConcrete;
	case SurfaceMaterial::Paper: return SoundId::SlidePaper;
	default: return SoundId::SlideCeramic;
	}
}

/// Choix de timbre pour un contact : l'identifiant du son vient de la matière de l'objet,
/// le gain, la hauteur et le passe-bas sont réglés par la surface qui l'accueille.
struct ContactSoundSpec {
	SoundId id = SoundId::ImpactWood;
	float pitch = 1.f;
	float gain = 1.f;
	float lowPassHz = 20000.f;
};
/// Porte ou tiroir d'un meuble, selon ses parois.
[[nodiscard]] SoundId FurnitureSound(PropKind furniture, bool open) noexcept;
[[nodiscard]] ContactSoundSpec ContactSound(SurfaceMaterial object, SurfaceMaterial surface, bool slide = false) noexcept;

/// Vrai pour un son fait pour tourner sans fin (raccord inaudible).
[[nodiscard]] bool IsLoop(SoundId id) noexcept;

class SoundBank {
public:
	/// Synthétise tout (environ une seconde de calcul, répartie sur les cœurs).
	SoundBank();
	[[nodiscard]] size_t Takes(SoundId id) const noexcept { return m_takes[size_t(id)].size(); }
	/// Prise `index` (modulo leur nombre).
	[[nodiscard]] std::span<const float> Take(SoundId id, size_t index = 0) const noexcept;

private:
	std::array<std::vector<std::vector<float>>, size_t(SoundId::Count)> m_takes;
};

} // namespace mute
