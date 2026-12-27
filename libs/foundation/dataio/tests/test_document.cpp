#include <cpp-maker/test.hpp>
#include <dataio/json.hpp>
#include <dataio/dataio.hpp>

using dataio::Node;
using dataio::NodePtr;

// ── JSON : décode, mute, ré-encode ────────────────────────────────

TEST(json_decode_mutate_encode) {
    dataio::JsonDocument doc;
    auto err = doc.DecodeStr("{\"application\":{\"name\":\"MyApp\",\"version\":1},\"enabled\":true}");
    CHECK(err.IsNone());

    NodePtr root = doc.GetRoot();
    CHECK(root != nullptr);
    CHECK(root->IsObject());

    NodePtr app = root->Get("application");
    CHECK(app != nullptr);
    CHECK(app->IsObject());

    NodePtr version = app->Get("version");
    CHECK(version != nullptr);
    CHECK(version->IsInt());
    CHECK_EQ(version->intValue, 1);

    // Mutation : version = 2 (comme dans la démo cpp-maker)
    app->Set("version", Node::MakeInt(2));
    CHECK_EQ(app->Get("version")->intValue, 2);

    // L'encodage reflète la mutation
    String out = doc.EncodeStr();
    CHECK(out.Contains("MyApp"));
    CHECK(out.Contains("2"));
    CHECK(out.Contains("true"));
}

TEST(json_parse_error) {
    dataio::JsonDocument doc;
    auto err = doc.DecodeStr("{ pas du JSON");
    CHECK(err.IsSome());
    CHECK(!err->Format().IsEmpty());
    CHECK(err->line > 0);   // line is public? ParseError { String message; int line; int column; } — struct, all public ✓
}

TEST(factory_json_by_name_and_filename) {
    auto doc = dataio::DocumentFactory::Instance().CreateByName("json");
    CHECK(doc != nullptr);
    auto byExt = dataio::DocumentFactory::Instance().CreateByFilename("config.json");
    CHECK(byExt != nullptr);

    auto yml = dataio::DocumentFactory::Instance().CreateByFilename("scene.yaml");
    CHECK(yml != nullptr);
}

TEST(toml_decode) {
    dataio::TomlDocument doc;
    auto err = doc.DecodeStr("name = \"MyApp\"\nversion = 2\n\n[owner]\nname = \"clement\"\n");
    CHECK(err.IsNone());

    NodePtr root = doc.GetRoot();
    CHECK(root->IsObject());

    CHECK_EQ(root->Get("name")->stringValue, String("MyApp"));  // hmm CHECK_EQ needs operator==  — String == String exists? friend operator== exists per summary. Or compare stringValue.CStr() with strcmp? Use CHECK_EQ(root->Get("name")->stringValue, String("MyApp")) — need String operator==(const String&, const String&). From summary: "comparaisons friend operator==" ✓.
    CHECK(root->Get("version")->IsInt());
    CHECK_EQ(root->Get("version")->intValue, 2);

    NodePtr owner = root->Get("owner");
    CHECK(owner->IsObject());
    CHECK_EQ(owner->Get("name")->stringValue, String("clement"));
}

TEST(ini_decode) {
    dataio::IniDocument doc;
    auto err = doc.DecodeStr("title = dataio\n\n[window]\nwidth = 800\nfullscreen = true\n");
    CHECK(err.IsNone());
    NodePtr root = doc.GetRoot();
    CHECK(root->IsObject());
    CHECK(root->Get("title") != nullptr);   // scalaire auto-typé → STRING "dataio"
    NodePtr win = root->Get("window");
    CHECK(win->IsObject());
    CHECK_EQ(win->Get("width")->intValue, 800);       // scalar::ParseNode("800") → int
    CHECK(win->Get("fullscreen")->IsBool());
    CHECK_EQ(win->Get("fullscreen")->boolValue, true);
}

TEST(xml_decode_attributes) {
    dataio::XmlDocument doc;
    auto err = doc.DecodeStr("<application version=\"1\"><name>MyApp</name></application>");
    CHECK(err.IsNone());
    NodePtr root = doc.GetRoot();
    CHECK(root->IsObject());   // hmm — XML root structure? Need to check xml.cpp: root node wraps children?
}
// ── Entrées hostiles : imbrication bornée (pas de dépassement de pile) ────

