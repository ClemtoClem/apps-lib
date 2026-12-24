#!/usr/bin/env python3
"""Ajoute les descriptions manquantes aux blocs, objets et créatures des mods.

Le reste des fichiers n'est pas réécrit : « description » est insérée après « displayName ».
Une description déjà présente est gardée. Les noms sont aussi corrigés (« de acacia » → « d'acacia »).
Une famille (escaliers, lits, minerais…) partage un modèle de phrase ; le reste est dans TEXTS.

Usage : python3 games/voxelia/mods/core/tools/gen_descriptions.py
"""
import json
import re
from pathlib import Path

MODS = Path(__file__).resolve().parents[2]

# ── Textes propres à un objet : « identifiant | description » ─────────────────
TEXTS = """
grass|Terre couverte d'herbe : le sol des plaines et des forêts.
water|Eau. On y nage ; la tête dessous, l'air s'épuise.
lava|Roche fondue. Elle brûle et éclaire ; au contact de l'eau, elle durcit.
sand|Sable des plages et des déserts. Il tombe s'il n'est pas soutenu.
gravel|Petits cailloux. Il tombe s'il n'est pas soutenu.
ice|Eau gelée, à la surface des mers froides.
dirt|Terre, juste sous l'herbe.
stone|Roche ordinaire du sous-sol.
cobble|Pierre cassée : elle sert à construire les premiers outils.
snow|Neige tassée.
bedrock|Roche du fond du monde. Rien ne la casse.
fire|Flammes. Le feu brûle ce qu'il touche et peut se propager.
hot_spring_water|Eau chaude naturelle, près des zones volcaniques.
honey|Miel épais : il coule très lentement.
poison|Liquide toxique. Mieux vaut ne pas s'y baigner.
glass|Vitre transparente.
mirror|Surface polie qui renvoie la lumière.
bricks|Briques d'argile cuite, pour des murs solides.
stone_bricks|Pierre taillée en briques.
mossy_stone_bricks|Briques de pierre envahies par la mousse.
cracked_stone_bricks|Briques de pierre usées par le temps.
chiseled_stone_bricks|Briques de pierre décorées au ciseau.
mud_bricks|Briques de boue séchée.
nether_bricks|Briques sombres, faites de roche infernale.
red_nether_bricks|Briques sombres teintées de rouge.
end_stone_bricks|Briques claires, taillées dans la pierre de l'End.
quartz_block|Quartz blanc poli, pour les beaux bâtiments.
chiseled_quartz|Quartz blanc décoré au ciseau.
quartz_pillar|Colonne de quartz blanc.
prismarine|Pierre bleu-vert des fonds marins.
prismarine_bricks|Briques bleu-vert des temples sous-marins.
dark_prismarine|Prismarine foncée.
purpur_block|Pierre violette venue de l'End.
purpur_pillar|Colonne de pierre violette.
crafting_table|Établi en bois, couvert d'outils : clic droit pour fabriquer des objets.
furnace|Four en pierre : clic droit pour cuire des objets avec un combustible.
furnace_lit|Four allumé : il cuit ce qu'on y a mis.
bookshelf|Étagère remplie de livres.
tnt|Explosif. Éloignez-vous avant de l'allumer.
pumpkin|Grosse courge orange.
carved_pumpkin|Citrouille taillée en visage.
jack_o_lantern|Citrouille taillée qui éclaire.
melon|Fruit plein d'eau, à couper en tranches.
hay_block|Paille serrée en botte.
bone_block|Os compressés en bloc.
sponge|Éponge de mer.
slime_block|Bloc gluant.
honeycomb_block|Alvéoles de cire d'abeille.
note_block|Caisse en bois musicale.
jukebox|Meuble à musique, pour les disques.
redstone_lamp|Lampe de verre à lumière rouge.
beacon|Balise de verre qui brille au loin.
enchanting_table|Table couverte de runes et de livres.
spawner|Cage où rôdent des monstres.
iron_bars|Grille en fer : on voit au travers sans pouvoir passer.
cactus|Plante du désert couverte d'épines.
cake|Gâteau à la crème, à partager.
hive|Maison des abeilles.
quicksand|Sable gorgé d'eau : on s'y enfonce.
coarse_dirt|Terre sèche et caillouteuse, où peu de choses poussent.
podzol|Sol acide des forêts de conifères.
mycelium|Sol violet des îles aux champignons.
snowy_grass|Herbe couverte de neige.
grass_path|Chemin de terre tassée.
farmland|Terre labourée, prête à recevoir des graines.
mud|Terre détrempée des marais.
clay|Argile molle : cuite, elle donne des briques.
red_sand|Sable rouge des badlands.
white_sand|Sable clair des plages froides.
packed_ice|Glace dure et opaque.
blue_ice|Glace très ancienne, presque bleue.
obsidian|Verre volcanique noir, très dur.
netherrack|Roche rouge et friable des terres volcaniques.
soul_sand|Sable sombre des terres volcaniques.
end_stone|Pierre pâle venue de l'End.
ash_block|Cendre tassée.
mossy_cobblestone|Vieilles pierres couvertes de mousse.
overgrown_stone|Pierre où la végétation a repris ses droits.
spectral_moss|Mousse rose des forêts enchantées.
granite|Roche rosée, née d'un magma refroidi lentement.
polished_granite|Granite poli, lisse au toucher.
diorite|Roche claire tachetée de noir.
polished_diorite|Diorite polie.
andesite|Roche volcanique grise.
polished_andesite|Andésite polie.
sandstone|Sable durci avec le temps.
chiseled_sandstone|Grès décoré au ciseau.
cut_sandstone|Grès taillé bien droit.
red_sandstone|Sable rouge durci.
chiseled_red_sandstone|Grès rouge décoré au ciseau.
cut_red_sandstone|Grès rouge taillé bien droit.
white_sandstone|Sable clair durci.
terracotta|Argile cuite, sans couleur ajoutée.
limestone|Roche faite de coquillages écrasés.
chalk|Roche blanche et tendre, qui laisse une trace.
chert|Roche dure à grain très fin.
conglomerate|Galets soudés ensemble.
dolomite|Roche claire, proche du calcaire.
shale|Boue durcie en fines couches.
siltstone|Limon durci en roche.
gypsum|Roche tendre qui sert à faire du plâtre.
gneiss|Roche rayée, transformée par la chaleur.
marble|Calcaire transformé : la pierre des statues.
slate|Roche qui se fend en plaques, pour les toits.
schist|Roche brillante en feuillets.
phyllite|Roche soyeuse, entre l'ardoise et le schiste.
hornfels|Roche cuite au contact du magma.
quartzite|Grès transformé, très dur.
novaculite|Roche si fine qu'elle aiguise les lames.
basalt|Lave noire refroidie vite.
gabbro|Roche sombre, formée en profondeur.
peridotite|Roche verte venue du manteau.
diabase|Roche sombre des filons volcaniques.
dolerite|Roche sombre à petits cristaux.
amphibolite|Roche noire et luisante.
rhyolite|Lave claire et épaisse.
scoria|Lave pleine de trous.
tuff|Cendre volcanique durcie.
basaltic_glass|Lave figée en verre noir.
pegmatite|Roche à très gros cristaux.
pumice|Pierre si légère qu'elle flotte.
salt|Sel laissé par une mer disparue.
amethyst|Cristaux violets.
quartz|Cristaux clairs et durs.
glowstone|Pierre qui éclaire autant que le jour.
sea_lantern|Lanterne des fonds marins.
magma|Roche brûlante, encore à moitié fondue.
dandelion|Petite fleur jaune des prés.
poppy|Fleur rouge des champs.
allium|Boule de petites fleurs violettes.
azure_bluet|Petite fleur blanche au cœur jaune.
blue_orchid|Orchidée bleue des marais.
oxeye_daisy|Marguerite blanche.
lily_of_the_valley|Clochettes blanches : le muguet.
rose|Fleur rouge à épines.
violet|Petite fleur des sous-bois.
lavender|Plante violette et parfumée.
wildflower|Fleur sauvage des prairies.
goldenrod|Longs épis de fleurs dorées.
bluebells|Clochettes bleues des forêts.
white_anemone|Fleur blanche des bois.
pink_daffodil|Narcisse rose du printemps.
pink_hibiscus|Grande fleur rose des pays chauds.
orange_cosmos|Fleur orange légère.
icy_iris|Iris qui pousse dans le froid.
swampflower|Fleur des marais.
deathbloom|Fleur noire des terres volcaniques.
blue_hydrangea|Gros bouquet de fleurs bleues.
bromeliad|Plante colorée de la jungle.
burning_blossom|Fleur rouge feu des terres volcaniques.
enderlotus|Lotus sombre des forêts enchantées.
flower_red|Petite fleur rouge.
flower_yellow|Petite fleur jaune.
glowflower|Fleur qui luit la nuit.
tall_grass|Hautes herbes.
medium_grass|Herbe un peu haute.
fern|Fougère des sous-bois.
dead_bush|Buisson sec.
dune_grass|Herbe des dunes.
desert_grass|Herbe sèche du désert.
desert_sprouts|Pousses du désert.
wheatgrass|Herbe dorée de la savane.
clover|Trèfle.
sprout|Jeune pousse.
bush|Petit buisson.
shrub|Arbuste.
thorn|Branche épineuse.
cattail|Massette du bord de l'eau.
reed|Roseau.
rivercane|Canne du bord des rivières.
sugar_cane|Canne dont on tire le sucre.
bamboo|Tige creuse qui pousse très vite.
berry_bush|Buisson à baies.
poison_ivy|Lierre qui irrite la peau.
devilweed|Herbe rouge et piquante.
miners_delight|Plante lumineuse des mines.
koru|Jeune fougère enroulée.
spectral_fern|Fougère pâle des forêts enchantées.
red_mushroom|Champignon rouge à points blancs.
brown_mushroom|Champignon brun.
toadstool|Champignon des bois sombres.
portobello|Gros champignon brun.
blue_milk_cap|Champignon bleu.
glowshroom|Champignon qui luit dans le noir.
shadow_shroom|Champignon des forêts sombres.
seagrass|Herbe des fonds marins.
kelp|Grande algue.
sea_pickle|Petit animal marin qui luit.
sunflower|Grande fleur qui suit le soleil.
vine|Liane : avancez pour grimper.
willow_vine|Rameaux du saule : on peut y grimper.
lily_pad|Feuille qui flotte sur l'eau.
leaf_pile|Tas de feuilles mortes.
shelf|Étagère murale.
shelf_fixed|Étagère murale.
slab|Demi-bloc de pierre.
stairs|Marches de pierre.
fence|Barrière trop haute pour être sautée.
torch|Torche : de la lumière partout où on la pose.
table|Table en bois.
chair|Chaise : clic droit pour s'asseoir.
lamp|Lampe : clic droit pour l'allumer ou l'éteindre.
button|Bouton à presser.
chest|Coffre : clic droit pour y ranger des objets.
large_chest|Grand coffre : clic droit pour y ranger des objets.
barrel|Tonneau : clic droit pour y ranger des objets.
crate|Caisse : clic droit pour y ranger des objets.
cabinet|Buffet : clic droit pour y ranger des objets.
drawers|Commode : clic droit pour y ranger des objets.
storage_shelf|Étagère : clic droit pour y ranger des objets.
wardrobe|Armoire : clic droit pour y ranger des objets.
ladder|Échelle : avancez pour grimper.
inverted_soil|Terre de la dimension Inversée.
inverted_grass|Herbe violette des îles inversées.
inverted_stone|Roche des îles inversées.
inverted_debris|Débris qui flottent sans jamais tomber.
inverted_bricks|Briques des ruines du Zénith.
gravity_crystal_block|Cristal qui semble tirer vers lui.
gravity_crystal_ore|Roche où poussent des cristaux de gravité.
inversion_crystal_ore|Roche où poussent des cristaux d'inversion.
inverted_flower|Fleur qui pousse la tête en bas.
void_lily|Lys pâle comme une étoile.
inverted_tall_grass|Herbe qui ondule sans vent.
gravity_field_up|Courant lumineux qui emporte vers le haut.
gravity_field_down|Courant lumineux qui pousse vers le bas.
zenith_altar|Autel : il faut un sceau pour réveiller le Gardien du Zénith.
crystal_dirt|Terre pleine de petits cristaux.
living_moss|Mousse de la dimension Vivante.
living_soil|Terre riche où tout pousse.
living_mycelium|Sol lumineux des forêts de champignons.
primordial_log|Bois des arbres géants.
primordial_planks|Planches taillées dans un arbre géant.
primordial_leaves|Feuilles des arbres géants.
primordial_sap_block|Sève durcie d'un arbre géant.
glow_fruit|Fruit qui éclaire les branches.
root_heart|Cœur d'un arbre géant. Mieux vaut le respecter.
glow_fern|Fougère qui luit.
lumen_flower|Fleur pleine de lumière.
spore_cap|Champignon à spores : marcher dessus a des effets surprenants.
creeping_vine|Liane qui envahit les constructions. On peut y grimper.
giant_mushroom_stem|Pied d'un champignon géant.
spore_cap_block|Chapeau d'un champignon géant.
glow_mushroom|Champignon lumineux.
thorn_bush|Buisson couvert d'épines.
magmacobble_block|Roche volcanique de la préhistoire.
giant_fern|Fougère grande comme un arbre.
ruined_wall|Mur abîmé par le temps.
restored_wall|Mur remis à neuf.
time_vault|Coffre fermé dans le présent. La clé est dans le passé.
time_vault_past|Le même coffre, dans le passé.
time_vault_open|Coffre temporel ouvert.
sealed_chest|Coffre scellé du futur.
future_pavement|Dalle d'une ville du futur.
future_concrete|Béton d'une ville du futur.
future_glass|Vitre d'une ville du futur.
future_lamp|Lampe d'une ville du futur.
chrono_stone_present|Pierre qui change d'époque : ici, le présent.
chrono_stone_past|Pierre qui change d'époque : ici, le passé.
chrono_stone_future|Pierre qui change d'époque : ici, le futur.
anomaly_fast|Anomalie : le temps y va plus vite.
anomaly_slow|Anomalie : le temps y va plus lentement.
anomaly_frozen|Anomalie : le temps y est arrêté.
chrono_altar|Autel : il faut un sceau pour réveiller le Chronophage.
time_crystal_ore|Roche où poussent des cristaux de temps.
core_ash|Cendre chaude du Noyau.
core_basalt|Basalte du Noyau.
core_stone|Roche du Noyau.
ember_crystal|Cristal rouge qui éclaire.
magma_vent|Évent d'où sort de la chaleur.
ancient_bronze|Métal d'une civilisation disparue.
ancient_machine_broken|Machine en panne : elle attend un kit de réparation.
ancient_machine|Machine antique remise en marche.
core_altar|Autel : il faut un sceau pour réveiller le Titan.
core_shadow_rock|Roche qui avale la lumière.
shadow_moss|Mousse des cavernes sans lumière.
core_metal_floor|Plancher des anciennes forges.
core_seal|Sceau qui ferme les forges.
solar_ore|Minerai brillant du Noyau.
unstable_ore|Minerai instable : prudence en le minant.
ember_ore|Minerai de braise.
void_crumble|Sol friable : il s'effondre sous les pas.
void_stone|Pierre sombre du Néant.
monolith_stone|Pierre des monolithes.
void_runes|Signes que personne ne sait lire.
void_beacon|Fanal qui perce le noir du Néant.
void_door|Porte d'un bloc de large. Derrière, c'est bien plus grand.
void_altar|Autel : il faut un sceau pour réveiller l'Effaceur.
void_shard_block|Éclat du Néant.
erased_ground|Sol presque effacé du monde.
void_fragment_ore|Roche contenant des fragments de Néant.
stick|Petit bâton, pour les outils et les torches.
coal|Combustible noir.
charcoal|Combustible fait avec du bois brûlé.
iron_ingot|Métal solide, pour les outils et les armures.
gold_ingot|Métal précieux.
iron_nugget|Petit morceau de fer.
gold_nugget|Petit morceau d'or.
diamond|Pierre précieuse, la plus dure de toutes.
emerald|Pierre verte : la monnaie des villageois.
lapis|Pierre bleue, utile comme couleur.
redstone|Poudre rouge et brillante.
flint|Pierre coupante, qui fait des étincelles.
clay_ball|Argile à modeler ou à cuire.
brick|Brique d'argile cuite.
nether_brick_item|Brique sombre de roche infernale.
glowstone_dust|Poudre qui luit.
paper|Feuille de papier.
book|Livre relié.
sugar|Sucre tiré de la canne.
sugar_cane_item|Canne à sucre coupée.
wheat|Épis mûrs : on en fait du pain.
string|Fil solide.
feather|Plume légère, pour les flèches.
leather|Peau tannée, pour les armures légères.
rabbit_hide|Petite peau de lapin.
rabbit_foot|Porte-bonheur, dit-on.
bone|Os de squelette.
bone_meal|Engrais fait d'os broyés.
gunpowder|Poudre explosive.
slime_ball|Boule gluante.
ender_pearl|Perle mystérieuse des Endermen.
ender_eye|Œil qui semble vous regarder.
blaze_rod|Bâton encore chaud.
ghast_tear|Larme très rare.
ghost_essence|Ce qui reste d'un fantôme.
egg|Œuf de poule.
snowball|Boule de neige.
ink_sac|Poche d'encre de poulpe.
scute|Écaille de tortue.
honeycomb|Cire d'abeille.
nautilus_shell|Coquille en spirale.
heart_of_the_sea|Trésor des profondeurs.
nether_star|Étoile d'une puissance rare.
prismarine_shard|Éclat bleu-vert des temples marins.
prismarine_crystals|Cristaux marins qui luisent.
phantom_membrane|Membrane fine et résistante.
shulker_shell|Carapace très dure.
pixie_dust|Poussière scintillante.
crystal_shard|Éclat de cristal.
biome_essence|Essence qui contient l'âme d'un lieu.
pinecone|Pomme de pin.
arrow|Flèche : il faut un arc pour la tirer.
spectral_arrow|Flèche lumineuse.
music_disc|Disque de musique.
name_tag|Étiquette pour donner un nom.
saddle|Selle de monte.
lead|Laisse pour animal.
totem|Petit totem doré.
map|Carte du monde.
compass|Boussole.
clock|Horloge de poche.
water_bucket|Seau plein d'eau : clic droit pour le vider.
lava_bucket|Seau plein de lave : clic droit pour le vider.
milk_bucket|Seau de lait.
bowl|Bol en bois.
glass_bottle|Fiole vide.
potion_regeneration|Potion qui soigne peu à peu.
potion_speed|Potion qui fait courir plus vite.
experience_bottle|Fiole pleine d'expérience.
magic_wand|Baguette aux pouvoirs inconnus.
magic_seed|Graine étrange.
book_of_knowledge|Livre ancien.
jar|Bocal en verre.
amber|Résine fossile dorée.
malachite|Pierre verte rayée.
peridot|Pierre vert clair.
ruby|Pierre rouge.
sapphire|Pierre bleue.
tanzanite|Pierre bleu-violet.
topaz|Pierre jaune.
gravity_crystal|Cristal qui pèse plus lourd qu'il n'en a l'air.
zenith_heart|Trophée du Gardien du Zénith.
glow_fruit_item|Fruit lumineux à manger.
spore_powder|Poudre de champignon.
root_seed|Graine du Cœur-Racine.
temporal_key|Clé d'un coffre temporel.
chrono_sigil|Sceau pour réveiller le Chronophage.
chrono_core|Trophée du Chronophage.
raw_solar|Minerai solaire brut, à fondre.
ember_shard|Éclat encore tiède.
unstable_shard|Éclat qui vibre dans la main.
core_energy_cell|Énergie prise au Noyau.
titan_sigil|Sceau pour réveiller le Titan.
titan_core|Trophée du Titan.
void_sigil|Sceau pour réveiller l'Effaceur.
eraser_core|Trophée de l'Effaceur.
bow|Arc : clic droit pour tirer une flèche.
shears|Cisailles pour les feuilles et la laine.
flint_and_steel|Briquet : il allume le feu.
fishing_rod|Canne à pêche.
trident|Trident des noyés.
pig|Animal de ferme, calme.
cow|Animal de ferme, calme.
mooshroom|Vache des îles aux champignons.
sheep|Animal de ferme à laine.
chicken|Volaille de ferme.
wolf|Loup. Il se défend si on l'attaque.
polar_bear|Ours blanc des pays froids.
llama|Animal des terres sèches.
squid|Poulpe paisible.
axolotl|Petit animal aquatique.
bear|Ours des forêts.
rabbit_mob|Lapin, rapide et craintif.
cat|Chat.
crocodile|Crocodile des marais. Dangereux.
dog|Chien fidèle.
elephant|Géant tranquille de la savane.
fox|Renard des forêts froides.
frog|Grenouille.
mole|Taupe qui creuse.
monkey|Singe de la jungle.
mouse|Petite souris.
panda|Panda des bambous.
parrot|Perroquet coloré.
penguin|Manchot des glaces.
piglet|Petit cochon.
turtle|Tortue.
unicorn|Licorne des forêts enchantées.
obj_cow|Vache.
obj_chicken|Poule.
zombie|Mort-vivant lent qui attaque de près.
husk|Zombie du désert.
drowned|Zombie des eaux.
zombie_villager|Villageois devenu zombie.
skeleton|Squelette archer : il tire de loin.
stray|Squelette des glaces.
wither_skeleton|Squelette noir, très dangereux.
creeper|Il s'approche en silence, puis explose.
spider|Araignée qui saute sur sa proie.
cave_spider|Petite araignée venimeuse.
enderman|Grande créature sombre. Évitez de la fixer.
slime|Créature gluante qui rebondit.
ghost|Fantôme qui flotte.
witch|Sorcière qui lance des potions.
villager|Habitant : clic droit pour échanger.
librarian|Villageois qui échange des livres.
priest|Villageois qui échange des objets rares.
blacksmith|Villageois qui échange outils et armures.
butcher|Villageois qui échange de la viande.
merchant|Marchand.
guard|Garde du village.
iron_golem|Géant de fer qui protège le village.
snow_golem|Bonhomme de neige vivant.
zenith_guardian|Gardien des îles inversées. Il retourne la gravité.
lumen_moth|Papillon lumineux.
sylvan_beetle|Gros scarabée de la forêt vivante.
thorn_stalker|Prédateur couvert d'épines.
root_heart_boss|Gardien de la forêt vivante.
raptor|Dinosaure rapide et dangereux.
brontosaur|Dinosaure géant et paisible.
sentry_drone|Robot qui surveille les ruines.
chronophage|Créature qui dévore le temps.
magma_crawler|Créature des cavernes de magma.
magma_titan|Géant de magma.
void_watcher|Il observe, sans bouger.
eraser|Il efface ce qu'il touche.
arrow_projectile|Flèche en vol.
potion_projectile|Potion lancée.
outer|Matière autour des Backrooms. On ne passe pas.
lobby_carpet|Moquette qui sent l'humidité.
lobby_wallpaper|Papier peint jaune, partout pareil.
lobby_ceiling|Plafond du hall.
fluorescent|Néon qui grésille : clic droit pour l'éteindre.
baseboard|Plinthe en bois.
hotel_carpet|Tapis épais de l'hôtel.
hotel_wallpaper|Papier peint rouge de l'hôtel.
hotel_ceiling|Plafond de l'hôtel.
mahogany|Boiserie sombre de l'hôtel.
hospital_floor|Sol lisse de l'hôpital.
hospital_wall|Mur de l'hôpital.
hospital_ceiling|Dalles du plafond de l'hôpital.
hospital_light|Plafonnier de l'hôpital : clic droit pour l'éteindre.
hospital_wall_low|Bas de mur de l'hôpital.
hospital_wall_tiles|Carrelage mural de l'hôpital.
hospital_floor_tiles|Carrelage de l'hôpital.
asphalt|Goudron.
concrete|Béton du parking.
concrete_dark|Béton sombre du parking.
parking_light|Lampe du parking : clic droit pour l'éteindre.
parking_floor|Sol du parking.
pillar|Pilier du parking.
parking_mark|Marque peinte au sol.
pool_tile|Carrelage des piscines.
pool_floor|Fond des piscines.
pool_water|Eau tiède et immobile.
exit_sign|Panneau de sortie. Dit-il vrai ?
exit_sign_left|Sortie à gauche.
exit_sign_right|Sortie à droite.
passage_level_2|Passage vers le parking.
passage_level_4|Passage vers l'hôpital.
passage_level_5|Passage vers l'hôtel.
passage_level_37|Passage vers les piscines.
passage_surface|Porte qui ramène à la surface.
shaft_wall|Mur de la gaine d'ascenseur.
rail|Rail qui guide la cabine.
cable|Câble d'ascenseur.
pulley|Poulie d'ascenseur.
counterweight|Contrepoids de la cabine.
"""
TEXTS = dict(line.split("|", 1) for line in TEXTS.strip().split("\n"))

