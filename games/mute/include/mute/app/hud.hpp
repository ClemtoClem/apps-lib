#pragma once
/**
 * @file hud.hpp
 * @brief Affichage tête haute de MUTE : jauge de bruit, quota, boussole d'extraction, escouade,
 *        réticule et objet visé, alertes acoustiques directionnelles, sous-titres.
 *
 * `Update` lit la simulation une fois par image ; l'interface retenue, montée une fois, reflète ces
 * valeurs. Rien n'y révèle ce que le robot ne peut pas entendre.
 */
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include <ui/retained.hpp>

#include "mute/core/world.hpp"

namespace mute {

/// État du micro affiché près de la jauge de bruit.
struct MicState {
	bool open = false;	  ///< périphérique ouvert
	bool talking = false; ///< voix transmise en ce moment
	bool radio = false;
	float db = -120.f;
};

class Hud {
public:
	static constexpr size_t kSubtitles = 4;

	struct Subtitle {
		std::string text;
		float angle = 0.f; ///< direction par rapport au regard (rad, + à droite)
		bool here = false; ///< sur soi : pas de flèche
		float left = 0.f;  ///< secondes d'affichage restantes
	};
	struct Mate {
		uint16_t id = 0;
		std::string name;
		float distance = 0.f, health = 100.f;
		bool downed = false, speaking = false, radio = false;
	};

	void Reset();
	/// Sous-titre, message ou éclat tiré d'un évènement de la simulation.
	void Hear(const SimEvent &event, const MissionSimulation &sim, uint16_t self);
	/// La caméra regarde le robot de face : pas de viseur, et les directions s'inversent.
	void FaceRobot(bool on) noexcept { m_facing = on; }
	void Update(const MissionSimulation &sim, uint16_t self, const Settings &settings, const MicState &mic, float dt);
	/// Message bref au centre de l'écran.
	void Say(std::string text, bool bad = false);

	[[nodiscard]] uint64_t Key() const;
	[[nodiscard]] ui::WidgetBuilder Build();

	/// Actions du menu de caisse à outils, reliées par l'application (hôte ou solo).
	std::function<void(uint16_t box, uint16_t tool)> onChestTake;
	std::function<void(uint16_t box)> onChestDeposit;

	[[nodiscard]] const HudState &State() const noexcept { return m_state; }
	[[nodiscard]] const std::deque<Subtitle> &Subtitles() const noexcept { return m_subtitles; }
	[[nodiscard]] const std::vector<Mate> &Squad() const noexcept { return m_squad; }

private:
	void Caption(std::string text, const FVector3 &from, float seconds);
	void DrawCentre(sdl3::Canvas &c, const sdl3::FRect &r) const;
	void DrawCompass(sdl3::Canvas &c, const sdl3::FRect &r) const;
	void DrawNoise(sdl3::Canvas &c, const sdl3::FRect &r) const;
	[[nodiscard]] std::string AimName() const;
	[[nodiscard]] std::string AimHint() const;
	/// Les mains prises : objet, chariot ou coéquipier.
	[[nodiscard]] bool Laden() const noexcept;
	[[nodiscard]] std::string CartWeight() const;
	/// Où se trouve l'installation dont dépend ce qui est visé : « Local technique, 1 étage plus bas ».
	[[nodiscard]] std::string Where() const;
	/// Pourquoi ce qui est visé ne marche pas, vide si tout va bien.
	[[nodiscard]] std::string AimFault() const;
	/// Ce que ferait la commande de la boîte à outils : ranger l'outil choisi, ou en prendre un.
	[[nodiscard]] std::string BoxHint() const;
	[[nodiscard]] ui::WidgetBuilder RepairSheet() const;
	[[nodiscard]] ui::WidgetBuilder ToolBar() const;
	[[nodiscard]] ui::WidgetBuilder CartLine(bool detailed) const;
	/// Libellé de la touche affectée à une action (reflète AZERTY/QWERTY et les remappages).
	[[nodiscard]] std::string KeyOf(GameAction action) const;

	HudState m_state;
	ControlsConfig m_controls;
	MicState m_mic;
	std::vector<Mate> m_squad;
	std::deque<Subtitle> m_subtitles;
	std::string m_message;
	float m_messageLeft = 0.f, m_time = 0.f, m_pain = 0.f, m_noise = 0.f, m_ambient = 0.f, m_threat = 0.f, m_threatAngle = 0.f;
	float m_yaw = 0.f, m_lastHealth = 100.f;
	bool m_messageBad = false, m_indicators = true, m_captions = true, m_locked = false, m_facing = false;
	std::string m_mateName; ///< coéquipier visé, ou transporté
	FVector3 m_ear{};
};

} // namespace mute
