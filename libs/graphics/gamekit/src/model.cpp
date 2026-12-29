// Modèles Wavefront OBJ/MTL.
#include "gamekit/model.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <core/log.hpp>

namespace gamekit {
namespace {

std::string_view Trim(std::string_view s) {
	while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
		s.remove_prefix(1);
	while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
		s.remove_suffix(1);
	return s;
}

std::vector<std::string_view> Split(std::string_view s) {
	std::vector<std::string_view> out;
	while (!s.empty()) {
		while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
			s.remove_prefix(1);
		if (s.empty())
			break;
		const size_t end = s.find_first_of(" \t");
		out.push_back(s.substr(0, end));
		s.remove_prefix(end == std::string_view::npos ? s.size() : end);
	}
	return out;
}

std::string_view NextLine(std::string_view &text) {
	const size_t nl = text.find('\n');
	std::string_view line = text.substr(0, nl);
	text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
	return Trim(line);
}

float Float(std::string_view s) {
	const std::string tmp(s);
	return std::strtof(tmp.c_str(), nullptr);
}

std::optional<int> Int(std::string_view s) {
	int value = 0;
	const auto result = std::from_chars(s.data(), s.data() + s.size(), value);
	if (result.ec != std::errc{})
		return std::nullopt;
	return value;
}

int Resolve(int index, size_t count) {
	if (index > 0)
		return index - 1;
	if (index < 0)
		return int(count) + index;
	return -1;
}

uint8_t Byte(float v) {
	return uint8_t(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f);
}

sdl3::LinearColor LinearOf(const math::FVector3 &srgb) {
	return sdl3::Srgb(Byte(srgb.x), Byte(srgb.y), Byte(srgb.z));
}

sdl3::Material MakeMaterial(const ObjMaterialDef &def) {
	sdl3::Material m = sdl3::Material::Pbr(LinearOf(def.color), std::clamp(def.metallic, 0.f, 1.f), std::clamp(def.roughness, 0.04f, 1.f));
	m.opacity = std::clamp(def.opacity, 0.05f, 1.f);
	m.emissive = def.emissive;
	m.castShadow = m.opacity >= 0.99f;
	m.doubleSided = m.opacity < 0.99f;
	return m;
}

struct Accumulator {
	sdl3::MeshData mesh;
	sdl3::Material material;
};

} // namespace

MaterialTable ParseMtl(std::string_view text) {
	MaterialTable table;
	ObjMaterialDef current;
	std::string currentName;
	bool active = false;
	while (!text.empty()) {
		const std::string_view line = NextLine(text);
		if (line.empty() || line.front() == '#')
			continue;
		const std::vector<std::string_view> t = Split(line);
		if (t.empty())
			continue;
		if (t[0] == "newmtl") {
			if (active && !currentName.empty())
				table[currentName] = current;
			current = {};
			currentName = t.size() > 1 ? std::string(t[1]) : std::string();
			active = true;
		} else if (t[0] == "Kd" && t.size() >= 4) {
			current.color = {Float(t[1]), Float(t[2]), Float(t[3])};
		} else if (t[0] == "Ks" && t.size() >= 2) {
			current.metallic = Float(t[1]);
		} else if (t[0] == "Ns" && t.size() >= 2) {
			current.roughness = std::clamp(Float(t[1]) / 1000.f, 0.04f, 1.f);
		} else if (t[0] == "d" && t.size() >= 2) {
			current.opacity = Float(t[1]);
		} else if (t[0] == "Ke" && t.size() >= 4) {
			current.emissive = {Float(t[1]), Float(t[2]), Float(t[3])};
		}
	}
	if (active && !currentName.empty())
		table[currentName] = current;
	return table;
}

bool ParseObj(std::string_view text, const MaterialTable &materials, Model &out) {
	out.parts.clear();
	out.bounds = {};
	std::vector<math::FVector3> positions;
	std::vector<math::FVector3> normals;
	std::vector<math::FVector2> uvs;
	std::vector<Accumulator> accumulators;
	std::unordered_map<std::string, size_t> byMaterial;
	std::string currentMaterial;

	const ObjMaterialDef fallback;
	auto accumulator = [&](const std::string &name) -> Accumulator & {
		const auto it = byMaterial.find(name);
		if (it != byMaterial.end())
			return accumulators[it->second];
		const auto def = materials.find(name);
		Accumulator acc;
		acc.material = MakeMaterial(def == materials.end() ? fallback : def->second);
		const size_t index = accumulators.size();
		accumulators.push_back(std::move(acc));
		byMaterial.emplace(name, index);
		return accumulators[index];
	};

	while (!text.empty()) {
		std::string_view line = NextLine(text);
		if (line.empty() || line.front() == '#')
			continue;
		if (line.starts_with("mtllib ") || line.starts_with("usemtl ") || line.starts_with("o ") || line.starts_with("g ")) {
			if (line.starts_with("usemtl ")) {
				const std::vector<std::string_view> t = Split(line);
				currentMaterial = t.size() > 1 ? std::string(t[1]) : std::string();
			}
			continue;
		}
		const std::vector<std::string_view> t = Split(line);
		if (t.empty())
			continue;
		if (t[0] == "v" && t.size() >= 4) {
			positions.push_back({Float(t[1]), Float(t[2]), Float(t[3])});
		} else if (t[0] == "vn" && t.size() >= 4) {
			normals.push_back(math::FVector3{Float(t[1]), Float(t[2]), Float(t[3])}.Normalized());
		} else if (t[0] == "vt" && t.size() >= 3) {
			uvs.push_back({Float(t[1]), 1.f - Float(t[2])});
		} else if (t[0] == "f" && t.size() >= 4) {
			struct Corner {
				int v = -1, n = -1, t = -1;
			};
			std::vector<Corner> corners;
			bool valid = true;
			for (size_t i = 1; i < t.size(); ++i) {
				const std::string_view token = t[i];
				const size_t s1 = token.find('/');
				const std::string_view vs = token.substr(0, s1);
				const auto vi = Int(vs);
				if (!vi) {
					valid = false;
					break;
				}
				Corner c;
				c.v = Resolve(*vi, positions.size());
				if (s1 != std::string_view::npos) {
					const std::string_view rest = token.substr(s1 + 1);
					const size_t s2 = rest.find('/');
					if (s2 != std::string_view::npos) {
						if (const auto ti = Int(rest.substr(0, s2)))
							c.t = Resolve(*ti, uvs.size());
						if (const auto ni = Int(rest.substr(s2 + 1)))
							c.n = Resolve(*ni, normals.size());
					} else if (const auto ti = Int(rest)) {
						c.t = Resolve(*ti, uvs.size());
					}
				}
				if (c.v < 0 || size_t(c.v) >= positions.size()) {
					valid = false;
					break;
				}
				corners.push_back(c);
			}
			if (!valid || corners.size() < 3)
				continue;
			Accumulator &acc = accumulator(currentMaterial);
			for (size_t k = 1; k + 1 < corners.size(); ++k) {
				const Corner tri[3] = {corners[0], corners[k], corners[k + 1]};
				math::FVector3 faceNormal = (positions[size_t(tri[1].v)] - positions[size_t(tri[0].v)])
												.Cross(positions[size_t(tri[2].v)] - positions[size_t(tri[0].v)])
												.Normalized();
				if (faceNormal.LengthSq() < 0.5f)
					faceNormal = {0.f, 1.f, 0.f};
				const uint32_t base = uint32_t(acc.mesh.vertices.size());
				for (const Corner &c : tri) {
					sdl3::MeshVertex v;
					v.position = positions[size_t(c.v)];
					v.normal = c.n >= 0 && size_t(c.n) < normals.size() ? normals[size_t(c.n)] : faceNormal;
					v.uv = c.t >= 0 && size_t(c.t) < uvs.size() ? uvs[size_t(c.t)] : math::FVector2{};
					acc.mesh.vertices.push_back(v);
				}
				acc.mesh.indices.push_back(base);
				acc.mesh.indices.push_back(base + 1);
				acc.mesh.indices.push_back(base + 2);
			}
		}
	}

	bool first = true;
	for (Accumulator &acc : accumulators) {
		if (acc.mesh.indices.empty())
			continue;
		const math::FAABB box = acc.mesh.Bounds();
		if (first) {
			out.bounds = box;
			first = false;
		} else {
			out.bounds.min = math::Min(out.bounds.min, box.min);
			out.bounds.max = math::Max(out.bounds.max, box.max);
		}
		out.parts.push_back({std::move(acc.mesh), acc.material});
	}
	return !out.parts.empty();
}

bool LoadModel(const std::filesystem::path &objPath, Model &out) {
	std::ifstream file(objPath, std::ios::binary);
	if (!file)
		return false;
	std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	MaterialTable materials;
	// Charge les .mtl référencés (chemins relatifs au dossier du .obj).
	std::string_view view = text;
	while (!view.empty()) {
		const std::string_view line = NextLine(view);
		if (line.starts_with("mtllib ")) {
			const std::vector<std::string_view> t = Split(line);
			for (size_t i = 1; i < t.size(); ++i) {
				std::ifstream mtl(objPath.parent_path() / std::string(t[i]), std::ios::binary);
				if (!mtl)
					continue;
				const std::string mtlText((std::istreambuf_iterator<char>(mtl)), std::istreambuf_iterator<char>());
				for (auto &[name, def] : ParseMtl(mtlText))
					materials[name] = def;
			}
		}
	}
	Model model;
	if (!ParseObj(text, materials, model))
		return false;
	model.name = objPath.stem().string();
	out = std::move(model);
	return true;
}

bool ModelLibrary::Load(const std::filesystem::path &directory, const std::vector<std::string> &names) {
	bool any = false;
	for (const std::string &name : names) {
		const std::filesystem::path path = directory / (name + ".obj");
		Model model;
		if (!LoadModel(path, model)) {
			core::log::Warn("modèle introuvable ou invalide : {}", path.string());
			continue;
		}
		m_models[name] = std::move(model);
		any = true;
	}
	return any;
}

size_t ModelLibrary::TriangleCount() const noexcept {
	size_t n = 0;
	for (const auto &[name, model] : m_models)
		n += model.TriangleCount();
	return n;
}

bool GpuModels::Upload(sdl3::Renderer3D &renderer, const ModelLibrary &library) {
	for (const auto &[name, model] : library.m_models) {
		std::vector<Part> parts;
		for (const ModelPart &part : model.parts)
			if (const sdl3::MeshId id = renderer.Upload(part.mesh); id != 0)
				parts.push_back({id, part.material});
		if (!parts.empty())
			m_models.insert_or_assign(name, std::move(parts));
	}
	return !m_models.empty();
}

void GpuModels::Draw(sdl3::Renderer3D &renderer, std::string_view name, const math::FMatrix4 &transform, const math::FVector4 &tint) const {
	const auto it = m_models.find(std::string(name));
	if (it == m_models.end())
		return;
	for (const Part &part : it->second)
		renderer.Draw(part.mesh, transform, part.material, tint);
}

} // namespace gamekit
