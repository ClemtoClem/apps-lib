#pragma once
/**
 * @file style.hpp
 * @brief Apparence de MUTE : terminal industriel, chasse fixe, angles francs, une seule couleur
 *        d'accent. L'ambre signale, le rouge menace ; rien d'autre n'est coloré.
 */
#include <memory>
#include <string>

#include <ui/retained.hpp>
#include <ui/ui.hpp>

namespace mute::style {

inline constexpr sdl3::Color kInk{9, 11, 11, 255};		 ///< fond
inline constexpr sdl3::Color kPlate{17, 20, 20, 255};	 ///< panneaux
inline constexpr sdl3::Color kEdge{58, 66, 64, 255};	 ///< filets
inline constexpr sdl3::Color kText{214, 220, 212, 255};
inline constexpr sdl3::Color kDim{136, 147, 141, 255};
inline constexpr sdl3::Color kAccent{143, 201, 174, 255}; ///< vert de phosphore : actif, sain
inline constexpr sdl3::Color kAmber{226, 168, 74, 255};	  ///< à surveiller
inline constexpr sdl3::Color kRust{209, 84, 60, 255};	  ///< danger

/// De l'accent au rouge selon `danger`, 0 … 1.
[[nodiscard]] sdl3::Color Gauge(float danger) noexcept;

[[nodiscard]] ui::Theme Theme();
/// Interface retenue aux couleurs de MUTE.
[[nodiscard]] std::unique_ptr<ui::Ui> MakeUi(ui::Context &immediate, sdl3::WindowID window);

/// « 12 400 » : milliers séparés.
[[nodiscard]] std::string Number(uint32_t value);
/// « 07:32 ».
[[nodiscard]] std::string Clock(float seconds);

} // namespace mute::style
