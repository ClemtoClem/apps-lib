# Garde

Modération d'un serveur.

- **Zones** : visez deux coins (`/zone a`, `/zone b`), puis `/zone create <nom>`. `/zone allow <nom> <joueur>` donne un accès.
- **Discussion** : mots refusés (`config.json`, `warden.words`), messages répétés et majuscules valent un avertissement.
- **Sanctions** : `/warn <joueur> <raison>` ; muet au bout de 3 avertissements, expulsé au bout de 5 (réglages). `/warden forgive <joueur>` efface tout.
- **Journal** : `/warden log [joueur]` ; `/warden block` dit qui a posé ou cassé le bloc visé.

Administrateurs et développeurs ne sont ni filtrés ni arrêtés par les zones.
