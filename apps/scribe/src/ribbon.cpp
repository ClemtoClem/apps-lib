#include "scribe/ribbon.hpp"

namespace scribe {

std::string_view TabName(RibbonTab tab) noexcept {
	switch (tab) {
	case RibbonTab::File: return "ui.file";
	case RibbonTab::Home: return "ui.home";
	case RibbonTab::Insert: return "ui.insert.2";
	case RibbonTab::References: return "ui.references";
	case RibbonTab::PageLayout: return "ui.layout";
	case RibbonTab::Table: return "ui.table";
	case RibbonTab::Arrange: return "ui.arrange.2";
	case RibbonTab::View: return "ui.view";
	case RibbonTab::Count: break;
	}
	return "?";
}

RibbonTab SuggestTab(const doc::SelectionContext &context, RibbonTab current) noexcept {
	if (context.Empty())
		return current;
	if (context.table)
		return RibbonTab::Table;
	if (context.group || ((context.image || context.shape) && !context.text))
		return RibbonTab::Arrange;
	if (context.page && !context.text)
		return RibbonTab::PageLayout;
	if (context.text)
		return RibbonTab::Home;
	return current;
}

} // namespace scribe
