#include "UIWebCompiler.h"

#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UICssParser.h>
#include <BECore/UI/UIHtmlParser.h>
#include <BECore/UI/UILayout.h>
#include <BECore/UI/UITextEdit.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIWebAttributes.h>
#include <BECore/UI/UIWebProperties.h>
#include <BECore/UI/UIWebStates.h>
#include <BECore/UI/UIWebText.h>
#include <BECore/UI/UIWebTree.h>
#include <BECore/UI/UIWebWriter.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/hash_set.h>

namespace BECore {

    using namespace UIWebDetail;

    namespace {

        constexpr StringView kWidgetAttribute = "data-widget";
        constexpr char kLineBreakMarker = '\x01';  // a `<br>` while the text of a label is gathered; the white space of the source is never this

        // The sizes that are of the header cell and of no cell of a row: the attribute, and the properties that give it
        struct ColumnSize {
            StringView key;
            StringView property;
            StringView other;
        };
        constexpr ColumnSize kColumnSizes[] = {{"width", "width", ""}, {"flex", "flex", "flex-grow"}, {"minWidth", "min-width", ""}, {"maxWidth", "max-width", ""}};
        // The children of a chart are its series: what they are made from
        constexpr const char* kSeriesOnlyAttributes[] = {kSeriesAttribute, "data-label", "data-mode", "data-width"};

        // Every `data-*` name the compile reads, so another one is a typo or a wish
        constexpr StringView kDataAttributes[] = {
            "data-action",        "data-allowed", "data-axes",    "data-badge",       "data-badge-kind",    "data-bind",    "data-close",   "data-counter",       "data-counter-time", "data-dim-time",
            "data-filter",        "data-grid",    "data-heatmap", "data-icon",        "data-icon-position", "data-indent",  "data-label",   "data-legend",        "data-max",          "data-min",
            "data-mode",          "data-multi",   "data-off",     "data-on",          "data-open",          "data-preview", "data-readout", "data-rename-action", "data-resizable",    "data-select",
            "data-select-action", "data-series",  "data-sort",    "data-sort-action", "data-sort-key",      "data-state",   "data-step",    "data-value",         "data-value-max",    "data-value-min",
            "data-widget",        "data-width",   "data-x-max",   "data-x-min",       "data-x-title",       "data-y-max",   "data-y-min",   "data-y-title",       "data-zoom"};
        constexpr StringView kDataPrefix = "data-";
        // What makes a component or a state of an element, so it is lost on what makes no element
        constexpr const char* kElementOnlyAttributes[] = {"data-badge", "data-counter", "data-state", "data-open", "data-close"};
        // Attributes that change nothing a browser draws or say what the engine does anyway, so nothing is said of them; `data-*` is not here, its names are checked
        constexpr StringView kSilentAttributes[] = {"id", "class", "style", "hidden", "role", "lang", "xmlns"};
        constexpr StringView kAccessibilityPrefix = "aria-";
        // Properties whose zero or `none` is what an inline element has anyway
        constexpr StringView kResettableProperties[] = {"margin", "padding", "border", "border-width", "background"};

        bool IsDataAttribute(StringView name) {
            return name.substr(0, kDataPrefix.size()) == kDataPrefix;
        }

        bool IsSilentByDesign(const UIHtmlAttribute& attribute) {
            const StringView name = attribute.name;
            // `alt=""` says there is no alternative text
            return IsKeyOf(kSilentAttributes, name) || name.substr(0, kAccessibilityPrefix.size()) == kAccessibilityPrefix || (name == "alt" && attribute.value.empty());
        }

        /// A kind whose caption is its text (a toggle's is the text of its caption child)
        bool IsTextKind(WebKind kind) {
            return kind == WebKind::Label || kind == WebKind::Button || kind == WebKind::Toggle;
        }

        // The kinds a `data-widget` names: the value of the attribute (lower case) and what it becomes
        struct WidgetName {
            StringView name;
            WebKind kind;
        };
        constexpr WidgetName kWidgetNames[] = {{"segmented", WebKind::Segmented}, {"toggle", WebKind::Toggle}, {"slider", WebKind::Slider},   {"progress", WebKind::Progress},
                                               {"pages", WebKind::Pages},         {"list", WebKind::List},     {"windows", WebKind::Windows}, {"table", WebKind::Table},
                                               {"tree", WebKind::Tree},           {"chart", WebKind::Chart}};

        bool IsWidgetKind(WebKind kind) {
            return std::any_of(std::begin(kWidgetNames), std::end(kWidgetNames), [kind](const WidgetName& widget) { return widget.kind == kind; });
        }

        /// A kind that is a control of its own whose children (if the markup has any) are not read as elements: its content is its text or nothing
        bool ReadsChildren(WebKind kind) {
            return kind == WebKind::Group || kind == WebKind::Panel || kind == WebKind::Scroll || kind == WebKind::Segmented || kind == WebKind::Pages || kind == WebKind::List ||
                   kind == WebKind::Table || kind == WebKind::Tree || kind == WebKind::Windows;
        }

        bool IsIgnoredTag(StringView tag) {
            return IsOneOf(tag, {"head", "style", "link", "script", "meta", "title", "noscript", "template", "br"});
        }

        bool IsTransparentTag(StringView tag) {
            return IsOneOf(tag, {"html", "body"});
        }

        bool IsContainerTag(StringView tag) {
            return IsOneOf(tag, {"div", "section", "article", "nav", "header", "footer", "main", "aside", "ul", "ol", "li", "form", "fieldset", "figure"});
        }

        bool IsLabelTag(StringView tag) {
            return IsOneOf(tag, {"span", "p", "h1", "h2", "h3", "h4", "h5", "h6", "label", "strong", "b", "i", "em", "small", "a", "code"});
        }

        /// Whether a declaration only says what an inline element has without it
        bool IsReset(StringView property, StringView value) {
            const String lower = AsciiText::ToLowerString(value);
            if (property == "display") {
                return lower != "none";
            }
            if (property == "visibility") {
                return lower == "visible";
            }
            if (!IsKeyOf(kResettableProperties, property)) {
                return false;
            }
            const auto words = UIWebText::SplitWords(lower);
            return std::all_of(words.begin(), words.end(), [](StringView word) { return word == "none" || UIWebText::ParsePixels(word) == 0.0f; });
        }

        /// A tag that may sit inside the text of a label
        bool IsInlineTag(StringView tag) {
            return IsOneOf(tag, {"span", "b", "i", "u", "em", "strong", "small", "a", "code", "mark", "sub", "sup", "br", "label"});
        }

        /// The properties CSS inherits that the compile follows
        bool IsInherited(StringView property) {
            return IsOneOf(property, {"color", "font-size", "font-family", "font-weight", "text-shadow", "-be-text-outline", "text-align", "line-height", "white-space"});
        }

        // What a variant can change, and the value an absent attribute stands for
        struct OverridableKey {
            StringView name;
            StringView defaultValue;
        };
        constexpr StringView kNoColor = "0,0,0,0";
        constexpr StringView kWhiteText = "255,255,255,255";  // the default `textColor` and `tint`
        constexpr StringView kNoShadow = "0,0,0,0,#00000000";
        constexpr OverridableKey kOverridableKeys[] = {{"visible", "true"},
                                                       {"anchor", "TopLeft"},
                                                       {"x", "0"},
                                                       {"y", "0"},
                                                       {"anchorMin", ""},  // the three edge fields are spelled out on both sides before they are compared
                                                       {"anchorMax", ""},
                                                       {"pivot", ""},
                                                       {"margin", "0"},
                                                       {"width", "0"},
                                                       {"height", "0"},
                                                       {"direction", "Vertical"},
                                                       {"fontSize", "0"},
                                                       {"color", kNoColor},
                                                       {"hoverColor", kNoColor},
                                                       {"pressedColor", kNoColor},
                                                       {"disabledColor", kNoColor},
                                                       {"selectedColor", kNoColor},
                                                       {"gradientColor", kNoColor},
                                                       {"borderColor", kNoColor},
                                                       {"borderWidth", "0"},
                                                       {"highlight", kNoColor},
                                                       {"shadow", kNoShadow},
                                                       {"glow", kNoShadow},
                                                       {"opacity", "1"},
                                                       {"textColor", kWhiteText},
                                                       {"tint", kWhiteText}};
        constexpr StringView kPseudoColorKeys[] = {"hoverColor", "pressedColor", "disabledColor", "selectedColor"};  // what the `:hover`... rules become
        constexpr StringView kBackgroundPrefix = "background";                                                       // the properties that give a fill
        constexpr StringView kEdgeKeys[] = {"anchorMin", "anchorMax", "pivot"};                                      // the fields of a rect that replace parts of its `anchor`
        constexpr StringView kVariantCan = "a variant can change only visibility, anchor, edge anchors, pivot, offset, margin, size, direction, font size, colors, the border, shadows and opacity";

        /// The edge anchors and the pivot that lay an element with @p attrs out: each explicit field, else what its `anchor` stands for
        UIEffectiveAnchors EdgesOf(const Attrs& attrs) {
            const auto fraction = [&attrs](StringView key) {
                const String* text = attrs.Find(key);
                return text != nullptr ? UIText::ParseFraction2(*text) : Optional<Vec2>{};
            };
            UIRectSpec spec;
            if (const String* anchor = attrs.Find("anchor")) {
                spec.anchor = EnumUtils<UIAnchor>::Cast(StringView(*anchor)).value_or(spec.anchor);
            }
            spec.anchorMin = fraction("anchorMin");
            spec.anchorMax = fraction("anchorMax");
            spec.pivot = fraction("pivot");
            return UILayout::EffectiveAnchors(spec);
        }

        void SpellOutEdges(Attrs& attrs) {
            const UIEffectiveAnchors edges = EdgesOf(attrs);
            attrs.Set("anchorMin", UIText::FormatFraction2(edges.min));
            attrs.Set("anchorMax", UIText::FormatFraction2(edges.max));
            attrs.Set("pivot", UIText::FormatFraction2(edges.pivot));
        }

        const OverridableKey* FindOverridable(StringView key) {
            for (const OverridableKey& candidate : kOverridableKeys) {
                if (candidate.name == key) {
                    return &candidate;
                }
            }
            return nullptr;
        }

        CORE_ENUM(CascadeState, uint8_t, None, Hover, Active, Disabled, Checked)

        UICssPseudo ToPseudo(CascadeState state) {
            switch (state) {
                case CascadeState::Hover:
                    return UICssPseudo::Hover;
                case CascadeState::Active:
                    return UICssPseudo::Active;
                case CascadeState::Disabled:
                    return UICssPseudo::Disabled;
                case CascadeState::Checked:
                    return UICssPseudo::Checked;
                case CascadeState::None:
                    break;
            }
            return UICssPseudo::None;
        }

        /// The declarations in effect for an element, the one that wins last
        class Compiler {
        public:
            Compiler(StringView html, const UIWebCompiler::StylesheetLoader& loader, UIWebReport& report) : _loader(loader), _report(report) {
                _document = UIHtmlParser::Parse(html, report);
            }

            String Run() {
                CollectStyles();
                CheckDeclarations();
                _states = UIWebStates::Read(_document, _sheet, _report);

                _baseStyles = Cascade(-1, CascadeState::None);
                const Vector<DeclarationList>& base = _baseStyles;
                BuildTree(UIHtmlDocument::kRootIndex, -1, base);
                _baseAttrs.reserve(_nodes.size());
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    _baseAttrs.push_back(BuildAttrs(static_cast<int>(i), base, _baseAttrs, &_report));
                    ReportUnshown(static_cast<int>(i), base, &_report);
                }
                ApplyStates(-1, nullptr, _baseAttrs);

                const Vector<VariantOutput> variants = BuildVariants(base);
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    if (_nodes[i].kind != WebKind::Scroll && _nodes[i].kind != WebKind::List) {
                        _baseAttrs[i].Remove("scrollAxis");
                    }
                }
                return WriteDocument(_document, _sheet, _nodes, _baseAttrs, variants, _names, _report);
            }

        private:
            /// What one variant is compared under
            struct VariantInput {
                int media = -1;
                const UIWebStateSet* states = nullptr;
                const Vector<DeclarationList>& baseStyles;
                const Vector<DeclarationList>& styles;
            };

            // ---- reading the style sheets ----

