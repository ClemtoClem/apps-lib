// La scène modelée uniquement par requêtes JSON, sans fenêtre ni GPU.
#include <cpp-maker/test.hpp>

#include <cstdio>
#include <filesystem>
#include <format>
#include <string>

#include "sandbox/editor/scene_api.hpp"

namespace {

struct Remote {
	remote::Api api{"sandbox", "test"};
	sandbox::Editor editor;
	Remote() { sandbox::RegisterSceneApi(api, editor); }

	remote::Json Ask(std::string_view method, const std::string &params) {
		remote::Json answer = remote::Object();
		api.SubmitText(std::format(R"({{"id":1,"method":"{}","params":{}}})", method, params), [&](const remote::Json &r) { answer = r; });
		api.Poll();
		return answer;
	}
	/// Requête qui doit réussir ; rend son résultat.
	remote::Json Tell(std::string_view method, const std::string &params) {
		const remote::Json answer = Ask(method, params);
		if (answer->Has("error"))
			std::printf("%.*s : %s\n", int(method.size()), method.data(), remote::Compact(answer).c_str());
		CHECK(!answer->Has("error"));
		return (*answer)["result"];
	}
	void Refused(std::string_view method, const std::string &params, remote::ErrorCode code) {
		const remote::Json answer = Ask(method, params);
		if (answer->At("error.code")->AsInt() != int64_t(code))
			std::printf("%.*s %s : %s\n", int(method.size()), method.data(), params.c_str(), remote::Compact(answer).c_str());
		CHECK(answer->At("error.code")->AsInt() == int64_t(code));
	}
};

double Coordinate(const remote::Json &node, std::string_view key, size_t axis) { return (*node)[StringView(key)]->At(axis)->AsNumber(); }

/// Volume d'un groupe d'après ses faces planes : juste seulement si la surface est entière.
double Volume(const modeling::Model &m) {
	double sum = 0.0;
	for (modeling::FaceId f = 0; f < m.Faces().size(); ++f)
		if (m.IsAlive(f)) {
			const modeling::PlaneInfo plane = m.FacePlane(f);
			sum += double(m.FaceArea(f)) * double(plane.normal.Dot(plane.origin)) / 3.0;
		}
	return sum;
}

} // namespace

TEST(SceneApi, Shapes) {
	Remote r;
	for (const char *shape : {"box", "sphere", "half_sphere", "cylinder", "cone", "pyramid", "capsule", "stairs", "ramp", "arch"}) {
		const auto made = r.Tell("entity.add_shape", std::format(R"({{"shape":"{}","size":[2,3,1.5],"position":[10,1,-4],"name":"{}"}})", shape, shape));
		const sandbox::Entity *e = r.editor.Doc().Find(sandbox::EntityId((*made)["id"]->AsInt()));
		REQUIRE(e != nullptr);
		const math::FAABB box = r.editor.Doc().WorldBounds(*e);
		const bool placed = std::abs(box.min.x - 9.f) < 1e-3f && std::abs(box.max.x - 11.f) < 1e-3f && std::abs(box.min.y - 1.f) < 1e-3f && std::abs(box.max.y - 4.f) < 1e-3f && std::abs(box.min.z + 4.75f) < 1e-3f && std::abs(box.max.z + 3.25f) < 1e-3f;
		if (!placed || !e->model.Diagnose().Clean())
			std::printf("%s : [%g %g %g] [%g %g %g], ouvertes %zu\n", shape, double(box.min.x), double(box.min.y), double(box.min.z), double(box.max.x), double(box.max.y), double(box.max.z), e->model.Diagnose().openEdges);
		CHECK(placed);
		CHECK(e->model.Diagnose().Clean());
	}
	CHECK_EQ(r.editor.Doc().Entities().size(), size_t(10));
	(void)r.Tell("document.undo", R"({"count":10})"); // un pas par requête
	CHECK(r.editor.Doc().Entities().empty());
	CHECK(!r.editor.Undos().CanUndo());
}

