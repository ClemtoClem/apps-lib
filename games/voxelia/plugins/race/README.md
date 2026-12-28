# Course

Jeu de courses chronométrées, à pied ou en kart (avec le plugin `karts`).

- Créez un monde « Circuit » : la piste, ses portes et ses accélérateurs sont prêts. Ailleurs, tracez le vôtre.
- Deux bosses sur la piste : un tremplin sur la moitié de la largeur, puis une bosse sur toute la largeur (blocs `ramp_*`).
- `/race` rejoint la course, `/race leave` la quitte, `/race list` et `/race records` montrent circuits et temps. Le drapeau reçu à l'arrivée fait de même.
- `/circuit create <nom>`, puis `/circuit gate [rayon]` à chaque porte, et `/circuit done` (rôle créatif).
- Réglages : nombre de tours, attente des autres pilotes sur un serveur.

Pour les autres plugins : évènements `race_ready`, `race_started`, `race_left`, service `race:locked` (voir `src/main.cpp`).
