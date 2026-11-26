// Mise en forme globale : copie des propriétés du document, de la page et des styles nommés.
#include "document/formatting.hpp"

#include <vector>

#include "document/properties.hpp"

namespace doc {

namespace {

/// Propriétés d'identité ou de contenu, jamais copiées (ni effacées) d'un nœud à l'autre.
bool IdentityProperty(PropertyId id) {
	switch (id) {
	case PropertyId::Name:
	case PropertyId::Text:
	case PropertyId::Resource:
	case PropertyId::PageGroup:
	case PropertyId::Field:
	case PropertyId::Variant:
	case PropertyId::Link:
		return true;
	default:
		return false;
	}
}

/// Copie les propriétés explicites de `fromNode` (vue `from`) vers `toNode` (document `to`),
/// en retirant d'abord les propriétés explicites de la cible (sauf identité) : les deux nœuds
/// se retrouvent avec exactement la même mise en forme explicite.
void MirrorProperties(const DocumentView &from, Document &to, NodeId fromNode, NodeId toNode) {
	const Node *targetNode = to.Find(toNode);
	if (!targetNode)
		return;
	std::vector<PropertyId> toClear;
	for (const auto &[id, value] : targetNode->Properties())
		if (!IdentityProperty(id))
			toClear.push_back(id);
	for (PropertyId id : toClear)
		(void)to.ClearProperty(toNode, id);

	const Node *sourceNode = from.Find(fromNode);
	if (!sourceNode)
		return;
	for (const auto &[id, value] : sourceNode->Properties())
		if (!IdentityProperty(id))
			(void)to.SetProperty(toNode, id, value);
}

} // namespace

Status CopyFormatting(const DocumentView &source, Document &target) {
	// 1. Nœud Document (valeurs par défaut du document : police, couleur, interligne…).
	MirrorProperties(source, target, source.Root(), target.Root());

	// 2. Sections (mise en page : format, orientation, marges, distances en-tête / pied).
	const std::vector<NodeId> srcSections = source.Sections();
	const std::vector<NodeId> dstSections = target.Sections();
	for (size_t i = 0; i < srcSections.size() && i < dstSections.size(); ++i)
		MirrorProperties(source, target, srcSections[i], dstSections[i]);

	// 3. Styles nommés : créés s'ils manquent, propriétés alignées.
	for (NodeId g : source.AllGroups()) {
		const std::string name = source.Get(g, props::Name);
		if (name.empty())
			continue;
		NodeId t = kNoNode;
		for (NodeId candidate : target.AllGroups())
			if (target.Get(candidate, props::Name) == name) {
				t = candidate;
				break;
			}
		if (t == kNoNode) {
			const DocResult<NodeId> created = target.CreateGroup(name);
			if (!created)
				return Err(created.Error());
			t = created.Value();
		}
		MirrorProperties(source, target, g, t);
	}
	return Success();
}

} // namespace doc
