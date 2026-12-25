#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UICssParser.h>
#include <BECore/UI/UIHtmlParser.h>

namespace BECore {

    /// A state an element declares in `data-state`: `name` or `name:variable`
    struct UIWebDeclaredState {
        String name;
        String variable;  ///< the `UIVars` variable that turns it on; empty: only code does
    };

    /// States that a selector asks for together
    struct UIWebStateSet {
        Vector<String> names;             ///< sorted
        const UICssRule* rule = nullptr;  ///< the strongest rule that names exactly these: one with no pseudo-class first, then the most specific, then the latest
    };

    /**
     * @brief What `data-state` and the class selectors of the style sheets say about named states, for UIWebCompiler.
     *
     * A class of a selector that some element declares as a state is one. `sets` are in the order their variants must apply: a set after its subsets, and among unrelated ones the set of
     * the more specific, then later, rule last.
     */
    struct UIWebStates {
        Vector<Vector<UIWebDeclaredState>> declared;  ///< by HTML node
        Vector<UIWebStateSet> sets;

        /// Reports a bad declaration and what exceeds a limit (`UIWebCompiler::kMaxStateSets`, `UIStatesComponent::kMaxBindings`, `UIVariantCondition::kMaxStates`)
        [[nodiscard]] static UIWebStates Read(const UIHtmlDocument& document, const UICssSheet& sheet, UIWebReport& report);

        [[nodiscard]] bool IsDeclared(int node, StringView name) const;
    };

}  // namespace BECore