TEST(SceneApi, House) {
	Remote r;
	(void)r.Tell("material.set", R"({"name":"Enduit","color":"Wheat"})");
	(void)r.Tell("material.set", R"({"name":"Tuiles","color":"#b04a2f","roughness":0.9})");
	// Murs en L, percés d'une porte.
	const auto walls = r.Tell("entity.add_prism", R"({"outline":[[0,0],[8,0],[8,4],[4,4],[4,6],[0,6]],"height":3,"material":"Enduit","name":"Murs","holes":[[[0.3,0.3],[7.7,0.3],[7.7,3.7],[0.3,3.7]]]})");
	const int64_t house = (*walls)["id"]->AsInt();
	CHECK_NEAR(Coordinate(walls, "size", 0), 8.0, 1e-3);
	CHECK_NEAR(Coordinate(walls, "size", 1), 3.0, 1e-3);
	const auto door = r.Tell("entity.add_shape", R"({"shape":"box","size":[1,2.2,1],"position":[2,-0.1,0]})");
	const auto cut = r.Tell("entity.boolean", std::format(R"({{"operation":"subtract","first":{},"second":{}}})", house, (*door)["id"]->AsInt()));
	CHECK((*cut)["id"]->AsInt() == house);
	const auto volume = [&] { return Volume(r.editor.Doc().Find(sandbox::EntityId(house))->model); };
	CHECK_NEAR(volume(), 14.84 * 3.0 - 0.63, 1e-2); // section des murs × hauteur, moins l'embrasure
	CHECK_EQ(r.editor.Doc().Entities().size(), size_t(1));
	// Le dessus se tire : la plus grande face tournée vers le haut.
	const auto faces = r.Tell("face.list", std::format(R"({{"entity":{}}})", house));
	int64_t top = -1;
	for (const auto &f : (*faces)["faces"]->AsArray())
		if (Coordinate(f, "normal", 1) > 0.99 && Coordinate(f, "center", 1) > 2.9 && top < 0)
			top = (*f)["id"]->AsInt();
	REQUIRE(top >= 0);
	(void)r.Tell("face.paint", std::format(R"({{"entity":{},"faces":[{}],"material":"Tuiles"}})", house, top));
	(void)r.Tell("face.push_pull", std::format(R"({{"entity":{},"face":{},"distance":0.5}})", house, top));
	const auto taller = r.Tell("entity.get", std::format(R"({{"entity":{}}})", house));
	CHECK_NEAR(Coordinate(taller, "size", 1), 3.5, 1e-3);
	CHECK_NEAR(volume(), 14.84 * 3.5 - 0.63, 1e-2);

	// Une rangée de poteaux, groupée puis tournée d'un bloc.
	const auto post = r.Tell("entity.add_shape", R"({"shape":"cylinder","size":[0.2,2.5,0.2],"position":[10,0,0],"segments":12})");
	const auto row = r.Tell("entity.duplicate", std::format(R"({{"entity":{},"offset":[0,0,1.5],"count":3}})", (*post)["id"]->AsInt()));
	CHECK_EQ((*row)["entities"]->Size(), size_t(3));
	CHECK_NEAR(Coordinate((*row)["entities"]->At(size_t(2)), "position", 2), 4.5, 1e-3);
	std::string ids = std::to_string((*post)["id"]->AsInt());
	for (const auto &e : (*row)["entities"]->AsArray())
		ids += "," + std::to_string((*e)["id"]->AsInt());
	const auto group = r.Tell("entity.group", std::format(R"({{"entities":[{}],"name":"Poteaux"}})", ids));
	const int64_t parent = (*group)["id"]->AsInt();
	(void)r.Tell("entity.set", std::format(R"({{"entity":{},"position":[20,0,0],"yaw":90,"tag":"Dehors"}})", parent));
	const auto scene = r.Tell("scene.get", "{}");
	CHECK_EQ((*scene)["entities"]->Size(), size_t(6));
	CHECK((*scene)["tags"]->Size() >= 2);
	for (const auto &e : (*scene)["entities"]->AsArray())
		if ((*e)["parent"]->AsInt() == parent)
			CHECK(Coordinate(e, "position", 0) > 15.0); // les enfants ont suivi

	(void)r.Tell("entity.set_behavior", std::format(R"({{"entity":{},"body":"dynamic","mass":12,"light":true,"light_color":"Orange"}})", house));
	(void)r.Tell("script.set", R"({"source":"class Main extends Scene {}"})");
	CHECK(r.Tell("script.get", "{}")->At("source")->AsString() == "class Main extends Scene {}");
	(void)r.Tell("environment.set", R"({"preset":"sunset","exposure":1.2})");
	CHECK_NEAR(r.editor.Doc().Environment().sunHour, 17.5f, 1e-4f);

	// Le document écrit par requêtes se relit à l'identique, aux numéros des groupes près (renumérotés à l'ouverture).
	const auto again = sandbox::Document::FromJson(std::string_view(r.editor.Doc().ToJson()));
	REQUIRE(again.IsOk());
	CHECK_EQ(again.Value().Entities().size(), r.editor.Doc().Entities().size());
	const auto third = sandbox::Document::FromJson(std::string_view(again.Value().ToJson()));
	REQUIRE(third.IsOk());
	CHECK(third.Value().ToJson() == again.Value().ToJson());
}

TEST(SceneApi, RefusalsChangeNothing) {
	using enum remote::ErrorCode;
	Remote r;
	const auto box = r.Tell("entity.add_shape", R"({"shape":"box"})");
	const int64_t id = (*box)["id"]->AsInt();
	(void)r.Tell("entity.set", std::format(R"({{"entity":{},"locked":true}})", id));
	const auto before = r.editor.Doc().ToJson();
	const size_t steps = r.editor.Undos().UndoCount();
	for (const auto &[method, params, code] : std::initializer_list<std::tuple<const char *, std::string, remote::ErrorCode>>{
			 {"entity.add_shape", R"({"shape":"teapot"})", InvalidParams},
			 {"entity.add_shape", R"({"shape":"box","size":[1,0,1]})", InvalidParams},
			 {"entity.add_shape", R"({"shape":"box","size":[1,1e30,1]})", InvalidParams},
			 {"entity.add_shape", R"({"shape":"box","material":"Rien"})", NotFound},
			 {"entity.add_shape", R"({"shape":"box","parent":999})", NotFound},
			 {"entity.add_prism", R"({"outline":[[0,0],[1,0]],"height":1})", InvalidParams},
			 {"entity.add_prism", R"({"outline":[[0,0],[1,0],[2,0]],"height":1})", InvalidParams},
			 {"entity.add_mesh", R"({"vertices":[[0,0,0],[1,0,0],[0,1,0]],"faces":[[0,1,3]]})", InvalidParams},
			 {"entity.set", std::format(R"({{"entity":{},"name":"x"}})", id), Refused},
			 {"entity.set", R"({"entity":999,"name":"x"})", NotFound},
			 {"entity.set", std::format(R"({{"entity":{},"locked":false,"parent":{}}})", id, id), InvalidParams},
			 {"entity.remove", std::format(R"({{"entities":[{}]}})", id), Refused},
			 {"entity.boolean", std::format(R"({{"operation":"union","first":{},"second":{}}})", id, id), InvalidParams},
			 {"face.push_pull", std::format(R"({{"entity":{},"face":0,"distance":1}})", id), Refused},
			 {"face.push_pull", R"({"entity":0,"face":12,"distance":1})", NotFound},
			 {"material.set", R"({"name":"X","color":"no such color"})", InvalidParams},
			 {"entity.import", R"({"path":"/nowhere/model.gltf"})", NotFound},
		 })
		r.Refused(method, params, code);
	CHECK(r.editor.Doc().ToJson() == before);
	CHECK_EQ(r.editor.Undos().UndoCount(), steps);
}

TEST(SceneApi, SaveReusableObject) {
	Remote r;
	const auto box = r.Tell("entity.add_shape", R"({"shape":"box","size":[1,2,1],"name":"Objet","material":"Jaune"})");
	const int64_t id = (*box)["id"]->AsInt();
	const std::filesystem::path file = std::filesystem::temp_directory_path() / "sandbox-test-reusable-object.object";
	std::error_code ec;
	std::filesystem::remove(file, ec);
	const auto saved = r.Tell("document.save_object", std::format(R"({{"entity":{},"path":"{}","description":"essai"}})", id, file.string()));
	CHECK(std::filesystem::exists(file, ec));
	CHECK((*saved)["bytes"]->AsInt() > 100);
	CHECK_EQ(std::string((*saved)["name"]->AsString()), std::string("Objet"));
	r.Refused("document.save_object", std::format(R"({{"entity":{},"path":"{}"}})", id, file.string()), remote::ErrorCode::Refused);
	r.Refused("document.save_object", std::format(R"({{"entity":{},"path":"relatif.object"}})", id), remote::ErrorCode::InvalidParams);
	r.Refused("document.save_object", std::format(R"({{"entity":{},"path":"{}","overwrite":true}})", 999999, file.string()), remote::ErrorCode::NotFound);
	// L'objet enregistré se réimporte dans une scène neuve.
	Remote r2;
	const auto imported = r2.Tell("entity.import", std::format(R"({{"path":"{}","position":[2,0,3]}})", file.string()));
	const sandbox::Entity *e = r2.editor.Doc().Find(sandbox::EntityId((*imported)["id"]->AsInt()));
	REQUIRE(e != nullptr);
	CHECK(e->model.Diagnose().Clean());
	CHECK_NEAR(Coordinate(imported, "size", 1), 2.0, 1e-3);
	std::filesystem::remove(file, ec);
}
