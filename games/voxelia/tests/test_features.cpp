// Registre des fonctionnalités de Voxelia (déclarées par les plugins, réglées par monde).
#include <cpp-maker/test.hpp>

#include <dataio/json.hpp>

#include "voxelia/core/features.hpp"

namespace {

using voxelia::FeatureRegistry;

dataio::NodePtr Json(std::string_view text) {
	auto r = dataio::ParseJson(std::string(text));
	return r ? r.Value() : nullptr;
}

FeatureRegistry Sample() {
	FeatureRegistry reg;
	(void)reg.Declare(Json(R"({"id": "vitals", "name": "Vitaux", "category": "Survie"})"), "vanilla");
	(void)reg.Declare(Json(R"({"id": "hunger", "name": "Faim", "category": "Survie", "requires": ["vitals"],
		"params": {"decay": {"value": 0.04, "min": 0, "max": 1, "step": 0.01},
		           "count": {"value": 3, "min": 1, "max": 9},
		           "kill": {"value": false},
		           "mode": {"value": "doux", "options": ["doux", "dur"]}}})"),
					  "vanilla");
	(void)reg.Declare(Json(R"({"id": "music", "enabled": false, "category": "Ambiance"})"), "vanilla");
	return reg;
}

} // namespace

TEST(Features_DeclareQualifyAndFind) {
	FeatureRegistry reg = Sample();
	CHECK_EQ(reg.All().size(), size_t(3));
	CHECK(reg.Find("vanilla:hunger") != nullptr);
	CHECK(reg.Find("hunger") != nullptr); // nom court : cherché dans core
	CHECK(reg.Find("hunger")->dependencies.front() == "vanilla:vitals");
	CHECK(reg.Find("nope") == nullptr);
	CHECK(reg.Enabled("hunger"));
	CHECK_FALSE(reg.Enabled("music"));
	CHECK(reg.Enabled("unknown", true)); // inconnue : valeur de repli
	CHECK_FALSE(reg.Enabled("unknown", false));
	CHECK_EQ(reg.Categories().size(), size_t(2));
	CHECK_FALSE(reg.Declare(Json(R"({"name": "sans id"})"), "vanilla").IsOk());
}

TEST(Features_DependenciesBlock) {
	FeatureRegistry reg = Sample();
	CHECK(reg.SetEnabled("vitals", false));
	CHECK_FALSE(reg.Enabled("hunger")); // activée, mais dépendance coupée
	CHECK(reg.Find("hunger")->enabled);
	CHECK_EQ(reg.Blockers("vanilla:hunger").size(), size_t(1));
	CHECK(reg.SetEnabled("vitals", true));
	CHECK(reg.Enabled("hunger"));
	CHECK(reg.Blockers("vanilla:hunger").empty());
}

TEST(Features_ParamsAreTypedClampedAndStepped) {
	FeatureRegistry reg = Sample();
	CHECK_NEAR(reg.Number("hunger", "decay", -1), 0.04, 1e-9);
	CHECK(reg.SetParam("hunger", "decay", dataio::Node::MakeFloat(0.123)).IsOk());
	CHECK_NEAR(reg.Number("hunger", "decay", -1), 0.12, 1e-9); // pas de 0,01
	CHECK(reg.SetParam("hunger", "decay", dataio::Node::MakeFloat(5)).IsOk());
	CHECK_NEAR(reg.Number("hunger", "decay", -1), 1.0, 1e-9); // borné au maximum
	CHECK(reg.SetParam("hunger", "decay", dataio::Node::MakeString("0.5")).IsOk()); // texte de la console
	CHECK_NEAR(reg.Number("hunger", "decay", -1), 0.5, 1e-9);
	CHECK_FALSE(reg.SetParam("hunger", "decay", dataio::Node::MakeString("abc")).IsOk());
	CHECK_FALSE(reg.SetParam("hunger", "decay", dataio::Node::MakeBool(true)).IsOk());
	CHECK(reg.SetParam("hunger", "count", dataio::Node::MakeFloat(4)).IsOk());
	CHECK(reg.Param("hunger", "count")->IsInt()); // un entier reste entier
	CHECK(reg.SetParam("hunger", "kill", dataio::Node::MakeString("oui")).IsOk());
	CHECK(reg.Flag("hunger", "kill", false));
	CHECK(reg.SetParam("hunger", "mode", dataio::Node::MakeString("dur")).IsOk());
	CHECK_FALSE(reg.SetParam("hunger", "mode", dataio::Node::MakeString("autre")).IsOk()); // hors des choix
	CHECK_FALSE(reg.SetParam("hunger", "missing", dataio::Node::MakeFloat(1)).IsOk());
	CHECK_FALSE(reg.SetParam("ghost", "decay", dataio::Node::MakeFloat(1)).IsOk());
}

