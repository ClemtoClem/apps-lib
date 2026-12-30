# Plugins audio

Un plugin est une petite bibliothèque C++ qui apporte à `daw` des effets et des instruments. Il se
modifie pendant que l'application joue : enregistrer un fichier recompile le plugin et remplace le
son en cours, sans relancer.

- [Écrire un plugin](#écrire-un-plugin)
- [Plugins livrés](#plugins-livrés)
- [Le kit](#le-kit)
- [Textes](#textes)
- [Essayer et compiler](#essayer-et-compiler)
- [Quand un plugin manque ou se trompe](#quand-un-plugin-manque-ou-se-trompe)

## Écrire un plugin

Panneau *Plugins* (`F11`), bouton `+`, *Nouvel effet* ou *Nouvel instrument*. Le modèle créé compile
et joue déjà ; l'onglet *Code* l'ouvre. On peut tout autant travailler dans son éditeur habituel : avec
*Recompiler en direct*, l'application surveille les sources une fois par seconde.

```cpp
#include <daw/plugins/sdk.hpp>
using namespace daw::plugin;

struct Gain final : Effect {
	static constexpr std::string_view kId = "gain", kCategory = "utility";
	enum : size_t { kLevel };
	static constexpr Param kParams[] = {{"level", 0.f, 2.f, 1.f, Scale::Fader, Unit::Gain}};

	void Process(float *left, float *right, size_t frames) noexcept override {
		m_level.Begin(P(kLevel), frames, Rate());   // lissé : pas de clic quand on tourne le bouton
		for (size_t i = 0; i < frames; ++i) {
			const float gain = m_level.Next();
			left[i] *= gain;
			right[i] *= gain;
		}
	}

private:
	Ramp m_level;
};

DAW_PLUGIN(Gain)
```

L'interface, l'automation, l'enregistrement dans le projet, l'annulation et les préréglages découlent
de `kParams` : rien d'autre à écrire.

```
<id>/
  plugin.toml     compilation (cpp-maker) ; le nom de la cible est l'identifiant
  plugin.json     nom, description, auteur, version
  src/main.cpp    le code, terminé par DAW_PLUGIN(Type, …)
  i18n/*.json     textes, un fichier par langue
  presets/*.json  préréglages livrés (facultatif)
```

## Plugins livrés

| Plugin | Types |
|---|---|
| `equalizers` | paramétrique, graphique, dynamique, phase linéaire |
| `dynamics` | maximiseur, porte de bruit, dé-esseur |
| `convolution` | réverbération à convolution, avec espaces calculés ou réponse déposée |
| `saturation` | bande, distorsion, lampe |
| `modulation` | flanger, phaser, trémolo, vibrato |
| `filters` | passe-bas, passe-haut, passe-bande, de 6 à 96 dB par octave |
| `glitch` | bitcrusher, granulateur, bégaiement, glitch |
| `vocal` | correction de hauteur, chaîne vocale |
| `stereo` | élargisseur, balance |
| `metering` | spectre, vumètre, phase, générateur de signaux |
| `synths` | FM, tables d'ondes, granulaire, additif, ensemble à cordes, voix chantée, puce 8 bits, ambiances |
| `samplers` | échantillonneur à huit zones, découpeur |
| `acoustic` | claviers, cordes pincées, batterie, orchestre, claviers à percussion, orgue, percussions |
| `rhythm` | boîte à rythmes avec séquenceur |

Compresseur, limiteur, écho, réverbération algorithmique, chorus, synthétiseur soustractif,
échantillonneur simple et lecteur SoundFont sont intégrés à `engine.audio`. Avant d'écrire un type de plus, regarder s'il
ne s'agit pas d'un réglage, d'un modèle ou d'un préréglage à ajouter à l'un d'eux.

Les instruments acoustiques sont des modèles calculés (partiels amortis, cordes simulées, pupitres
additifs), pas des enregistrements : ils évoquent l'instrument sans s'y substituer. Chaque modèle est
une ligne d'un tableau (`kModels`, `kSections`…) : en ajouter un se fait **à la fin**, car un projet
enregistre le rang du choix.

## Le kit

| En-tête | Contenu |
|---|---|
| `daw/plugins/sdk.hpp` | `Effect`, `Instrument`, réglages, mesures, `Ramp`, `Follower`, `Random`, divisions rythmiques |
| `daw/plugins/dsp.hpp` | filtres lissés, filtre à balayer (`SweepFilter`), filtres à pente, compression, limiteur à anticipation, coupe-continu |
| `daw/plugins/voice.hpp` | polyphonie prête à dériver (`Polyphonic`), partiels amortis (`ModalBank`), sinus rapide |
| `daw/plugins/wavetable.hpp` | tables d'ondes sans repliement (`WaveBank`) |
| `audio/*.hpp` | briques de `engine.audio` : biquads, retards, FFT, convolution, suréchantillonnage |

### Un effet

`Process` reçoit au plus 64 échantillons et les remplace par le signal entièrement traité.
L'application ajoute les réglages *actif* et *dosage*, le fondu entre les deux, et compense la valeur
rendue par `Latency()`.

### Un instrument

`NoteOn` et `NoteOff` se correspondent par `note.id`. `Render` **ajoute** au contenu des tampons.
`Update` est appelé en début de bloc, pour relire les réglages. Dériver de `Polyphonic<Voix, N>`
dispense de gérer les voix.

Pour un filtre dont une enveloppe ou un LFO déplace la coupure, prendre `SweepFilter` : un
`audio::BiQuad` très résonant dont les réglages sautent à chaque bloc peut s'emballer.

### Des préréglages

Un fichier de `presets/` contient un préréglage (celui qu'enregistre l'application) ou une banque :

```json
{
	"format": "daw-preset-bank",
	"presets": [
		{"name": "plugin.acoustic.choice.marimba", "instrument": "acoustic:mallets",
		 "category": "mallets", "key": 60, "params": {"model": "marimba", "hardness": 0.4}}
	]
}
```

`name` est une clé du catalogue, `category` une famille du navigateur (`daw.category.<id>`), `key` la
touche de l'écoute. Un réglage absent garde sa valeur par défaut ; un choix s'écrit par son
identifiant.

### Les réglages

| Champ | Rôle |
|---|---|
| `id` | nom stable, en anglais : il figure dans les projets et les automations |
| `min`, `max`, `def` | bornes et valeur par défaut |
| `scale` | `Linear`, `Logarithmic`, `Fader`, `Integer`, `Toggle`, `Choice`, `Steps` (rangée de pas) |
| `unit` | affichage : `Hertz`, `Seconds`, `Decibel`, `Percent`, `Semitones`, `Key`, … |
| `choices`, `group` | choix possibles ; famille, qui regroupe les boutons |

Une fois un plugin utilisé dans un projet, garder les `id`. L'ordre, les bornes et l'ajout de réglages
restent libres : les valeurs sont enregistrées par nom.

### Mesures et sons

`kOutputs` déclare ce que le plugin montre : valeur, niveau, réduction de gain, courbe, spectre ou
figure de phase. `Show(i, valeur)` et `Curve(i)` les publient depuis le thread audio.

`static constexpr size_t kSounds = 2;` ajoute deux emplacements où déposer un son ; `Sample(i)` les
rend, ou `nullptr` s'ils sont vides.

### Temps et tempo

`Time()` donne le tempo, la position en noires et l'état de lecture ; `BeatFrames()` la durée d'une
noire. `kDivisions` et `DivisionBeats` proposent les divisions usuelles.

### Règle du temps réel

`Prepare` peut allouer. **Tout le reste s'exécute sur le thread audio** : pas d'allocation, de
verrou, d'attente, de fichier ni d'exception. Prendre `Random` plutôt que `rand()` : deux exports du
même projet doivent être identiques.

## Textes

Aucun texte dans le code : l'application cherche les clés dans le catalogue du plugin, puis dans le
sien.

| Clé | Texte |
|---|---|
| `plugin.<id>.name`, `plugin.<id>.description` | nom et description du plugin |
| `plugin.<id>.<type>` | nom d'un effet ou d'un instrument |
| `plugin.<id>.param.<réglage>` | réglage |
| `plugin.<id>.choice.<choix>`, `.group.<famille>`, `.output.<mesure>` | choix, famille, mesure |
| `plugin.<id>.slot.<type>_<n>` | emplacement de son, à partir de 1 |

Un réglage courant (`attack`, `mix`, `cutoff`…) est déjà traduit par l'application. Un nom terminé
par `_<n>` reprend le texte de sa racine suivi du numéro. Fournir `fr`, `en`, `ja` et `zh-CN` ; un test
signale les oublis des plugins livrés.

## Essayer et compiler

```sh
cpp-maker build release stereo vocal          # toujours en release, quel que soit le mode de daw
cpp-maker run release daw -- --test-plugins=stereo,vocal
cpp-maker run release daw -- --plugins=/autre/dossier
```

`--test-plugins` (sans liste : tous) fait passer à chaque type du silence, du bruit, une impulsion et
des notes, réglages au défaut puis à leurs bornes. Il vérifie que la sortie reste finie et bornée et
que deux passages donnent le même résultat. Il affiche la crête et la part du
temps réel prise par le passage le plus lent : au-delà de quelques dizaines de pour cent, le plugin
ne tiendra pas dans un vrai projet. Dans le panneau, *Compiler puis essayer hors de l’application* fait la même chose.

Les bibliothèques vont dans `plugins_bin/`, hors du dépôt. Une modification de `sdk.hpp`, `dsp.hpp`,
`voice.hpp` ou `wavetable.hpp` demande de tout recompiler (*Compiler ce qui a changé*).

## Quand un plugin manque ou se trompe

- **Il ne compile pas** : l'erreur est dans l'onglet *Journal*, la ligne est marquée dans *Code*, et la
  version précédente continue de jouer.
- **Il est coupé, absent ou en échec** : le projet s'ouvre et garde tous ses réglages. L'effet laisse
  passer le son, l'instrument se tait. Tout revient avec le plugin.
- **Il produit un son invalide** (infini, NaN) : le bloc est remplacé par du silence et compté dans
  *Sorties invalides*.
- **Il plante** : il tourne dans l'application et l'emporte avec lui. L'essai, lui, se
  fait dans un processus à part : commencer par là.

Un plugin est du code natif, sans bac à sable : n'installer que ceux dont on connaît l'origine.