WOODS = {}                                  # essence → « chêne » (lu dans les noms des planches)
TOOLS = {"pickaxe": "Pioche : pour la pierre et les minerais", "axe": "Hache : pour le bois", "shovel": "Pelle : pour la terre et le sable",
         "hoe": "Houe : pour labourer la terre", "sword": "Épée : pour se défendre"}
SLOTS = {"head": "Se porte sur la tête", "chest": "Se porte sur le torse", "legs": "Se porte sur les jambes", "feet": "Se porte aux pieds"}
EFFECTS = {"regeneration": "régénération", "absorption": "protection", "poison": "poison", "hunger": "faim", "nausea": "nausée", "speed": "rapidité",
           "night_vision": "vision de nuit", "slowness": "lenteur", "jump_boost": "saut", "resistance": "résistance", "strength": "force",
           "fire_resistance": "résistance au feu", "water_breathing": "respiration sous l'eau", "saturation": "satiété", "instant_health": "soin",
           "weakness": "faiblesse", "luck": "chance"}
CROPS = {"wheat": "Blé", "carrots": "Carottes", "potatoes": "Pommes de terre", "beetroots": "Betteraves", "turnips": "Navets"}
PARTS = {"cabin_floor": "Plancher de la cabine d'ascenseur.", "cabin_wall": "Paroi de la cabine d'ascenseur.",
         "cabin_ceiling": "Plafond de la cabine d'ascenseur.", "cabin_lamp": "Lampe de la cabine d'ascenseur.",
         "cabin_panel": "Clic droit : choisir un étage.", "display": "Montre l'étage où se trouve la cabine.",
         "arrow": "Montre si la cabine monte ou descend.", "cabin_door_wide": "Grande porte de cabine, à deux battants.",
         "landing_door_wide": "Grande porte d'étage, à deux battants.", "cabin_door": "Porte de la cabine d'ascenseur.",
         "landing_door_glass": "Porte d'étage vitrée.", "landing_door": "Porte d'étage de l'ascenseur.",
         "frame": "Encadrement de la porte d'ascenseur.", "call": "Clic droit : appeler l'ascenseur.",
         "cabin_kit": "Pose une cabine complète au fond d'une gaine.", "landing_kit_glass": "Pose une porte d'étage vitrée et ses boutons.",
         "landing_kit": "Pose une porte d'étage et ses boutons."}