TEST(Features_OverridesRoundTripAndReset) {
	FeatureRegistry reg = Sample();
	CHECK_EQ(reg.OverridesJson()->GetSize(), size_t(0)); // rien de modifié
	(void)reg.SetEnabled("music", true);
	(void)reg.SetParam("hunger", "decay", dataio::Node::MakeFloat(0.3));
	const dataio::NodePtr saved = reg.OverridesJson();
	CHECK_EQ(saved->GetSize(), size_t(2));
	CHECK(saved->Has("vanilla:music"));
	CHECK(!(*saved)["vanilla:hunger"]->Has("enabled")); // seulement ce qui diffère

	FeatureRegistry other = Sample();
	other.ApplyOverrides(saved);
	CHECK(other.Enabled("music"));
	CHECK_NEAR(other.Number("hunger", "decay", -1), 0.3, 1e-9);

	other.Reset("hunger");
	CHECK_NEAR(other.Number("hunger", "decay", -1), 0.04, 1e-9);
	CHECK(other.Enabled("music")); // seule « hunger » réinitialisée
	other.Reset();
	CHECK_FALSE(other.Enabled("music"));
}

TEST(Features_PendingOverridesSurviveReload) {
	FeatureRegistry reg;
	// Réglages d'un monde pour une fonctionnalité d'un plugin pas encore chargé…
	reg.ApplyOverrides(Json(R"({"extra:boost": {"enabled": false, "params": {"power": 7}}})"));
	CHECK(reg.Find("extra:boost") == nullptr);
	CHECK(reg.OverridesJson()->Has("extra:boost")); // …conservés à l'enregistrement
	(void)reg.Declare(Json(R"({"id": "boost", "params": {"power": {"value": 1, "max": 10}}})"), "extra");
	CHECK_FALSE(reg.Enabled("extra:boost"));
	CHECK_NEAR(reg.Number("extra:boost", "power", -1), 7, 1e-9);
	// Rechargement des plugins (Clear + Declare) : les réglages du joueur restent.
	reg.Clear();
	(void)reg.Declare(Json(R"({"id": "boost", "params": {"power": {"value": 2, "max": 10}}})"), "extra");
	CHECK_FALSE(reg.Enabled("extra:boost"));
	CHECK_NEAR(reg.Number("extra:boost", "power", -1), 7, 1e-9);
}

TEST(Features_RedeclarationKeepsPlayerChoices) {
	FeatureRegistry reg = Sample();
	(void)reg.SetParam("hunger", "decay", dataio::Node::MakeFloat(0.2));
	const uint64_t rev = reg.Revision();
	// Un plugin plus tardif redéfinit vanilla:hunger (nouveaux défauts).
	CHECK(reg.Declare(Json(R"({"id": "vanilla:hunger", "params": {"decay": {"value": 0.08, "max": 1}}})"), "hardcore").IsOk());
	CHECK_GT(reg.Revision(), rev);
	CHECK_EQ(reg.Find("hunger")->plugin, std::string("hardcore"));
	CHECK_NEAR(reg.Number("hunger", "decay", -1), 0.2, 1e-9); // choix du joueur conservé
	reg.Reset("vanilla:hunger");
	CHECK_NEAR(reg.Number("hunger", "decay", -1), 0.08, 1e-9); // nouveaux défauts
}
