#pragma once
/**
 * @file cursor.hpp
 * @brief Curseur de la souris partagé entre toutes les interfaces du programme.
 *
 * Le système n'a qu'un curseur, mais plusieurs interfaces peuvent le vouloir dans la même image :
 * le `ui::Context` de l'application (barre de titre, notifications) et un ou plusieurs `ui::Ui`.
 * Chacune possède un `CursorClaim` et dit à chaque image ce qu'elle veut (`Request`) ou qu'elle ne
 * veut rien (`Release`). La demande la plus prioritaire est affichée ; à égalité, la plus récente.
 * Quand plus personne ne demande rien, le curseur par défaut revient.
 *
 * Une interface qui n'est plus présentée (écran fermé) ne laisse pas son curseur derrière elle : sa
 * demande est oubliée dès qu'une autre interface a fait une image complète sans elle.
 *
 * Un seul fil d'exécution : celui de l'interface.
 */

#include <cstdint>
#include <optional>

#include <sdl3/input/input.hpp>

namespace ui {

/// Importance d'une demande de curseur.
enum class CursorPriority : uint8_t {
	Hover,	///< widget survolé
	Held,	///< widget tenu : son geste l'emporte sur ce que la souris survole en passant
	Forced, ///< imposé par l'application (attente…)
};

/// Demande de curseur d'une interface. Non copiable : son adresse l'identifie.
class CursorClaim {
public:
	CursorClaim() = default;
	~CursorClaim();
	CursorClaim(const CursorClaim &) = delete;
	CursorClaim &operator=(const CursorClaim &) = delete;

	/// Demande un curseur système pour cette image (`DEFAULT` à la priorité `Hover` : rien).
	void Request(sdl3::SystemCursor cursor, CursorPriority priority = CursorPriority::Hover);
	/// Demande un curseur image ; `cursor` doit vivre aussi longtemps que la demande.
	void Request(const sdl3::Cursor &cursor, CursorPriority priority = CursorPriority::Hover);
	/// Rien à montrer de particulier à cette image.
	void Release();

	/// Curseur système demandé (rien : aucune demande, ou une image).
	[[nodiscard]] std::optional<sdl3::SystemCursor> Requested() const noexcept;

private:
	void Update(bool wanted, sdl3::SystemCursor system, const sdl3::Cursor *image, CursorPriority priority);
	void Unlink() noexcept;
	static void Apply();

	CursorClaim *m_previous = nullptr, *m_next = nullptr; ///< demandes en cours
	bool m_linked = false;
	uint64_t m_updated = 0; ///< dernière image présentée
	uint64_t m_since = 0;	///< début de la demande en cours
	const sdl3::Cursor *m_image = nullptr;
	sdl3::SystemCursor m_system = sdl3::SystemCursor::DEFAULT;
	CursorPriority m_priority = CursorPriority::Hover;

	static constinit CursorClaim *s_first;
	static constinit uint64_t s_clock;
	static constinit const sdl3::Cursor *s_shownImage;
	static constinit sdl3::SystemCursor s_shownSystem;
	friend std::optional<sdl3::SystemCursor> ShownCursor() noexcept;
};

/// Curseur système affiché par les interfaces (rien : une image).
[[nodiscard]] std::optional<sdl3::SystemCursor> ShownCursor() noexcept;

} // namespace ui
