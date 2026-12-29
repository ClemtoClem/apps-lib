#pragma once
/// Volumes du style sculpté partagés par sculpt.cpp (corps, visage, coiffure) et wear.cpp (vêtements, accessoires).
#include "build.hpp"

namespace voxelia::avatar::build {

/// Bande souple le long de `pts` : section ovale, large de `width`, épaisse de `thick` vers `outs`.
void AddStrand(Geom &g, BoneId bone, const std::vector<FVector3> &pts, const std::vector<FVector3> &outs, const std::vector<float> &width, float thick, const Paint &paint,
			   float sway = 0.f, float phase = 0.f, float square = 2.6f);
void TransformFrom(Geom &g, size_t first, const FVector3 &rot, const FVector3 &at);
/// Anneau d'axe Y, tourné de `rot` puis posé en `c`.
void AddHoop(Geom &g, BoneId bone, FVector3 c, float radius, float thick, const Paint &paint, const FVector3 &rot = {}, int sides = 16);

/// Profondeur de la face avant de la tête (z négatif).
[[nodiscard]] float FrontOf(const RigGeom &rg, float x, float y);
/// Point à `extra` de la surface de la tête ; angle 0 = arrière, π = visage.
[[nodiscard]] FVector3 HeadPoint(const RigGeom &rg, float angle, float y, float extra);
[[nodiscard]] FVector3 HeadOut(const RigGeom &rg, float angle, float y);

/// Morceau de coque posé sur la tête : cheveux, bonnet, barbe, masque.
struct HeadPatch {
	float from = 0.f, to = 2.f * kPi;
	int cols = 20, rows = 6;
	std::function<float(float)> low, high; // hauteurs selon l'angle ; `high` vide : jusqu'au sommet
	std::function<float(float, float)> extra; // épaisseur (angle, hauteur 0…1)
	float thick = 0.03f;
	bool rim = false; // le bord rejoint la peau
};
void AddHeadPatch(Geom &g, const RigGeom &rg, const HeadPatch &p, const Paint &paint);
void AddHeadBand(Geom &g, const RigGeom &rg, float y0, float y1, float thick, const Paint &paint);

/// Mèche : part de (angle, hauteur), suit la tête, puis s'en écarte de `lift`.
struct Lock {
	float a0 = kPi, y0 = 0.f, a1 = kPi, y1 = 0.f;
	float width = 0.05f, thick = 0.02f, base = 0.02f, lift = 0.02f, rise = 0.f, wave = 0.f;
	float sway = 0.f, phase = 0.f;
	int points = 5;
	bool blunt = false;
};
void AddLock(Geom &g, const RigGeom &rg, const Lock &l, const Paint &paint);

void AddHand(Geom &g, AvatarPart arm, const RigGeom &rg, float extra, const Paint &paint, bool fingers = true);
void AddFoot(Geom &g, AvatarPart leg, const RigGeom &rg, float extra, const Paint &paint, float toe = 0.f, float lift = 0.f);

} // namespace voxelia::avatar::build
