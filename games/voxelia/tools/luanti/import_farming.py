#!/usr/bin/env python3
"""Plugin « farming » : cultures et cuisine du mod Luanti « Farming Redo » (TenPlus1, code MIT).

Les images sous licence non commerciale (chapathi, gulab_jamun, kitkat, laddu, samosa) ne sont pas reprises.
"""
from luanti import Media, Plugin

p = Plugin("farming")
media = Media("mods/farming")
V, F = "vanilla:", "farming:"

# nom : (images des stades, image de la récolte, nourriture ou 0, textes, image des graines à part)
CROPS = {
    "artichoke": ("farming_artichoke", "farming_artichoke", 4, ("Artichaut", "Artichoke", "アーティチョーク", "洋蓟")),
    "asparagus": ("farming_asparagus", "farming_asparagus", 1, ("Asperge", "Asparagus", "アスパラガス", "芦笋")),
    "barley": ("farming_barley", "farming_barley", 0, ("Orge", "Barley", "大麦", "大麦"), "farming_barley_seed"),
    "beans": ("farming_beanpole", "farming_beans", 1, ("Haricots verts", "Green beans", "インゲン", "四季豆")),
    "blackberry": ("farming_blackberry", "farming_blackberry", 1, ("Mûres", "Blackberries", "ブラックベリー", "黑莓")),
    "blueberry": ("farming_blueberry", "farming_blueberries", 1, ("Myrtilles", "Blueberries", "ブルーベリー", "蓝莓")),
    "cabbage": ("farming_cabbage", "farming_cabbage", 1, ("Chou", "Cabbage", "キャベツ", "卷心菜")),
    "chili": ("farming_chili", "farming_chili_pepper", 0, ("Piment", "Chili pepper", "唐辛子", "辣椒")),
    "coffee": ("farming_coffee", "farming_coffee_beans", 0, ("Grains de café", "Coffee beans", "コーヒー豆", "咖啡豆")),
    "corn": ("farming_corn", "farming_corn", 3, ("Maïs", "Corn", "トウモロコシ", "玉米")),
    "cotton": ("farming_cotton", "farming_cotton", 0, ("Coton", "Cotton", "綿花", "棉花"), "farming_cotton_seed"),
    "cucumber": ("farming_cucumber", "farming_cucumber", 4, ("Concombre", "Cucumber", "キュウリ", "黄瓜")),
    "eggplant": ("farming_eggplant", "farming_eggplant", 3, ("Aubergine", "Eggplant", "ナス", "茄子")),
    "garlic": ("crops_garlic_plant", "crops_garlic", 1, ("Ail", "Garlic", "ニンニク", "大蒜")),
    "ginger": ("farming_ginger", "farming_ginger", 1, ("Gingembre", "Ginger", "ショウガ", "生姜")),
    "grapes": ("farming_grapes", "farming_grapes", 2, ("Raisin", "Grapes", "ブドウ", "葡萄")),
    "hemp": ("farming_hemp", "farming_hemp_leaf", 0, ("Chanvre", "Hemp", "麻", "麻"), "farming_hemp_seed"),
    "lettuce": ("farming_lettuce", "farming_lettuce", 2, ("Laitue", "Lettuce", "レタス", "生菜")),
    "mint": ("farming_mint", "farming_mint_leaf", 1, ("Menthe", "Mint", "ミント", "薄荷"), "farming_mint_seeds"),
    "oat": ("farming_oat", "farming_oat", 0, ("Avoine", "Oat", "オーツ麦", "燕麦"), "farming_oat_seed"),
    "onion": ("crops_onion_plant", "crops_onion", 1, ("Oignon", "Onion", "タマネギ", "洋葱")),
    "parsley": ("farming_parsley", "farming_parsley", 1, ("Persil", "Parsley", "パセリ", "欧芹")),
    "peas": ("farming_pea", "farming_pea_pod", 1, ("Petits pois", "Peas", "エンドウ豆", "豌豆")),
    "pepper": ("crops_pepper_plant", "crops_pepper", 2, ("Poivron", "Bell pepper", "ピーマン", "甜椒")),
    "pineapple": ("farming_pineapple", "farming_pineapple", 4, ("Ananas", "Pineapple", "パイナップル", "菠萝")),
    "raspberry": ("farming_raspberry", "farming_raspberries", 1, ("Framboises", "Raspberries", "ラズベリー", "覆盆子")),
    "rhubarb": ("farming_rhubarb", "farming_rhubarb", 1, ("Rhubarbe", "Rhubarb", "ルバーブ", "大黄")),
    "rice": ("farming_rice", "farming_rice", 0, ("Riz", "Rice", "米", "稻米"), "farming_rice_seed"),
    "rye": ("farming_rye", "farming_rye", 0, ("Seigle", "Rye", "ライ麦", "黑麦"), "farming_rye_seed"),
    "soy": ("farming_soy", "farming_soy_pod", 1, ("Soja", "Soy", "大豆", "大豆")),
    "spinach": ("farming_spinach", "farming_spinach", 2, ("Épinard", "Spinach", "ホウレンソウ", "菠菜")),
    "strawberry": ("ethereal_strawberry", "ethereal_strawberry", 1, ("Fraise", "Strawberry", "イチゴ", "草莓")),
    "sunflower": ("farming_sunflower", "farming_sunflower", 0, ("Tournesol", "Sunflower", "ヒマワリ", "向日葵"), "farming_sunflower_seeds"),
    "tomato": ("farming_tomato", "farming_tomato", 4, ("Tomate", "Tomato", "トマト", "番茄")),
    "vanilla_pod": ("farming_vanilla", "farming_vanilla", 1, ("Gousse de vanille", "Vanilla pod", "バニラの鞘", "香草荚")),
}
SEEDS = ("Graines : {}", "Seeds: {}", "種：{}", "种子：{}")
YOUNG = ("Plant : {}", "Crop: {}", "作物：{}", "作物：{}")
blocks, items, recipes = [], [], []


