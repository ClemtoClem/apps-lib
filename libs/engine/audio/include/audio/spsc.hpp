#pragma once
/**
 * @file spsc.hpp
 * @brief File sans verrou à un producteur et un consommateur (interface → audio, ou l'inverse).
 */
#include <array>
#include <atomic>
#include <cstddef>
#include <optional>
#include <type_traits>

namespace audio {

/// `N` : puissance de deux. `Push` (un seul thread) rend faux si la file est pleine ; `Pop` (un seul
/// autre thread) rend `nullopt` si elle est vide. Ni verrou, ni allocation.
template <typename T, size_t N> class SpscQueue {
	static_assert(N >= 2 && (N & (N - 1)) == 0, "capacité : puissance de deux");
	static_assert(std::is_trivially_copyable_v<T>, "éléments copiés octet par octet");

public:
	bool Push(const T &value) noexcept {
		const size_t head = m_head.load(std::memory_order_relaxed);
		if (head - m_tail.load(std::memory_order_acquire) == N)
			return false;
		m_items[head & (N - 1)] = value;
		m_head.store(head + 1, std::memory_order_release);
		return true;
	}
	[[nodiscard]] std::optional<T> Pop() noexcept {
		const size_t tail = m_tail.load(std::memory_order_relaxed);
		if (tail == m_head.load(std::memory_order_acquire))
			return std::nullopt;
		const T value = m_items[tail & (N - 1)];
		m_tail.store(tail + 1, std::memory_order_release);
		return value;
	}
	/// Nombre d'éléments (indicatif si l'autre thread travaille).
	[[nodiscard]] size_t Size() const noexcept { return m_head.load(std::memory_order_acquire) - m_tail.load(std::memory_order_acquire); }
	[[nodiscard]] bool Full() const noexcept { return Size() >= N; }

private:
	alignas(64) std::atomic<size_t> m_head{0};
	alignas(64) std::atomic<size_t> m_tail{0};
	alignas(64) std::array<T, N> m_items{};
};

} // namespace audio
