#include "remote_ui/service.hpp"

namespace remote {

AppService::AppService(app::Application &app, std::string application, std::string summary)
	: m_api(std::move(application), std::move(summary)), m_driver(app), m_server(m_api) {
	m_driver.Register(m_api);
}

void AppService::BeforeEvents() {
	m_driver.BeforeEvents(); // écarte la souris réelle avant que le geste ne dépose ses évènements
	if (m_server.Listening())
		m_server.Poll();
	else
		m_api.Poll(); // service coupé pendant un appel : il se termine
}

} // namespace remote