def named(form, names):
    return tuple(f.format(n) for f, n in zip(form, names))


for name, (stages, icon, food, names, *seed) in CROPS.items():
    count = sum(1 for f in media.files if f.startswith(stages + "_") and f.removeprefix(stages + "_").removesuffix(".png").isdigit())
    source = f"{name}_seeds" if seed else name
    for i in range(count):
        ripe = i == count - 1
        block = p.block(f"{name}_{i}", named(YOUNG, names), p.texture(f"blocks/{name}_{i}", media.image(f"{stages}_{i + 1}.png")), tags=("plant", "crop", "ripe") if ripe else ("plant", "crop"),
                        sounds="vanilla:plant", hardness=0, graphics={"material": "CUTOUT"}, gameplay={"solid": False, "drops": {"item": F + (name if ripe else source), "count": 3 if ripe else 1}},
                        shape="cross", physics={"solid": False}, placement={"on": ["vanilla:farmland"]})
        block["displayName"] = p.text(f"block.farming.{name}.name", *named(YOUNG, names))
        del block["gameplay"]["tool"]
        del p.texts["fr"][f"block.farming.{name}_{i}.name"], p.texts["en"][f"block.farming.{name}_{i}.name"], p.texts["ja"][f"block.farming.{name}_{i}.name"], p.texts["zh-CN"][f"block.farming.{name}_{i}.name"]
        if not ripe:
            block["simulation"] = {"randomTick": {"chance": round(count / 20, 2), "replaceWith": f"{F}{name}_{i + 1}", "requiresBelow": ["vanilla:farmland"]}}
        else:
            block["crop"] = {"again": f"{F}{name}_0", "seed": F + source}
        blocks.append(block)
    extra = {"food": food, "saturation": round(food * 0.6, 1)} if food else {}
    items.append(p.item(name, names, p.texture(f"items/{name}", media.image(icon + ".png")), tags=("food", "crops") if food else ("material", "crops"), **extra, **({} if seed else {"places": f"{F}{name}_0"})))
    if seed:
        items.append(p.item(source, named(SEEDS, names), p.texture(f"items/{source}", media.image(seed[0] + ".png")), tags=("seeds",), places=f"{F}{name}_0"))

