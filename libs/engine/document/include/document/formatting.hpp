#pragma once
/**
 * @file formatting.hpp
 * @brief Mise en forme globale d'un document : copier la mise en forme (nœud Document,
 *        mise en page des sections, styles nommés) d'un document vers un autre, sans
 *        toucher au contenu ni aux identifiants — pour uniformiser plusieurs documents.
 */
#include "document/document.hpp"

namespace doc {

/// Copie la mise en forme globale de `source` vers `target` :
///  - propriétés explicites du nœud Document (police, couleur, interligne, numérotation…) ;
///  - mise en page des sections (format, orientation, marges, distances en-tête / pied) ;
///  - styles nommés (groupes « Titre », « Titre 1 »… : créés s'ils manquent, propriétés alignées).
///
/// Le contenu (paragraphes, tableaux, images) et les noms des nœuds ne sont pas modifiés ;
/// les paragraphes déjà membres d'un style nommé du document cible adoptent les nouvelles
/// valeurs, les autres gardent leur mise en forme.
[[nodiscard]] Status CopyFormatting(const DocumentView &source, Document &target);

} // namespace doc
