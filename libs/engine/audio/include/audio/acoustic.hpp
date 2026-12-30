#pragma once
/**
 * @file acoustic.hpp
 * @brief Mesure du niveau de bruit en un point 3D : cumul des sources émissives (chocs,
 *        pas, voix, machines, alarmes, ennemis), atténuation par la distance et occlusion
 *        par le décor (`physics::World::Raycast`, décor statique + maillages cinématiques).
 *
 * Modèle énergétique simple et déterministe :
 *   - chaque source émet `levelDb` à `referenceDistance` (dB SPL arbitraire, 0 dB = seuil) ;
 *   - décroissance en 1 / max(d, ref) (soit −20 log10(d/ref) dB) puis silence au-delà de
 *     `maxDistance` (la dernière fraction s'éteint linéairement en dB) ;
 *   - l'occlusion est sondée par jusqu'à 3 rayons (centre + deux points à largeur de tête) :
 *     chaque rayon bloqué ajoute `wallTransmissionDb` (ou la perte propre au propriétaire du
 *     triangle) ; l'énergie transmise est 10^(−perte/10) et le passe-bas d'occlusion est
 *     renvoyé pour la spatialisation ;
 *   - les puissances des sources sont sommées (dB incohérents) : 10·log10(Σ 10^(Li/10)).
 *
 *   audio::AcousticField field;
 *   field.SetWorld(&world);                 // optionnel : sans monde, aucune occlusion
 *   field.SetSource({.id = 7, .position = pos, .levelDb = 86.f, .kind = NoiseSourceKind::Impact});
 *   const auto e = field.Evaluate(listenerPos);
 *   if (e.totalDb > 62.f) …                  // l'IA investigue `e.dominantPosition`
 */
#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <unordered_map>
#include <vector>

#include <math/math.hpp>
#include <physics/world.hpp>

namespace audio {

enum class NoiseSourceKind : uint8_t { Impact, Footstep, Voice, Machine, Alarm, Enemy, Other };
inline constexpr size_t kNoiseKindCount = 7;

[[nodiscard]] const char *NoiseKindName(NoiseSourceKind kind) noexcept;

struct AcousticSource {
	uint32_t id = 0;
	math::FVector3 position{};
	/// Niveau en dB à `referenceDistance` (≈ 1 m).
	float levelDb = 60.f;
	float referenceDistance = 1.f;
	float maxDistance = 60.f;
	/// Coupure passe-bas propre au matériau (Hz) — un objet en verre/choc plus aigu qu'un mur.
	float lowPassHz = 20000.f;
	/// Directivité (0 = omnidirectionnel, 1 = n'émet que vers l'avant).
	float directivity = 0.f;
	math::FVector3 direction{0.f, 0.f, -1.f};
	NoiseSourceKind kind = NoiseSourceKind::Other;
	bool active = true;
};

struct AcousticConfig {
	/// Nombre de rayons d'occlusion (1 : centre seulement ; 3 : centre + bords d'une tête).
	int occlusionRays = 3;
	/// Perte par rayon bloqué (dB), utilisée quand le triangle n'a pas de perte dédiée.
	float wallTransmissionDb = 16.f;
	/// Plancher de bruit de fond ajouté au niveau total (dB) ; 0 pour ne rien ajouter.
	float ambientFloorDb = 0.f;
	/// Épaisseur simulée de la tête pour les rayons latéraux (m).
	float headRadius = 0.09f;
	/// Longueur d'onde/distance minimale avant qu'un contact compte comme une occlusion.
	float minOcclusionDistance = 0.05f;
};

/// Occlusion entre une source et un point d'écoute.
struct OcclusionResult {
	float transmission = 1.f; ///< 0 … 1 (énergie transmise)
	float pathLossDb = 0.f;	  ///< perte totale en dB
	float lowPassHz = 20000.f;
	int blockedRays = 0;
	int rays = 1;
	[[nodiscard]] float BlockedFraction() const noexcept { return rays > 0 ? float(blockedRays) / float(rays) : 0.f; }
};

struct AcousticProbe {
	uint32_t sourceId = 0;
	NoiseSourceKind kind = NoiseSourceKind::Other;
	math::FVector3 position{};
	math::FVector3 direction{}; ///< du point d'écoute vers la source (normalisé)
	float distance = 0.f;
	float sourceDb = 0.f;	  ///< niveau émis à la distance de référence
	float directivityDb = 0.f;
	float geometricDb = 0.f;  ///< niveau après distance et directivité, avant occlusion
	float pathLossDb = 0.f;	  ///< perte d'occlusion
	float effectiveDb = 0.f;  ///< contribution de cette source au point
	float occlusion = 0.f;	  ///< 1 − transmission
	float lowPassHz = 20000.f;
	bool audible = false;
};

struct AcousticEvaluation {
	float totalDb = 0.f;
	float peakDb = 0.f;		 ///< source dominante seule
	float ambientFloorDb = 0.f;
	uint32_t dominantId = 0;
	math::FVector3 dominantPosition{};
	math::FVector3 dominantDirection{}; ///< du point vers la source dominante
	NoiseSourceKind dominantKind = NoiseSourceKind::Other;
	int audibleSources = 0;
	/// Puissance cumulée par type de source (dB).
	std::array<float, kNoiseKindCount> kindDb{};
};

class AcousticField {
public:
	AcousticField() = default;
	explicit AcousticField(const AcousticConfig &config) : m_config(config) {}