# nom : (image, nourriture, textes, ingrédients, nombre[, effets])
FOODS = {
    "flour": ("farming_flour", 0, ("Farine", "Flour", "小麦粉", "面粉"), ["vanilla:wheat"] * 3, 1),
    "bowl_of_salad": ("farming_salad", 8, ("Salade composée", "Mixed salad", "ミックスサラダ", "什锦沙拉"), [V + "bowl", F + "tomato", F + "cucumber", F + "lettuce", F + "onion"], 1),
    "tomato_soup": ("farming_tomato_soup", 8, ("Soupe à la tomate", "Tomato soup", "トマトスープ", "番茄汤"), [V + "bowl", F + "tomato", F + "tomato"], 1),
    "onion_soup": ("farming_onion_soup", 6, ("Soupe à l'oignon", "Onion soup", "オニオンスープ", "洋葱汤"), [V + "bowl", F + "onion", F + "onion", F + "onion"], 1),
    "pea_soup": ("farming_pea_soup", 6, ("Soupe de pois", "Pea soup", "エンドウ豆のスープ", "豌豆汤"), [V + "bowl", F + "peas", F + "peas"], 1),
    "chili_bowl": ("farming_chili_bowl", 8, ("Chili", "Bowl of chili", "チリコンカン", "辣味炖菜"), [V + "bowl", F + "chili", F + "tomato", F + "beans", F + "barley"], 1, [("speed", 20)]),
    "popcorn": ("farming_popcorn", 4, ("Pop-corn", "Popcorn", "ポップコーン", "爆米花"), [F + "corn", V + "bowl"], 1),
    "garlic_bread": ("farming_garlic_bread", 6, ("Pain à l'ail", "Garlic bread", "ガーリックブレッド", "蒜蓉面包"), [V + "bread", F + "garlic"], 1),
    "multigrain_bread": ("farming_bread_multigrain", 7, ("Pain aux céréales", "Multigrain bread", "雑穀パン", "杂粮面包"), [F + "barley", F + "oat", F + "rye"], 1),
    "sunflower_bread": ("farming_sunflower_bread", 7, ("Pain au tournesol", "Sunflower bread", "ひまわりパン", "葵花籽面包"), [F + "flour", F + "sunflower_seeds", F + "sunflower_seeds"], 1),
    "blueberry_pie": ("farming_blueberry_pie", 6, ("Tarte aux myrtilles", "Blueberry pie", "ブルーベリーパイ", "蓝莓派"), [F + "flour", V + "sugar", F + "blueberry", F + "blueberry"], 1),
    "rhubarb_pie": ("farming_rhubarb_pie", 6, ("Tarte à la rhubarbe", "Rhubarb pie", "ルバーブパイ", "大黄派"), [F + "flour", V + "sugar", F + "rhubarb", F + "rhubarb"], 1),
    "apple_pie": ("farming_apple_pie", 6, ("Tarte aux pommes", "Apple pie", "アップルパイ", "苹果派"), [F + "flour", V + "sugar", V + "apple", V + "apple"], 1),
    "blueberry_muffin": ("farming_blueberry_muffin", 3, ("Muffin aux myrtilles", "Blueberry muffin", "ブルーベリーマフィン", "蓝莓松饼"), [F + "blueberry", V + "bread", F + "blueberry"], 2),
    "donut": ("farming_donut", 4, ("Beignet", "Donut", "ドーナツ", "甜甜圈"), [F + "flour", V + "sugar", V + "egg"], 3),
    "croissant": ("farming_croissant", 4, ("Croissant", "Croissant", "クロワッサン", "牛角面包"), [F + "flour", F + "flour", V + "egg"], 2),
    "gingerbread_man": ("farming_gingerbread_man", 2, ("Bonhomme en pain d'épices", "Gingerbread man", "ジンジャーブレッドマン", "姜饼人"), [V + "egg", F + "flour", V + "sugar", F + "ginger"], 3),
    "spaghetti": ("farming_spaghetti", 8, ("Spaghettis", "Spaghetti", "スパゲッティ", "意大利面"), [V + "bowl", F + "flour", V + "egg", F + "tomato", F + "garlic"], 1),
    "paella": ("farming_paella", 8, ("Paella", "Paella", "パエリア", "西班牙海鲜饭"), [V + "bowl", F + "rice", F + "pepper", F + "peas", F + "chili"], 1),
    "bibimbap": ("farming_bibimbap", 8, ("Bibimbap", "Bibimbap", "ビビンバ", "石锅拌饭"), [V + "bowl", F + "rice", F + "cabbage", V + "carrot", V + "egg"], 1),
    "onigiri": ("farming_onigiri", 3, ("Onigiri", "Onigiri", "おにぎり", "饭团"), [F + "rice", F + "rice", V + "dried_kelp"], 2),
    "burger": ("farming_burger", 14, ("Hamburger", "Burger", "ハンバーガー", "汉堡"), [V + "bread", V + "cooked_beef", F + "lettuce", F + "tomato", F + "onion"], 1),
    "porridge": ("farming_porridge", 6, ("Porridge", "Porridge", "ポリッジ", "燕麦粥"), [V + "bowl", F + "oat", F + "oat", V + "milk_bucket"], 1),
    "potato_omelet": ("farming_potato_omelet", 6, ("Omelette aux pommes de terre", "Potato omelette", "じゃがいもオムレツ", "土豆煎蛋饼"), [V + "egg", V + "egg", V + "potato", F + "onion"], 1),
    "tofu": ("farming_tofu", 3, ("Tofu", "Tofu", "豆腐", "豆腐"), [F + "soy", F + "soy", F + "soy"], 1),
    "coffee_cup": ("farming_coffee_cup", 2, ("Tasse de café", "Cup of coffee", "コーヒー", "一杯咖啡"), [V + "glass_bottle", F + "coffee", F + "coffee"], 1, [("speed", 60)]),
    "mint_tea": ("farming_mint_tea", 2, ("Thé à la menthe", "Mint tea", "ミントティー", "薄荷茶"), [V + "glass_bottle", F + "mint", F + "mint"], 1, [("jump_boost", 30)]),
    "berry_smoothie": ("farming_berry_smoothie", 6, ("Smoothie aux fruits rouges", "Triple berry smoothie", "ベリースムージー", "三莓果昔"), [V + "glass_bottle", F + "raspberry", F + "blackberry", F + "blueberry"], 1),
    "pineapple_juice": ("farming_pineapple_juice", 4, ("Jus d'ananas", "Pineapple juice", "パイナップルジュース", "菠萝汁"), [V + "glass_bottle", F + "pineapple"], 1),
    "vanilla_flan": ("farming_vanilla_flan", 6, ("Flan à la vanille", "Vanilla flan", "バニラプリン", "香草布丁"), [V + "sugar", V + "egg", V + "milk_bucket", F + "vanilla_pod"], 1),
}
for name, (icon, food, names, needs, count, *effects) in FOODS.items():
    drink = V + "glass_bottle" in needs
    extra = {"food": food, "saturation": round(food * 0.8, 1), **({"alwaysEdible": True} if effects else {})} if food else {}
    if effects:
        extra["effects"] = [{"id": e, "seconds": s} for e, s in effects[0]]
    items.append(p.item(name, names, p.texture(f"items/{name}", media.image(icon + ".png")), tags=("food",) if food else ("material",), **extra, **({"maxStack": 16} if drink else {})))
    recipes.append({"type": "recipe", "id": name, "category": "food", "ingredients": needs, "result": {"item": name, "count": count}})