            void CollectStyles() {
                _inlineStyles.resize(_document.nodes.size());
                for (size_t i = 0; i < _document.nodes.size(); ++i) {
                    const UIHtmlNode& node = _document.nodes[i];
                    if (!node.IsElement()) {
                        continue;
                    }
                    if (node.tag == "style") {
                        for (const int child : node.children) {
                            UICssParser::ParseInto(_sheet, _document.nodes[child].text, kCssSource, _document.nodes[child].line, _report);
                        }
                    } else if (node.tag == "link") {
                        ReadLink(node);
                    }
                    if (const String* style = node.FindAttribute("style")) {
                        _inlineStyles[i] = UICssParser::ParseDeclarations(*style, node.line, UICssDeclaration::kHtmlSource, _report);
                    }
                }
            }

            void ReadLink(const UIHtmlNode& link) {
                const String* rel = link.FindAttribute("rel");
                const String* href = link.FindAttribute("href");
                const bool stylesheet = rel != nullptr && AsciiText::ToLowerString(*rel) == "stylesheet";
                if (stylesheet != (href != nullptr)) {
                    _report.AddOnce(kHtmlSource, link.line, "a <link> loads a style sheet only with rel=\"stylesheet\" and an href: this one is left out");
                }
                if (!stylesheet || href == nullptr) {
                    return;
                }
                Optional<String> css = _loader ? _loader(*href) : std::nullopt;
                if (!css) {
                    _report.AddOnce(kHtmlSource, link.line, Format("the style sheet '{}' cannot be read", href->c_str()));
                    return;
                }
                UICssParser::ParseInto(_sheet, *css, Format("css:{}", href->c_str()), 1, _report);
            }

            /// Every declaration is looked at once, whether or not an element matches it, so a typo does not stay silent
            void CheckDeclarations() {
                for (const UICssRule& rule : _sheet.rules) {
                    for (const UICssDeclaration& declaration : rule.declarations) {
                        CheckDeclaration(declaration);
                    }
                }
                for (const auto& declarations : _inlineStyles) {
                    for (const UICssDeclaration& declaration : declarations) {
                        ++_report.declarations;
                        CheckDeclaration(declaration);
                    }
                }
            }

            void CheckDeclaration(const UICssDeclaration& declaration) {
                Resolved scratch;
                const ApplyResult result = ApplyDeclaration(scratch, declaration);
                if (result == ApplyResult::Applied && !scratch.note.empty()) {
                    // Understood, with a caveat: the value counts and the declaration is still reported once
                    if (_report.AddOnce(SourceOf(_sheet, declaration), declaration.line,
                                        Format("'{}: {}': {}", UIText::Excerpt(declaration.property).c_str(), UIText::Excerpt(declaration.value).c_str(), scratch.note.c_str()))) {
                        ++_report.declarationsUnsupported;
                    }
                }
                if (result == ApplyResult::Applied && declaration.property == "box-shadow") {
                    const auto shadows = UIWebText::ParseBoxShadows(declaration.value);
                    if (shadows && shadows->count > UIWebText::kMaxShadowLayers &&
                        _report.AddOnce(SourceOf(_sheet, declaration), declaration.line,
                                        Format("box-shadow holds at most {} layers (the shadow and the glow of a box): the rest is left out", UIWebText::kMaxShadowLayers))) {
                        ++_report.declarationsUnsupported;
                    }
                }
                if (result == ApplyResult::Applied || result == ApplyResult::Ignored) {
                    return;
                }
                const bool hasVar = AsciiText::ToLowerString(declaration.value).find("var(") != String::npos;
                const String message = result == ApplyResult::UnknownProperty ? Format("property '{}' is not supported", UIText::Excerpt(declaration.property).c_str())
                                       : hasVar                               ? Format("'{}: {}': var() is read only as var(--name) of a theme token, with no fallback value, where a color is read",
                                                                                       UIText::Excerpt(declaration.property).c_str(), UIText::Excerpt(declaration.value).c_str())
                                                : Format("'{}: {}' is not understood or not supported", UIText::Excerpt(declaration.property).c_str(), UIText::Excerpt(declaration.value).c_str());
                if (_report.AddOnce(SourceOf(_sheet, declaration), declaration.line, message)) {
                    ++_report.declarationsUnsupported;
                }
            }

            // ---- the cascade ----

            /// One step, and for a compound with classes the scan of the element's `class` attribute once per class (the scan is as long as the attribute and a miss reads all of it).
            /// False without looking once the work is spent
            [[nodiscard]] bool MatchesCompound(int node, const UICssCompound& compound) {
                const UIHtmlNode& element = _document.nodes[node];
                size_t cost = 1;
                if (!compound.classes.empty()) {
                    const String* classAttribute = element.FindAttribute("class");
                    const size_t scanBytes = classAttribute != nullptr ? classAttribute->size() : 0;
                    cost += compound.classes.size() * (1 + scanBytes / UIWebCompiler::kClassScanUnit);
                }
                if (!SpendCascadeWork(cost)) {
                    return false;
                }
                if (!compound.tag.empty() && element.tag != compound.tag) {
                    return false;
                }
                if (!compound.id.empty()) {
                    const String* id = element.FindAttribute("id");
                    if (id == nullptr || *id != compound.id) {
                        return false;
                    }
                }
                return std::all_of(compound.classes.begin(), compound.classes.end(), [&](const String& className) { return element.HasClass(className) || IsOnClass(node, className); });
            }

            /// Whether @p className is a state the cascade running now has on, which counts as a class of the elements that declare it
            [[nodiscard]] bool IsOnClass(int node, const String& className) const {
                const bool on = _everyStateOn || (_onStates != nullptr && eastl::find(_onStates->begin(), _onStates->end(), className) != _onStates->end());
                return on && _states.IsDeclared(node, className);
            }

            /// Which (part of the selector, level above the element) pairs were tried and did not match. A selector is `a b c` and an ancestor chain is a path, so the same pair is
            /// asked again by every way down to it: without this memory `a a a a a a a b` over a chain of `a` costs the number of ways to choose its parts
            struct SelectorMemory {
                uint64_t failed[UICssParser::kMaxSelectorParts] = {};
            };
            static_assert(UIHtmlParser::kMaxDepth <= 64, "a level above the element is a bit of a 64-bit mask");

            [[nodiscard]] bool MatchesSelector(int node, const UICssSelector& selector) {
                SelectorMemory memory;
                return MatchesPart(node, 0, selector, selector.compounds.size() - 1, memory);
            }

            /// Whether @p node, @p level steps above the element, matches part @p index of @p selector and the parts to the left of it match above it
            [[nodiscard]] bool MatchesPart(int node, size_t level, const UICssSelector& selector, size_t index, SelectorMemory& memory) {
                if (!MatchesCompound(node, selector.compounds[index])) {
                    return false;
                }
                if (index == 0) {
                    return true;
                }
                const int parent = _document.nodes[node].parent;
                const auto matchesAbove = [&](int ancestor, size_t ancestorLevel) {
                    const uint64_t bit = uint64_t{1} << ancestorLevel;
                    if ((memory.failed[index - 1] & bit) != 0) {
                        return false;
                    }
                    if (MatchesPart(ancestor, ancestorLevel, selector, index - 1, memory)) {
                        return true;
                    }
                    memory.failed[index - 1] |= bit;
                    return false;
                };
                if (selector.compounds[index].combinator == UICssCombinator::Child) {
                    return parent != UIHtmlDocument::kRootIndex && matchesAbove(parent, level + 1);
                }
                size_t ancestorLevel = level + 1;
                for (int ancestor = parent; ancestor != UIHtmlDocument::kRootIndex && !CascadeSpent(); ancestor = _document.nodes[ancestor].parent, ++ancestorLevel) {
                    if (matchesAbove(ancestor, ancestorLevel)) {
                        return true;
                    }
                }
                return false;
            }

            [[nodiscard]] bool CascadeSpent() const {
                return _cascadeWork > UIWebCompiler::kMaxCascadeWork;
            }

            /// Takes @p steps from the work the cascades of this compile may do (UIWebCompiler::kMaxCascadeWork). False, with one entry in the report, once it is spent; after that
            /// it takes nothing and says nothing, so the matcher that is still unwinding costs no more
            [[nodiscard]] bool SpendCascadeWork(size_t steps) {
                if (CascadeSpent()) {
                    return false;
                }
                _cascadeWork += steps;
                if (_cascadeWork <= UIWebCompiler::kMaxCascadeWork) {
                    return true;
                }
                _report.AddOnce(kCssSource, 0,
                                Format("the style sheets are too large for this document (more than {} steps of matching): the rest of the styling is left out", UIWebCompiler::kMaxCascadeWork));
                return false;
            }

            struct Match {
                const UICssDeclaration* declaration = nullptr;
                bool important = false;
                bool inlineStyle = false;
                uint32_t specificity = 0;
                uint32_t order = 0;
                uint32_t index = 0;

                [[nodiscard]] bool operator<(const Match& other) const {
                    return std::tie(important, inlineStyle, specificity, order, index) < std::tie(other.important, other.inlineStyle, other.specificity, other.order, other.index);
                }
            };

            /// The declarations in effect for every HTML node when the rules of @p media apply (-1: only those outside `@media`), every button is in @p state and the states of @p on
            /// are on for the elements that declare them
            [[nodiscard]] Vector<DeclarationList> Cascade(int media, CascadeState state, const UIWebStateSet* on = nullptr) {
                _onStates = on != nullptr ? &on->names : nullptr;
                Vector<DeclarationList> styles(_document.nodes.size());
                // What each element hands to its children: kept short, or every child would copy all the declarations of all its ancestors
                Vector<DeclarationList> handedDown(_document.nodes.size());
                for (size_t i = 1; i < _document.nodes.size(); ++i) {
                    const UIHtmlNode& node = _document.nodes[i];
                    if (!node.IsElement()) {
                        continue;
                    }
                    DeclarationList& list = styles[i];
                    if (node.parent != UIHtmlDocument::kRootIndex) {
                        for (const UICssDeclaration* inherited : handedDown[node.parent]) {
                            // A button keeps its own text alignment and wrapping, like a browser's default style sheet, so these two do not reach it
                            const bool buttonKeeps = node.tag == "button" && (inherited->property == "text-align" || inherited->property == "white-space");
                            if (!buttonKeeps) {
                                list.push_back(inherited);
                            }
                        }
                    }

                    Vector<Match> matches;
                    const size_t ruleCount = SpendCascadeWork(_sheet.rules.size() + list.size()) ? _sheet.rules.size() : 0;
                    for (size_t r = 0; r < ruleCount && !CascadeSpent(); ++r) {
                        const UICssRule& rule = _sheet.rules[r];
                        if (rule.media != -1 && rule.media != media) {
                            continue;
                        }
                        Optional<uint32_t> specificity;
                        for (const UICssSelector& selector : rule.selectors) {
                            if (!SpendCascadeWork(1)) {
                                break;
                            }
                            const UICssPseudo pseudo = selector.compounds.back().pseudo;
                            if (pseudo != UICssPseudo::None && pseudo != ToPseudo(state)) {
                                continue;
                            }
                            if (MatchesSelector(static_cast<int>(i), selector)) {
                                specificity = std::max(specificity.value_or(0), selector.specificity);
                            }
                        }
                        if (!specificity) {
                            continue;
                        }
                        for (size_t d = 0; d < rule.declarations.size(); ++d) {
                            const UICssDeclaration& declaration = rule.declarations[d];
                            matches.push_back({&declaration, declaration.important, false, *specificity, rule.order, static_cast<uint32_t>(d)});
                        }
                    }
                    if (!SpendCascadeWork(matches.size())) {
                        matches.clear();
                    }
                    for (size_t d = 0; d < _inlineStyles[i].size(); ++d) {
                        const UICssDeclaration& declaration = _inlineStyles[i][d];
                        matches.push_back({&declaration, declaration.important, true, 0, 0, static_cast<uint32_t>(d)});
                    }
                    std::sort(matches.begin(), matches.end());
                    for (const Match& match : matches) {
                        list.push_back(match.declaration);
                    }
                    if (!node.children.empty()) {
                        handedDown[i] = LastInherited(list);
                    }
                }
                return styles;
            }

            // ---- what an element cannot show ----

            [[nodiscard]] CssNotes NotesOn(int html, const Vector<DeclarationList>& styles, UIWebReport* report) const {
                return {report, _sheet, styles[html], _document.nodes[html].tag};
            }

