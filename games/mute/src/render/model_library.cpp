// Définitions de mute/render/model_library.hpp
#include "mute/render/model_library.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

#include <dataio/documents/gltf.hpp>
#include <dataio/json.hpp>
#include <sdl3/render/image_ops.hpp>

#include "mute/core/types.hpp"

namespace mute {

namespace {

/// Matières lumineuses de `tools/palette.py` : force de l'émission.
float GlowOf(std::string_view material) {
	constexpr std::array<std::pair<std::string_view, float>, 11> kGlow = {{{"Tube", 5.f}, {"ExitGreen", 2.6f}, {"Screen", 1.3f}, {"LedRed", 3.f}, {"LedAmber", 2.4f},
																			{"Lens", 3.f}, {"Eye", 2.6f}, {"EyePale", 1.6f}, {"CandleFlame", 2.8f}, {"Ember", 2.2f}, {"SpectralGlow", 1.8f}}};
	for (const auto &[name, strength] : kGlow)
		if (name == material)
			return strength;
	return 0.f;
}

math::FVector3 ReadVec(const dataio::NodePtr &node) {
	if (!node || !node->IsArray() || node->GetSize() < 3)
		return {};
	return {node->At(0)->AsFloat(), node->At(1)->AsFloat(), node->At(2)->AsFloat()};
}

} // namespace

void SmoothNormals(sdl3::MeshData &mesh, float degrees) {
	const float limit = std::cos(degrees * math::DEG2RAD);
	const size_t corners = mesh.indices.size() - mesh.indices.size() % 3;
	std::vector<math::FVector3> faces(corners / 3); // longueur : deux fois l'aire
	for (size_t f = 0; f < faces.size(); ++f) {
		const auto &a = mesh.vertices[mesh.indices[f * 3]].position, &b = mesh.vertices[mesh.indices[f * 3 + 1]].position, &c = mesh.vertices[mesh.indices[f * 3 + 2]].position;
		faces[f] = (b - a).Cross(c - a);
	}
	const auto key = [](const math::FVector3 &p) { return std::tuple(std::lround(p.x * 5000.f), std::lround(p.y * 5000.f), std::lround(p.z * 5000.f)); };
	std::map<std::tuple<long, long, long>, std::vector<uint32_t>> around;
	for (size_t i = 0; i < corners; ++i)
		around[key(mesh.vertices[mesh.indices[i]].position)].push_back(uint32_t(i / 3));
	sdl3::MeshData out;
	out.vertices.reserve(corners);
	out.indices.reserve(corners);
	std::map<std::tuple<long, long, long, long, long, long, long, long>, uint32_t> seen;
	for (size_t i = 0; i < corners; ++i) {
		const math::FVector3 own = faces[i / 3].Normalized();
		if (own.LengthSq() < 0.5f && i % 3 == 0) { // triangle plat
			i += 2;
			continue;
		}
		sdl3::MeshVertex v = mesh.vertices[mesh.indices[i]];
		math::FVector3 sum{};
		for (const uint32_t f : around[key(v.position)])
			if (faces[f].Normalized().Dot(own) >= limit)
				sum = sum + faces[f];
		v.normal = sum.LengthSq() > 1e-16f ? sum.Normalized() : own;
		const auto [x, y, z] = key(v.position);
		const auto id = std::tuple(x, y, z, std::lround(v.normal.x * 200.f), std::lround(v.normal.y * 200.f), std::lround(v.normal.z * 200.f), std::lround(v.uv.x * 2000.f), std::lround(v.uv.y * 2000.f));
		const auto [it, fresh] = seen.try_emplace(id, uint32_t(out.vertices.size()));
		if (fresh)
			out.vertices.push_back(v);
		out.indices.push_back(it->second);
	}
	mesh = std::move(out);
}

sdl3::TextureId ModelLibrary::Texture(sdl3::Renderer3D &renderer, const std::string &path) {
	if (const auto it = m_textures.find(path); it != m_textures.end())
		return it->second;
	sdl3::TextureId id = 0;
	if (const auto image = sdl3::LoadImageRgba(path); image.IsOk()) {
		const sdl3::Surface &src = image.Value();
		const int w = src.GetWidth() / 2, h = src.GetHeight() / 2, pitch = src.Get()->pitch;
		if (w > 0 && h > 0) {
			// Moitié de la définition : suffisant à l'échelle d'une pièce. La clarté sert de relief.
			std::vector<uint8_t> rgba(size_t(w) * size_t(h) * 4);
			for (int y = 0; y < h; ++y)
				for (int x = 0; x < w; ++x) {
					int sum[3] = {};
					for (int k = 0; k < 4; ++k) {
						const uint8_t *p = src.Pixels() + (y * 2 + k / 2) * pitch + (x * 2 + k % 2) * 4;
						for (int c = 0; c < 3; ++c)
							sum[c] += p[c];
					}
					uint8_t *q = &rgba[(size_t(y) * size_t(w) + size_t(x)) * 4];
					for (int c = 0; c < 3; ++c)
						q[c] = uint8_t(sum[c] / 4);
					q[3] = uint8_t((sum[0] * 2 + sum[1] * 5 + sum[2]) / 32);
				}
			id = renderer.CreateTexture(rgba, uint32_t(w), uint32_t(h), true);
		}
	}
	return m_textures[path] = id;
}

std::string ModelLibrary::Load(sdl3::Renderer3D &renderer, std::string_view set) {
	const std::filesystem::path path = ResolveAsset("models/" + std::string(set) + ".gltf");
	std::filesystem::path indexPath = path;
	indexPath.replace_extension(".json");
	auto loaded = dataio::gltf::LoadFile(String(path.string()), true);
	if (!loaded.IsOk())
		return path.string() + " : " + std::string(loaded.Error().GetData(), loaded.Error().GetSize());
	const auto index = dataio::LoadJsonFile(indexPath.string());
	if (!index || !index.Value()->IsObject())
		return "index illisible : " + indexPath.string();
	const dataio::gltf::Document &doc = loaded.Value();
	std::vector<sdl3::Material> materials;
	for (const dataio::gltf::Material &m : doc.materials) {
		sdl3::Material out = sdl3::Material::Pbr({m.baseColor[0], m.baseColor[1], m.baseColor[2]}, m.metallic, std::max(0.05f, m.roughness));
		out.opacity = m.baseColor[3];
		if (m.baseColorTexture.IsSet()) {
			const int image = doc.textures[size_t(m.baseColorTexture.index)].source;
			out.texture = Texture(renderer, std::string(doc.ResolveUri(doc.images[size_t(image)].uri).View()));
			out.bump = 0.004f;
		}
		if (const float glow = GlowOf(std::string_view(m.name.View())); glow > 0.f) {
			out.emissive = out.color * glow;
			out.castShadow = false;
		}
		out.castShadow = out.castShadow && out.opacity >= 1.f;
		materials.push_back(out);
	}
	// Les nœuds nommés sont des parents : la géométrie est sur leur enfant.
	std::string error;
	for (const dataio::gltf::Node &node : doc.nodes) {
		const std::string_view full = node.name.View();
		const size_t first = full.find('.'), last = full.rfind('.');
		if (first == std::string_view::npos)
			continue;
		const std::string name(full.substr(0, first)), part(first == last ? std::string_view{} : full.substr(first + 1, last - first - 1));
		const std::string material(full.substr(last + 1));
		const dataio::NodePtr info = index.Value()->Get(name.c_str());
		if (!info || !info->IsObject())
			continue;
		std::vector<const dataio::gltf::Node *> holders{&node};
		for (const int child : node.children)
			holders.push_back(&doc.nodes[size_t(child)]);
		const math::FVector3 origin = ReadVec(info->Get("origin"));
		const dataio::NodePtr pivots = info->Get("pivots");
		const math::FVector3 pivot = pivots && pivots->IsObject() && !part.empty() ? ReadVec(pivots->Get(part.c_str())) : math::FVector3{};
		for (const dataio::gltf::Node *holder : holders) {
			if (holder->mesh < 0)
				continue;
			math::FVector3 at{node.translation[0], node.translation[1], node.translation[2]};
			if (holder != &node)
				at = at + math::FVector3{holder->translation[0], holder->translation[1], holder->translation[2]};
			for (const dataio::gltf::Primitive &prim : doc.meshes[size_t(holder->mesh)].primitives) {
				const auto positions = doc.ReadFloats(prim.Find("POSITION"));
				const auto indices = doc.ReadIndices(prim.indices);
				if (!positions.IsOk() || !indices.IsOk()) {
					error = name + " : géométrie illisible";
					continue;
				}
				std::vector<float> uvs;
				if (const int uv = prim.Find("TEXCOORD_0"); uv >= 0)
					if (auto read = doc.ReadFloats(uv); read.IsOk())
						uvs = std::move(read.Value());
				sdl3::MeshData data;
				data.vertices.resize(positions.Value().size() / 3);
				for (size_t i = 0; i < data.vertices.size(); ++i) {
					const float *p = &positions.Value()[i * 3];
					data.vertices[i].position = math::FVector3{p[0], p[1], p[2]} + at - origin - pivot;
					if (uvs.size() >= i * 2 + 2)
						data.vertices[i].uv = {uvs[i * 2], uvs[i * 2 + 1]};
				}
				data.indices = indices.Value();
				SmoothNormals(data, 50.f);
				if (data.indices.empty())
					continue;
				Model &model = m_models[name];
				model.name = name;
				model.box = {ReadVec(info->Get("min")), ReadVec(info->Get("max"))};
				auto slot = std::find_if(model.parts.begin(), model.parts.end(), [&](const ModelPart &p) { return p.name == part; });
				if (slot == model.parts.end())
					slot = model.parts.insert(model.parts.end(), ModelPart{part, pivot, {}});
				ModelMesh mesh;
				mesh.mesh = renderer.Upload(data);
				mesh.material = prim.material >= 0 ? materials[size_t(prim.material)] : sdl3::Material{};
				mesh.accent = material == "Accent";
				mesh.glow = GlowOf(material) > 0.f;
				mesh.index = m_meshes++;
				slot->meshes.push_back(mesh);
			}
		}
	}
	return error;
}

const Model *ModelLibrary::Find(std::string_view name) const {
	const auto it = m_models.find(name);
	return it != m_models.end() ? &it->second : nullptr;
}

} // namespace mute
