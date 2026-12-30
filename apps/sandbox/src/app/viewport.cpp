#include "sandbox/app/viewport.hpp"

#include "sandbox/phrase.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "sandbox/modeling/operations.hpp"
#include "sandbox/modeling/triangulate.hpp"

namespace sandbox {

namespace {

constexpr float kAxisLength = 1000.f;

uint64_t Mix(uint64_t h, uint64_t v) { return (h ^ v) * 0x100000001b3ull; }

} // namespace

bool Viewport::Init(sdl3::GpuDevice &device) {
	m_r3d = sdl3::Renderer3D::Create(device, 4096);
	return m_r3d != nullptr;
}

void Viewport::SetMaterialFolder(std::filesystem::path folder) {
	if (folder == m_materialFolder)
		return;
	m_materialFolder = std::move(folder);
	for (TextureSlot &t : m_textures)
		if (t.built && !t.built->image.IsEmpty())
			t.built.reset(); // chemins relatifs : à relire
}

void Viewport::SyncTextures(const Document &doc) {
	const std::vector<modeling::Material> &palette = doc.Materials();
	for (size_t i = palette.size(); i < m_textures.size(); ++i)
		m_r3d->ReleaseTexture(m_textures[i].id);
	m_textures.resize(palette.size());
	for (size_t i = 0; i < palette.size(); ++i) {
		TextureSlot &slot = m_textures[i];
		const modeling::Material &m = palette[i];
		if (slot.built && *slot.built == m)
			continue;
		// Une image ne dépend que de son fichier et de la présence d'un relief ; un motif, de ses couleurs.
		const bool same = slot.built && slot.built->image == m.image && PatternOf(*slot.built) == PatternOf(m) && slot.built->kind == m.kind &&
						  (slot.built->bump != 0.f) == (m.bump != 0.f) && (!m.image.IsEmpty() || (slot.built->color == m.color && slot.built->accent == m.accent));
		slot.built = m;
		if (same)
			continue;
		const MaterialImage image = BuildMaterialImage(m, m_materialFolder);
		if (!image.error.IsEmpty())
			m_warnings.push_back(image.error);
		if (image.Empty()) {
			m_r3d->ReleaseTexture(slot.id);
			slot.id = 0;
		} else if (slot.id == 0 || !m_r3d->ReplaceTexture(slot.id, image.rgba, image.width, image.height, true)) {
			slot.id = m_r3d->CreateTexture(image.rgba, image.width, image.height, true);
		}
	}
}

sdl3::Material Viewport::MaterialFor(const Document &doc, uint32_t index, float opacity) const {
	static const modeling::Material kFallback{String(), {0.93f, 0.92f, 0.88f, 1.f}};
	const bool known = index < doc.Materials().size();
	sdl3::Material m = SurfaceFor(known ? doc.Materials()[index] : kFallback, opacity);
	if (known && index < m_textures.size())
		m.texture = m_textures[index].id;
	return m;
}

void Viewport::Sync(const modeling::Model &model, Cache &cache) {
	if (cache.revision == model.Revision())
		return;
	cache.revision = model.Revision();
	const modeling::MeshData mesh = modeling::BuildMesh(model);
	// Un maillage sdl3 par matériau (les groupes du noyau peuvent se répéter).
	std::map<uint32_t, sdl3::MeshData> byMaterial;
	for (const modeling::MeshGroup &g : mesh.groups) {
		sdl3::MeshData &out = byMaterial[g.material == modeling::INVALID_ID ? 0u : g.material];
		std::unordered_map<uint32_t, uint32_t> remap;
		for (uint32_t i = g.start; i < g.start + g.count; ++i) {
			const uint32_t src = mesh.indices[i];
			auto [it, added] = remap.try_emplace(src, uint32_t(out.vertices.size()));
			if (added)
				out.vertices.push_back({mesh.positions[src], mesh.normals[src], mesh.uvs[src]});
			out.indices.push_back(it->second);
		}
	}
	size_t used = 0;
	for (auto &[material, data] : byMaterial) {
		if (used < cache.parts.size()) {
			if (!m_r3d->Replace(cache.parts[used].mesh, data))
				cache.parts[used].mesh = m_r3d->Upload(data);
			cache.parts[used].material = material;
		} else
			cache.parts.push_back({m_r3d->Upload(data), material});
		++used;
	}
	for (size_t i = used; i < cache.parts.size(); ++i)
		m_r3d->Release(cache.parts[i].mesh);
	cache.parts.resize(used);
	SyncEdges(model, cache);
}

void Viewport::SyncEdges(const modeling::Model &model, Cache &cache) {
	cache.revision = model.Revision();
	cache.edges.clear();
	for (modeling::EdgeId e : modeling::VisibleEdges(model)) {
		const modeling::Edge &edge = model.Edges()[e];
		cache.edges.push_back({e, {model.Position(edge.a), model.Position(edge.b)}});
	}
	cache.contours.clear();
	std::map<std::pair<modeling::VertexId, modeling::VertexId>, size_t> soft; // arête adoucie → rang + 1 de son contour
	for (const modeling::Edge &edge : model.Edges())
		if (edge.alive && edge.soft && modeling::LayerVisible(model, edge.layer))
			soft.emplace(std::minmax(edge.a, edge.b), 0);
	if (soft.empty())
		return;
	const auto visit = [&](const modeling::Loop &loop, const modeling::Vec3 &normal) {
		for (size_t i = 0; i < loop.size(); ++i) {
			const modeling::VertexId a = loop[i], b = loop[(i + 1) % loop.size()];
			const auto it = soft.find(std::minmax(a, b));
			if (it == soft.end())
				continue;
			if (it->second == 0) {
				cache.contours.push_back({model.Position(a), model.Position(b), normal, normal * -1.f}); // bord : toujours visible
				it->second = cache.contours.size();
			} else
				cache.contours[it->second - 1].right = normal;
		}
	};
	for (const modeling::Face &face : model.Faces()) {
		if (!face.alive)
			continue;
		visit(face.outer, face.normal);
		for (const modeling::Loop &hole : face.holes)
			visit(hole, face.normal);
	}
}

std::vector<Viewport::Segment> Viewport::Outline(const Cache &cache, const math::FMatrix4 &transform) const {
	std::vector<Segment> out;
	if (cache.contours.empty())
		return out;
	const math::FMatrix4 local = transform.Inverse();
	const math::FVector3 eye = local.TransformPoint(m_camera.position), back = local.TransformDirection(m_camera.position - m_camera.target);
	for (const Cache::Contour &c : cache.contours) {
		const math::FVector3 view = m_camera.orthographic ? back : eye - c.a;
		if ((c.left.Dot(view) > 0.f) == (c.right.Dot(view) > 0.f))
			continue;
		// Avancé vers l'œil (même place à l'écran), sinon la surface en cache la moitié intérieure.
		const auto forward = [&](const math::FVector3 &p) { return p + (m_camera.orthographic ? back * (0.006f * m_camera.orthoHeight / std::max(back.Length(), 1e-6f)) : (eye - p) * 0.006f); };
		out.emplace_back(forward(c.a), forward(c.b));
	}
	return out;
}

void Viewport::DrawFaces(const Document &doc, const modeling::Model &model, Cache &cache, const math::FMatrix4 &transform, float opacity) {
	Sync(model, cache);
	for (const Part &p : cache.parts)
		if (p.mesh)
			m_r3d->Draw(p.mesh, transform, MaterialFor(doc, p.material, opacity));
}

sdl3::LineStyle Viewport::Stroke(uint8_t r, uint8_t g, uint8_t b, uint8_t a, float width) const { return {.r = r, .g = g, .b = b, .a = a, .width = width * m_lineScale}; }

void Viewport::Highlight(std::span<const Segment> segments, const math::FMatrix4 &transform) {
	// Liseré clair sous un trait bleu : lisible sur toutes les couleurs. Ce qui est caché reste deviné.
	const auto draw = [&](sdl3::LineStyle style, bool onTop) {
		style.onTop = onTop;
		for (const auto &[a, b] : segments)
			m_r3d->Line(transform.TransformPoint(a), transform.TransformPoint(b), style);
	};
	draw(Stroke(0, 100, 255, 70, 1.5f), true);
	draw(Stroke(255, 255, 255, 255, 6.f), false);
	draw(Stroke(0, 90, 255, 255, 3.2f), false);
}

void Viewport::DrawEdges(const Cache &cache, const math::FMatrix4 &transform, uint8_t alpha, const modeling::Selection *selection) {
	for (const auto &[id, seg] : cache.edges) {
		if (alpha > 0 && !(selection && selection->HasEdge(id)))
			m_r3d->Line(transform.TransformPoint(seg.first), transform.TransformPoint(seg.second), Stroke(12, 13, 17, alpha, 2.2f));
	}
	if (alpha > 0)
		for (const auto &[a, b] : Outline(cache, transform))
			m_r3d->Line(transform.TransformPoint(a), transform.TransformPoint(b), Stroke(12, 13, 17, alpha, 2.2f));
}

void Viewport::DrawModel(const Editor &editor, const modeling::Model &model, Cache &cache, const math::FMatrix4 &transform, bool active, float opacity,
						 const DisplayOptions &options) {
	DrawFaces(editor.Doc(), model, cache, transform, opacity);
	const uint8_t alpha = !options.edges ? 0 : opacity < 1.f ? 90 : 255;
	if (const Entity *open = active ? editor.Doc().Find(editor.Context()) : nullptr; open && !open->modifiers.empty()) {
		const modeling::Model &edited = open->base;
		// Groupe à modificateurs : le résultat est affiché, mais c'est la base que l'on édite. Ses
		// arêtes ressortent par-dessus ; celles du résultat sont estompées.
		DrawEdges(cache, transform, uint8_t(alpha / 4), nullptr);
		Cache &base = m_baseCache[editor.Context()];
		if (base.revision != edited.Revision())
			SyncEdges(edited, base);
		DrawEdges(base, transform, 255, &editor.Selection());
		return;
	}
	if (alpha > 0)
		DrawEdges(cache, transform, alpha, active ? &editor.Selection() : nullptr);
}

void Viewport::DrawSelection(Editor &editor) {
	const modeling::Model &model = editor.ActiveModel();
	const modeling::Selection &sel = editor.Selection();
	const math::FMatrix4 transform = editor.ActiveTransform();
	// Faces sélectionnées : voile bleu translucide sur la même géométrie (même profondeur).
	uint64_t key = Mix(0xcbf29ce484222325ull, model.Revision());
	key = Mix(key, editor.Context());
	for (modeling::FaceId f : sel.faces)
		key = Mix(key, f + 1);
	if (sel.faces.empty()) {
		m_selectionKey = 0;
	} else {
		if (key != m_selectionKey) {
			m_selectionKey = key;
			const modeling::MeshData mesh = modeling::BuildMesh(modeling::ExtractFaces(model, sel.faces));
			sdl3::MeshData data;
			for (size_t i = 0; i < mesh.positions.size(); ++i)
				data.vertices.push_back({mesh.positions[i], mesh.normals[i], mesh.uvs[i]});
			data.indices = mesh.indices;
			if (m_selectionMesh == 0 || !m_r3d->Replace(m_selectionMesh, data))
				m_selectionMesh = m_r3d->Upload(data);
		}
		sdl3::Material veil = sdl3::Material::Unlit(sdl3::Srgb(30, 110, 255));
		veil.opacity = 0.55f;
		veil.doubleSided = true;
		m_r3d->Draw(m_selectionMesh, transform, veil);
		std::vector<Segment> border;
		std::map<modeling::EdgeId, int> uses;
		for (const modeling::FaceId f : sel.faces)
			for (const modeling::EdgeId e : model.EdgesOfFace(f))
				++uses[e];
		for (const auto &[e, count] : uses)
			if (const modeling::Edge &edge = model.Edges()[e]; count == 1 || !edge.soft) // facettes d'une même surface courbe : sans quadrillage
				border.emplace_back(model.Position(edge.a), model.Position(edge.b));
		Highlight(border, transform);
	}
	// Groupes sélectionnés : leurs arêtes, et la boîte englobante (déplacées avec l'aperçu de l'outil).
	const Option<math::FVector3> offset = editor.EntityMoveOffset();
	for (EntityId id : editor.SelectedEntities())
		if (const Entity *e = editor.Doc().Find(id)) {
			const math::FMatrix4 m = offset ? math::FMatrix4::Translation(*offset) * e->transform : e->transform;
			if (const auto cache = m_cache.find(id); cache != m_cache.end()) {
				std::vector<Segment> edges = Outline(cache->second, m);
				for (const auto &[edge, segment] : cache->second.edges)
					edges.push_back(segment);
				Highlight(edges, m);
			}
			m_r3d->WireBox(e->model.Bounds(), m, Stroke(0, 90, 255, 230, 1.6f));
		}
	// Groupe ouvert : boîte en pointillés.
	if (editor.Context() != kRootId)
		if (const Entity *e = editor.Doc().Find(editor.Context())) {
			const math::FAABB b = e->model.Bounds();
			math::FVector3 c[8];
			for (int i = 0; i < 8; ++i)
				c[i] = e->transform.TransformPoint({i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z});
			static constexpr int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
			for (const auto &ed : edges)
				m_r3d->DashedLine(c[ed[0]], c[ed[1]], 0.08f, 0.06f, Stroke(70, 72, 84, 255, 1.6f));
		}
}

void Viewport::DrawGrid(const Editor &editor) {
	const float step = editor.inference.gridStep;
	if (step < 0.02f)
		return;
	const math::FVector3 c = editor.camera.Target();
	const int cx = int(std::lround(c.x / step)), cz = int(std::lround(c.z / step));
	const int half = 24;
	const float x0 = float(cx - half) * step, x1 = float(cx + half) * step;
	const float z0 = float(cz - half) * step, z1 = float(cz + half) * step;
	const float y = 0.f;
	for (int i = -half; i <= half; ++i) {
		const float x = float(cx + i) * step, z = float(cz + i) * step;
		const bool majorX = (cx + i) % 5 == 0, majorZ = (cz + i) % 5 == 0;
		m_r3d->Line({x, y, z0}, {x, y, z1}, Stroke(60, 64, 74, majorX ? 170 : 85, 1.f));
		m_r3d->Line({x0, y, z}, {x1, y, z}, Stroke(60, 64, 74, majorZ ? 170 : 85, 1.f));
	}
}

void Viewport::DrawAxes() {
	static constexpr struct {
		math::FVector3 dir;
		uint8_t r, g, b;
	} kAxes[] = {{{1.f, 0.f, 0.f}, 235, 35, 35}, {{0.f, 1.f, 0.f}, 30, 85, 255}, {{0.f, 0.f, 1.f}, 0, 160, 50}};
	for (const auto &a : kAxes) {
		m_r3d->Line({}, a.dir * kAxisLength, Stroke(255, 255, 255, 150, 4.6f)); // liseré : lisible sur un sol de même teinte
		m_r3d->Line({}, a.dir * kAxisLength, Stroke(a.r, a.g, a.b, 255, 2.6f));
		m_r3d->DashedLine({}, a.dir * -kAxisLength, 0.25f, 0.2f, Stroke(a.r, a.g, a.b, 255, 1.8f));
	}
}

void Viewport::DrawPreview(const Editor &editor) {
	const modeling::ToolPreview p = editor.Preview();
	const math::FMatrix4 t = editor.ActiveTransform();
	for (const auto &[a, b] : p.lines)
		m_r3d->Line(t.TransformPoint(a), t.TransformPoint(b), Stroke(10, 10, 14, 255, 2.4f));
	for (const auto &[a, b] : p.guides)
		m_r3d->DashedLine(t.TransformPoint(a), t.TransformPoint(b), 0.06f, 0.05f, Stroke(20, 20, 26, 255, 1.6f));
	for (const sdl3::LineStyle &style : {Stroke(20, 20, 26, 200, 5.f), Stroke(255, 190, 0, 255, 2.8f)}) // contour survolé ou visé
		for (size_t i = 0; i < p.polygon.size(); ++i)
			m_r3d->Line(t.TransformPoint(p.polygon[i]), t.TransformPoint(p.polygon[(i + 1) % p.polygon.size()]), style);
	// Inférence d'axe : trait coloré depuis le point d'ancrage.
	const modeling::Inference &at = editor.Hovered();
	if (at.IsAxis() && !p.lines.empty()) {
		const modeling::Color c = modeling::InferenceColor(at.kind);
		m_r3d->Line(t.TransformPoint(p.lines.back().first), t.TransformPoint(at.point), Stroke(uint8_t(c.r * 255.f), uint8_t(c.g * 255.f), uint8_t(c.b * 255.f), 255, 3.2f));
	}
}

void Viewport::Refresh(const Document &doc) {
	if (doc.Revision() != m_docRevision) { // annulation, chargement, palette : tout est recalculé
		m_docRevision = doc.Revision();
		for (auto &[id, cache] : m_cache)
			cache.revision = ~uint64_t(0);
		m_baseCache.clear();
		SyncTextures(doc);
	}
	// Groupes disparus : maillages libérés.
	for (auto it = m_cache.begin(); it != m_cache.end();) {
		if (it->first != kRootId && !doc.Find(it->first)) {
			for (const Part &p : it->second.parts)
				m_r3d->Release(p.mesh);
			it = m_cache.erase(it);
		} else
			++it;
	}
	for (auto it = m_lodCache.begin(); it != m_lodCache.end();) {
		if (!doc.Find(it->first)) {
			for (const Part &p : it->second.parts)
				m_r3d->Release(p.mesh);
			m_lodModels.erase(it->first);
			it = m_lodCache.erase(it);
		} else
			++it;
	}
}

void Viewport::Render(Editor &editor, sdl3::Renderer &view2d, int width, int height, const DisplayOptions &options, const game::GameSession *game, float scale) {
	if (!m_r3d || !m_target.Resize(*m_r3d, &view2d, width, height))
		return;
	m_lineScale = std::max(scale, 0.5f);
	Document &doc = editor.Doc();
	Refresh(doc);
	// LOD : au-delà de `lodDistance`, le maillage du groupe est remplacé par une version
	// décimée (agrégation de sommets) mise en cache.
	const math::FVector3 eye = game ? game->Camera().position : editor.camera.Camera().position;
	const auto modelFor = [&](const Entity &e) -> const modeling::Model * {
		if (e.lodDistance <= 0.f)
			return &e.model;
		const math::FAABB b = doc.WorldBounds(e);
		const float dist = b.min.x <= b.max.x ? (eye - b.Center()).Length() : (eye - math::FVector3{e.transform.m[3][0], e.transform.m[3][1], e.transform.m[3][2]}).Length();
		if (dist <= e.lodDistance)
			return &e.model;
		const float extent = e.model.Bounds().min.x <= e.model.Bounds().max.x ? e.model.Bounds().Extent().Length() : 1.f;
		const float cell = std::max(0.05f, extent * 0.12f);
		LodModel &lod = m_lodModels[e.id];
		if (lod.sourceRevision != e.model.Revision() || lod.cell != cell || lod.model.FaceCount() == 0) {
			lod.model = modeling::Decimate(e.model, cell);
			lod.sourceRevision = e.model.Revision();
			lod.cell = cell;
		}
		return &lod.model;
	};
	m_camera = game ? game->Camera() : editor.camera.Camera();
	if (!game) { // sous les arêtes du modèle
		DrawGrid(editor);
		if (options.axes)
			DrawAxes();
	}
	if (game) { // partie : état de la session, ni sélection ni aides
		DisplayOptions play = options;
		play.xray = false;
		DrawModel(editor, doc.Root(), m_cache[kRootId], math::FMatrix4::Identity(), false, 1.f, play);
		for (const Entity &e : doc.Entities())
			if (doc.IsVisible(e) && game->IsVisible(e.id)) {
				const modeling::Model *m = modelFor(e);
				DrawModel(editor, *m, m == &e.model ? m_cache[e.id] : m_lodCache[e.id], game->TransformOf(e.id), false, 1.f, play);
			}
	}
	const bool inGroup = editor.Context() != kRootId;
	const float faded = 0.3f, base = options.xray ? 0.5f : 1.f;
	if (!game)
		DrawModel(editor, doc.Root(), m_cache[kRootId], math::FMatrix4::Identity(), !inGroup, inGroup ? faded : base, options);
	const Option<math::FVector3> offset = editor.EntityMoveOffset();
	for (const Entity &e : doc.Entities()) {
		if (!doc.IsVisible(e) || game)
			continue;
		const bool active = e.id == editor.Context();
		const bool moving = offset && std::ranges::find(editor.SelectedEntities(), e.id) != editor.SelectedEntities().end();
		const math::FMatrix4 m = moving ? math::FMatrix4::Translation(*offset) * e.transform : e.transform;
		const bool inside = active || doc.IsAncestor(editor.Context(), e.id); // descendants du groupe ouvert : nets
		const modeling::Model *lodModel = modelFor(e);
		DrawModel(editor, *lodModel, lodModel == &e.model ? m_cache[e.id] : m_lodCache[e.id], m, active, inGroup && !inside ? faded : base, options);
	}
	if (!game) {
		DrawSelection(editor);
		DrawPreview(editor);
		// En dernier : le contour de la face survolée ne cache pas ses arêtes sélectionnées.
		std::vector<Segment> edges;
		const modeling::Model &model = editor.ActiveModel();
		for (const modeling::EdgeId e : editor.Selection().edges)
			edges.emplace_back(model.Position(model.Edges()[e].a), model.Position(model.Edges()[e].b));
		Highlight(edges, editor.ActiveTransform());
	}

	// Environnement du document (ciel, soleil, brouillard, exposition) ; lampes de l'aperçu en édition.
	sdl3::Lighting lighting = LightingFor(doc, !game && options.lamps);
	lighting.sun.castShadow = options.shadows;
	lighting.environment.drawSky = options.sky;
	lighting.post = PostFor(options.quality); // bloom, rayons, saturation, vignettage selon la qualité
	if (game) {
		game->Lights(lighting); // lampes allumées (8 ponctuelles et 4 spots au plus sont rendus)
		lighting.environment.drawSky = true;
		lighting.environment.showSun = true;
	}
	auto buffer = m_r3d->Device().AcquireCommandBuffer();
	m_r3d->Render(buffer, m_target, m_camera, lighting);
	(void)buffer.Submit();
}

Result<Picture, String> Viewport::RenderImage(const Document &doc, const sdl3::Camera3D &camera, const RenderSettings &requested) {
	if (!m_r3d)
		return Err(String("sandbox.msg.3d.rendering.unavailable"));
	const RenderSettings settings = requested.Clamped();
	Refresh(doc);
	m_r3d->Clear();
	// Au-delà de 16 384 pixels par côté, aucun GPU courant n'accepte la cible.
	int factor = settings.supersampling;
	while (factor > 1 && std::max(settings.width, settings.height) * factor > 16384)
		--factor;
	sdl3::RenderTarget3D target;
	if (!target.Resize(*m_r3d, nullptr, settings.width * factor, settings.height * factor))
		return Err(Phrase("sandbox.msg.the.graphics.card.refused.a.image", settings.width * factor, settings.height * factor));
	m_camera = camera;
	m_lineScale = float(factor); // l'image est réduite d'autant ensuite
	const auto draw = [&](const modeling::Model &model, Cache &cache, const math::FMatrix4 &transform) {
		DrawFaces(doc, model, cache, transform, 1.f);
		if (settings.edges)
			DrawEdges(cache, transform, 255, nullptr);
	};
	draw(doc.Root(), m_cache[kRootId], math::FMatrix4::Identity());
	for (const Entity &e : doc.Entities())
		if (doc.IsVisible(e))
			draw(e.model, m_cache[e.id], e.transform);
	sdl3::Lighting lighting = LightingFor(doc, true);
	lighting.sun.castShadow = settings.shadows;
	lighting.post = PostFor(RenderQuality::High);
	lighting.post.fxaa = factor < 2;
	lighting.post.vignette = 0.f; // une image finale garde ses coins
	auto buffer = m_r3d->Device().AcquireCommandBuffer();
	m_r3d->Render(buffer, target, camera, lighting);
	if (!buffer.Submit())
		return Err(Phrase("sandbox.msg.the.graphics.card.refused.the.render"));
	Picture picture{settings.width * factor, settings.height * factor, target.ReadPixels(m_r3d->Device())};
	if (picture.Empty())
		return Err(Phrase("sandbox.msg.the.image.could.not.be.read.back"));
	return Ok(Downsample(picture, factor));
}

} // namespace sandbox
