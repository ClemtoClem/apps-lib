#include "ui/cursor.hpp"

#include <SDL3/SDL.h>

namespace ui {

constinit CursorClaim *CursorClaim::s_first = nullptr;
constinit uint64_t CursorClaim::s_clock = 0;
constinit const sdl3::Cursor *CursorClaim::s_shownImage = nullptr;
constinit sdl3::SystemCursor CursorClaim::s_shownSystem = sdl3::SystemCursor::DEFAULT;

CursorClaim::~CursorClaim() {
	if (m_linked) {
		Unlink();
		Apply();
	}
}

void CursorClaim::Request(sdl3::SystemCursor cursor, CursorPriority priority) {
	Update(cursor != sdl3::SystemCursor::DEFAULT || priority != CursorPriority::Hover, cursor, nullptr, priority);
}

void CursorClaim::Request(const sdl3::Cursor &cursor, CursorPriority priority) { Update(true, sdl3::SystemCursor::DEFAULT, &cursor, priority); }

void CursorClaim::Release() { Update(false, sdl3::SystemCursor::DEFAULT, nullptr, CursorPriority::Hover); }

std::optional<sdl3::SystemCursor> CursorClaim::Requested() const noexcept {
	return m_linked && !m_image ? std::optional(m_system) : std::nullopt;
}

void CursorClaim::Update(bool wanted, sdl3::SystemCursor system, const sdl3::Cursor *image, CursorPriority priority) {
	// Demandes oubliées : pas renouvelées depuis la dernière image de cette interface.
	for (CursorClaim *c = s_first; c;) {
		CursorClaim *next = c->m_next;
		if (c != this && c->m_updated < m_updated)
			c->Unlink();
		c = next;
	}
	m_updated = ++s_clock;
	if (!wanted) {
		if (m_linked)
			Unlink();
	} else {
		if (!m_linked) {
			m_linked = true;
			m_since = s_clock;
			m_previous = nullptr;
			m_next = s_first;
			if (s_first)
				s_first->m_previous = this;
			s_first = this;
		}
		m_system = system;
		m_image = image;
		m_priority = priority;
	}
	Apply();
}

void CursorClaim::Unlink() noexcept {
	(m_previous ? m_previous->m_next : s_first) = m_next;
	if (m_next)
		m_next->m_previous = m_previous;
	m_previous = m_next = nullptr;
	m_linked = false;
	m_image = nullptr;
}

void CursorClaim::Apply() {
	const CursorClaim *best = nullptr;
	for (const CursorClaim *c = s_first; c; c = c->m_next)
		if (!best || c->m_priority > best->m_priority || (c->m_priority == best->m_priority && c->m_since > best->m_since))
			best = c;
	const sdl3::Cursor *image = best ? best->m_image : nullptr;
	const sdl3::SystemCursor system = best ? best->m_system : sdl3::SystemCursor::DEFAULT;
	if (image == s_shownImage && system == s_shownSystem)
		return;
	s_shownImage = image;
	s_shownSystem = system;
	if (!SDL_WasInit(SDL_INIT_VIDEO)) // SDL déjà fermé (interface détruite après lui)
		return;
	if (!image)
		sdl3::mouse::SetSystemCursor(system);
	else
		(void)image->Set();
}

std::optional<sdl3::SystemCursor> ShownCursor() noexcept {
	return CursorClaim::s_shownImage ? std::nullopt : std::optional(CursorClaim::s_shownSystem);
}

} // namespace ui
