// Date et heure locales (voir clock.hpp).
#include "core/clock.hpp"

namespace core {

std::tm LocalTime(std::time_t t) noexcept {
	std::tm tm{};
#if defined(_WIN32)
	localtime_s(&tm, &t);
#else
	localtime_r(&t, &tm);
#endif
	return tm;
}

std::string LocalTimeText(const char *format, std::time_t t) {
	const std::tm tm = LocalTime(t);
	char text[512];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral" // format choisi par l'appelant, comme strftime
	const size_t n = std::strftime(text, sizeof text, format, &tm);
#pragma GCC diagnostic pop
	return {text, n};
}

} // namespace core
