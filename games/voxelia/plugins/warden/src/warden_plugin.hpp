#pragma once
/// Plugin « warden » : modération d'un serveur.
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <warden/warden.hpp>

namespace guard {

using namespace voxelia::sdk;

/// Un modérateur n'est ni filtré ni arrêté par une zone.
[[nodiscard]] inline bool Trusted(Entity p) {
	const std::string role = entity::Role(p);
	return role == "admin" || role == "developer";
}

void RegisterZones();  ///< /zone, blocs protégés
void RegisterChat();   ///< filtre de la discussion
void RegisterBlocks(); ///< journal des blocs posés et cassés
void RegisterStaff();  ///< sanctions, /warn, /warden

} // namespace guard