            /// What @p styles say of node @p index that nothing draws or reads; called for every set of styles the node is built from
            void ReportUnshown(int index, const Vector<DeclarationList>& styles, UIWebReport* report) {
                const WebNode& node = _nodes[index];
                const Resolved r = Resolve(styles[node.html]);
                const CssNotes notes = NotesOn(node.html, styles, report);
                if (node.kind != WebKind::Panel) {
                    if (!r.sprite.empty()) {
                        ReportUndrawn({"background-image", "background"}, "background-image", node, notes);
                    }
                    if (r.slice) {
                        ReportUndrawn({"border-image-slice"}, "border-image-slice", node, notes);
                    }
                }
                const bool raised = !r.verticalAlign.empty();
                const bool elided = !r.textOverflow.empty();
                const bool fitted = r.textFit.value_or(false);
                if (!IsTextKind(node.kind) && node.kind != WebKind::Input && (raised || elided || fitted || r.minFontSize)) {
                    notes.AddEach({raised ? "vertical-align" : "", elided ? "text-overflow" : "", fitted ? "-be-text-fit" : "", r.minFontSize ? "-be-min-font-size" : ""},
                                  Format("vertical-align, text-overflow, -be-text-fit and -be-min-font-size apply to an element with text: a <{}> has none", _document.nodes[node.html].tag.c_str()));
                }
                for (const int series : node.series) {
                    ReportSeriesStyle(series, styles, report);
                }
                if (_document.nodes[node.html].HasAttribute("hidden")) {
                    ReportShownWhileHidden(_baseStyles[node.html], styles[node.html]);
                }
            }

            /// What the styles of a series of a chart say and it cannot show: of its box it takes one colour
            void ReportSeriesStyle(int html, const Vector<DeclarationList>& styles, UIWebReport* report) const {
                const Resolved style = Resolve(styles[html]);
                const CssNotes notes = NotesOn(html, styles, report);
                if (style.displayNone || style.visibilityHidden) {
                    notes.AddEach({style.displayNone ? "display" : "", style.visibilityHidden ? "visibility" : ""}, "a series of data-widget=\"chart\" cannot be hidden: it is drawn");
                }
                if (style.gradient || !style.sprite.empty()) {
                    notes.Add({"background", "background-image"}, "a series of data-widget=\"chart\" takes one colour as its background: a gradient or a picture is left out");
                }
                if (style.axisColor || style.gridColor || style.lowColor || style.highColor) {
                    notes.AddEach({style.axisColor ? "-be-axis-color" : "", style.gridColor ? "-be-grid-color" : "", style.lowColor ? "-be-low-color" : "", style.highColor ? "-be-high-color" : ""},
                                  "-be-axis-color, -be-grid-color, -be-low-color and -be-high-color apply to the element with data-widget=\"chart\", not to its series");
                }
            }

            void ReportUndrawn(std::initializer_list<StringView> properties, const char* what, const WebNode& node, const CssNotes& notes) const {
                const char* tag = _document.nodes[node.html].tag.c_str();
                String drawer;
                const char* advice = "put it on a <div> around it";
                if (node.kind == WebKind::Scroll || node.kind == WebKind::List || node.kind == WebKind::Tree) {
                    drawer = "a scroll view";
                } else if (IsWidgetKind(node.kind)) {
                    const auto* widget = std::find_if(std::begin(kWidgetNames), std::end(kWidgetNames), [&node](const WidgetName& entry) { return entry.kind == node.kind; });
                    drawer = Format("data-widget=\"{}\"", String(widget->name).c_str());
                    if (node.kind == WebKind::Windows) {
                        advice = "put it on a window";
                    }
                } else if (node.kind == WebKind::Label) {
                    drawer = Format("a <{}> with text", tag);
                } else {
                    drawer = Format("a <{}>", tag);
                }
                notes.Add(properties, Format("{} is not drawn by {}: {}", what, drawer.c_str(), advice));
            }

            /// Whether the declaration of @p property in effect for the HTML node is its own and not only what the parent hands down. A node that matches the same rule as its
            /// parent has it twice
            [[nodiscard]] bool IsOwn(int html, StringView property, const Vector<DeclarationList>& styles) const {
                const DeclarationList& list = styles[html];
                const UICssDeclaration* winner = WinnerOf(list, {property});
                const DeclarationList& above = styles[_document.nodes[html].parent];
                return winner != nullptr && (eastl::find(above.begin(), above.end(), winner) == above.end() || eastl::count(list.begin(), list.end(), winner) > 1);
            }

            /// The text properties a widget draws nothing by. Inherited ones are no wish of this element (a font set on the body), so only its own are reported
            void ReportIgnoredText(const WebNode& node, const Resolved& r, const Vector<DeclarationList>& styles, const CssNotes& notes) const {
                const auto note = [&](StringView property, StringView reason) {
                    if (IsOwn(node.html, property, styles)) {
                        notes.Add({property}, reason);
                    }
                };
                if (node.kind == WebKind::Segmented && !r.textAlign.empty() && r.textAlign != "Center") {
                    note("text-align", "text-align does not apply to data-widget=\"segmented\": a segment centres its text");
                }
                if (node.kind == WebKind::Chart) {
                    constexpr StringView kDefaultFontOnly = "a chart draws its texts in the default font";
                    if (!r.fontFamily.empty() || !r.fontPath.empty()) {
                        note("font-family", kDefaultFontOnly);
                    }
                    if (r.fontWeight && *r.fontWeight != kFontWeightNormal) {
                        note("font-weight", kDefaultFontOnly);
                    }
                }
                if (node.kind == WebKind::Input && (r.lineHeightPixels || r.lineHeightRatio.value_or(1.0f) != 1.0f)) {
                    note("line-height", "line-height does not apply to an <input>: it has one line");
                }
            }

            static void ReportPlacedByStack(const Resolved& r, const CssNotes& notes) {
                constexpr StringView kPlaced = "a display: flex parent places its elements itself: left, top, right, bottom and inset on them are left out";
                const Pair<bool, StringView> sides[] = {{r.left.has_value(), "left"}, {r.top.has_value(), "top"}, {r.right.has_value(), "right"}, {r.bottom.has_value(), "bottom"}};
                for (const auto& [set, side] : sides) {
                    if (set) {
                        notes.Add({side, "inset"}, kPlaced);
                    }
                }
            }

            /// The row of a toggle is a stack of its own, so each property of the style's stack is left out
            static void ReportToggleStack(const Resolved& r, const CssNotes& notes) {
                const bool spaced = r.gap && *r.gap != 0.0f;
                const bool padded = r.padding && !(*r.padding == UIEdges{});
                constexpr StringView kOwnStack = "a toggle lays its caption and switch out itself: display: flex, gap, padding, flex-direction, flex-wrap and align-items on it are left out";
                notes.AddEach({"display", r.flexDirection.empty() ? "" : "flex-direction"}, kOwnStack);
                if (spaced) {
                    notes.Add({"gap", "row-gap", "column-gap"}, kOwnStack);
                }
                notes.AddEach({padded ? "padding" : "", r.wrapChildren.value_or(false) ? "flex-wrap" : "", r.alignItems.empty() ? "" : "align-items"}, kOwnStack);
            }

            /// `hidden` wins over the styles; only a rule that comes and goes reads as meant to show the element
            void ReportShownWhileHidden(const DeclarationList& base, const DeclarationList& list) {
                for (const UICssDeclaration* declaration : list) {
                    const String value = AsciiText::ToLowerString(declaration->value);
                    const bool shows = (declaration->property == "display" && value != "none") || (declaration->property == "visibility" && value == "visible");
                    if (!shows) {
                        continue;
                    }
                    // Both lists are as long as the rules make them, so the searches are part of the work of the compile
                    if (!SpendCascadeWork(base.size())) {
                        return;
                    }
                    if (eastl::find(base.begin(), base.end(), declaration) == base.end()) {
                        _report.AddOnce(SourceOf(_sheet, *declaration), declaration->line,
                                        Format("'{}: {}' does not show an element with the hidden attribute: hidden wins", declaration->property.c_str(), UIText::Excerpt(value).c_str()));
                    }
                }
            }

            // ---- the tree ----

            /// The text of an element and of the inline elements in it: white space collapsed, a `<br>` a line break
            void GatherText(int node, String& out) const {
                for (const int child : _document.nodes[node].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (!html.IsElement()) {
                        out += html.text;
                    } else if (html.tag == "br") {
                        out.push_back(kLineBreakMarker);
                    } else if (!IsIgnoredTag(html.tag)) {
                        GatherText(child, out);
                    }
                }
            }

            [[nodiscard]] static String CollapseWhitespace(const String& raw) {
                String result;
                bool pendingSpace = false;
                for (const char c : raw) {
                    if (c == kLineBreakMarker) {
                        result.push_back('\n');
                        pendingSpace = false;
                    } else if (UIWebText::IsSpace(c)) {
                        pendingSpace = true;
                    } else {
                        if (pendingSpace && !result.empty() && result.back() != '\n') {
                            result.push_back(' ');
                        }
                        pendingSpace = false;
                        result.push_back(c);
                    }
                }
                while (!result.empty() && result.back() == '\n') {
                    result.pop_back();
                }
                return result;
            }

            /// An element that holds text and nothing but inline elements around it
            [[nodiscard]] bool HoldsOnlyText(int node, bool& hasText) const {
                for (const int child : _document.nodes[node].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (!html.IsElement()) {
                        hasText |= !UIWebText::TrimSpace(html.text).empty();
                    } else if (IsInlineTag(html.tag)) {
                        if (!HoldsOnlyText(child, hasText)) {
                            return false;
                        }
                    } else if (!IsIgnoredTag(html.tag)) {
                        return false;
                    }
                }
                return true;
            }

            /// A text of its own among the children (not only inside an inline element): `<div>Hello <b>big</b></div>`, not `<div><span>a</span><span>b</span></div>`
            [[nodiscard]] bool HasDirectText(int node) const {
                return std::any_of(_document.nodes[node].children.begin(), _document.nodes[node].children.end(), [&](int child) {
                    const UIHtmlNode& html = _document.nodes[child];
                    return !html.IsElement() && !UIWebText::TrimSpace(html.text).empty();
                });
            }

            [[nodiscard]] bool IsEmptyContent(int node) const {
                return std::all_of(_document.nodes[node].children.begin(), _document.nodes[node].children.end(), [&](int child) {
                    const UIHtmlNode& html = _document.nodes[child];
                    return html.IsElement() ? IsIgnoredTag(html.tag) : UIWebText::TrimSpace(html.text).empty();
                });
            }

            void BuildTree(int htmlParent, int parent, const Vector<DeclarationList>& base) {
                for (const int child : _document.nodes[htmlParent].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (!html.IsElement()) {
                        if (!UIWebText::TrimSpace(html.text).empty() && (parent == -1 || _nodes[parent].kind != WebKind::Label)) {
                            _report.AddOnce(kHtmlSource, html.line,
                                            parent == -1 ? "text outside any element is left out: put it in a <span>" : "text next to other elements is left out: put it in a <span>");
                        }
                        continue;
                    }
                    if (IsIgnoredTag(html.tag)) {
                        continue;
                    }
                    if (IsTransparentTag(html.tag)) {
                        ReportUnreadComponent(html);
                        ReportAttributesOfTransparent(html);
                        if (ScrollAxisOf(Resolve(base[child]))) {
                            _report.AddOnce(kHtmlSource, html.line, Format("overflow does not apply to <{}>, which makes no element: put it on a <div>", html.tag.c_str()));
                        }
                        BuildTree(child, parent, base);
                        continue;
                    }
                    AddNode(child, parent, base);
                }
            }

            /// The kind a `data-widget` value names (not case sensitive); nothing for a name that is not a widget
            [[nodiscard]] static Optional<WebKind> WidgetKindOf(const String& widget) {
                const String lower = AsciiText::ToLowerString(widget);
                for (const WidgetName& entry : kWidgetNames) {
                    if (lower == entry.name) {
                        return entry.kind;
                    }
                }
                return std::nullopt;
            }

            /// The widget an element is, when it says `data-widget` with a name we know and is not a button, an image or an input (those keep their own kind and the attribute is reported)
            [[nodiscard]] static Optional<WebKind> WidgetOf(const UIHtmlNode& html) {
                const String* widget = html.FindAttribute(kWidgetAttribute);
                if (widget == nullptr || html.tag == "button" || html.tag == "img" || html.tag == "input") {
                    return std::nullopt;
                }
                return WidgetKindOf(*widget);
            }

