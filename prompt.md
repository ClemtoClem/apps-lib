Continue d'améliorer au maximum les applications Sandbox et Voxelia, afin que l'interface soit la plus esthétique, robuste et facile d'utilisation, qu'elles proposent le plus d'outils possible pour développer une jeux 2D et/ou 3D pour sandbox et des mods avec dépendance entre mods, objets 3D statique et animé, texture UV, physique et que le jeux voxelia fonctionne correctement (affichage du skin du joueur, des entités, fonctionnement des mods, physique des blocs du liquide et du feu, propagation de la lumière, calcul des ombres, ia des entités, génération procédurale ...)
1. Conception, métriques et organisation de projet

    Éditeur de schémas / Top view / Layout : outil de tracé 2D rapide (plan de dessus) pour définir les placements, lignes de vue, distances et métriques avant d'entrer dans la scène.

    Système de métriques et de grille unifiée :

        Grille configurable avec référentiel d'unités partagé entre le logiciel 3D, le level design et le moteur.

        Aimantation (snap) sur la grille et sur les objets.

        Paramétrage des règles « 3C » (Character, Camera, Controls) : vitesses, hauteurs de saut, tailles de hitbox servant de référence dimensionnelle.

        Budgets et contraintes par asset : limite de triangles (tris), résolution maximale des textures, taille mémoire.

    Outils de documentation et de collaboration : intégration ou liaison avec des documents de référence (GDD, bible artistique, fiches de gameplay/lore) et outils de versioning / travail collaboratif.

2. Level design, blockout et itération rapide

    Outils de White box / Grey box (Blockout) :

        Génération rapide de primitives géométriques simples (cubes, cylindres, plans) en volumes neutres/gris.

        Proxy meshes : remplacement ou raffinement progressif d'un volume simple par une silhouette approchée avant la modélisation finale.

    Marqueurs visuels d'erreur / placeholders :

        Textures d'alerte très visibles (ex. damier noir et violet) ou maillages placeholder distinctifs pour repérer immédiatement les assets manquants, obsolètes ou à corriger.

    Mode Playtest instantané dans l'éditeur : passer immédiatement de l'édition au jeu pour tester les déplacements, couvertures, lignes de vue et mécaniques, avec ajustement à chaud (déplacement, mise à l'échelle, duplication).

    Outils de review et de réutilisation de zones : préfabrication/copier-coller de configurations de gameplay testées (ex. zones de combat, pièges, couvertures).

3. Import, géométrie, UV et baking

    Import et gestion de modèles 3D (2D/3D) :

        Prise en charge des maillages High-poly (référence haute résolution) et Low-poly (modèle optimisé temps réel, wireframe inspectable).

        Outils de retopologie / ajustement de maillage et vérification de la topologie.

    Gestion des UV (UV unwrapping) :

        Édition/visualisation des cartes UV, coutures (seams), taux d'occupation de l'espace UV et contrôle de la texel density (cohérence de densité de pixels par unité de surface entre parties ou variantes d'un même objet, ex. version intacte vs détruite).

    Module de Baking (projection de détails) :

        Projection des détails d'un maillage High-poly vers un Low-poly superposé dans l'espace 3D.

        Génération et inspection des maps d'information : Normal map, Ambient Occlusion (AO), Curvature map, ainsi que la détection/correction des artefacts de baking.

4. Matériaux, shaders et texturing (PBR)

    Pipeline de rendu PBR (Physically Based Rendering) :

        Support des cartes Base Color (Albedo / Diffuse), Roughness (rugosité) et Metallic (métallicité), ainsi que des light maps (éclairages bakés).

    Éditeur de matériaux et de shaders :

        Association des textures aux paramètres des shaders et prévisualisation sous différentes conditions lumineuses.

        Matériaux paramétriques / procéduraux et blending (mélange de matériaux, textures tileables réutilisables à grande échelle, usure/rouille/salissures basées sur la géométrie ou peintes).

5. Optimisation et rendu temps réel

    Système de LOD (Level of Detail) :

        Gestion de plusieurs niveaux de détail (LOD 0, LOD 1, LOD 2, LOD 3…) basculant automatiquement selon la distance à la caméra.

        Réglage des seuils de transition pour éviter le popping visuel.

        Imposteurs : représentation par image/plan 2D simplifié à très grande distance pour économiser le GPU.

    Outils de diagnostic de performance : suivi du framerate (30/60/120 FPS), du coût en polygones, textures, éclairages et particules, et identification des assets qui font ramer la scène.

6. Éclairage (Lighting)

    Sources lumineuses et éclairage hybride : placement et configuration de lumières directes, latérales, colorées, diffuses ou directionnelles, combinant calcul temps réel (global illumination, ray tracing, etc.) et éclairage précalculé (baked / light maps).

    Outils de composition et de guidage visuel : contrôle des contrastes, de la saturation, des ombres et de l'ambiance pour guider le regard du joueur et mettre en valeur les éléments clés ou chemins.

7. Physique, destruction, animation et VFX

    Moteur physique et collisions :

        Édition et vérification des hitboxes / colliders (collisions avec le sol, les murs, le joueur, les PNJ, les projectiles).

        Simulation de mouvements physiques : rouler, vaciller sous un choc, rebondir, empiler, faire apparaître de multiples instances.

    Système de destruction / fracturation :

        Gestion de maillages fracturés/prédécoupés substituant l'objet intact lorsqu'une condition est atteinte (dégâts, explosion), avec projection physique et part d'aléatoire.

        Configuration du gameplay lié aux débris (dégâts ou purement visuel).

    Éditeur de VFX / systèmes de particules :

        Génération et simulation de particules (boules de feu, fumée, étincelles, flammes, effets d'environnement) avec contrôle de la vélocité, turbulence, transparence, durée de vie et lisibilité vs bruit visuel.

    Connexion gameplay ↔ FX / animation : déclenchement d'effets et d'animations depuis les règles/événements du jeu (portée, dégâts, type d'élément feu/glace/poison, disparition).

8. Audio (Sound design)

    Intégration et déclenchement sonore : association de sons aux actions et matériaux (impact selon la zone touchée, roulement, explosion, rebonds des éclats).

    Spatialisation, réverbération et mixage contextuel : adaptation acoustique selon l'environnement (intérieur vs extérieur, réverbération, fréquences/intensité) et synchronisation avec l'image et le gameplay.

9. Contrôle qualité (QA) et suivi de bugs

    Outils de test et de stress : spawn massif d'objets (ex. 50 ou 100 tonneaux), inspection des collisions, états de destruction, boucles d'effets/sons et non-régression à chaque nouveau build.

L'api de voxelia doit proposer le maximum de fonctionnalités, mais le comportement du jeu et du joueur seront programmé dans les mods et en particulier dans le mod core. Il faut créer un script building robuste qui permet d'activer/désactiver et configurer des fonctionnalités du jeu.

-----------------------------------------------------------------

Restent vides : voxel.generator (générateur de terrain en script), et pour le mod elevators les dimensions, les blocs mobiles (spawn_structure, structure_set) et set_state.

Côté Sandbox, rien de neuf dans cette passe. Les points encore ouverts de ta liste sont le baking, l'édition des UV, les niveaux de détail (LOD), l'éditeur de particules et l'audio d'environnement.