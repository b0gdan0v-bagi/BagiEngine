#include "UIWebStates.h"

#include <BECore/UI/UIStatesComponent.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIVariantCondition.h>
#include <BECore/UI/UIWebCompiler.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr StringView kHtmlSource = "html";
        constexpr StringView kStateAttribute = "data-state";
        constexpr char kStateSeparator = ';';
        constexpr char kVariableSeparator = ':';

        /// A name a class selector can spell
        bool IsStateName(StringView name) {
            return !name.empty() && std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' || c == '_'; });
        }

        /// The names declared above the element the walk is at, so that each is looked up once and not in the list of every ancestor: a document is content, and that is
        /// nodes x names x depth x names otherwise
        class DeclaredAbove {
        public:
            /// Keeps the names of the ancestors of an element with @p parent; elements come in document order, so those are a stack
            void Enter(const UIWebStates& states, int parent) {
                while (!_open.empty() && _open.back() != parent) {
                    for (const UIWebDeclaredState& state : states.declared[_open.back()]) {
                        --_counts[StringView(state.name)];
                    }
                    _open.pop_back();
                }
            }

            /// Adds the names of element @p node for what is below it
            void Push(const UIWebStates& states, int node) {
                for (const UIWebDeclaredState& state : states.declared[node]) {
                    ++_counts[StringView(state.name)];
                }
                _open.push_back(node);
            }

            [[nodiscard]] bool Contains(StringView name) const {
                const auto found = _counts.find(name);
                return found != _counts.end() && found->second > 0;
            }

        private:
            Vector<int> _open;
            HashMap<StringView, uint32_t> _counts;  ///< views of the names in `UIWebStates::declared`, which stay where they are once read
        };

        void ReadElement(const UIHtmlDocument& document, int index, const DeclaredAbove& above, UIWebStates& states, UIWebReport& report) {
            const UIHtmlNode& node = document.nodes[index];
            const String* attribute = node.FindAttribute(kStateAttribute);
            if (attribute == nullptr) {
                return;
            }
            Vector<UIWebDeclaredState>& declared = states.declared[index];
            for (const StringView rawPart : StringUtils::Split(StringView(*attribute), kStateSeparator)) {
                const StringView part = AsciiText::TrimBlanks(rawPart);
                if (part.empty()) {
                    continue;
                }
                const size_t colon = part.find(kVariableSeparator);
                const StringView name = AsciiText::TrimBlanks(part.substr(0, colon));
                const StringView variable = colon == StringView::npos ? StringView{} : AsciiText::TrimBlanks(part.substr(colon + 1));
                if (!IsStateName(name)) {
                    report.AddOnce(kHtmlSource, node.line, Format("data-state: '{}' is not a state name (letters, digits, '-' and '_'): left out", UIText::Excerpt(name).c_str()));
                    continue;
                }
                if (colon != StringView::npos && variable.empty()) {
                    report.AddOnce(kHtmlSource, node.line, Format("data-state: '{}' has no variable after ':': only code turns it on", UIText::Excerpt(name).c_str()));
                }
                if (declared.size() == UIStatesComponent::kMaxBindings) {
                    report.AddOnce(kHtmlSource, node.line, Format("data-state declares more than {} states: the rest are left out", UIStatesComponent::kMaxBindings));
                    break;
                }
                if (node.HasClass(name)) {
                    report.AddOnce(kHtmlSource, node.line,
                                   Format("'{}' is both a class and a state of this element: the class is always on, so the state changes nothing by it", UIText::Excerpt(name).c_str()));
                }
                if (above.Contains(name)) {
                    report.AddOnce(kHtmlSource, node.line,
                                   Format("the state '{}' is declared here and on an ancestor: a state of the ancestor is on for this element too", UIText::Excerpt(name).c_str()));
                }
                declared.push_back({String(name), String(variable)});
            }
        }

        /// How strongly a selector names a set of states. A rule of a pseudo-class says nothing about the order of the plain ones, so any plain rule outranks it
        struct Rank {
            const UICssRule* rule = nullptr;
            uint32_t specificity = 0;
            bool plain = false;

            [[nodiscard]] bool IsWeakerThan(const Rank& other) const {
                return std::tie(plain, specificity, rule->order) < std::tie(other.plain, other.specificity, other.rule->order);
            }
        };

        struct FoundSet {
            Vector<String> names;
            Rank rank;
        };

        /// The declared states the classes of @p selector name, sorted
        Vector<String> StatesOf(const UICssSelector& selector, const HashSet<String>& declaredNames) {
            Vector<String> names;
            for (const UICssCompound& compound : selector.compounds) {
                for (const String& className : compound.classes) {
                    if (declaredNames.find(className) != declaredNames.end() && eastl::find(names.begin(), names.end(), className) == names.end()) {
                        names.push_back(className);
                    }
                }
            }
            eastl::sort(names.begin(), names.end());
            return names;
        }

        Vector<FoundSet> FindSets(const UICssSheet& sheet, const HashSet<String>& declaredNames, UIWebReport& report) {
            Vector<FoundSet> found;
            bool full = false;
            for (const UICssRule& rule : sheet.rules) {
                if (rule.declarations.empty()) {
                    continue;
                }
                const UICssDeclaration& first = rule.declarations.front();
                const StringView source = first.sourceId == UICssDeclaration::kHtmlSource ? kHtmlSource : StringView(sheet.sources[first.sourceId]);
                for (const UICssSelector& selector : rule.selectors) {
                    Vector<String> names = StatesOf(selector, declaredNames);
                    if (names.empty()) {
                        continue;
                    }
                    if (names.size() > UIVariantCondition::kMaxStates) {
                        report.AddOnce(source, first.line, Format("a selector asks for more than {} states together: it is left out of the states", UIVariantCondition::kMaxStates));
                        continue;
                    }
                    const Rank rank{&rule, selector.specificity, selector.compounds.back().pseudo == UICssPseudo::None};
                    auto* set = eastl::find_if(found.begin(), found.end(), [&names](const FoundSet& other) { return other.names == names; });
                    if (set != found.end()) {
                        if (set->rank.IsWeakerThan(rank)) {
                            set->rank = rank;
                        }
                    } else if (found.size() < UIWebCompiler::kMaxStateSets) {
                        found.push_back({std::move(names), rank});
                    } else if (!full) {
                        full = true;
                        report.AddOnce(source, first.line, Format("the style sheets ask for more than {} sets of states: the rules of the further ones are left out", UIWebCompiler::kMaxStateSets));
                    }
                }
            }
            return found;
        }

    }  // namespace

    bool UIWebStates::IsDeclared(int node, StringView name) const {
        return std::any_of(declared[node].begin(), declared[node].end(), [name](const UIWebDeclaredState& state) { return StringView(state.name) == name; });
    }

    UIWebStates UIWebStates::Read(const UIHtmlDocument& document, const UICssSheet& sheet, UIWebReport& report) {
        UIWebStates states;
        states.declared.resize(document.nodes.size());
        HashSet<String> declaredNames;
        DeclaredAbove above;
        // A parent comes before its children, so the ancestors of a node are read when it is
        for (size_t i = 1; i < document.nodes.size(); ++i) {
            if (document.nodes[i].IsElement()) {
                above.Enter(states, document.nodes[i].parent);
                ReadElement(document, static_cast<int>(i), above, states, report);
                above.Push(states, static_cast<int>(i));
                for (const UIWebDeclaredState& state : states.declared[i]) {
                    declaredNames.insert(state.name);
                }
            }
        }
        if (declaredNames.empty()) {
            return states;
        }

        const Vector<FoundSet> found = FindSets(sheet, declaredNames, report);
        // A set applies after its subsets, so it takes the strongest rank of them all as its place; among equals the smaller set comes first
        struct Placed {
            const FoundSet* set = nullptr;
            Rank place;
        };
        Vector<Placed> placed;
        for (const FoundSet& set : found) {
            Rank place = set.rank;
            for (const FoundSet& part : found) {
                if (eastl::includes(set.names.begin(), set.names.end(), part.names.begin(), part.names.end()) && place.IsWeakerThan(part.rank)) {
                    place = part.rank;
                }
            }
            placed.push_back({&set, place});
        }
        eastl::sort(placed.begin(), placed.end(), [](const Placed& left, const Placed& right) {
            if (left.place.IsWeakerThan(right.place)) {
                return true;
            }
            if (right.place.IsWeakerThan(left.place)) {
                return false;
            }
            const size_t leftSize = left.set->names.size();
            const size_t rightSize = right.set->names.size();
            return leftSize != rightSize ? leftSize < rightSize : left.set < right.set;  // the order they were found in, so the output does not depend on the sort
        });
        for (const Placed& entry : placed) {
            states.sets.push_back({entry.set->names, entry.set->rank.rule});
        }
        return states;
    }

}  // namespace BECore
