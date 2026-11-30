// Tests unitaires — dataio::Node (arbre commun)
#include <cpp-maker/test.hpp>
#include <dataio/node.hpp>

using namespace dataio;

TEST(Node, MakeScalarsAndPredicates) {
    auto none = Node::MakeNone();
    EXPECT_TRUE(none->IsNone());
    EXPECT_FALSE(none->IsScalar());

    auto s = Node::MakeString("hello");
    EXPECT_TRUE(s->IsString());
    EXPECT_TRUE(s->IsScalar());
    EXPECT_EQ(s->stringValue, "hello");

    auto b = Node::MakeBool(true);
    EXPECT_TRUE(b->IsBool());
    EXPECT_TRUE(b->boolValue);

    auto i = Node::MakeInt(42);
    EXPECT_TRUE(i->IsInt());
    EXPECT_TRUE(i->IsNumber());
    EXPECT_EQ(i->intValue, int64_t(42));

    auto f = Node::MakeFloat(3.5);
    EXPECT_TRUE(f->IsFloat());
    EXPECT_TRUE(f->IsNumber());
    EXPECT_EQ(f->floatValue, 3.5);

    auto obj = Node::MakeObject();
    EXPECT_TRUE(obj->IsObject());
    EXPECT_FALSE(obj->IsScalar());

    auto arr = Node::MakeArray();
    EXPECT_TRUE(arr->IsArray());
    EXPECT_FALSE(arr->IsScalar());
}

TEST(Node, ObjectSetGetHasRemove) {
    auto obj = Node::MakeObject();
    EXPECT_FALSE(obj->Has("a"));
    EXPECT_TRUE(obj->Get("a") == nullptr);

    obj->Set("a", Node::MakeInt(1));
    obj->Set("b", Node::MakeString("x"));

    ASSERT_TRUE(obj->Has("a"));
    ASSERT_TRUE(obj->Has("b"));
    ASSERT_TRUE(obj->Get("a") != nullptr);
    ASSERT_TRUE(obj->Get("b") != nullptr);
    EXPECT_EQ(obj->Get("a")->intValue, int64_t(1));
    EXPECT_EQ(obj->Get("b")->stringValue, "x");

    ASSERT_EQ(obj->Keys().size(), size_t(2));
    EXPECT_EQ(obj->Keys()[0], "a");
    EXPECT_EQ(obj->Keys()[1], "b");

    // Écraser une clé existante ne doit ni la dupliquer dans l'ordre ni la
    // déplacer.
    obj->Set("a", Node::MakeInt(2));
    ASSERT_EQ(obj->Keys().size(), size_t(2));
    EXPECT_EQ(obj->Keys()[0], "a");
    ASSERT_TRUE(obj->Get("a") != nullptr);
    EXPECT_EQ(obj->Get("a")->intValue, int64_t(2));

    obj->Remove("a");
    EXPECT_FALSE(obj->Has("a"));
    EXPECT_TRUE(obj->Get("a") == nullptr);
    ASSERT_EQ(obj->Keys().size(), size_t(1));
    EXPECT_EQ(obj->Keys()[0], "b");
}

TEST(Node, ArrayPushAt) {
    auto arr = Node::MakeArray();
    EXPECT_EQ(arr->GetSize(), size_t(0));

    arr->Push(Node::MakeInt(10));
    arr->Push(Node::MakeInt(20));
    arr->Push(Node::MakeInt(30));

    ASSERT_EQ(arr->GetSize(), size_t(3));
    ASSERT_TRUE(arr->At(0) != nullptr);
    ASSERT_TRUE(arr->At(1) != nullptr);
    ASSERT_TRUE(arr->At(2) != nullptr);
    EXPECT_EQ(arr->At(0)->intValue, int64_t(10));
    EXPECT_EQ(arr->At(1)->intValue, int64_t(20));
    EXPECT_EQ(arr->At(2)->intValue, int64_t(30));

    // Hors limites : At() retourne nullptr plutôt que de planter.
    EXPECT_TRUE(arr->At(3) == nullptr);
}

TEST(Node, CloneIsDeepCopy) {
    auto root = Node::MakeObject();
    auto list = Node::MakeArray();
    list->Push(Node::MakeInt(1));
    list->Push(Node::MakeInt(2));
    root->Set("list", list);
    root->Set("name", Node::MakeString("orig"));

    auto copy = root->Clone();
    ASSERT_TRUE(copy != nullptr);

    auto copyName = copy->Get("name");
    auto copyList = copy->Get("list");
    ASSERT_TRUE(copyName != nullptr);
    ASSERT_TRUE(copyList != nullptr);

    // Modifier la copie ne doit pas affecter l'original (copie profonde).
    copyName->stringValue = "changed";
    copyList->Push(Node::MakeInt(3));

    ASSERT_TRUE(root->Get("name") != nullptr);
    ASSERT_TRUE(root->Get("list") != nullptr);
    EXPECT_EQ(root->Get("name")->stringValue, "orig");
    EXPECT_EQ(root->Get("list")->GetSize(), size_t(2));
    EXPECT_EQ(copy->Get("list")->GetSize(), size_t(3));
}

TEST(Node, ArrayContiguousStorageKeepsKeyApi) {
    auto a = Node::MakeArray();
    for (int i = 0; i < 4; ++i)
        a->Push(Node::MakeInt(i * 10));
    ASSERT_EQ(a->GetSize(), size_t(4));
    // Clés textuelles toujours disponibles (« 0 », « 1 »…) et accès par indice textuel.
    ASSERT_EQ(a->Keys().size(), size_t(4));
    EXPECT_EQ(a->Keys()[2], "2");
    EXPECT_EQ(a->Get("3")->intValue, 30);
    EXPECT_TRUE(a->Has("1"));
    EXPECT_FALSE(a->Has("4"));
    EXPECT_FALSE(a->Has("x"));
    EXPECT_TRUE(a->Get("9") == nullptr);
    // Set : remplace un élément, ou ajoute à la fin.
    a->Set("1", Node::MakeString("un"));
    EXPECT_EQ(a->At(1)->stringValue, "un");
    a->Set("4", Node::MakeInt(40));
    EXPECT_EQ(a->GetSize(), size_t(5));
    // Remove : décale la suite, les clés sont renumérotées.
    a->Remove("0");
    EXPECT_EQ(a->GetSize(), size_t(4));
    EXPECT_EQ(a->At(0)->stringValue, "un");
    EXPECT_EQ(a->Keys().back(), "3");
    // Copie, égalité, accès tolérant, chemin pointé.
    auto copy = a->Clone();
    EXPECT_TRUE(copy->Equals(a));
    EXPECT_TRUE((*a)[size_t(99)]->IsNone());
    auto root = Node::MakeObject();
    root->Set("liste", a);
    EXPECT_EQ(root->At("liste.3")->intValue, 40);
    EXPECT_EQ(a->AsArray().size(), size_t(4));
}

TEST(Node, LargeArrayPushIsLinear) {
    // Un million d'éléments : un tableau contigu, sans table de hachage ni clé par élément.
    auto a = Node::MakeArray();
    for (int i = 0; i < 1000000; ++i)
        a->Push(Node::MakeInt(i));
    ASSERT_EQ(a->GetSize(), size_t(1000000));
    EXPECT_EQ(a->At(999999)->intValue, 999999);
    EXPECT_TRUE(a->children.empty());
}
