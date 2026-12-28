# Karts

Quatre karts à construire et à conduire. Dépend du jeu `race` : un kart attend chaque pilote sur la grille.

- Posez le kart, clic droit pour monter, accroupi pour descendre, clic gauche pour le ranger.
- Pour démarrer, baissez les yeux vers le volant et cliquez dessus (ou E) ; un second clic coupe le moteur. En course, démarrez pendant le décompte.
- Le compteur de vitesse est en bas à gauche.
- Avancer et reculer accélèrent, gauche et droite tournent, sauter fait déraper. Les blocs `race_boost` donnent de l'élan.
- `tools/gen_karts.py` refait modèles, peaux, entités, objets et recettes des quatre couleurs. Le baquet y est dessiné autour du joueur assis (`HIP`).
- Moteur, direction, pneus, suspension et châssis se règlent dans la section `vehicle` des entités (valeurs communes : `VEHICLE` dans `gen_karts.py`). L'herbe ralentit et glisse : `physics.surface.grip` du bloc.
