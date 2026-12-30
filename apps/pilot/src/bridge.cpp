#include "pilot/bridge.hpp"

#include <algorithm>
#include <format>
#include <thread>

namespace pilot {

using remote::Error;
using remote::ErrorCode;
using remote::Json;
using remote::Object;
using remote::Outcome;

namespace {

Json Running(const std::vector<remote::Instance> &instances) {
	return remote::List(instances, [](const remote::Instance &i) { return Object({{"app", i.application}, {"pid", i.pid}}); });
}

} // namespace

Json Bridge::Applications() const {
	return Object({{"running", Running(remote::Discover(m_sockets))}, {"available", remote::List(kApps, [](const AppInfo &a) { return Object({{"app", a.name}, {"summary", a.summary}}); })}});
}

Result<remote::Instance, Error> Bridge::Select(std::string_view app) const {
	std::vector<remote::Instance> all = remote::Discover(m_sockets), found;
	for (const remote::Instance &i : all)
		if (app.empty() || i.application == app || std::to_string(i.pid) == app)
			found.push_back(i);
	if (found.size() == 1)
		return Ok(std::move(found.front()));
	if (found.size() > 1)
		return Err(Error{ErrorCode::InvalidParams, "several applications match: say which one, by its name or its pid", Object({{"running", Running(found)}})});
	if (all.empty())
		return Err(Error{ErrorCode::Connection, "no application accepts requests: launch one, or ask the user to turn on 'Control by programs' in its Settings menu"});
	return Err(Error{ErrorCode::NotFound, std::format("'{}' is not running, or does not accept requests", app), Object({{"running", Running(all)}})});
}

Outcome Bridge::Call(std::string_view app, std::string_view method, const Json &params, std::chrono::milliseconds timeout) {
	const auto target = Select(app);
	if (!target)
		return Err(target.Error());
	auto it = m_connections.find(target->path);
	if (it == m_connections.end() || !it->second.Connected()) {
		auto opened = remote::Connection::Open(target->path);
		if (!opened)
			return Err(Error{ErrorCode::Connection, std::format("{} cannot be reached: {}", target->application, opened.Error())});
		it = m_connections.insert_or_assign(target->path, std::move(opened.Value())).first;
	}
	return it->second.Call(method, params, timeout);
}

Outcome Bridge::Launch(std::string app, std::vector<std::string> arguments) {
	const auto started = pilot::Launch({.app = std::move(app), .arguments = std::move(arguments), .binaries = m_binaries, .sockets = m_sockets});
	if (!started)
		return Err(started.Error());
	const std::string pid = std::to_string(started->pid);
	Outcome state = Call(pid, "app.state", nullptr, std::chrono::seconds(60));
	if (!state)
		return state;
	return Ok(Object({{"app", started->application}, {"pid", started->pid}, {"state", *state}}));
}

Outcome Bridge::Quit(std::string_view app, bool discard) {
	const auto target = Select(app);
	if (!target)
		return Err(target.Error());
	const std::string pid = std::to_string(target->pid);
	if (Outcome asked = Call(pid, "app.quit", Object({{"discard", discard}}), std::chrono::seconds(30)); !asked)
		return asked;
	const auto gone = [&] { return std::ranges::none_of(remote::Discover(m_sockets), [&](const remote::Instance &i) { return i.pid == target->pid; }); };
	for (int i = 0; i < 200 && !gone(); ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	m_connections.erase(target->path);
	return Ok(Object({{"app", target->application}, {"pid", target->pid}, {"closed", gone()}}));
}

} // namespace pilot