items.append(p.item("corn_cob", ("Épi de maïs grillé", "Corn on the cob", "焼きトウモロコシ", "烤玉米"), p.texture("items/corn_cob", media.image("farming_corn_cob.png")), tags=("food",), food=6, saturation=6))
items.append(p.item("scythe", ("Faux", "Scythe", "大鎌", "镰刀"), p.texture("items/scythe", media.image("farming_scythe_mithril.png")), tags=("tools",), maxStack=1,
                    about=("Clic droit : récolte et replante tout ce qui est mûr autour.", "Right-click: harvests and replants everything ripe around.", "右クリック：周囲の実った作物を収穫し植え直す。", "右键：收割并重新种植周围所有成熟作物。")))
recipes += [
    {"type": "smelting", "id": "smelt_corn", "input": F + "corn", "result": F + "corn_cob"},
    {"type": "recipe", "id": "scythe", "category": "tools", "pattern": ["III", "  S", "  S"], "key": {"I": V + "iron_ingot", "S": V + "stick"}, "result": {"item": "scythe", "count": 1}},
    {"type": "recipe", "id": "string_from_cotton", "category": "materials", "ingredients": [F + "cotton", F + "cotton"], "result": {"item": V + "string", "count": 2}},
    {"type": "recipe", "id": "string_from_hemp", "category": "materials", "ingredients": [F + "hemp"] * 3, "result": {"item": V + "string", "count": 2}},
    {"type": "recipe", "id": "wool_from_cotton", "category": "building", "pattern": ["CC", "CC"], "key": {"C": F + "cotton"}, "result": {"item": V + "white_wool", "count": 1}},
]
p.write("blocks/crops.json", blocks)
p.write("items/items.json", items)
p.write("recipes/recipes.json", recipes)
for key, texts in {
    "name": ("Cultures et cuisine", "Farming", "農業と料理", "种植与烹饪"), "category": ("nature", "nature", "自然", "自然"),
    "description": (f"{len(CROPS)} plantes à cultiver et {len(FOODS) + 1} recettes, d'après le mod Luanti « Farming Redo » de TenPlus1. Un clic droit récolte une plante mûre et la replante.",
                    f"{len(CROPS)} plants to grow and {len(FOODS) + 1} recipes, after TenPlus1's Luanti mod “Farming Redo”. Right-click a ripe plant to harvest and replant it.",
                    f"育てられる作物{len(CROPS)}種と料理{len(FOODS) + 1}種。TenPlus1 の Luanti MOD「Farming Redo」より。実った作物を右クリックで収穫と植え直し。",
                    f"{len(CROPS)}种作物与{len(FOODS) + 1}道食谱，源自 TenPlus1 的 Luanti 模组“Farming Redo”。右键成熟作物即可收割并重新种植。"),
    "command.garden.usage": ("/garden",) * 4, "command.garden.description": ("Plante devant toi un pied mûr de chaque culture.", "Plants one ripe plant of every crop in front of you.", "目の前に全作物の実った株を植える。", "在你面前种下每种作物的成熟植株。"),
    "setting.seed_chance.label": ("Chance de trouver des graines dans l'herbe", "Chance to find seeds in grass", "草から種が出る確率", "草中发现种子的概率"),
    "setting.scythe_radius.label": ("Portée de la faux (blocs)", "Scythe reach (blocks)", "大鎌の範囲（ブロック）", "镰刀范围（方块）"),
}.items():
    p.text("plugin.farming." + key, *texts)
p.licence("mods/farming", "Farming Redo", "TenPlus1 and contributors", "code MIT; pictures CC0, CC BY, CC BY-SA, MIT or AFL-1.1 (author by author in the licence file)", "license.txt")
p.finish()