	void SetConfig(const AcousticConfig &config) noexcept { m_config = config; }
	[[nodiscard]] const AcousticConfig &Config() const noexcept { return m_config; }
	/// Monde physique pour l'occlusion (pointeur non possédé ; nullptr = aucune occlusion).
	void SetWorld(const physics::World *world) noexcept { m_world = world; }
	[[nodiscard]] const physics::World *World() const noexcept { return m_world; }
	/// Perte d'occlusion (dB) associée aux triangles d'un propriétaire (`physics::UserId`).
	void SetSurfaceLoss(physics::UserId user, float lossDb);
	void ClearSurfaceLoss();
	/// Perte par défaut si aucune perte n'est enregistrée pour le propriétaire touché.
	void SetWallTransmissionDb(float lossDb) noexcept { m_config.wallTransmissionDb = lossDb > 0.f ? lossDb : 0.f; }

	// ── Sources ────────────────────────────────────────────────────────────
	void SetSource(const AcousticSource &source);
	void UpdateSource(const AcousticSource &source) { SetSource(source); }
	void RemoveSource(uint32_t id);
	void ClearSources() noexcept { m_sources.clear(); }
	[[nodiscard]] bool HasSource(uint32_t id) const noexcept { return m_sources.contains(id); }
	[[nodiscard]] const AcousticSource *FindSource(uint32_t id) const noexcept;
	[[nodiscard]] size_t SourceCount() const noexcept { return m_sources.size(); }
	[[nodiscard]] std::vector<AcousticSource> Sources() const;

	// ── Mesures ────────────────────────────────────────────────────────────
	/// Occlusion entre `from` (source) et `to` (auditeur), par rayons dans le monde.
	[[nodiscard]] OcclusionResult QueryOcclusion(const math::FVector3 &from, const math::FVector3 &to) const noexcept;
	/// Contribution détaillée d'une source en un point.
	[[nodiscard]] AcousticProbe Probe(const AcousticSource &source, const math::FVector3 &point) const noexcept;
	/// Évalue toutes les sources actives en `point` (alloue un vecteur de détails).
	[[nodiscard]] AcousticEvaluation Evaluate(const math::FVector3 &point, std::vector<AcousticProbe> *probes = nullptr) const;
	/// Niveau total (dB) en un point, sans allocation.
	[[nodiscard]] float TotalDbAt(const math::FVector3 &point) const noexcept;
	/// Niveau total dans une bande de type donnée.
	[[nodiscard]] float KindDbAt(const math::FVector3 &point, NoiseSourceKind kind) const noexcept;
	/// Source la plus forte perçue en `point` (direction et position pour l'IA).
	[[nodiscard]] AcousticProbe LoudestAt(const math::FVector3 &point) const noexcept;
	/// Point le plus bruyant parmi `candidates` (pour l'investigation multi-points).
	[[nodiscard]] math::FVector3 LoudestPoint(const math::FVector3 &origin, float radius, int samples = 12) const;

	[[nodiscard]] static float DbToPower(float db) noexcept;
	[[nodiscard]] static float PowerToDb(float power) noexcept;

private:
	AcousticConfig m_config;
	const physics::World *m_world = nullptr;
	std::unordered_map<uint32_t, AcousticSource> m_sources;
	std::unordered_map<physics::UserId, float> m_surfaceLoss;
};

} // namespace audio