            /// The `data-*` attributes of a chart and of its series, where they stand on an element
            void CheckChartAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                for (const char* attribute : kSeriesOnlyAttributes) {
                    if (html.HasAttribute(attribute)) {
                        report(Format("{} only applies to a series of data-widget=\"chart\" (a child of it)", attribute));
                    }
                }
                if (kind != WebKind::Chart) {
                    const auto stray = [&](const char* attribute) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"chart\"", attribute));
                        }
                    };
                    for (const Span<const ChartAttribute> table : {Span<const ChartAttribute>(kChartSwitches), Span<const ChartAttribute>(kChartTexts), Span<const ChartAttribute>(kChartNumbers)}) {
                        for (const ChartAttribute& entry : table) {
                            stray(entry.attribute);
                        }
                    }
                    stray(kChartZoomAttribute);
                    return;
                }
                if (html.HasAttribute("data-bind")) {
                    report("data-bind does not apply to data-widget=\"chart\": it shows the series its <div data-series> children name and the grid of data-heatmap");
                }
                if (html.HasAttribute("disabled")) {
                    report("disabled does not apply to data-widget=\"chart\"");
                }
                for (const ChartAttribute& entry : kChartNumbers) {
                    if (const String* text = html.FindAttribute(entry.attribute); text != nullptr && !ReadDouble(html, entry.attribute)) {
                        report(Format("{}=\"{}\" is not a number: the end follows the data", entry.attribute, text->c_str()));
                    }
                }
                for (const ChartAttribute& entry : kChartSwitches) {
                    if (const String* text = html.FindAttribute(entry.attribute); text != nullptr && *text != "true" && *text != "false") {
                        report(Format("{}=\"{}\" is not \"true\" or \"false\": the default is kept", entry.attribute, text->c_str()));
                    }
                }
                if (const String* zoom = html.FindAttribute(kChartZoomAttribute); zoom != nullptr && !ZoomOf(*zoom)) {
                    report(Format("data-zoom=\"{}\" is not supported (\"none\", \"x\", \"y\" or \"both\"): the chart does not zoom", zoom->c_str()));
                }
                if (const String* heatmap = html.FindAttribute("data-heatmap"); heatmap != nullptr && heatmap->empty()) {
                    report("data-heatmap needs the name of a grid: no heat map is drawn");
                }
            }

            /// The series of a chart are its children with `data-series`, in order; whatever else is inside it is reported and left out
            [[nodiscard]] Vector<int> GatherSeries(int htmlIndex) {
                Vector<int> series;
                for (const int child : _document.nodes[htmlIndex].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                    if (!html.IsElement()) {
                        if (!UIWebText::TrimSpace(html.text).empty()) {
                            report("text inside data-widget=\"chart\" is left out: a chart holds its series only (<div data-series=\"name\">)");
                        }
                        continue;
                    }
                    if (IsIgnoredTag(html.tag)) {
                        continue;
                    }
                    const String* data = html.FindAttribute(kSeriesAttribute);
                    if (data == nullptr) {
                        report(Format("a <{}> without data-series inside data-widget=\"chart\" is left out: a chart holds its series only", html.tag.c_str()));
                    } else if (data->empty()) {
                        report("data-series needs the name of a series: the element is left out");
                    } else {
                        CheckSeries(child);
                        series.push_back(child);
                    }
                }
                if (series.size() > UIChartComponent::kMaxShownSeries) {
                    _report.AddOnce(kHtmlSource, _document.nodes[htmlIndex].line, Format("a chart draws {} series at most: the further ones are never shown", UIChartComponent::kMaxShownSeries));
                }
                return series;
            }

            /// What the markup of a series cannot say or show; its styles are ReportSeriesStyle's
            void CheckSeries(int htmlIndex) {
                const UIHtmlNode& html = _document.nodes[htmlIndex];
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                if (!IsContainerTag(html.tag) && !IsLabelTag(html.tag)) {
                    report(Format("<{}> is not supported, it is read as a <div>", html.tag.c_str()));
                }
                if (!IsEmptyContent(htmlIndex)) {
                    report("a series of data-widget=\"chart\" shows no content: what is inside it is left out (data-label names it in the legend)");
                }
                if (const String* mode = html.FindAttribute("data-mode"); mode != nullptr && !ModeOf(*mode)) {
                    report(Format("data-mode=\"{}\" is not supported (\"line\", \"points\" or \"both\"): a line is drawn", mode->c_str()));
                }
                if (const String* width = html.FindAttribute("data-width"); width != nullptr && !ReadSeriesWidth(html)) {
                    report(Format("data-width=\"{}\" is not a number from 0 to {}: the default is kept", width->c_str(), UIChartComponent::kMaxWidth));
                }
                for (const UIHtmlAttribute& attribute : html.attributes) {
                    const StringView name = attribute.name;
                    const auto is = [name](const char* known) { return name == known; };
                    // Badges, counters and window buttons are reported with those of anything else that makes no element
                    const bool read = std::any_of(std::begin(kSeriesOnlyAttributes), std::end(kSeriesOnlyAttributes), is) || name == "data-badge" || name == "data-counter" ||
                                      std::any_of(std::begin(kWindowButtonAttributes), std::end(kWindowButtonAttributes), is);
                    if (!read && !IsSilentByDesign(attribute)) {
                        report(Format("{} does not apply to a series of data-widget=\"chart\"", UIText::Excerpt(name).c_str()));
                    }
                }
                if (html.HasAttribute("hidden")) {
                    report("a series of data-widget=\"chart\" cannot be hidden: it is drawn");
                }
            }

            /// The icon and the tooltip of a button: `data-icon`, `data-icon-position` and `title` anywhere else, or with a value that is not understood, are reported
            void CheckIconAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const bool button = kind == WebKind::Button;
                if (!button) {
                    if (html.HasAttribute("data-icon")) {
                        report("data-icon only applies to a <button>");
                    }
                    if (html.HasAttribute("data-icon-position")) {
                        report("data-icon-position only applies to a <button>");
                    }
                    if (html.HasAttribute("title")) {
                        report("title only applies to a <button> (it becomes the tooltip): it is left out here");
                    }
                    return;
                }
                const String* icon = html.FindAttribute("data-icon");
                if (icon != nullptr && icon->empty()) {
                    report("data-icon needs the name of a sprite: no icon is drawn");
                }
                if (const String* position = html.FindAttribute("data-icon-position")) {
                    if (icon == nullptr || icon->empty()) {
                        report("data-icon-position has no effect without data-icon");
                    }
                    if (!IconPlacementOf(*position)) {
                        report(Format("data-icon-position=\"{}\" is not supported (\"left\" or \"above\"): the default (left) is kept", position->c_str()));
                    } else if (icon != nullptr && !icon->empty() && StringView(IconPlacementOf(*position)) == "Above") {
                        report("data-icon-position=\"above\" is not supported on a <button> yet: the icon is put left of the caption");
                    }
                }
            }

            /// The placement a `data-icon-position` names
            [[nodiscard]] static const char* IconPlacementOf(const String& position) {
                const String lower = AsciiText::ToLowerString(UIWebText::TrimSpace(position));
                if (lower == "left") {
                    return "Left";
                }
                return lower == "above" ? "Above" : nullptr;
            }

            /// The attributes of an `<input>`: one it cannot honour, and one of a field anywhere else, are reported
            void CheckInputAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                if (kind != WebKind::Input) {
                    for (const char* attribute : {"placeholder", "maxlength", "data-filter", "data-allowed"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an <input>", attribute));
                        }
                    }
                    return;
                }
                if (const String* type = html.FindAttribute("type"); type != nullptr && !type->empty() && AsciiText::ToLowerString(*type) != "text") {
                    report(Format("<input type=\"{}\"> is not supported (only text): it is read as a text field", type->c_str()));
                }
                if (html.HasAttribute("value")) {
                    report("value is not supported on an <input>: the value of a field is the variable data-bind names");
                }
                for (const char* attribute : {"readonly", "pattern"}) {
                    if (html.HasAttribute(attribute)) {
                        report(Format("{} is not supported on an <input>", attribute));
                    }
                }
                if (const String* limit = html.FindAttribute("maxlength"); limit != nullptr && !ReadMaxLength(html)) {
                    report(Format("maxlength=\"{}\" is not a whole number from 1 to {}: no limit is set", limit->c_str(), UITextEdit::kMaxBytes));
                }
                if (const String* filter = html.FindAttribute("data-filter"); filter != nullptr && !FilterOf(*filter)) {
                    report(Format("data-filter=\"{}\" is not supported (\"digits\", \"latin\" or \"latin-digits\"): every character is let in", filter->c_str()));
                }
            }

            /// `data-badge` goes on any element, `data-counter` on one that has a text component
            void CheckComponentAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const String* badge = html.FindAttribute("data-badge");
                if (badge != nullptr && badge->empty()) {
                    report("data-badge needs the name of a variable: no badge is made");
                }
                if (const String* badgeKind = html.FindAttribute("data-badge-kind")) {
                    if (badge == nullptr) {
                        report("data-badge-kind only applies to an element with data-badge");
                    } else if (!BadgeKindOf(*badgeKind)) {
                        report(Format("data-badge-kind=\"{}\" is not supported (\"dot\" or \"count\"): the default (dot) is kept", badgeKind->c_str()));
                    }
                }
                const String* counter = html.FindAttribute("data-counter");
                if (counter != nullptr && !IsTextKind(kind)) {
                    report(
                        Format("data-counter needs an element with a text (a text element, a <button> or a toggle; an empty <div> with no background-image or overflow): it is left out on this <{}>",
                               html.tag.c_str()));
                } else if (counter != nullptr && counter->empty()) {
                    report("data-counter needs the name of a variable: no counter is made");
                }
                if (const String* time = html.FindAttribute("data-counter-time")) {
                    if (counter == nullptr) {
                        report("data-counter-time only applies to an element with data-counter");
                    } else if (!ReadNumber(html, "data-counter-time", 0.0f)) {
                        report(Format("data-counter-time=\"{}\" is not a number of seconds, 0 or more: the default is kept", time->c_str()));
                    }
                }
            }

            /// `<html>` and `<body>` read their styles only; the attributes of kElementOnlyAttributes are ReportUnreadComponent's
            void ReportAttributesOfTransparent(const UIHtmlNode& html) {
                for (const UIHtmlAttribute& attribute : html.attributes) {
                    // `hidden` is silent on an element, which it hides; here there is none
                    const bool unread = IsDataAttribute(attribute.name) ? !IsElementOnly(attribute.name) : attribute.name == "hidden" || !IsSilentByDesign(attribute);
                    if (unread) {
                        _report.AddOnce(kHtmlSource, html.line, Format("{} on <{}> is left out: nothing reads it there", UIText::Excerpt(attribute.name).c_str(), html.tag.c_str()));
                    }
                }
            }

            [[nodiscard]] static bool IsElementOnly(StringView name) {
                return std::any_of(std::begin(kElementOnlyAttributes), std::end(kElementOnlyAttributes), [name](const char* known) { return name == known; });
            }

            /// What the text of a label, a button or a toggle drops of the elements inside it: all but their characters
            void ReportInlineContent(int htmlIndex, const char* owner) {
                const DeclarationList inherited = LastInherited(_baseStyles[htmlIndex]);
                for (const int child : _document.nodes[htmlIndex].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (!html.IsElement() || IsIgnoredTag(html.tag)) {
                        continue;
                    }
                    const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                    if (!IsInlineTag(html.tag)) {
                        report(Format("a <{}> inside the text of a <{}> makes no element: only its characters are taken", html.tag.c_str(), owner));
                        continue;
                    }
                    for (const UIHtmlAttribute& attribute : html.attributes) {
                        const StringView name = attribute.name;
                        // An `id` and `hidden` do something on an element, and this is none
                        const bool lost = name == "id" || name == "hidden" || (IsDataAttribute(name) ? !IsElementOnly(name) : !IsSilentByDesign(attribute));
                        if (lost) {
                            report(Format("{} on a <{}> inside the text of a <{}> is left out: it makes no element", UIText::Excerpt(name).c_str(), html.tag.c_str(), owner));
                        }
                    }
                    if (HasOwnStyle(child, inherited)) {
                        report(Format("the style of a <{}> inside the text of a <{}> is not applied: a text has one style", html.tag.c_str(), owner));
                    }
                    ReportInlineContent(child, owner);
                }
            }

            /// The declaration of each inherited property that wins in @p list, a value that is not understood winning nothing: what an element inside takes unless it says otherwise
            [[nodiscard]] static DeclarationList LastInherited(const DeclarationList& list) {
                DeclarationList last;
                for (auto it = list.rbegin(); it != list.rend(); ++it) {
                    const UICssDeclaration* declaration = *it;
                    const bool later = std::any_of(last.begin(), last.end(), [declaration](const UICssDeclaration* kept) { return kept->property == declaration->property; });
                    if (later || !IsInherited(declaration->property)) {
                        continue;
                    }
                    Resolved scratch;
                    if (ApplyDeclaration(scratch, *declaration) == ApplyResult::Applied) {
                        last.push_back(declaration);
                    }
                }
                return last;
            }

            /// Whether a declaration of the element's `style` or of any rule that can match it (in any `@media` block, pseudo-class or state) would change how it looks.
            /// No cascade has paid for this, so it takes its steps from the same total (UIWebCompiler::kMaxCascadeWork)
            [[nodiscard]] bool HasOwnStyle(int htmlIndex, const DeclarationList& inherited) {
                const auto changes = [&inherited](const UICssDeclaration& declaration) { return ChangesInline(inherited, declaration); };
                if (std::any_of(_inlineStyles[htmlIndex].begin(), _inlineStyles[htmlIndex].end(), changes)) {
                    return true;
                }
                if (!SpendCascadeWork(_sheet.rules.size())) {
                    return false;
                }
                _everyStateOn = true;
                const bool styled = std::any_of(_sheet.rules.begin(), _sheet.rules.end(), [&](const UICssRule& rule) {
                    const bool matched =
                        std::any_of(rule.selectors.begin(), rule.selectors.end(), [&](const UICssSelector& selector) { return SpendCascadeWork(1) && MatchesSelector(htmlIndex, selector); });
                    return matched && SpendCascadeWork(rule.declarations.size()) && std::any_of(rule.declarations.begin(), rule.declarations.end(), changes);
                });
                _everyStateOn = false;
                return styled;
            }

            [[nodiscard]] static bool ChangesInline(const DeclarationList& inherited, const UICssDeclaration& declaration) {
                Resolved scratch;
                if (ApplyDeclaration(scratch, declaration) != ApplyResult::Applied || IsReset(declaration.property, declaration.value)) {
                    return false;
                }
                if (!IsInherited(declaration.property)) {
                    return true;
                }
                const auto above = std::find_if(inherited.begin(), inherited.end(), [&](const UICssDeclaration* kept) { return kept->property == declaration.property; });
                return above == inherited.end() || !AsciiText::EqualsIgnoreCase((*above)->value, declaration.value);
            }

            /// A badge or a counter written on what becomes no element would be lost in silence
            void ReportUnreadComponent(const UIHtmlNode& html) {
                for (const char* attribute : kElementOnlyAttributes) {
                    if (html.HasAttribute(attribute)) {
                        _report.AddOnce(kHtmlSource, html.line,
                                        Format("{} on a <{}> that makes no element of its own (<html>, <body>, or inside a text or a control) is left out", attribute, html.tag.c_str()));
                    }
                }
            }

            /// The same for everything inside an element whose children are not read
            void ReportUnreadComponentsInside(int htmlIndex) {
                for (const int child : _document.nodes[htmlIndex].children) {
                    const UIHtmlNode& html = _document.nodes[child];
                    if (html.IsElement()) {
                        ReportUnreadComponent(html);
                        ReportUnreadComponentsInside(child);
                    }
                }
            }

            /// `data-open` and `data-close` go on what has no click of its own but a button's; `data-dim-time` and `data-preview` on a layer of windows
            void CheckWindowAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const bool clickable = kind == WebKind::Button || kind == WebKind::Group || kind == WebKind::Panel || kind == WebKind::Label || kind == WebKind::Image;
                for (const char* attribute : kWindowButtonAttributes) {
                    const String* window = html.FindAttribute(attribute);
                    if (window == nullptr) {
                        continue;
                    }
                    if (!clickable) {
                        report(Format("{} only applies to a <button> or a plain element (a <div>, a text or an <img>): it is left out here", attribute));
                    } else if (window->empty()) {
                        report(Format("{} needs the id of a window", attribute));
                    }
                }
                if (kind != WebKind::Windows) {
                    for (const char* attribute : {"data-dim-time", "data-preview"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"windows\"", attribute));
                        }
                    }
                } else if (const String* time = html.FindAttribute("data-dim-time"); time != nullptr && !ReadNumber(html, "data-dim-time", 0.0f)) {
                    report(Format("data-dim-time=\"{}\" is not a number of seconds, 0 or more: the default is kept", time->c_str()));
                }
            }

            /// `data-widget` and the `data-*` attributes of the widgets outside the places that understand them are reported, never dropped in silence
            void CheckWidgetAttributes(int htmlIndex, WebKind kind, TableRole role, int parent) {
                const UIHtmlNode& html = _document.nodes[htmlIndex];
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const bool widget = IsWidgetKind(kind);
                for (const UIHtmlAttribute& attribute : html.attributes) {
                    if (IsDataAttribute(attribute.name) && !IsKeyOf(kDataAttributes, attribute.name)) {
                        report(Format("{} is not supported: nothing reads it", UIText::Excerpt(attribute.name).c_str()));
                    }
                }
                if (const String* name = html.FindAttribute(kWidgetAttribute)) {
                    if (!widget) {
                        report(WidgetKindOf(*name) ? Format("data-widget=\"{}\" on a <{}> is left out: it belongs on a <div>", name->c_str(), html.tag.c_str())
                                                   : Format("data-widget=\"{}\" is not supported (the widgets are \"segmented\", \"toggle\", \"slider\", \"progress\", \"pages\", \"list\", \"table\", "
                                                            "\"tree\", \"windows\" and \"chart\")",
                                                            name->c_str()));
                    }
                }
                if (!widget && kind != WebKind::Input && html.HasAttribute("data-bind")) {
                    report("data-bind only applies to an <input> or an element with data-widget=\"segmented\", \"toggle\", \"slider\", \"progress\", \"pages\", \"list\", \"table\" or \"tree\"");
                }
                if (kind == WebKind::Windows && html.HasAttribute("data-bind")) {
                    report("data-bind does not apply to data-widget=\"windows\": a window is opened by its id");
                }
                if (kind == WebKind::Pages && !html.HasAttribute("data-bind")) {
                    report("data-widget=\"pages\" needs data-bind: without it only its first page is ever shown");
                }
                const bool row = IsClickableRow(role, kind);
                if (kind != WebKind::Button && !row && html.HasAttribute("data-value")) {
                    report("data-value only applies to a <button> or the row template of a table");
                } else if (row && html.HasAttribute("data-value") && !html.HasAttribute("data-action") && !html.HasAttribute("action")) {
                    report("data-value of a row template needs data-action: nothing says it");
                }
                if (html.HasAttribute("data-action") && kind != WebKind::Button && kind != WebKind::Toggle && kind != WebKind::Slider && kind != WebKind::Input && !row) {
                    report("data-action only applies to a <button>, an <input>, the row template of a table or an element with data-widget=\"toggle\" or \"slider\"");
                }
                CheckUnreadAttributes(html, kind, role);
                CheckIconAttributes(html, kind);
                CheckInputAttributes(html, kind);
                CheckComponentAttributes(html, kind);
                CheckWindowAttributes(html, kind);
                CheckTableAttributes(html, kind, role, parent);
                CheckTreeAttributes(html, kind);
                CheckChartAttributes(html, kind);
                if (kind != WebKind::Toggle) {
                    for (const char* attribute : {"data-on", "data-off"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"toggle\"", attribute));
                        }
                    }
                }
                const bool ranged = kind == WebKind::Slider || kind == WebKind::Progress;
                for (const char* attribute : {"data-min", "data-max"}) {
                    if (!html.HasAttribute(attribute)) {
                        continue;
                    }
                    if (!ranged) {
                        report(Format("{} only applies to an element with data-widget=\"slider\" or \"progress\"", attribute));
                    } else if (!ReadNumber(html, attribute)) {
                        report(Format("{}=\"{}\" is not a number: the default is kept", attribute, html.FindAttribute(attribute)->c_str()));
                    }
                }
                if (html.HasAttribute("data-step")) {
                    if (kind != WebKind::Slider) {
                        report("data-step only applies to an element with data-widget=\"slider\"");
                    } else if (!ReadNumber(html, "data-step", 0.0f)) {
                        report(Format("data-step=\"{}\" is not a number of 0 or more: the default (a continuous slider) is kept", html.FindAttribute("data-step")->c_str()));
                    }
                }
                if (kind == WebKind::Progress && html.HasAttribute("disabled")) {
                    report("disabled does not apply to a progress bar: it takes no input");
                }
                if ((kind == WebKind::Slider || kind == WebKind::Progress) && !IsEmptyContent(htmlIndex)) {
                    report("a slider or progress bar shows no content: what is inside it is left out");
                }
            }

            /// An attribute that is no `data-*` and that an element of this kind does not read. `title`, `placeholder`, `maxlength` and what an input or a widget cannot honour have
            /// messages of their own
            void CheckUnreadAttributes(const UIHtmlNode& html, WebKind kind, TableRole role) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                const bool row = IsClickableRow(role, kind);
                const bool control = kind == WebKind::Button || kind == WebKind::Toggle || kind == WebKind::Slider || kind == WebKind::Input;
                for (const UIHtmlAttribute& attribute : html.attributes) {
                    const StringView name = attribute.name;
                    if (IsDataAttribute(name) || IsSilentByDesign(attribute) || name == "title" || name == "placeholder" || name == "maxlength") {
                        continue;
                    }
                    if (kind == WebKind::Input && IsOneOf(name, {"value", "type", "readonly", "pattern"})) {
                        continue;
                    }
                    if ((name == "src" && kind == WebKind::Image) || (name == "action" && (control || row))) {
                        continue;
                    }
                    if (name == "disabled") {
                        if (control || kind == WebKind::Segmented || kind == WebKind::Progress || kind == WebKind::Chart) {
                            continue;
                        }
                        if (row) {
                            if (!html.HasAttribute("data-action") && !html.HasAttribute("action")) {
                                report("disabled on the row template of a table needs data-action: without it the row takes no input");
                            }
                            continue;
                        }
                    }
                    if (kind == WebKind::Button && name == "type" && AsciiText::EqualsIgnoreCase(attribute.value, "button")) {
                        continue;
                    }
                    if (kind == WebKind::Button && name == "value") {
                        report("value is not read on a <button>: use data-value");
                        continue;
                    }
                    report(Format("{} is not supported on a <{}>: nothing reads it", UIText::Excerpt(name).c_str(), html.tag.c_str()));
                }
            }

            [[nodiscard]] static bool IsClickableRow(TableRole role, WebKind kind) {
                return role == TableRole::Row && (kind == WebKind::Group || kind == WebKind::Panel);
            }

            /// What a person presses without it being a control of HTML: a header cell of a table, its row template with an action, and the row template of a tree
            [[nodiscard]] bool IsPressablePart(int index) const {
                const WebNode& node = _nodes[index];
                const UIHtmlNode& html = _document.nodes[node.html];
                return node.role == TableRole::HeaderCell || (IsClickableRow(node.role, node.kind) && (html.HasAttribute("data-action") || html.HasAttribute("action"))) || IsTreeRow(node);
            }

            [[nodiscard]] bool IsTreeRow(const WebNode& node) const {
                return node.parent != -1 && _nodes[node.parent].kind == WebKind::Tree && (node.kind == WebKind::Group || node.kind == WebKind::Panel);
            }

            /// The part of a table the next child of node @p parent is, by its place
            [[nodiscard]] TableRole TableRoleOf(int parent) const {
                if (parent == -1) {
                    return TableRole::None;
                }
                const WebNode& above = _nodes[parent];
                if (above.kind == WebKind::Table) {
                    return above.children.empty() ? TableRole::Header : above.children.size() == 1 ? TableRole::Row : TableRole::None;
                }
                if (above.role == TableRole::Header) {
                    return TableRole::HeaderCell;
                }
                return above.role == TableRole::Row ? TableRole::RowCell : TableRole::None;
            }

            /// `data-sort`, `data-sort-action` and `data-select` on a table, `data-sort-key` and `data-resizable` on its header cells; @p parent is the node the element is in
            void CheckTableAttributes(const UIHtmlNode& html, WebKind kind, TableRole role, int parent) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                if (kind != WebKind::Table) {
                    for (const char* attribute : {"data-sort", "data-sort-action"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"table\"", attribute));
                        }
                    }
                    if (kind != WebKind::Tree && html.HasAttribute("data-select")) {
                        report("data-select only applies to an element with data-widget=\"table\" or \"tree\"");
                    }
                }
                if (role != TableRole::HeaderCell) {
                    for (const char* attribute : {"data-sort-key", "data-resizable"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to a header cell of data-widget=\"table\" (a child of its first element)", attribute));
                        }
                    }
                    return;
                }
                const UIHtmlNode& table = _document.nodes[_nodes[_nodes[parent].parent].html];
                if (html.HasAttribute("data-sort-key") && !table.HasAttribute("data-sort-action")) {
                    report("data-sort-key needs data-sort-action on the table: a click asks for nothing");
                }
                if (const String* resizable = html.FindAttribute("data-resizable"); resizable != nullptr && *resizable != "true" && *resizable != "false") {
                    report(Format("data-resizable=\"{}\" is not \"true\" or \"false\": the column stays resizable", resizable->c_str()));
                }
            }

            /// `data-select-action`, `data-multi`, `data-rename-action` and `data-indent` of a tree
            void CheckTreeAttributes(const UIHtmlNode& html, WebKind kind) {
                const auto report = [&](String message) { _report.AddOnce(kHtmlSource, html.line, std::move(message)); };
                if (kind != WebKind::Tree) {
                    for (const char* attribute : {"data-select-action", "data-multi", "data-rename-action", "data-indent"}) {
                        if (html.HasAttribute(attribute)) {
                            report(Format("{} only applies to an element with data-widget=\"tree\"", attribute));
                        }
                    }
                    return;
                }
                if (const String* multi = html.FindAttribute("data-multi"); multi != nullptr && !multi->empty() && *multi != "true" && *multi != "false") {
                    report(Format("data-multi=\"{}\" is not \"true\" or \"false\": the choice stays multiple", multi->c_str()));
                }
                if (const String* indent = html.FindAttribute("data-indent"); indent != nullptr && !ReadNumber(html, "data-indent", 0.0f)) {
                    report(Format("data-indent=\"{}\" is not a number of 0 or more: the default is kept", indent->c_str()));
                }
            }

            void AddNode(int htmlIndex, int parent, const Vector<DeclarationList>& base) {
                const UIHtmlNode& html = _document.nodes[htmlIndex];
                WebNode node;
                node.html = htmlIndex;
                node.parent = parent;
                node.role = TableRoleOf(parent);

                bool hasText = false;
                const bool onlyText = HoldsOnlyText(htmlIndex, hasText);
                const Optional<WebKind> widget = WidgetOf(html);
                if (widget) {
                    node.kind = *widget;
                    if (node.kind == WebKind::Segmented && !Resolve(base[htmlIndex]).flex) {
                        _report.AddOnce(kHtmlSource, html.line, "a data-widget=\"segmented\" group needs display: flex (it lays its buttons out as a row or a column)");
                    }
                } else if (html.tag == "button") {
                    node.kind = WebKind::Button;
                } else if (html.tag == "img") {
                    node.kind = WebKind::Image;
                } else if (html.tag == "input") {
                    node.kind = WebKind::Input;
                } else if (onlyText && (HasDirectText(htmlIndex) || (IsLabelTag(html.tag) && (hasText || IsEmptyContent(htmlIndex))))) {
                    node.kind = WebKind::Label;
                } else {
                    const Resolved resolved = Resolve(base[htmlIndex]);
                    node.kind = ScrollAxisOf(resolved) ? WebKind::Scroll : resolved.sprite.empty() ? WebKind::Group : WebKind::Panel;
                    // The number is the text of an empty box, unless the box is something else: a text has no picture and does not scroll
                    if (node.kind == WebKind::Group && html.HasAttribute("data-counter") && IsContainerTag(html.tag) && IsEmptyContent(htmlIndex)) {
                        node.kind = WebKind::Label;
                    }
                    if (!IsContainerTag(html.tag) && !IsLabelTag(html.tag)) {
                        _report.AddOnce(kHtmlSource, html.line, Format("<{}> is not supported, it is read as a <div>", html.tag.c_str()));
                    }
                }
                CheckWidgetAttributes(htmlIndex, node.kind, node.role, parent);
                if ((node.role == TableRole::Header || node.role == TableRole::Row) && node.kind != WebKind::Group && node.kind != WebKind::Panel) {
                    _report.AddOnce(kHtmlSource, html.line, "the header row and the row template of data-widget=\"table\" are plain elements that hold one element per column");
                }
                if (IsTextKind(node.kind)) {
                    GatherText(htmlIndex, node.text);
                    node.text = CollapseWhitespace(node.text);
                }
                if (const String* id = html.FindAttribute("id")) {
                    node.name = *id;
                    if (!id->empty() && !_names.Take(*id)) {
                        _report.AddOnce(kHtmlSource, html.line, Format("the id '{}' is used twice: a variant finds the first element only", id->c_str()));
                    }
                }

                if (parent != -1 && _nodes[parent].kind == WebKind::Pages && node.name.empty()) {
                    _report.AddOnce(kHtmlSource, html.line, "a page of data-widget=\"pages\" needs an id: the id is the value of the variable that shows it");
                }
                if (parent != -1 && _nodes[parent].kind == WebKind::Windows && node.name.empty()) {
                    _report.AddOnce(kHtmlSource, html.line, "a window of data-widget=\"windows\" needs an id: without one nothing opens it");
                }

                if (node.kind == WebKind::Chart) {
                    node.series = GatherSeries(htmlIndex);
                }

                const int index = static_cast<int>(_nodes.size());
                _nodes.push_back(std::move(node));
                if (parent != -1) {
                    _nodes[parent].children.push_back(index);
                }
                if (ReadsChildren(_nodes[index].kind)) {
                    BuildTree(htmlIndex, index, base);
                } else {
                    ReportUnreadComponentsInside(htmlIndex);
                }
                if (IsTextKind(_nodes[index].kind)) {
                    ReportInlineContent(htmlIndex, html.tag.c_str());
                }
                if (_nodes[index].kind == WebKind::List || _nodes[index].kind == WebKind::Tree) {
                    CheckItemTemplate(index, html.line);
                }
                if (_nodes[index].kind == WebKind::Windows) {
                    CheckPreview(index, html);
                }
                if (_nodes[index].kind == WebKind::Table) {
                    CheckTableParts(index, html.line);
                }
            }

            void CheckTableParts(int index, int line) {
                const Vector<int>& parts = _nodes[index].children;
                if (parts.size() != 2) {
                    _report.AddOnce(kHtmlSource, line, Format("data-widget=\"table\" takes two elements, the header row and the row template, not {}: further ones are never shown", parts.size()));
                }
                if (parts.size() >= 2) {
                    const size_t columns = _nodes[parts[0]].children.size();
                    const size_t cells = _nodes[parts[1]].children.size();
                    if (columns != cells) {
                        _report.AddOnce(kHtmlSource, line, Format("the row template of data-widget=\"table\" has {} cells for the {} columns of the header row", cells, columns));
                    }
                }
            }

            void CheckPreview(int index, const UIHtmlNode& html) {
                const String* preview = html.FindAttribute("data-preview");
                const auto& windows = _nodes[index].children;
                if (preview != nullptr && std::none_of(windows.begin(), windows.end(), [&](int child) { return _nodes[child].name == *preview; })) {
                    _report.AddOnce(kHtmlSource, html.line, Format("data-preview=\"{}\" names no window of this element", preview->c_str()));
                }
            }

            /// A list and a tree show copies of their first element child and nothing else of what is inside them
            void CheckItemTemplate(int index, int line) {
                const bool tree = _nodes[index].kind == WebKind::Tree;
                const char* widget = tree ? "tree" : "list";
                const char* role = tree ? "row" : "item";
                const Vector<int>& elements = _nodes[index].children;
                if (elements.empty()) {
                    _report.AddOnce(kHtmlSource, line, Format("data-widget=\"{}\" needs an element inside it, the {} template: nothing is shown", widget, role));
                    return;
                }
                if (elements.size() > 1) {
                    _report.AddOnce(kHtmlSource, line, Format("data-widget=\"{}\" shows copies of its first element only, the {} template: the others are never shown", widget, role));
                }
                const WebNode& first = _nodes[elements.front()];
                if (tree && !IsTreeRow(first)) {
                    _report.AddOnce(kHtmlSource, _document.nodes[first.html].line,
                                    "the row template of data-widget=\"tree\" is a plain element that holds what a row shows: a text, picture or control of its own is not indented");
                }
            }

            // ---- the attributes ----

            /// Whether the parent of node @p index is a stack, which places its children itself. @p built holds the attributes of the nodes before it
            [[nodiscard]] bool IsInStack(int index, const Vector<Attrs>& built) const {
                const int parent = _nodes[index].parent;
                return parent >= 0 && built[parent].Find("layout") != nullptr;
            }

            /// The attributes of node @p index when @p styles are in effect, @p built those of the nodes before it under the same styles. @p report is null when the cascade was cut
            /// short: what it left out says nothing of the styles
            [[nodiscard]] Attrs BuildAttrs(int index, const Vector<DeclarationList>& styles, const Vector<Attrs>& built, UIWebReport* report) const {
                const WebNode& node = _nodes[index];
                const UIHtmlNode& html = _document.nodes[node.html];
                Resolved r = Resolve(styles[node.html]);
                Attrs attrs;
                const CssNotes notes = NotesOn(node.html, styles, report);
                // A layer of windows fills its parent unless the style places or sizes it
                if (node.kind == WebKind::Windows && r.anchor.empty() && !r.left && !r.top && !r.right && !r.bottom && !r.width && !r.height) {
                    r.anchor = "Stretch";
                }

                if (r.displayNone || r.visibilityHidden || html.HasAttribute("hidden")) {
                    attrs.Set("visible", "false");
                }
                if (r.flex) {
                    attrs.Set("layout", "Stack");
                }

                AddPosition(attrs, r, notes);
                AddSize(attrs, r, node.kind);
                AddStack(attrs, r, notes);
                if (IsInStack(index, built)) {
                    ReportPlacedByStack(r, notes);
                }
                if (node.kind == WebKind::Toggle && r.flex) {
                    ReportToggleStack(r, notes);
                }
                ReportIgnoredText(node, r, styles, notes);

                if ((IsTextKind(node.kind) || node.kind == WebKind::Input || node.kind == WebKind::Chart) && r.fontSize) {
                    attrs.Set("fontSize", Number(*r.fontSize));
                }
                // A gradient replaces the background color (CSS paints the image over the color); its start is the `color` of the element
                const bool hasFill = r.gradient ? r.gradient->start.IsVisible() : (r.background && r.background->IsVisible());
                if (r.gradient) {
                    attrs.Set("color", UIText::FormatColorRef(r.gradient->start));
                } else if (hasFill) {
                    attrs.Set("color", UIText::FormatColorRef(*r.background));
                }
                AddBox(attrs, r, node.kind, notes);
                AddTransition(attrs, r, notes);
                // A panel takes clicks by itself; any other element does when it is a visible plate, and `pointer-events` decides when it is said.
                // A button, a toggle, a slider and an input are interactive already, which is hit-testable, and a progress bar takes no input at all, so they are left alone
                const bool defaultBlocks = node.kind == WebKind::Panel || node.kind == WebKind::Scroll || node.kind == WebKind::List || node.kind == WebKind::Table || node.kind == WebKind::Tree;
                // A table's pressable parts are hit-testable by their component: a fill says nothing, so a state rule that gives them one is not a change of it
                const bool blocks = r.pointerEvents.value_or(defaultBlocks || (hasFill && !IsPressablePart(index)));
                const bool ownsInput = node.kind == WebKind::Button || node.kind == WebKind::Toggle || node.kind == WebKind::Slider || node.kind == WebKind::Progress || node.kind == WebKind::Input;
                if (!ownsInput && blocks != defaultBlocks) {
                    attrs.Set("blocksInput", blocks ? "true" : "false");
                }
                if (r.pointerEvents && (node.kind == WebKind::Toggle || node.kind == WebKind::Slider || node.kind == WebKind::Progress)) {
                    notes.Add({"pointer-events"}, "pointer-events does not apply to a toggle, slider or progress bar: a toggle and a slider take input and a progress bar never does");
                }
                if (r.pointerEvents && node.kind == WebKind::Input) {
                    notes.Add({"pointer-events"}, "pointer-events does not apply to an <input>: it takes input");
                }

                if (r.pointerEvents && !*r.pointerEvents && node.kind == WebKind::Button) {
                    notes.Add({"pointer-events"}, "pointer-events: none does not apply to a <button>: it takes input");
                }

                switch (node.kind) {
                    case WebKind::Panel:
                        AddSprite(attrs, r, "sprite");
                        if (r.slice) {
                            attrs.Set("sliceBorder", UIText::FormatEdges(*r.slice));
                        }
                        break;
                    case WebKind::Image:
                        if (const String* src = html.FindAttribute("src")) {
                            attrs.Set("sprite", *src);
                        }
                        AddImageFit(attrs, r, notes);
                        break;
                    case WebKind::Label:
                    case WebKind::Button:
                        AddText(attrs, r, node, html, notes);
                        break;
                    case WebKind::Segmented:
                        AddBind(attrs, html);
                        AddDisabled(attrs, html);
                        break;
                    case WebKind::Pages:
                        AddBind(attrs, html);
                        break;
                    case WebKind::List:
                        AddBind(attrs, html);
                        DropListStack(attrs, notes);
                        break;
                    case WebKind::Table:
                        AddBind(attrs, html);
                        AddAttribute(attrs, html, "data-sort", "sortBind");
                        AddAttribute(attrs, html, "data-sort-action", "sortAction");
                        AddAttribute(attrs, html, "data-select", "selectionBind");
                        DropTableStack(attrs, notes);
                        break;
                    case WebKind::Tree:
                        AddBind(attrs, html);
                        AddTree(attrs, r, html, notes);
                        break;
                    case WebKind::Windows:
                        AddNumber(attrs, html, "data-dim-time", "dimFade", 0.0f);
                        if (const String* preview = html.FindAttribute("data-preview")) {
                            attrs.Set("preview", *preview);
                        }
                        break;
                    case WebKind::Toggle:
                        AddText(attrs, r, node, html, notes);
                        AddBind(attrs, html);
                        AddAction(attrs, html);
                        if (const String* on = html.FindAttribute("data-on")) {
                            attrs.Set("onValue", *on);
                        }
                        if (const String* off = html.FindAttribute("data-off")) {
                            attrs.Set("offValue", *off);
                        }
                        AddDisabled(attrs, html);
                        break;
                    case WebKind::Slider:
                        AddBind(attrs, html);
                        AddAction(attrs, html);
                        AddNumber(attrs, html, "data-min", "minValue");
                        AddNumber(attrs, html, "data-max", "maxValue");
                        AddNumber(attrs, html, "data-step", "step", 0.0f);
                        AddDisabled(attrs, html);
                        break;
                    case WebKind::Progress:
                        AddBind(attrs, html);
                        AddNumber(attrs, html, "data-min", "minValue");
                        AddNumber(attrs, html, "data-max", "maxValue");
                        break;
                    case WebKind::Input:
                        AddBind(attrs, html);
                        AddAction(attrs, html);
                        AddField(attrs, r, html, notes);
                        AddDisabled(attrs, html);
                        break;
                    case WebKind::Chart:
                        AddChart(attrs, r, html, notes);
                        AddSeriesColors(attrs, node, styles);
                        break;
                    case WebKind::Scroll:
                    case WebKind::Group:
                        break;
                }
                AddTablePart(index, styles, attrs, notes);
                AddScroll(attrs, r, node.kind, html.tag, notes);
                AddWidgetColors(attrs, r, node.kind, notes);
                AddFieldColors(attrs, r, node.kind, notes);
                AddChartColors(attrs, r, node.kind, notes);
                AddBadge(attrs, r, html, notes);
                AddWindowButton(attrs, html, node.kind);
                if (IsTextKind(node.kind)) {
                    AddCounter(attrs, html);
                }
                if (node.kind == WebKind::Toggle) {
                    AddDerivedSwitchColors(attrs, r, notes);
                }
                AddStatesBinding(attrs, node.html);
                if (node.kind == WebKind::Button && attrs.Find("icon") != nullptr) {
                    // The tint of the icon is `-be-icon-color`, else the colour of the text
                    if (const String* tint = attrs.Find("iconTint") != nullptr ? attrs.Find("iconTint") : attrs.Find("textColor")) {
                        attrs.Set("tint", String(*tint));
                    }
                }
                return attrs;
            }

            void AddStatesBinding(Attrs& attrs, int html) const {
                String bind;
                for (const UIWebDeclaredState& state : _states.declared[html]) {
                    if (state.variable.empty()) {
                        continue;
                    }
                    if (!bind.empty()) {
                        bind += ';';
                    }
                    bind += state.name;
                    bind += ':';
                    bind += state.variable;
                }
                if (!bind.empty()) {
                    attrs.Set("statesBind", std::move(bind));
                }
            }

            /// What the place of an element in a table adds to it or takes from it
            void AddTablePart(int index, const Vector<DeclarationList>& styles, Attrs& attrs, const CssNotes& notes) const {
                const WebNode& node = _nodes[index];
                const UIHtmlNode& html = _document.nodes[node.html];
                if (node.role == TableRole::HeaderCell) {
                    attrs.Set(kColumnKey, "");
                    AddAttribute(attrs, html, "data-sort-key", kColumnFields[0].attribute);
                    if (const String* resizable = html.FindAttribute("data-resizable"); resizable != nullptr && *resizable == "false") {
                        attrs.Set(kColumnFields[1].attribute, *resizable);
                    }
                    return;
                }
                if (node.role == TableRole::RowCell) {
                    DropCellSize(index, styles, attrs, notes);
                    return;
                }
                if (node.role != TableRole::Header && node.role != TableRole::Row) {
                    return;
                }
                // The `direction` of a stack is written for a sideways one only: without it the style asks for a column
                if (attrs.Find("layout") != nullptr && attrs.Find("direction") == nullptr) {
                    notes.Add({"flex-direction"}, "flex-direction: column does not apply to the header row or the row template of a table: their elements are its columns");
                }
                DropTableStack(attrs, notes);
                if (node.role == TableRole::Row) {
                    const int header = _nodes[node.parent].children.front();
                    const String* gap = attrs.Find("spacing");
                    if (gap != nullptr && Resolve(styles[_nodes[header].html]).gap.value_or(0.0f) != Resolve(styles[node.html]).gap.value_or(0.0f)) {
                        notes.Add({"gap", "row-gap", "column-gap"}, "gap on the row template of a table is left out: the gap between columns is the header row's");
                    }
                    attrs.Remove("spacing");
                    if (IsClickableRow(node.role, node.kind)) {
                        AddRowClicker(attrs, html);
                    }
                }
            }

            /// A cell of a row is as wide as its column, so the sizes of its style say nothing; ones that differ from what the header cell has under the same styles are reported
            void DropCellSize(int index, const Vector<DeclarationList>& styles, Attrs& attrs, const CssNotes& notes) const {
                const WebNode& row = _nodes[_nodes[index].parent];
                const Vector<int>& columns = _nodes[_nodes[row.parent].children.front()].children;
                const size_t column = static_cast<size_t>(std::find(row.children.begin(), row.children.end(), index) - row.children.begin());
                Attrs header;
                if (column < columns.size()) {
                    const WebNode& cell = _nodes[columns[column]];
                    AddSize(header, Resolve(styles[cell.html]), cell.kind);
                }
                for (const ColumnSize& size : kColumnSizes) {
                    const String* own = attrs.Find(size.key);
                    if (own == nullptr) {
                        continue;
                    }
                    if (const String* ofHeader = header.Find(size.key); ofHeader == nullptr || *ofHeader != *own) {
                        notes.Add({size.property, size.other}, "width, flex, min-width and max-width of a column are its header cell's: those of a cell of the row template are left out");
                    }
                    attrs.Remove(size.key);
                }
            }

            /// The colour of a series is its own `background` (never inherited); without one the chart takes its palette
            void AddSeriesColors(Attrs& attrs, const WebNode& node, const Vector<DeclarationList>& styles) const {
                for (size_t i = 0; i < node.series.size(); ++i) {
                    const Resolved style = Resolve(styles[node.series[i]]);
                    if (!style.gradient && style.background && style.background->IsVisible()) {
                        attrs.Set(Format("{}{}", kSeriesColorKey, i + 1), UIText::FormatColorRef(*style.background));
                    }
                }
            }

            // ---- variants and states ----

            /// The variants in the order they apply: the media blocks, then the sets of states, then each set within each media block. Each holds only what differs from what the ones
            /// before it give under its condition
            [[nodiscard]] Vector<VariantOutput> BuildVariants(const Vector<DeclarationList>& base) {
                Vector<int> medias;
                for (size_t m = 0; m < _sheet.medias.size(); ++m) {
                    const bool used = std::any_of(_sheet.rules.begin(), _sheet.rules.end(), [m](const UICssRule& rule) { return rule.media == static_cast<int>(m); });
                    if (used && !_sheet.medias[m].alternatives.empty()) {
                        medias.push_back(static_cast<int>(m));
                    }
                }
                _stateDurations.resize(_nodes.size());
                Vector<VariantOutput> variants;
                for (const int media : medias) {
                    AddVariant(variants, base, media, nullptr);
                }
                for (const UIWebStateSet& states : _states.sets) {
                    AddVariant(variants, base, -1, &states);
                }
                for (const UIWebStateSet& states : _states.sets) {
                    for (const int media : medias) {
                        AddVariant(variants, base, media, &states);
                    }
                }
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    if (!_stateDurations[i].empty()) {
                        _baseAttrs[i].Set("stateDuration", std::move(_stateDurations[i]));
                    }
                }
                return variants;
            }

            /// Whether what holds under @p earlier holds wherever @p states are on
            [[nodiscard]] static bool IsPartOf(const UIWebStateSet* earlier, const UIWebStateSet* states) {
                return earlier == nullptr || (states != nullptr && eastl::includes(states->names.begin(), states->names.end(), earlier->names.begin(), earlier->names.end()));
            }

            void AddVariant(Vector<VariantOutput>& variants, const Vector<DeclarationList>& base, int media, const UIWebStateSet* states) {
                if (CascadeSpent()) {
                    return;
                }
                const auto styles = Cascade(media, CascadeState::None, states);
                Vector<Attrs> actual;
                actual.reserve(_nodes.size());
                UIWebReport* const report = CascadeSpent() ? nullptr : &_report;
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    actual.push_back(BuildAttrs(static_cast<int>(i), styles, actual, report));
                    ReportUnshown(static_cast<int>(i), styles, report);
                }
                const bool repaints = ChangesFill(media, states);
                if (repaints) {
                    ApplyStates(media, states, actual);
                }
                // A cascade cut short would read as styles that were taken away
                if (CascadeSpent()) {
                    return;
                }

                Vector<Attrs> before = _baseAttrs;
                for (const VariantOutput& earlier : variants) {
                    if ((earlier.media != -1 && earlier.media != media) || !IsPartOf(earlier.states, states)) {
                        continue;
                    }
                    for (const Override& entry : earlier.overrides) {
                        for (const auto& [key, value] : entry.values) {
                            before[entry.node].Set(key, String(value));
                        }
                    }
                }

                if (!repaints) {
                    // The fills of the pseudo-classes are as they were: no cascade is spent on finding that out
                    for (size_t i = 0; i < _nodes.size(); ++i) {
                        for (const StringView key : kPseudoColorKeys) {
                            if (const String* color = before[i].Find(key)) {
                                actual[i].Set(key, String(*color));
                            }
                        }
                    }
                }

                VariantOutput variant{media, states, {}};
                const VariantInput input{media, states, base, styles};
                // Asked before the loop: it takes the attributes of a parent away before it comes to the children
                Vector<bool> inStack(_nodes.size());
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    inStack[i] = IsInStack(static_cast<int>(i), actual);
                }
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    Override entry = DiffForVariant(static_cast<int>(i), std::move(before[i]), std::move(actual[i]), inStack[i], input);
                    if (!entry.values.empty()) {
                        variant.overrides.push_back(std::move(entry));
                    }
                }
                if (variant.overrides.empty()) {
                    return;
                }
                _report.variants += media == -1 ? 1 : _sheet.medias[media].alternatives.size();
                variants.push_back(std::move(variant));
            }

            /// Whether a rule that the media block or the states bring in can change a fill, so the fills of the pseudo-classes have to be found again
            [[nodiscard]] bool ChangesFill(int media, const UIWebStateSet* states) const {
                return std::any_of(_sheet.rules.begin(), _sheet.rules.end(), [&](const UICssRule& rule) {
                    const bool ofMedia = media != -1 && rule.media == media;
                    if (!ofMedia && (states == nullptr || rule.media != -1 || !Names(rule, *states))) {
                        return false;
                    }
                    return std::any_of(rule.selectors.begin(), rule.selectors.end(), [](const UICssSelector& selector) { return selector.compounds.back().pseudo != UICssPseudo::None; }) ||
                           std::any_of(rule.declarations.begin(), rule.declarations.end(),
                                       [](const UICssDeclaration& declaration) { return StringView(declaration.property).substr(0, kBackgroundPrefix.size()) == kBackgroundPrefix; });
                });
            }

            /// Whether a selector of @p rule asks for one of @p states
            [[nodiscard]] static bool Names(const UICssRule& rule, const UIWebStateSet& states) {
                return std::any_of(rule.selectors.begin(), rule.selectors.end(), [&states](const UICssSelector& selector) {
                    return std::any_of(selector.compounds.begin(), selector.compounds.end(), [&states](const UICssCompound& compound) {
                        return std::any_of(compound.classes.begin(), compound.classes.end(),
                                           [&states](const String& className) { return eastl::find(states.names.begin(), states.names.end(), className) != states.names.end(); });
                    });
                });
            }

            /// Spells out what an absent attribute cannot say in a variant: a gradient made flat and a state color taken away are the fill itself, and an edge field
            /// taken away is what the `anchor` of that side stands for
            static void CompleteForVariant(Attrs& before, Attrs& after) {
                const bool explicitEdges = std::any_of(std::begin(kEdgeKeys), std::end(kEdgeKeys), [&](StringView key) { return before.Find(key) != nullptr || after.Find(key) != nullptr; });
                if (explicitEdges) {
                    SpellOutEdges(before);
                    SpellOutEdges(after);
                }
                const String* color = after.Find("color");
                const String fill = color != nullptr ? *color : String(kNoColor);
                if (const String* direction = before.Find("gradientDirection"); direction != nullptr && after.Find("gradientDirection") == nullptr) {
                    after.Set("gradientDirection", String(*direction));
                    after.Set("gradientColor", String(fill));
                } else if (direction == nullptr && after.Find("gradientDirection") != nullptr) {
                    after.Remove("gradientColor");  // the direction is reported, and without one there is no gradient
                }
                for (const StringView key : kPseudoColorKeys) {
                    if (before.Find(key) != nullptr && after.Find(key) == nullptr) {
                        after.Set(key, String(fill));
                    }
                }
            }

            /// What the variant of @p input writes for node @p index, whose edges say nothing of its size when @p inStack
            [[nodiscard]] Override DiffForVariant(int index, Attrs before, Attrs after, bool inStack, const VariantInput& input) {
                CompleteForVariant(before, after);
                const UIEffectiveAnchors edges = EdgesOf(after);
                const bool sizeUnreadX = !inStack && edges.min.x < edges.max.x;
                const bool sizeUnreadY = !inStack && edges.min.y < edges.max.y;
                Override entry;
                entry.node = index;
                auto consider = [&](StringView key) {
                    if (key == "iconTint") {
                        return;  // `tint` says it
                    }
                    // The text of a chart is its component's, which no variant reaches
                    const OverridableKey* overridable = key == "textColor" && _nodes[index].kind == WebKind::Chart ? nullptr : FindOverridable(key);
                    const String* was = before.Find(key);
                    const String* is = after.Find(key);
                    const StringView wasText = was ? StringView(*was) : (overridable ? overridable->defaultValue : StringView());
                    const StringView isText = is ? StringView(*is) : (overridable ? overridable->defaultValue : StringView());
                    if (wasText == isText) {
                        return;
                    }
                    // A stretched axis takes its size from the parent, and a size of 0 there reads as an element that is gone
                    if (is == nullptr && ((sizeUnreadX && key == "width") || (sizeUnreadY && key == "height"))) {
                        return;
                    }
                    if (overridable != nullptr) {
                        entry.values.emplace_back(String(key), String(isText));
                    } else if (!IsAccountedFor(index, key, after, input) && IsFirstChange(index, key, isText, input)) {
                        ReportFixed(key, input);
                    }
                };
                for (const auto& [key, value] : before.Entries()) {
                    consider(key);
                }
                for (const auto& [key, value] : after.Entries()) {
                    if (before.Find(key) == nullptr) {
                        consider(key);
                    }
                }
                const bool fades = std::any_of(entry.values.begin(), entry.values.end(), [](const Pair<String, String>& value) { return value.first == "opacity"; });
                if (fades && input.states != nullptr && input.media == -1 && _baseAttrs[index].Find("stateDuration") == nullptr && _stateDurations[index].empty()) {
                    const Resolved style = Resolve(input.styles[_nodes[index].html]);
                    if (style.transition && style.transition->fade.value_or(0.0f) > 0.0f) {
                        _stateDurations[index] = Number(*style.transition->fade);
                    }
                }
                return entry;
            }

            /// What no variant writes stays as the base has it, so a change that one media block or set of states brought shows again wherever they meet: only the first is reported
            [[nodiscard]] bool IsFirstChange(int index, StringView key, StringView value, const VariantInput& input) {
                const String change = Format("{} {} {}", index, String(key).c_str(), String(value).c_str());
                if (input.states == nullptr) {
                    _changedByMedia.insert(change);
                    return true;
                }
                const bool seen = input.media != -1 && _changedByMedia.find(change) != _changedByMedia.end();
                return _changedByStates.insert(change).second && !seen;
            }

            /// Whether a change of an attribute no variant writes is one the author did not ask for or one that is used otherwise, so there is nothing to report
            [[nodiscard]] bool IsAccountedFor(int index, StringView key, const Attrs& after, const VariantInput& input) {
                const Attrs& base = _baseAttrs[index];
                // A fill makes a plate take clicks by itself; only `pointer-events` asks for that
                if (key == "blocksInput") {
                    const int html = _nodes[index].html;
                    return Resolve(input.baseStyles[html]).pointerEvents == Resolve(input.styles[html]).pointerEvents;
                }
                if (input.states == nullptr) {
                    return false;
                }
                // The time a state eases by is the element's one, taken from the state rule when the element has none
                if (key == "stateDuration" && base.Find(key) == nullptr) {
                    const String* time = after.Find(key);
                    if (time == nullptr || input.media != -1) {
                        return true;
                    }
                    if (_stateDurations[index].empty()) {
                        _stateDurations[index] = *time;
                    }
                    return _stateDurations[index] == *time;
                }
                // A state rule that fades may say how long: the time is used, and no show or hide comes with it
                const String* wasOpacity = base.Find("opacity");
                const String* isOpacity = after.Find("opacity");
                const bool fades = (wasOpacity != nullptr ? *wasOpacity : String("1")) != (isOpacity != nullptr ? *isOpacity : String("1"));
                return fades && base.Find("duration") == nullptr && IsKeyOf(kTransitionKeys, key);
            }

            void ReportFixed(StringView key, const VariantInput& input) {
                if (input.states == nullptr) {
                    const UICssMedia& media = _sheet.medias[input.media];
                    _report.AddOnce(_sheet.sources[media.sourceId], media.line, Format("@media changes '{}': {}", String(key).c_str(), kVariantCan));
                    return;
                }
                String names;
                for (const String& name : input.states->names) {
                    names += names.empty() ? "" : ".";
                    names += name;
                }
                const UICssDeclaration& first = input.states->rule->declarations.front();
                _report.AddOnce(SourceOf(_sheet, first), first.line, Format("a rule of the state '{}' changes '{}': {}", UIText::Excerpt(names).c_str(), String(key).c_str(), kVariantCan));
            }

            /// `:hover`, `:active`, `:disabled` and `:checked` of a button become its hoverColor, pressedColor, disabledColor and selectedColor; of an input the first three.
            /// Writes them into @p attrs, the attributes under the same @p media and @p states
            void ApplyStates(int media, const UIWebStateSet* states, Vector<Attrs>& attrs) {
                static const Pair<CascadeState, const char*> kStates[] = {
                    {CascadeState::Hover, "hoverColor"}, {CascadeState::Active, "pressedColor"}, {CascadeState::Disabled, "disabledColor"}, {CascadeState::Checked, "selectedColor"}};
                for (const auto& [state, colorKey] : kStates) {
                    const UICssPseudo pseudo = ToPseudo(state);
                    const bool used = std::any_of(_sheet.rules.begin(), _sheet.rules.end(), [&](const UICssRule& rule) {
                        return std::any_of(rule.selectors.begin(), rule.selectors.end(), [&](const UICssSelector& selector) { return selector.compounds.back().pseudo == pseudo; });
                    });
                    if (!used) {
                        continue;
                    }
                    const auto styles = Cascade(media, state, states);
                    // A cascade cut short would read as styles that were taken away
                    const bool whole = !CascadeSpent();
                    for (size_t i = 0; i < _nodes.size(); ++i) {
                        const int index = static_cast<int>(i);
                        UIWebReport* const report = whole ? &_report : nullptr;
                        ReportUnshown(index, styles, report);
                        const Attrs stateAttrs = BuildAttrs(index, styles, attrs, report);
                        Attrs& plain = attrs[i];
                        const WebKind kind = _nodes[i].kind;
                        // The pressable parts of a table show their states as a button does: `:checked` is the sorted column and the chosen row
                        const bool buttonLike = kind == WebKind::Button || IsPressablePart(index) || (kind == WebKind::Input && state != CascadeState::Checked);
                        for (const auto& [key, value] : stateAttrs.Entries()) {
                            const String* before = plain.Find(key);
                            if (key == "tint" || (before != nullptr && *before == value)) {
                                continue;  // `tint` follows `iconTint` and `textColor`, which are reported
                            }
                            if (buttonLike && key == "color") {
                                plain.Set(colorKey, String(value));
                            } else if (buttonLike && key == "gradientColor") {
                                _report.AddOnce(kCssSource, 0, "the far end of a state gradient is derived from its start color, as the states of a <button> are: it is left out");
                            } else {
                                ReportStateChange(index, key);
                            }
                        }
                        if (!whole) {
                            continue;
                        }
                        // What the state takes away has no value among its attributes
                        for (const auto& [key, value] : plain.Entries()) {
                            const bool derived = key == "tint" || key == "blocksInput" || IsKeyOf(kPseudoColorKeys, key) ||
                                                 ((key == "gradientDirection" || key == "gradientColor") && (buttonLike || stateAttrs.Find("color") != nullptr));
                            if (derived || stateAttrs.Find(key) != nullptr) {
                                continue;
                            }
                            if (buttonLike && key == "color") {
                                _report.AddOnce(kCssSource, 0, "a state cannot have a transparent fill: it is left out");
                            } else {
                                ReportStateChange(index, key);
                            }
                        }
                    }
                }
            }

            /// A change that a state rule makes and no element shows
            void ReportStateChange(int index, const String& key) {
                const WebKind kind = _nodes[index].kind;
                const char* tag = _document.nodes[_nodes[index].html].tag.c_str();
                if (kind == WebKind::Toggle || kind == WebKind::Slider || kind == WebKind::Progress) {
                    _report.AddOnce(kCssSource, 0,
                                    Format("a state rule does not apply to a toggle, slider or progress bar: its states are derived from its colors ('{}' of a <{}> is left out)", key.c_str(), tag));
                } else {
                    _report.AddOnce(kCssSource, 0,
                                    Format("a state rule can change only the background of a <button> or an <input> (an <input> has no :checked), not '{}' of a <{}>", key.c_str(), tag));
                }
            }

            const UIWebCompiler::StylesheetLoader& _loader;
            UIWebReport& _report;
            UIHtmlDocument _document;
            UICssSheet _sheet;
            Vector<Vector<UICssDeclaration>> _inlineStyles;
            Vector<WebNode> _nodes;
            Vector<Attrs> _baseAttrs;
            Vector<DeclarationList> _baseStyles;  ///< the styles outside every `@media` and state
            ElementNames _names;
            UIWebStates _states;
            const Vector<String>* _onStates = nullptr;  ///< the states of the cascade running now
            bool _everyStateOn = false;                 ///< every declared state is on, whatever _onStates says
            Vector<String> _stateDurations;             ///< by node, the `stateDuration` the state rules give an element that had none
            HashSet<String> _changedByMedia;            ///< the changes no variant can write that were reported, `node key value`
            HashSet<String> _changedByStates;
            size_t _cascadeWork = 0;
        };

    }  // namespace

    String UIWebCompiler::Compile(StringView html, const StylesheetLoader& loadStylesheet, UIWebReport& report) {
        return Compiler(html, loadStylesheet, report).Run();
    }

}  // namespace BECore
