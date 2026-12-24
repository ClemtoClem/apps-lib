#!/usr/bin/env bash
# Dump IL2CPP reproductible (Il2CppDumper + runtime .NET local).
#
#   tools/il2cpp_dump.sh <libil2cpp.so> <global-metadata.dat> <sortie>
#
# Refuse les métadonnées protégées (header non Unity, ex. LIKEY) : aucun contournement.
# Télécharge .NET 8 et Il2CppDumper 6.7.46 dans /tmp/opencode/il2cpp si absents.
set -euo pipefail

usage() {
  cat <<'EOF'
Dump IL2CPP reproductible (Il2CppDumper + runtime .NET local).

  tools/il2cpp_dump.sh <libil2cpp.so> <global-metadata.dat> <sortie>

Refuse les métadonnées protégées (header non Unity, ex. LIKEY) : aucun contournement.
Télécharge .NET 8 et Il2CppDumper 6.7.46 dans /tmp/opencode/il2cpp si absents.
EOF
}

if [[ $# -ne 3 || "${1:-}" == "-h" || "${1:-}" == "--help" ]]; then
  usage
  exit 0
fi
lib="$1"
meta="$2"
out="$3"

[[ -f "$lib" ]] || { echo "erreur : $lib introuvable" >&2; exit 1; }
[[ -f "$meta" ]] || { echo "erreur : $meta introuvable" >&2; exit 1; }

magic="$(od -An -tx1 -N4 "$meta" | tr -d ' \n')"
if [[ "$magic" != "af1bb1fa" ]]; then
  echo "métadonnées non Unity (magic=$magic) : probablement chiffrées/protégées." >&2
  echo "Aucun dump tenté ; utiliser des placeholders ou des données fournies." >&2
  exit 2
fi

root="${CPP_MAKER_ROOT:-$(cd "$(dirname "$0")/.." && pwd)}"
work="${IL2CPP_TOOLS_DIR:-/tmp/opencode/il2cpp}"
dotnet="$HOME/.local/dotnet/dotnet"
dumper="$work/dumper/Il2CppDumper.dll"

mkdir -p "$work"
if [[ ! -x "$dotnet" ]]; then
  echo "→ installation du runtime .NET 8 dans $HOME/.local/dotnet"
  curl -sSL https://dot.net/v1/dotnet-install.sh -o "$work/dotnet-install.sh"
  bash "$work/dotnet-install.sh" --runtime dotnet --channel 8.0 --install-dir "$HOME/.local/dotnet" >/dev/null
fi
if [[ ! -f "$dumper" ]]; then
  echo "→ téléchargement d'Il2CppDumper 6.7.46"
  curl -sSL -o "$work/dumper.zip" https://github.com/Perfare/Il2CppDumper/releases/download/v6.7.46/Il2CppDumper-net7-v6.7.46.zip
  unzip -q -o "$work/dumper.zip" -d "$work/dumper"
fi

mkdir -p "$out"
echo "→ Il2CppDumper"
DOTNET_ROLL_FORWARD=LatestMajor "$dotnet" "$dumper" "$(realpath "$lib")" "$(realpath "$meta")" "$(realpath "$out")" || true
# Le dumper attend une touche à la fin quand l'entrée standard est un terminal ; en
# redirection il peut terminer sur une exception bénigne. Les fichiers produits restent valides.
echo
echo "Fichiers produits :"
find "$out" -maxdepth 1 -type f -printf '  %f (%s octets)\n' | sort