def lower(name):
    return name[0].lower() + name[1:] if name else name


def of(name):
    """« de planches », « d'ardoise »."""
    return ("d'" if name[0].lower() in "aeéèêiouh" else "de ") + lower(name)


def fix_name(name):
    return re.sub(r"\bde (?=[aeéèêiou])", "d'", name)


def describe(i, d, names, category):
    short = i.split(":")[-1]
    name = fix_name(d.get("displayName", short))
    tags = d.get("tags", [])
    if short in TEXTS:
        return TEXTS[short]
    # ── Outils, armures, nourriture ──
    if "tool" in d and isinstance(d["tool"], dict):
        t = d["tool"]
        return f"{TOOLS.get(t.get('kind'), 'Outil')}. Dégâts : {t.get('damage', 1)}."
    if "armor" in d:
        n = d["armor"].get("points", 0)
        return f"{SLOTS.get(d['armor'].get('slot'), 'Armure')}. Protection : {n} point{'s' if n > 1 else ''}."
    if "food" in d:
        n = d["food"]
        text = f"À manger : rend {n} point{'s' if n > 1 else ''} de faim."
        effects = [EFFECTS[e["id"]] for e in d.get("effects", []) if isinstance(e, dict) and e.get("id") in EFFECTS]
        return text + (f" Effet : {', '.join(dict.fromkeys(effects))}." if effects else "")
    if short.endswith("_dye"):
        return "Colorant, pour teindre la laine et d'autres blocs."
    if short.endswith("_seeds"):
        return "Graines à semer dans une terre labourée."
    # ── Ascenseurs ──
    m = re.match(r"(modern|industrial|backrooms|glass)_(.+)", short)
    if m:
        for part, text in PARTS.items():
            if m[2] == part or m[2].startswith(part + "_"):
                return text
    if short.startswith("passage_"):
        return "Passage vers un autre niveau."
    if short.startswith("fluorescent"):
        return TEXTS["fluorescent"]
    # ── Cultures ──
    m = re.match(r"(\w+)_(\d)$", short)
    if m and m[1] in CROPS:
        last = {"wheat": 7}.get(m[1], 3)
        return f"{CROPS[m[1]]} : " + ("mûr, prêt à récolter." if int(m[2]) == last else "encore en train de pousser.")
    # ── Formes taillées ──
    for suffix, text in (("_stair_inner", "Angle rentrant d'escalier en"), ("_stair_outer", "Angle sortant d'escalier en"), ("_stair", "Marche en"),
                         ("_slab_top", "Demi-bloc du haut en"), ("_slab", "Demi-bloc en"), ("_slope", "Pente en")):
        if short.endswith(suffix):
            base = short[: -len(suffix)]
            material = name.split("—")[-1].strip()
            return f"{text} {lower(material)}."
    # ── Bois ──
    for suffix, text in (("_planks", "Planches de bois, pour construire et fabriquer."), ("_leaves", "Feuillage. Il laisse passer un peu de lumière."),
                         ("_sapling", "Jeune arbre à planter.")):
        if short.endswith(suffix):
            return text
    if short.startswith("stripped_") and short.endswith("_log"):
        return "Tronc sans son écorce."
    if short.endswith("_log"):
        return "Tronc d'arbre : on en tire des planches."
    # ── Mobilier ──
    if "trapdoor" in short:
        return "Trappe : clic droit pour l'ouvrir ou la fermer."
    if "door" in short and "door" in tags:
        return "Porte : clic droit pour l'ouvrir ou la fermer."
    if "shutter" in short:
        return "Volet : clic droit pour l'ouvrir ou le fermer."
    if "ladder" in short:
        return "Échelle : avancez pour grimper."
    if short.startswith("bed_"):
        return "Lit : clic droit pour dormir."
    # ── Minerais et gemmes ──
    if short.endswith("_ore"):
        return "Minerai : à miner avec une pioche."
    if short.endswith("_block") and category == "block" and "coral" not in short:
        return "Bloc compact, pour décorer ou stocker."
    if "coral" in short:
        return "Corail des mers chaudes."
    # ── Blocs colorés ──
    for suffix, text in (("_wool", "Laine teinte, douce au toucher."), ("_concrete_powder", "Poudre de béton : elle tombe si rien ne la soutient."),
                         ("_concrete", "Béton teinté, lisse et solide."), ("_glazed_terracotta", "Terre cuite émaillée, à motifs."),
                         ("_terracotta", "Terre cuite teintée."), ("_stained_glass", "Verre teinté."), ("_carpet", "Tapis fin, à poser au sol.")):
        if short.endswith(suffix):
            return text
    if short.endswith("_tulip"):
        return "Tulipe des forêts fleuries."
    if short.startswith("portal_"):
        return "Portail : restez dedans pour partir vers " + {"portal_return": "là d'où vous venez."}.get(short, "une autre dimension.")
    if "flower" in tags:
        return "Fleur décorative."
    if "plant" in tags:
        return "Plante sauvage."
    return None


