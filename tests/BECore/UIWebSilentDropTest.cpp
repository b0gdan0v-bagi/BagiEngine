#include <BECore/UI/UIWebCompiler.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // In the order of kKinds: the tables of silences below name kinds by these bits
        constexpr uint32_t kGroup = 1u << 0, kPanel = 1u << 1, kText = 1u << 2, kImg = 1u << 3, kButton = 1u << 4, kInput = 1u << 5, kSegmented = 1u << 6, kPages = 1u << 7, kToggle = 1u << 8,
                           kSlider = 1u << 9, kProgress = 1u << 10, kChart = 1u << 11, kList = 1u << 12, kTree = 1u << 13, kTable = 1u << 14, kWindows = 1u << 15, kScroll = 1u << 16;
        constexpr uint32_t kEveryKind = (1u << 17) - 1;

        struct Kind {
            const char* name;
            const char* html;  ///< `@A` takes more attributes of the element, `@C` a child
            const char* base;  ///< what the element's rule needs for the kind to compile without an issue
        };

        constexpr Kind kKinds[] = {
            {"group", R"(<div id="k" class="k" @A>@C<span id="in">T</span></div>)", ""},
            {"panel", R"(<div id="k" class="k" @A>@C<span id="in">T</span></div>)", "background-image: url(Bg)"},
            {"text", R"(<span id="k" class="k" @A>Hi@C</span>)", ""},
            {"img", R"(<img id="k" class="k" src="Pic" @A>)", ""},
            {"button", R"(<button id="k" class="k" @A>Go@C</button>)", ""},
            {"input", R"(<input id="k" class="k" @A>)", ""},
            {"segmented", R"(<div id="k" class="k" data-widget="segmented" data-bind="v" @A><button id="s" data-value="a">A</button>@C</div>)", "display: flex"},
            {"pages", R"(<div id="k" class="k" data-widget="pages" data-bind="v" @A><div id="p"><span>T</span></div>@C</div>)", ""},
            {"toggle", R"(<div id="k" class="k" data-widget="toggle" data-bind="v" @A>Label@C</div>)", ""},
            {"slider", R"(<div id="k" class="k" data-widget="slider" data-bind="v" @A>@C</div>)", ""},
            {"progress", R"(<div id="k" class="k" data-widget="progress" data-bind="v" @A>@C</div>)", ""},
            {"chart", R"(<div id="k" class="k" data-widget="chart" @A><div data-series="s"></div>@C</div>)", ""},
            {"list", R"(<div id="k" class="k" data-widget="list" data-bind="v" @A><div id="t"><span>T</span></div>@C</div>)", ""},
            {"tree", R"(<div id="k" class="k" data-widget="tree" data-bind="v" @A><div id="t"><span>T</span></div>@C</div>)", ""},
            {"table", R"(<div id="k" class="k" data-widget="table" data-bind="v" @A><div><span>H</span></div><div><span>{.a}</span></div>@C</div>)", ""},
            {"windows", R"(<div id="k" class="k" data-widget="windows" @A><div id="w"><span>T</span></div>@C</div>)", ""},
            {"scroll", R"(<div id="k" class="k" @A><span id="in">T</span>@C</div>)", "overflow: auto"},
        };

        struct Property {
            const char* name;
            const char* value;
            const char* needs = "";       ///< declarations the property needs to mean something
            const char* attributes = "";  ///< attributes it needs
            const char* reportedAs = "";  ///< what an entry of the report may call it besides its name: the fields it is compiled to, `|`-separated
        };

        constexpr Property kProperties[] = {
            {"display", "none", "", "", "'visible'"},
            {"visibility", "hidden", "", "", "'visible'"},
            {"flex-direction", "column", "display: flex", "", "'direction'|'scrollAxis'"},
            {"gap", "7px", "display: flex", "", "'spacing'"},
            {"row-gap", "7px", "display: flex", "", "'spacing'"},
            {"column-gap", "7px", "display: flex", "", "'spacing'"},
            {"padding", "7px", "display: flex"},
            {"flex-wrap", "wrap", "display: flex", "", "'wrapChildren'|'scrollAxis'"},
            {"align-items", "center", "display: flex", "", "'crossAlign'"},
            {"flex", "2"},
            {"flex-grow", "2", "", "", "'flex'"},
            {"left", "7px", "", "", "'x'"},
            {"top", "7px", "", "", "'y'"},
            {"right", "7px", "", "", "'anchor'"},
            {"bottom", "7px", "", "", "'anchor'"},
            {"inset", "7px", "", "", "'anchor'|'margin'"},
            {"anchor", "bottom-right"},
            {"width", "77px"},
            {"height", "77px"},
            {"min-width", "77px", "", "", "'minWidth'"},
            {"min-height", "77px", "", "", "'minHeight'"},
            {"max-width", "77px", "", "", "'maxWidth'"},
            {"max-height", "77px", "", "", "'maxHeight'"},
            {"aspect-ratio", "2", "", "", "'aspectRatio'"},
            {"object-fit", "cover", "aspect-ratio: 2", "", "'aspectMode'"},
            {"margin", "7px"},
            {"background", "#123456", "", "", "'color'"},
            {"background-color", "#123456", "", "", "'color'"},
            {"background-image", "url(Other)", "", "", "'sprite'"},
            {"border-image-slice", "4", "", "", "'sliceBorder'"},
            {"border-radius", "7px", "", "", "'cornerRadius'"},
            {"border-top-left-radius", "7px", "", "", "'cornerRadius'"},
            {"border-top-right-radius", "7px", "", "", "'cornerRadius'"},
            {"border-bottom-right-radius", "7px", "", "", "'cornerRadius'"},
            {"border-bottom-left-radius", "7px", "", "", "'cornerRadius'"},
            {"border", "2px solid #f00"},
            {"border-width", "2px", "border-color: #f00", "", "'borderWidth'"},
            {"border-color", "#f00", "border-width: 2px", "", "'borderWidth'"},
            {"border-style", "none", "border: 2px solid #f00", "", "'borderWidth'"},
            {"box-shadow", "1px 2px #000", "", "", "'shadow'"},
            {"-be-highlight", "#f00", "", "", "'highlight'"},
            {"-be-shape", "round", "", "", "'partShape'"},
            {"color", "#123456", "", "", "'textColor'|'arrowColor'"},
            {"font-size", "33px", "", "", "'fontSize'"},
            {"font-family", "Foo", "", "", "'fontFamily'"},
            {"font-weight", "bold", "", "", "'fontWeight'"},
            {"text-align", "right", "", "", "'align'"},
            {"vertical-align", "bottom", "", "", "'verticalAlign'"},
            {"text-overflow", "ellipsis", "", "", "'overflow'"},
            {"white-space", "nowrap", "", "", "'wrap'"},
            {"line-height", "2", "", "", "'lineSpacing'"},
            {"text-shadow", "1px 1px #000", "", "", "'textShadow'"},
            {"-be-text-outline", "1px #000", "", "", "'textOutline'"},
            {"-be-text-fit", "shrink", "", "", "'overflow'"},
            {"-be-min-font-size", "9px", "", "", "'minFontSize'"},
            {"-be-track-color", "#123456", "", "", "'trackColor'"},
            {"-be-fill-color", "#123456", "", "", "'fillColor'"},
            {"-be-thumb-color", "#123456", "", "", "'thumbColor'"},
            {"-be-icon-color", "#123456", "", R"(data-icon="Star")", "'iconTint'"},
            {"-be-badge-color", "#123456", "", R"(data-badge="n")", "'badgeColor'"},
            {"-be-dim-color", "#123456", "", "", "'dimColor'"},
            {"caret-color", "#123456", "", "", "'caretColor'"},
            {"-be-placeholder-color", "#123456", "", "", "'placeholderColor'"},
            {"-be-selection-color", "#123456", "", "", "'selectionColor'"},
            {"-be-focus-color", "#123456", "", "", "'focusColor'"},
            {"-be-axis-color", "#123456", "", "", "'axisColor'"},
            {"-be-grid-color", "#123456", "", "", "'gridColor'"},
            {"-be-low-color", "#123456", "", "", "'lowColor'"},
            {"-be-high-color", "#123456", "", "", "'highColor'"},
            {"overflow", "scroll", "", "", "'scrollAxis'"},
            {"overflow-x", "scroll", "", "", "'scrollAxis'|overflow is left out|scroll view moves"},
            {"overflow-y", "scroll", "", "", "'scrollAxis'|overflow is left out|scroll view moves"},
            {"-be-scroll-snap", "center", "overflow: auto", "", "'snap'"},
            {"-be-scroll-bar", "always", "overflow: auto", "", "'scrollBar'"},
            {"opacity", "0.5"},
            {"transition", "opacity 1s", "", "", "'duration'|'stateDuration'"},
            {"transition", "background-color 1s", "", "", "'duration'|'stateDuration'"},
            {"-be-transition-scale", "0.5", "transition: transform 1s", "", "'duration'"},
            {"-be-transition-slide", "3px 4px", "transition: transform 1s", "", "'duration'"},
            {"-be-transition-input", "allow", "transition: opacity 1s", "", "'inputDuringTransition'"},
            {"pointer-events", "auto", "", "", "'blocksInput'|'readout'"},
            {"pointer-events", "none", "", "", "'blocksInput'|'readout'"},
            {"box-sizing", "border-box"},
            {"cursor", "pointer"},
            {"user-select", "none"},
            {"-webkit-user-select", "none"},
            {"-webkit-tap-highlight-color", "transparent"},
            {"position", "absolute"},
        };

        constexpr const char* kContexts[] = {"plain", "hover", "media", "state"};
        constexpr uint32_t kPlain = 1u << 0;
        constexpr uint32_t kRules = 0b1110;  ///< `:hover`, `@media` and a named state
        constexpr uint32_t kAnywhere = kPlain | kRules;

        struct Result {
            String xml;
            UIWebReport report;
        };

        Result Compile(const String& source) {
            Result result;
            result.xml = UIWebCompiler::Compile(source, {}, result.report);
            return result;
        }

        String Fill(const char* html, StringView attributes, StringView child) {
            String out = html;
            for (const auto& [token, text] : {Pair<const char*, StringView>{"@A", attributes}, {"@C", child}}) {
                if (const size_t at = out.find(token); at != String::npos) {
                    out.replace(at, 2, String(text));
                }
            }
            return out;
        }

        String Document(const Kind& kind, const Property& property, StringView context, bool declared) {
            const String declaration = declared ? Format("{}: {}", property.name, property.value) : String();
            const String base = Format("{}; {}", kind.base, property.needs);
            String attributes = property.attributes;
            String css;
            if (context == "plain") {
                css = Format(".k {{ {}; {} }}", base.c_str(), declaration.c_str());
            } else if (context == "hover") {
                css = Format(".k {{ {} }} .k:hover {{ {} }}", base.c_str(), declaration.c_str());
            } else if (context == "media") {
                css = Format(".k {{ {} }} @media (orientation: portrait) {{ .k {{ {} }} }}", base.c_str(), declaration.c_str());
            } else {
                css = Format(".k {{ {} }} .k.lit {{ {} }}", base.c_str(), declaration.c_str());
                attributes += " data-state=\"lit\"";
            }
            return Format("<style>{}</style>{}", css.c_str(), Fill(kind.html, attributes, {}).c_str());
        }

        /// The issues of @p with that @p without has not
        Vector<String> NewIssues(const Result& with, const Result& without) {
            Vector<String> added;
            for (const UIWebIssue& issue : with.report.issues) {
                bool known = false;
                for (const UIWebIssue& other : without.report.issues) {
                    known = known || (other.line == issue.line && other.message == issue.message);
                }
                if (!known) {
                    added.push_back(issue.message);
                }
            }
            return added;
        }

        /// Cells of the matrix that stay silent: the compile gives the same XML and names nothing
        struct Silence {
            const char* item;  ///< a property (`name` or `name: value`), an attribute or the markup of a child
            uint32_t kinds;
            uint32_t contexts;
            const char* reason;
        };

        // Silent by design
        constexpr Silence kOnPurpose[] = {
            {"box-sizing", kEveryKind, kAnywhere, "a border is inside the rect already"},
            {"cursor", kEveryKind, kAnywhere, "the engine's cursor is not the style's"},
            {"user-select", kEveryKind, kAnywhere, "nothing is selected by dragging"},
            {"-webkit-user-select", kEveryKind, kAnywhere, "a prefixed user-select"},
            {"-webkit-tap-highlight-color", kEveryKind, kAnywhere, "a browser's touch flash"},
            {"position", kEveryKind, kAnywhere, "the anchor places an element, whatever its position says"},
            {"color", kImg | kSlider | kProgress, kAnywhere, "inherited by text, and there is none"},
            {"font-size", kImg | kSlider | kProgress, kAnywhere, "inherited by text, and there is none"},
            {"font-family", kImg | kSlider | kProgress, kAnywhere, "inherited by text, and there is none"},
            {"font-weight", kImg | kSlider | kProgress, kAnywhere, "inherited by text, and there is none"},
            {"text-align", kImg | kSlider | kProgress | kChart, kAnywhere, "reaches text components only"},
            {"line-height", kImg | kSlider | kProgress | kChart, kAnywhere, "reaches text components only"},
            {"text-shadow", kImg | kSlider | kProgress | kChart, kAnywhere, "reaches text components only"},
            {"-be-text-outline", kImg | kSlider | kProgress | kChart, kAnywhere, "reaches text components only"},
            {"white-space", kImg | kSlider | kProgress | kChart, kAnywhere, "reaches text components only"},
            {"white-space", kInput | kSegmented, kAnywhere, "one line is what it does already"},
            {"white-space", kButton | kToggle, kPlain, "one line is what it does already"},
            {"flex-direction", kTree | kTable, kAnywhere, "its rows run down already"},
            {"overflow", kList | kTree | kTable | kScroll, kAnywhere, "scrolls already"},
            {"overflow-y", kList | kTree | kTable, kAnywhere, "scrolls down already"},
            {"overflow-y", kScroll, kRules, "scrolls down already"},
            {"pointer-events: auto", kPanel | kButton | kList | kTree | kTable | kScroll, kAnywhere, "takes the pointer already"},
            {"pointer-events: auto", kInput | kToggle | kSlider | kProgress, kRules, "as the base rule has it"},
            {"pointer-events: none", kGroup | kText | kImg | kSegmented | kPages | kWindows, kAnywhere, "takes no pointer already"},
            {"data-counter-time", kEveryKind & ~(kText | kButton | kToggle), kPlain, "the data-counter it belongs to is what gets reported"},
            {"class", kEveryKind, kPlain, "only selectors read it"},
            {"<br>", kEveryKind, kPlain, "a line break with no text to break"},
        };

        // Real silent drops of the compiler. A row that starts to change the XML or to be reported fails the test: remove it then
        constexpr const char* kRuleNotRead = "a rule's declaration that the element does not read is not reported, the base rule's is";
        constexpr const char* kToggleRow = "the row of a toggle overwrites the layout the style asks for";
        constexpr const char* kUnreadAttribute = "an HTML attribute nothing reads is not reported, a data-* one is";
        constexpr Silence kKnownGaps[] = {
            {"margin", kEveryKind & ~kWindows, kRules, kRuleNotRead},
            {"-be-shape", kEveryKind & ~(kToggle | kSlider | kProgress), kRules, kRuleNotRead},
            {"-be-track-color", kEveryKind & ~(kToggle | kSlider | kProgress), kRules, kRuleNotRead},
            {"-be-fill-color", kEveryKind & ~(kToggle | kSlider | kProgress), kRules, kRuleNotRead},
            {"-be-thumb-color", kGroup | kPanel | kText | kImg | kButton | kInput | kSegmented | kPages | kProgress | kChart | kWindows, kRules, kRuleNotRead},
            {"-be-icon-color", kEveryKind & ~kButton, kRules, kRuleNotRead},
            {"-be-dim-color", kEveryKind & ~kWindows, kRules, kRuleNotRead},
            {"caret-color", kEveryKind & ~kInput, kRules, kRuleNotRead},
            {"-be-placeholder-color", kEveryKind & ~kInput, kRules, kRuleNotRead},
            {"-be-selection-color", kEveryKind & ~kInput, kRules, kRuleNotRead},
            {"-be-focus-color", kEveryKind & ~kInput, kRules, kRuleNotRead},
            {"-be-axis-color", kEveryKind & ~kChart, kRules, kRuleNotRead},
            {"-be-grid-color", kEveryKind & ~kChart, kRules, kRuleNotRead},
            {"-be-low-color", kEveryKind & ~kChart, kRules, kRuleNotRead},
            {"-be-high-color", kEveryKind & ~kChart, kRules, kRuleNotRead},
            {"-be-scroll-snap", kEveryKind & ~(kGroup | kPanel | kList | kTree | kScroll), kRules, kRuleNotRead},
            {"-be-scroll-bar", kText | kImg | kButton | kInput | kSegmented | kPages | kToggle | kSlider | kProgress | kChart | kWindows, kRules, kRuleNotRead},
            {"object-fit", kImg, kRules, kRuleNotRead},
            {"vertical-align", kInput, kRules, kRuleNotRead},
            {"text-overflow", kInput, kRules, kRuleNotRead},
            {"-be-text-fit", kInput, kRules, kRuleNotRead},
            {"-be-min-font-size", kInput, kRules, kRuleNotRead},
            {"text-align", kInput, kRules, kRuleNotRead},
            {"text-shadow", kInput, kRules, kRuleNotRead},
            {"-be-text-outline", kInput, kRules, kRuleNotRead},
            {"padding", kTable, kRules, kRuleNotRead},
            {"flex-wrap", kTree | kTable, kRules, kRuleNotRead},
            {"align-items", kList | kTree | kTable, kRules, kRuleNotRead},
            {"overflow-x", kTree | kTable | kScroll, kRules, "a rule that asks for a second scroll axis is not reported"},
            {"overflow-x", kTable, kPlain, "a table scrolls down only, and asking it to scroll sideways is not reported"},
            {"pointer-events: none", kButton, kAnywhere, "a button cannot be told to let the pointer through"},
            {"pointer-events: none", kInput | kToggle | kSlider | kProgress, kRules, "a rule cannot stop the element taking the pointer"},
            {"flex-direction", kToggle, kPlain, kToggleRow},
            {"gap", kToggle, kPlain, kToggleRow},
            {"row-gap", kToggle, kPlain, kToggleRow},
            {"column-gap", kToggle, kPlain, kToggleRow},
            {"padding", kToggle, kPlain, kToggleRow},
            {"flex-wrap", kToggle, kPlain, kToggleRow},
            {"align-items", kToggle, kPlain, kToggleRow},
            {"text-align", kSegmented, kAnywhere, "a segment keeps its own alignment over the inherited one"},
            {"font-family", kChart, kAnywhere, "a chart draws its texts in the default font"},
            {"font-weight", kChart, kAnywhere, "a chart draws its texts in the default font"},
            {"line-height", kInput, kAnywhere, "a text field has one line, and unlike an alignment this is not reported"},
            {"data-bind", kWindows, kPlain, "a window layer takes no variable, and the attribute is not reported"},
            {"disabled", kGroup | kPanel | kText | kImg | kPages | kList | kTree | kTable | kWindows | kScroll, kPlain, kUnreadAttribute},
            {"value", kEveryKind & ~kInput, kPlain, kUnreadAttribute},
            {"type", kEveryKind & ~kInput, kPlain, kUnreadAttribute},
            {"src", kEveryKind & ~kImg, kPlain, kUnreadAttribute},
            {"action", kEveryKind & ~(kButton | kInput | kToggle | kSlider), kPlain, kUnreadAttribute},
            {"alt", kEveryKind, kPlain, kUnreadAttribute},
            {"name", kEveryKind, kPlain, kUnreadAttribute},
            {"idx", kEveryKind, kPlain, kUnreadAttribute},
            {"classx", kEveryKind, kPlain, kUnreadAttribute},
            {"stylex", kEveryKind, kPlain, kUnreadAttribute},
            {"titlex", kEveryKind, kPlain, kUnreadAttribute},
            {"hiddenx", kEveryKind, kPlain, kUnreadAttribute},
            {"disabledx", kEveryKind, kPlain, kUnreadAttribute},
            {"placeholderx", kEveryKind, kPlain, kUnreadAttribute},
            {"maxlengthx", kEveryKind, kPlain, kUnreadAttribute},
            {"valuex", kEveryKind, kPlain, kUnreadAttribute},
            {"typex", kEveryKind, kPlain, kUnreadAttribute},
            {"altx", kEveryKind, kPlain, kUnreadAttribute},
            {"srcx", kEveryKind, kPlain, kUnreadAttribute},
            {"actionx", kEveryKind, kPlain, kUnreadAttribute},
            {"namex", kEveryKind, kPlain, kUnreadAttribute},
        };

        constexpr const char* kChildren[] = {
            "x",
            "<span>x</span>",
            R"(<span id="extra">x</span>)",
            "<br>",
            "<div></div>",
            R"(<div id="extra"></div>)",
            R"(<img src="Pic">)",
            "<button>x</button>",
            "<input>",
            R"(<div data-widget="segmented" data-bind="v"></div>)",
            R"(<div data-widget="pages" data-bind="v"></div>)",
            R"(<div data-widget="toggle" data-bind="v"></div>)",
            R"(<div data-widget="slider" data-bind="v"></div>)",
            R"(<div data-widget="progress" data-bind="v"></div>)",
            R"(<div data-widget="chart"></div>)",
            R"(<div data-widget="list" data-bind="v"><div></div></div>)",
            R"(<div data-widget="tree" data-bind="v"><div></div></div>)",
            R"(<div data-widget="table" data-bind="v"><div></div><div></div></div>)",
            R"(<div data-widget="windows"></div>)",
            R"(<div style="overflow: auto"></div>)",
            R"(<div data-series="extra"></div>)",
            "<zz></zz>",
        };

        struct Attribute {
            const char* name;
            const char* value;
            const char* needs = "";
        };

        constexpr Attribute kAttributes[] = {
            {"data-action", "Act"},
            {"data-allowed", "ab"},
            {"data-badge", "n"},
            {"data-badge-kind", "count", R"(data-badge="n")"},
            {"data-bind", "w"},
            {"data-close", "w"},
            {"data-counter", "n"},
            {"data-counter-time", "2", R"(data-counter="n")"},
            {"data-dim-time", "2"},
            {"data-filter", "digits"},
            {"data-grid", "false"},
            {"data-heatmap", "h"},
            {"data-icon", "Star"},
            {"data-icon-position", "above", R"(data-icon="Star")"},
            {"data-indent", "9"},
            {"data-label", "L"},
            {"data-legend", "false"},
            {"data-max", "5"},
            {"data-min", "2"},
            {"data-mode", "points"},
            {"data-multi", "true"},
            {"data-off", "no"},
            {"data-on", "yes"},
            {"data-open", "w"},
            {"data-preview", "w"},
            {"data-readout", "false"},
            {"data-rename-action", "Ren"},
            {"data-resizable", "false"},
            {"data-select", "sel"},
            {"data-select-action", "Sel"},
            {"data-series", "s"},
            {"data-sort", "so"},
            {"data-sort-action", "So"},
            {"data-sort-key", "key"},
            {"data-state", "lit:v"},
            {"data-step", "2"},
            {"data-value", "5"},
            {"data-value-max", "5"},
            {"data-value-min", "2"},
            {"data-widget", "slider"},
            {"data-width", "3"},
            {"data-x-max", "5"},
            {"data-x-min", "2"},
            {"data-x-title", "X"},
            {"data-y-max", "5"},
            {"data-y-min", "2"},
            {"data-y-title", "Y"},
            {"data-zoom", "both"},
            {"id", "named"},
            {"class", "other"},
            {"style", "width: 5px"},
            {"title", "tip"},
            {"hidden", ""},
            {"disabled", ""},
            {"placeholder", "type"},
            {"maxlength", "3"},
            {"value", "v"},
            {"type", "number"},
            {"alt", "picture"},
            {"src", "Other"},
            {"action", "Act"},
            {"name", "n"},
        };

        /// @p html without the attribute @p name, so a kind that has it already can be given another value
        String Strip(String html, StringView name) {
            const String prefix = Format(" {}=\"", name);
            if (const size_t at = html.find(prefix); at != String::npos) {
                const size_t end = html.find('"', at + prefix.size());
                html.erase(at, end + 1 - at);
            }
            return html;
        }

        /// Whether an entry of @p added holds @p name or one of the `|`-separated texts of @p others
        bool Names(const Vector<String>& added, StringView name, StringView others) {
            for (const String& message : added) {
                if (message.find(name.data(), 0, name.size()) != String::npos) {
                    return true;
                }
                for (StringView rest = others; !rest.empty();) {
                    const size_t bar = rest.find('|');
                    const StringView other = rest.substr(0, bar);
                    if (message.find(other.data(), 0, other.size()) != String::npos) {
                        return true;
                    }
                    rest = bar == StringView::npos ? StringView() : rest.substr(bar + 1);
                }
            }
            return false;
        }

        /// Holds every cell of the matrix to the two tables of silences, both ways
        class Judge {
        public:
            /// @p item and @p detail are the two names a row may give the thing: `name` and `name: value`
            void Check(StringView item, StringView detail, size_t kind, uint32_t context, bool silent) {
                const Silence* listed = nullptr;
                for (const Silence& row : kOnPurpose) {
                    listed = Matches(row, item, detail, kind, context) ? &row : listed;
                }
                for (const Silence& row : kKnownGaps) {
                    listed = Matches(row, item, detail, kind, context) ? &row : listed;
                }
                if (listed != nullptr) {
                    _used.insert(listed);
                }
                if (silent && listed == nullptr) {
                    ADD_FAILURE() << "dropped in silence: " << String(detail).c_str() << " | " << kContexts[context] << " | " << kKinds[kind].name;
                } else if (!silent && listed != nullptr) {
                    ADD_FAILURE() << "listed as silent (" << listed->reason << ") and is not: " << String(detail).c_str() << " | " << kContexts[context] << " | " << kKinds[kind].name;
                }
            }

            /// A row that matched no cell is a misspelt one
            void CheckEveryRowUsed() const {
                for (const Silence& row : kOnPurpose) {
                    EXPECT_TRUE(_used.count(&row) != 0) << "no cell for the row " << row.item << ": " << row.reason;
                }
                for (const Silence& row : kKnownGaps) {
                    EXPECT_TRUE(_used.count(&row) != 0) << "no cell for the row " << row.item << ": " << row.reason;
                }
            }

        private:
            static bool Matches(const Silence& row, StringView item, StringView detail, size_t kind, uint32_t context) {
                return (row.item == item || row.item == detail) && (row.kinds & (1u << kind)) != 0 && (row.contexts & (1u << context)) != 0;
            }

            HashSet<const Silence*> _used;
        };

    }  // namespace

    TEST(UIWebSilentDropTest, ADeclarationAnAttributeOrAChildChangesTheXmlOrIsReported) {
        static_assert((1u << eastl::size(kKinds)) - 1 == kEveryKind);
        static_assert(eastl::size(kProperties) != 0 && eastl::size(kAttributes) != 0 && eastl::size(kChildren) != 0);
        Judge judge;
        uint32_t changed = 0;
        uint32_t reported = 0;

        for (size_t kind = 0; kind < eastl::size(kKinds); ++kind) {
            const Result bare = Compile(Format("<style>.k {{ {} }}</style>{}", kKinds[kind].base, Fill(kKinds[kind].html, {}, {}).c_str()));
            EXPECT_FALSE(bare.report.HasIssues()) << kKinds[kind].name << ": " << (bare.report.HasIssues() ? bare.report.issues[0].message.c_str() : "");
        }

        for (const Property& property : kProperties) {
            const String detail = Format("{}: {}", property.name, property.value);
            for (uint32_t context = 0; context < eastl::size(kContexts); ++context) {
                for (size_t kind = 0; kind < eastl::size(kKinds); ++kind) {
                    const Result with = Compile(Document(kKinds[kind], property, kContexts[context], true));
                    const Result without = Compile(Document(kKinds[kind], property, kContexts[context], false));
                    const bool differs = with.xml != without.xml;
                    const bool named = Names(NewIssues(with, without), property.name, property.reportedAs);
                    changed |= differs ? 1u << kind : 0;
                    reported |= named ? 1u << kind : 0;
                    judge.Check(property.name, detail, kind, context, !differs && !named);
                }
            }
        }

        // Every attribute and a misspelt twin of it
        for (const Attribute& attribute : kAttributes) {
            for (const bool misspelt : {false, true}) {
                const String name = misspelt ? Format("{}x", attribute.name) : String(attribute.name);
                for (size_t kind = 0; kind < eastl::size(kKinds); ++kind) {
                    const String html = Strip(kKinds[kind].html, attribute.name);
                    const String style = Format("<style>.k {{ {} }}</style>", kKinds[kind].base);
                    const Result with = Compile(style + Fill(html.c_str(), Format("{}=\"{}\" {}", name.c_str(), attribute.value, attribute.needs), {}));
                    const Result without = Compile(style + Fill(html.c_str(), attribute.needs, {}));
                    judge.Check(name, name, kind, 0, with.xml == without.xml && !Names(NewIssues(with, without), name, {}));
                }
            }
        }

        // A child has no name to be reported by: any new entry counts
        for (const char* child : kChildren) {
            for (size_t kind = 0; kind < eastl::size(kKinds); ++kind) {
                if (StringView(kKinds[kind].html).find("@C") == StringView::npos) {
                    continue;
                }
                const String style = Format("<style>.k {{ {} }}</style>", kKinds[kind].base);
                const Result with = Compile(style + Fill(kKinds[kind].html, {}, child));
                const Result without = Compile(style + Fill(kKinds[kind].html, {}, {}));
                judge.Check(child, child, kind, 0, with.xml == without.xml && NewIssues(with, without).empty());
            }
        }

        judge.CheckEveryRowUsed();
        EXPECT_EQ(changed, kEveryKind) << "a kind no property changes is not being tested";
        EXPECT_EQ(reported, kEveryKind) << "a kind nothing is reported on is not being tested";
    }

}  // namespace BECore::Tests