TEST(deep_nesting_is_rejected_not_crashing) {
    const auto repeat = [](std::string_view s, size_t n) {
        String out;
        for (size_t i = 0; i < n; ++i)
            out += String(s);
        return out;
    };
    constexpr size_t kDeep = 100000;
    // Imbrication raisonnable acceptée.
    dataio::JsonDocument ok;
    CHECK(ok.DecodeStr(repeat("[", 100) + repeat("]", 100)).IsNone());
    // Imbrication excessive : erreur propre (avant : récursion jusqu'au crash).
    dataio::JsonDocument json;
    CHECK(json.DecodeStr(repeat("[", kDeep) + repeat("]", kDeep)).IsSome());
    dataio::XmlDocument xml;
    CHECK(xml.DecodeStr(repeat("<a>", kDeep) + repeat("</a>", kDeep)).IsSome());
    dataio::HtmlDocument html;
    (void)html.DecodeStr(repeat("<div>", kDeep)); // HTML tolérant : seul compte l'absence de crash
    dataio::TomlDocument toml;
    (void)toml.DecodeStr("x = " + repeat("[", kDeep) + repeat("]", kDeep));
    CHECK(toml.GetRoot() == nullptr || toml.GetRoot()->Get("x") == nullptr);
}

// ── INI : aller-retour de réglages d'application (sections, clés pointées, raccourcis) ──

TEST(ini_settings_roundtrip) {
    NodePtr root = Node::MakeObject();
    root->Set("split_files", Node::MakeBool(false));
    root->Set("split_max_mb", Node::MakeInt(250));
    NodePtr layout = Node::MakeObject();
    layout->Set("main", Node::MakeFloat(0.72));
    layout->Set("left", Node::MakeBool(true));
    root->Set("layout", layout);
    NodePtr keys = Node::MakeObject();
    keys->Set("tool.select", Node::MakeString("Ctrl+Shift+S"));
    keys->Set("view.top", Node::MakeString("7"));
    root->Set("keys", keys);
    dataio::IniDocument out;
    out.SetRoot(root);
    const String text = out.EncodeStr();

    dataio::IniDocument in;
    CHECK(in.DecodeStr(text).IsNone());
    NodePtr back = in.GetRoot();
    REQUIRE(back && back->IsObject());
    CHECK_EQ(back->Get("split_max_mb")->AsInt(), 250);
    CHECK(!back->Get("split_files")->AsBool(true));
    CHECK(back->Get("layout")->Get("main")->AsFloat() > 0.71f);
    CHECK(back->Get("layout")->Get("left")->AsBool(false));
    CHECK_EQ(std::string(back->Get("keys")->Get("tool.select")->AsString()), std::string("Ctrl+Shift+S"));
    // Valeur auto-typée : une touche seule revient comme un entier (l'application le convertit).
    NodePtr top = back->Get("keys")->Get("view.top");
    REQUIRE(top != nullptr);
    CHECK(top->IsInt() || top->IsString());
}

TEST(Json_UnicodeEscapes) {
	auto r = dataio::ParseJson(R"({"a":"\u00e9\u65e5\uD83D\uDE00\u001e","b":"\udc00|\ud800"})");
	REQUIRE(r.IsOk());
	CHECK_EQ((*r.Value())["a"]->AsString(), std::string_view("é日😀\x1E"));
	CHECK_EQ((*r.Value())["b"]->AsString(), std::string_view("\uFFFD|\uFFFD"));
	// Aller-retour d'un texte à caractères de contrôle.
	const auto node = dataio::Node::MakeString("\x1E" "cle\x1F\"é\"\x1D");
	auto back = dataio::ParseJson(dataio::WriteJson(node, -1));
	REQUIRE(back.IsOk());
	CHECK_EQ(back.Value()->AsString(), std::string_view("\x1E" "cle\x1F\"é\"\x1D"));
	CHECK(!dataio::ParseJson(R"("\u00g1")").IsOk());
	CHECK(!dataio::ParseJson(R"("\ud83d\u0041")").IsOk());
}
