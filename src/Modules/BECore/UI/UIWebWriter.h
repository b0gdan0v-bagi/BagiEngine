#pragma once

#include <BECore/UI/UICssParser.h>
#include <BECore/UI/UIWebReport.h>
#include <BECore/UI/UIWebTree.h>

/// The XML of the tree `UIWebCompiler` has finished
namespace BECore::UIWebDetail {

    /// The text of the `.ui.xml`. An element a variant names and the page gave no `id` is named here, so @p nodes changes; the elements written are counted in @p report
    [[nodiscard]] String WriteDocument(const UIHtmlDocument& document, const UICssSheet& sheet, Vector<WebNode>& nodes, const Vector<Attrs>& baseAttrs, const Vector<VariantOutput>& variants,
                                       ElementNames& names, UIWebReport& report);

}  // namespace BECore::UIWebDetail
