#!/usr/bin/env bash
#
# push-progressif.sh — pousse un historique volumineux par lots successifs
# pour contourner les timeouts (HTTP 408/413, RPC, etc.) d'un push unique.
#
# Usage :
#   ./push-progressif.sh
#   REMOTE=upstream BRANCH=feature-x BATCH_SIZE=100 ./push-progressif.sh
#
# Limite : utile quand le problème vient du NOMBRE de commits.
# Si un seul commit contient un objet géant (fichier de plusieurs Go),
# ce script n'aidera pas — il faut réécrire l'historique (git filter-repo, LFS…).

set -euo pipefail

REMOTE="${REMOTE:-origin}"
BATCH_SIZE="${BATCH_SIZE:-50}"

# --- Validation -----------------------------------------------------------
if ! [[ "$BATCH_SIZE" =~ ^[1-9][0-9]*$ ]]; then
    echo "Erreur : BATCH_SIZE doit être un entier > 0 (reçu: '$BATCH_SIZE')" >&2
    exit 1
fi

if ! git remote get-url "$REMOTE" >/dev/null 2>&1; then
    echo "Erreur : remote '$REMOTE' introuvable." >&2
    exit 1
fi

# Branche cible (par défaut : branche courante, plus fiable que 'main' codé en dur)
if [ -z "${BRANCH:-}" ]; then
    if ! BRANCH=$(git symbolic-ref --short HEAD 2>/dev/null); then
        echo "Erreur : HEAD détaché, définissez BRANCH=..." >&2
        exit 1
    fi
fi

if [ -n "$(git status --porcelain)" ]; then
    echo "⚠️  Modifications non commitées présentes (ignorées)." >&2
fi

# --- État du remote -------------------------------------------------------
git fetch --quiet "$REMOTE" 2>/dev/null || true

REMOTE_REF="refs/remotes/$REMOTE/$BRANCH"
if git show-ref --verify --quiet "$REMOTE_REF"; then
    if ! git merge-base --is-ancestor "$REMOTE_REF" HEAD; then
        echo "Erreur : $REMOTE/$BRANCH a divergé (pas d'ancêtre commun) — push non fast-forward." >&2
        exit 1
    fi
    RANGE=("HEAD" "--not" "$REMOTE_REF")   # reprise : ne pousse que le nouveau
else
    RANGE=("HEAD")
fi

mapfile -t COMMITS < <(git rev-list --reverse "${RANGE[@]}")
TOTAL=${#COMMITS[@]}

if [ "$TOTAL" -eq 0 ]; then
    echo "Rien à pousser : $REMOTE/$BRANCH est déjà à jour."
    exit 0
fi

echo "→ $TOTAL commit(s) à pousser vers $REMOTE/$BRANCH, par lots de $BATCH_SIZE."

# --- Push par lots --------------------------------------------------------
COUNT=0
for COMMIT in "${COMMITS[@]}"; do
    COUNT=$((COUNT + 1))
    if [ $((COUNT % BATCH_SIZE)) -eq 0 ] || [ "$COUNT" -eq "$TOTAL" ]; then
        echo "[$COUNT/$TOTAL] push ${COMMIT:0:12} → $REMOTE/$BRANCH"
        git push --progress "$REMOTE" "$COMMIT:refs/heads/$BRANCH"
    fi
done

echo "✅ Terminé : $REMOTE/$BRANCH est à jour (HEAD = $(git rev-parse --short HEAD))."