def objects(raw):
    """Objets de premier niveau d'une liste JSON : (début, fin) dans le texte."""
    depth, start, i, text = 0, None, 0, False
    while i < len(raw):
        c = raw[i]
        if text:
            if c == "\\":
                i += 1
            elif c == '"':
                text = False
        elif c == '"':
            text = True
        elif raw.startswith("//", i):
            i = raw.find("\n", i)
            if i < 0:
                return
        elif c in "{[":
            depth += 1
            if c == "{" and depth == 2:
                start = i
        elif c in "}]":
            depth -= 1
            if c == "}" and depth == 1:
                yield start, i + 1
        i += 1


def parse(chunk):
    return json.loads(re.sub(r",(\s*[\]}])", r"\1", re.sub(r"^\s*//.*$", "", chunk, flags=re.M)))


def main():
    files = []
    for mod in ("core", "backrooms", "elevators"):
        for pattern, category in (("blocks.json", "block"), ("blocks/*.json", "block"), ("items.json", "item"), ("items/*.json", "item"),
                                  ("creatures/*.json", "entity")):
            files += [(p, category) for p in sorted((MODS / mod).glob(pattern))]
    added, missing, renamed, known = 0, [], 0, {}
    # Première passe : textes des objets entiers, pour leurs états (porte ouverte, lampe éteinte).
    for path, category in files:
        for a, b in objects(path.read_text()):
            d = parse(path.read_text()[a:b])
            if "id" in d and d.get("type") != "texture":
                known[d["id"].split(":")[-1]] = d.get("description") or describe(d["id"], d, None, category)
    for path, category in files:
        raw, out, last = path.read_text(), [], 0
        for a, b in objects(raw):
            chunk = raw[a:b]
            d = parse(chunk)
            if "id" not in d or d.get("type") == "texture" or "displayName" not in d:
                continue
            new = chunk
            name = fix_name(d["displayName"])
            if name != d["displayName"]:
                new = new.replace(json.dumps(d["displayName"], ensure_ascii=False), json.dumps(name, ensure_ascii=False), 1)
                renamed += 1
            if not d.get("description"):
                short = d["id"].split(":")[-1]
                text = describe(d["id"], d, None, category)
                base = short
                while not text and "_" in base:          # état : description de l'objet
                    base = base.rsplit("_", 1)[0]
                    text = known.get(base)
                if not text:
                    missing.append(f"{path.relative_to(MODS)} {d['id']} ({d['displayName']})")
                else:
                    line = re.search(r'(\n?[ \t]*)("displayName":\s*' + re.escape(json.dumps(name, ensure_ascii=False)) + r")", new)
                    sep = line[1] if line[1].startswith("\n") else " "
                    new = new[: line.end()] + "," + sep + '"description": ' + json.dumps(text, ensure_ascii=False) + new[line.end():]
                    added += 1
            out += [raw[last:a], new]
            last = b
        path.write_text("".join(out) + raw[last:])
    print(added, "descriptions ajoutées,", renamed, "noms corrigés,", len(missing), "sans description")
    for m in missing:
        print("   ", m)


main()
