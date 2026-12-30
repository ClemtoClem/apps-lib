#include "sandbox/render/image_render.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>

#include <dataio/documents/gltf_writer.hpp>
#include <sdl3/render/image.hpp>

#include "sandbox/game/session.hpp"
#include "sandbox/modeling/triangulate.hpp"
#include "sandbox/render/scene_view.hpp"

namespace sandbox {

namespace fs = std::filesystem;

namespace {

constexpr float kGamma = 2.2f; // celui du post-traitement (post.frag)

/// Géométrie du monde : libre puis groupes visibles, avec leur transformation.
template <typename Fn> void ForEachVisible(const Document &doc, Fn &&fn) {
	if (doc.Root().FaceCount() > 0)
		fn(String("root"), doc.Root(), math::FMatrix4::Identity());
	for (const Entity &e : doc.Entities())
		if (doc.IsVisible(e) && e.model.FaceCount() > 0)
			fn(e.name, e.model, e.transform);
}

pathtrace::Lamp LampFrom(const math::FVector3 &position, const math::FVector3 &color, float range) {
	pathtrace::Lamp lamp;
	lamp.position = position;
	lamp.color = color;
	lamp.range = range;
	return lamp;
}

} // namespace

Picture Downsample(const Picture &source, int factor) {
	if (factor <= 1 || source.Empty())
		return source;
	static const std::array<float, 256> kLinear = [] {
		std::array<float, 256> t{};
		for (size_t i = 0; i < t.size(); ++i)
			t[i] = std::pow(float(i) / 255.f, kGamma);
		return t;
	}();
	Picture out;
	out.width = source.width / factor;
	out.height = source.height / factor;
	out.rgba.resize(size_t(out.width) * size_t(out.height) * 4);
	const float weight = 1.f / float(factor * factor);
	jobs::ParallelFor(0, size_t(out.height), 16, [&](size_t row) {
		for (int x = 0; x < out.width; ++x) {
			float sum[4] = {};
			for (int j = 0; j < factor; ++j)
				for (int i = 0; i < factor; ++i) {
					const uint8_t *p = &source.rgba[((row * size_t(factor) + size_t(j)) * size_t(source.width) + size_t(x * factor + i)) * 4];
					for (int c = 0; c < 3; ++c)
						sum[c] += kLinear[p[c]];
					sum[3] += float(p[3]);
				}
			uint8_t *q = &out.rgba[(row * size_t(out.width) + size_t(x)) * 4];
			for (int c = 0; c < 3; ++c)
				q[c] = uint8_t(std::pow(sum[c] * weight, 1.f / kGamma) * 255.f + 0.5f);
			q[3] = uint8_t(sum[3] * weight + 0.5f);
		}
	});
	return out;
}

Option<String> SavePicture(const Picture &picture, const fs::path &file) {
	if (picture.Empty())
		return Some(Phrase("sandbox.msg.empty.image"));
	auto surface = sdl3::Surface::CreateFromPixels(picture.width, picture.height, sdl3::PixelFormat::RGBA32, picture.rgba.data(), picture.width * 4);
	if (!surface)
		return Some(String(surface.Error()));
	const std::string extension = file.extension().string();
	const String path(file.string());
	const auto saved = extension == ".jpg" || extension == ".jpeg" ? sdl3::ImgSaveJpg(surface.Value(), path, 95) : extension == ".webp" ? sdl3::ImgSaveWebp(surface.Value(), path, 0.95f) : sdl3::ImgSavePng(surface.Value(), path);
	if (!saved)
		return Some(Phrase("sandbox.msg.detail", file.string(), saved.Error()));
	return NONE;
}

pathtrace::Camera TraceCamera(const sdl3::Camera3D &camera) {
	pathtrace::Camera out;
	out.position = camera.position;
	out.target = camera.target;
	out.up = camera.up;
	out.fovY = camera.fovY;
	out.orthographic = camera.orthographic;
	out.orthoHeight = camera.orthoHeight;
	return out;
}

pathtrace::Scene TraceScene(const Document &doc, const fs::path &folder, std::vector<String> *warnings) {
	pathtrace::Scene scene;
	const auto add = [&](const modeling::Material &m) {
		const sdl3::Material s = SurfaceFor(m);
		pathtrace::Material t;
		t.color = s.color;
		t.metallic = s.metallic;
		t.roughness = s.roughness;
		t.opacity = s.opacity;
		t.emissive = s.emissive;
		t.unlit = s.unlit;
		t.bump = s.bump;
		if (const MaterialImage image = BuildMaterialImage(m, folder, 1024); !image.Empty())
			t.texture = scene.AddTexture(pathtrace::Texture::FromRgba(image.rgba, image.width, image.height, true));
		else if (!image.error.IsEmpty() && warnings)
			warnings->push_back(image.error);
		return scene.AddMaterial(t);
	};
	for (const modeling::Material &m : doc.Materials())
		(void)add(m); // mêmes indices que la palette
	const int fallback = add({String(), {0.93f, 0.92f, 0.88f, 1.f}}); // comme la vue 3D
	ForEachVisible(doc, [&](const String &, const modeling::Model &model, const math::FMatrix4 &transform) {
		const modeling::MeshData mesh = modeling::BuildMesh(model);
		for (const modeling::MeshGroup &g : mesh.groups) {
			const bool known = g.material < doc.Materials().size();
			scene.AddMesh({mesh.positions, mesh.normals, mesh.uvs, std::span(mesh.indices).subspan(g.start, g.count), known ? int(g.material) : fallback}, transform);
		}
	});
	const sdl3::Lighting light = LightingFor(doc, false);
	pathtrace::Sky &sky = scene.sky;
	sky.zenith = light.environment.zenith;
	sky.horizon = light.environment.horizon;
	sky.ground = light.environment.ground;
	sky.intensity = light.environment.intensity;
	sky.sunDirection = light.sun.direction;
	sky.sunColor = light.sun.color;
	sky.sunIntensity = light.sun.intensity;
	sky.fogColor = light.environment.fogColor;
	sky.fogDensity = light.environment.fogDensity;
	for (const Entity &e : doc.Entities()) {
		if (!e.behavior.light || !doc.IsVisible(e))
			continue;
		const math::FAABB box = doc.WorldBounds(e);
		sdl3::Lighting one;
		game::AddLamp(e.behavior, e.transform, box.Center(), one);
		// L'ampoule ou l'abat-jour qui entoure la lampe ne la masque pas (comme en temps réel).
		const float around = box.min.x <= box.max.x ? box.Extent().Length() * 1.01f : 0.f;
		for (const sdl3::PointLight &p : one.points) {
			pathtrace::Lamp lamp = LampFrom(p.position, p.color * p.intensity, p.range);
			lamp.radius = around;
			scene.AddLamp(lamp);
		}
		for (const sdl3::SpotLight &s : one.spots) {
			pathtrace::Lamp lamp = LampFrom(s.position, s.color * s.intensity, s.range);
			lamp.radius = around;
			lamp.direction = s.direction;
			lamp.cosOuter = std::cos(s.angle);
			lamp.cosInner = std::cos(s.angle * (1.f - s.penumbra));
			scene.AddLamp(lamp);
		}
	}
	return scene;
}

// ── Tâche de fond ─────────────────────────────────────────────────────────────

ImageTracer::~ImageTracer() { Stop(); }

void ImageTracer::Stop() {
	m_cancel.store(true, std::memory_order_relaxed);
	if (m_thread.joinable())
		m_thread.join();
}

void ImageTracer::Start(const Document &doc, const fs::path &folder, const sdl3::Camera3D &camera, const RenderSettings &requested, unsigned threads) {
	Stop();
	const RenderSettings settings = requested.Clamped();
	m_cancel.store(false);
	m_samples.store(0);
	m_seconds.store(0.0);
	m_target = settings.samples;
	m_warnings.clear();
	{
		const std::scoped_lock lock(m_mutex);
		m_picture = {};
	}
	auto scene = std::make_unique<pathtrace::Scene>(TraceScene(doc, folder, &m_warnings));
	pathtrace::Camera view = TraceCamera(camera);
	view.aperture = settings.aperture;
	const float exposure = doc.Environment().exposure;
	m_running.store(true, std::memory_order_release);
	if (threads == 0)
		threads = std::max(1u, std::thread::hardware_concurrency() > 3 ? std::thread::hardware_concurrency() - 3 : 1u);
	m_thread = std::jthread([this, scene = std::move(scene), view, settings, exposure, threads] {
		const auto begin = std::chrono::steady_clock::now();
		scene->Build();
		jobs::ThreadPool pool(threads); // à part : le pool commun reste libre pour l'interface
		pathtrace::Settings options;
		options.maxBounces = settings.bounces;
		options.showSky = !settings.transparent;
		if (settings.transparent)
			options.background = {};
		pathtrace::Film film(uint32_t(settings.width), uint32_t(settings.height));
		double published = -1.0;
		for (int i = 0; i < settings.samples; ++i) {
			if (!pathtrace::RenderPass(*scene, view, options, film, pool, &m_cancel))
				break;
			const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
			m_seconds.store(elapsed, std::memory_order_relaxed);
			m_samples.store(i + 1, std::memory_order_release);
			// La conversion coûte autant qu'une passe légère : au plus deux images publiées par seconde.
			if (i + 1 == settings.samples || published < 0.0 || elapsed - published > 0.5) {
				published = elapsed;
				Picture picture{settings.width, settings.height, film.Resolve(exposure, 1.1f, settings.transparent)}; // saturation : celle de `sdl3::Post`
				const std::scoped_lock lock(m_mutex);
				m_picture = std::move(picture);
				++m_version;
			}
		}
		if (m_cancel.load() && film.Samples() > 0) { // arrêt demandé : dernier état
			Picture picture{settings.width, settings.height, film.Resolve(exposure, 1.1f, settings.transparent)};
			const std::scoped_lock lock(m_mutex);
			m_picture = std::move(picture);
			++m_version;
		}
		m_running.store(false, std::memory_order_release);
	});
}

bool ImageTracer::Latest(Picture &out, uint64_t &version) const {
	const std::scoped_lock lock(m_mutex);
	if (version == m_version || m_picture.Empty())
		return false;
	version = m_version;
	out = m_picture;
	return true;
}

// ── glTF ──────────────────────────────────────────────────────────────────────

Option<String> ExportGltf(const Document &doc, const fs::path &file, const fs::path &folder) {
	namespace gltf = dataio::gltf;
	gltf::SceneDescription scene;
	scene.generator = String("sandbox");
	scene.smoothTextures = true;
	std::vector<modeling::Material> palette = doc.Materials();
	palette.push_back({String("default"), {0.93f, 0.92f, 0.88f, 1.f}});
	for (size_t i = 0; i < palette.size(); ++i) {
		const modeling::Material &m = palette[i];
		const sdl3::Material s = SurfaceFor(m);
		gltf::MaterialDescription d;
		d.name = m.name;
		d.baseColor[0] = s.color.x;
		d.baseColor[1] = s.color.y;
		d.baseColor[2] = s.color.z;
		d.baseColor[3] = s.opacity;
		d.alphaMask = false;
		d.alphaBlend = s.opacity < 1.f;
		d.metallic = s.metallic;
		d.roughness = s.roughness;
		d.emissive[0] = s.emissive.x;
		d.emissive[1] = s.emissive.y;
		d.emissive[2] = s.emissive.z;
		modeling::Material flat = m;
		flat.bump = 0.f; // couleur seule : l'alpha d'une image glTF est une opacité
		if (MaterialImage image = BuildMaterialImage(flat, folder, 1024); !image.Empty()) {
			const fs::path name = file.stem().string() + "_" + std::to_string(i) + ".png";
			if (const auto error = SavePicture({int(image.width), int(image.height), std::move(image.rgba)}, file.parent_path() / name))
				return error;
			d.baseColorUri = String(name.string());
		} else if (!image.error.IsEmpty()) {
			return Some(image.error);
		}
		scene.materials.push_back(std::move(d));
	}
	ForEachVisible(doc, [&](const String &name, const modeling::Model &model, const math::FMatrix4 &transform) {
		const modeling::MeshData mesh = modeling::BuildMesh(model);
		// Un maillage par matériau (une primitive chacun), rattachés au nœud du groupe. Les sommets
		// sont écrits dans le repère du monde : un nœud glTF ne porte pas de cisaillement.
		gltf::NodeDescription parent;
		parent.name = name;
		const int owner = int(scene.nodes.size());
		scene.nodes.push_back(parent);
		std::map<uint32_t, gltf::MeshDescription> parts;
		std::map<uint32_t, std::map<uint32_t, uint32_t>> remaps;
		const math::FVector3 c0 = transform.TransformDirection({1.f, 0.f, 0.f}), c1 = transform.TransformDirection({0.f, 1.f, 0.f}), c2 = transform.TransformDirection({0.f, 0.f, 1.f});
		const bool flipped = c0.Cross(c1).Dot(c2) < 0.f;
		const float side = flipped ? -1.f : 1.f;
		for (const modeling::MeshGroup &g : mesh.groups) {
			const uint32_t material = g.material < doc.Materials().size() ? g.material : uint32_t(palette.size() - 1);
			gltf::MeshDescription &part = parts[material];
			auto &remap = remaps[material];
			part.material = int(material);
			part.name = name;
			for (uint32_t t = g.start; t + 2 < g.start + g.count; t += 3)
				for (const uint32_t k : {0u, flipped ? 2u : 1u, flipped ? 1u : 2u}) {
					const uint32_t source = mesh.indices[t + k];
					const auto [it, added] = remap.try_emplace(source, uint32_t(part.positions.size() / 3));
					if (added) {
						const math::FVector3 p = transform.TransformPoint(mesh.positions[source]), &ln = mesh.normals[source];
						const math::FVector3 n = ((c1.Cross(c2) * ln.x + c2.Cross(c0) * ln.y + c0.Cross(c1) * ln.z) * side).Normalized();
						part.positions.insert(part.positions.end(), {p.x, p.y, p.z});
						part.normals.insert(part.normals.end(), {n.x, n.y, n.z});
						part.uvs.insert(part.uvs.end(), {mesh.uvs[source].x, mesh.uvs[source].y});
					}
					part.indices.push_back(it->second);
				}
		}
		for (auto &[material, part] : parts) {
			gltf::NodeDescription node;
			node.name = palette[material].name;
			node.parent = owner;
			node.mesh = int(scene.meshes.size());
			scene.nodes.push_back(node);
			scene.meshes.push_back(std::move(part));
		}
	});
	if (scene.meshes.empty())
		return Some(Phrase("sandbox.msg.no.visible.face.to.export"));
	return gltf::SaveScene(String(file.string()), scene);
}

} // namespace sandbox
