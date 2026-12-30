#include "sdl3/io/command_runner.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <iterator>
#include <optional>

namespace sdl3 {

namespace {

/// Texte sans séquences d'échappement de terminal (couleurs) ni retours chariot.
std::string PlainText(std::string_view s) {
	std::string out;
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
			for (i += 2; i < s.size() && (s[i] < '@' || s[i] > '~'); ++i) {
			}
			continue;
		}
		if (s[i] != '\r')
			out += s[i];
	}
	return out;
}

} // namespace

bool CommandRunner::Start(std::vector<Command> commands) {
	if (m_running)
		return false;
	Cancel();
	m_running = true;
	m_succeeded = false;
	m_finished = m_result = false;
	m_lastStart = m_lines.size();
	m_thread = std::jthread([this, commands = std::move(commands)](std::stop_token stop) { Run(stop, commands); });
	return true;
}

void CommandRunner::Cancel() {
	if (m_thread.joinable()) {
		m_thread.request_stop();
		m_thread.join();
	}
}

void CommandRunner::Run(std::stop_token stop, const std::vector<Command> &commands) {
	const auto send = [this](std::string line) {
		std::scoped_lock lock(m_mutex);
		m_received.push_back(std::move(line));
	};
	bool ok = true;
	for (const Command &command : commands) {
		send("$ " + command.title);
		auto process = Process::Create(command.options);
		if (!process) {
			send(std::format("{} : {}", command.title, process.Error()));
			ok = false;
			break;
		}
		auto out = process.Value().StdoutStream();
		std::string pending;
		char buffer[4096];
		std::optional<int> exitCode;
		for (bool killed = false;;) {
			if (stop.stop_requested() && !killed)
				killed = process.Value().Kill(false);
			const size_t n = out ? out->Read(buffer, sizeof buffer) : 0; // ne bloque pas
			pending.append(buffer, n);
			for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1))
				send(PlainText(std::string_view(pending).substr(0, end)));
			if (n > 0)
				continue;
			if (exitCode) // terminé, et plus rien à lire
				break;
			if (const auto code = process.Value().Wait(false))
				exitCode = *code;
			else
				std::this_thread::sleep_for(std::chrono::milliseconds(15));
		}
		if (!pending.empty())
			send(PlainText(pending));
		if (ok = *exitCode == 0 && !stop.stop_requested(); !ok)
			break;
	}
	std::scoped_lock lock(m_mutex);
	m_finished = true;
	m_result = ok;
}

bool CommandRunner::Poll() {
	if (!m_running)
		return false;
	bool finished = false;
	{
		std::scoped_lock lock(m_mutex);
		m_revision += m_received.size();
		std::ranges::move(m_received, std::back_inserter(m_lines));
		m_received.clear();
		finished = m_finished;
		m_succeeded = m_result;
	}
	if (constexpr size_t kMax = 20000; m_lines.size() > kMax) {
		const size_t drop = m_lines.size() - kMax;
		m_lines.erase(m_lines.begin(), m_lines.begin() + std::ptrdiff_t(drop));
		m_lastStart -= std::min(m_lastStart, drop);
	}
	if (finished)
		m_running = false;
	return finished;
}

std::string CommandRunner::LastOutput() const {
	std::string out;
	for (size_t i = m_lastStart; i < m_lines.size(); ++i)
		(out += m_lines[i]) += '\n';
	return out;
}

void CommandRunner::Print(std::string line) {
	m_lines.push_back(std::move(line));
	++m_revision;
}

void CommandRunner::Clear() {
	m_lines.clear();
	m_lastStart = 0;
	++m_revision;
}

} // namespace sdl3
