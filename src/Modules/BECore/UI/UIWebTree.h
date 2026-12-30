#pragma once

#include <BECore/UI/UIHtmlParser.h>
#include <BECore/UI/UIWebStates.h>
#include <BECore/Utils/EnumUtils.h>

/// The tree `UIWebCompiler` builds of a page and the attributes it gives each node, between the style sheets and the XML
namespace BECore::UIWebDetail {

    constexpr StringView kCssSource = "css";
    constexpr StringView kHtmlSource = "html";

    // The kinds of element the compile writes
    CORE_ENUM(WebKind, uint8_t, Group, Panel, Scroll, Label, Button, Image, Segmented, Pages, List, Table, Tree, Windows, Toggle, Slider, Progress, Input, Chart)

    // The part of a `data-widget="table"` an element is, by its place: the two children of the table and their children
    CORE_ENUM(TableRole, uint8_t, None, Header, Row, HeaderCell, RowCell)

    inline const char* TypeName(WebKind kind) {
        switch (kind) {
            case WebKind::Panel:
                return "UIPanel";
            case WebKind::Scroll:
                return "UIScrollView";
            case WebKind::Segmented:
                return "UISegmented";
            case WebKind::Pages:
                return "UIPages";
            case WebKind::List:
                return "UIListView";
            case WebKind::Table:
                return "UITable";
            case WebKind::Tree:
                return "UITreeView";
            case WebKind::Windows:
                return "UIWindowLayer";
            case WebKind::Progress:
                return "UIProgressBar";
            case WebKind::Group:
            case WebKind::Label:   // a `UIElement` with a `UITextComponent`
            case WebKind::Image:   // a `UIElement` with a `UIImageComponent`
            case WebKind::Button:  // written by `WriteButton`, a composed `UIElement`
            case WebKind::Toggle:  // by `WriteToggle`
            case WebKind::Slider:  // by `WriteSlider`
            case WebKind::Input:   // by `WriteInput`
            case WebKind::Chart:   // by `WriteChart`
                break;
        }
        return "UIElement";
    }

    template <size_t N>
    bool IsKeyOf(const StringView (&keys)[N], StringView key) {
        return std::find(std::begin(keys), std::end(keys), key) != std::end(keys);
    }

    struct WebNode {
        int html = UIHtmlNode::kNoNode;
        WebKind kind = WebKind::Group;
        TableRole role = TableRole::None;
        String name;
        int parent = -1;
        Vector<int> children;
        String text;
        Vector<int> series;  ///< of a chart: the HTML nodes of its series
    };

    /// The attributes of one `<element>` in the order they are written; setting a key again replaces its value in place
    class Attrs {
    public:
        void Set(StringView key, String value) {
            for (auto& entry : _entries) {
                if (entry.first == key) {
                    entry.second = std::move(value);
                    return;
                }
            }
            _entries.emplace_back(String(key), std::move(value));
        }

        [[nodiscard]] const String* Find(StringView key) const {
            for (const auto& entry : _entries) {
                if (entry.first == key) {
                    return &entry.second;
                }
            }
            return nullptr;
        }

        void Remove(StringView key) {
            eastl::erase_if(_entries, [key](const Pair<String, String>& entry) { return entry.first == key; });
        }

        [[nodiscard]] const Vector<Pair<String, String>>& Entries() const {
            return _entries;
        }

    private:
        Vector<Pair<String, String>> _entries;
    };

    inline String Number(float value) {
        return Format("{}", value + 0.0f);  // + 0 turns -0 into 0
    }

    // A share of the parent as a percent length. Rounded to a hundredth of a percent: the float product of a share and 100 is not exact (0.6 would be written 60.000004%)
    inline String Percent(float share) {
        return Format("{}%", std::round(share * 10000.0f) / 100.0f);
    }

    // A component an attribute of the page makes (`data-badge`, `data-open`...) has its fields among the attributes of the node, under keys of their own (`bind` and `color`
    // there are the element's), and the writers move them into it
    struct ComponentKey {
        StringView attribute;
        StringView field;
    };
    constexpr ComponentKey kWindowButtonKeys[] = {{"windowOpen", "open"}, {"windowClose", "close"}};  // `data-open` and `data-close`; either one makes the component
    constexpr const char* kWindowButtonAttributes[] = {"data-open", "data-close"};
    // What a header cell and the row template of a table become. The column component is made by its marker, with no field of its own too; the clicker of a row by its action
    constexpr StringView kColumnKey = "column";
    constexpr ComponentKey kColumnFields[] = {{"columnSortKey", "sortKey"}, {"columnResizable", "resizable"}};
    constexpr ComponentKey kRowClickerKeys[] = {{"rowAction", "action"}, {"rowValue", "value"}, {"rowDisabled", "disabled"}};
    // Under this key and the number of the series, among the attributes of a chart's node, is the colour of each series, so a variant or a state that changes one is reported as
    // any other change
    constexpr StringView kSeriesColorKey = "series background ";
    constexpr const char* kSeriesAttribute = "data-series";  // makes a child of a chart one of its series
    // The fields of the `UITransitionComponent` a `transition` makes (written as attributes of the node, moved into the component by the writers)
    constexpr StringView kTransitionKeys[] = {"fade", "scaleFrom", "slideX", "slideY", "duration", "ease", "inputDuringTransition"};

    /// The names of the elements of one document: the ids of the page, which the tree takes first, and the made-up ones of the elements a variant has to find
    class ElementNames {
    public:
        /// False when the name is taken already
        [[nodiscard]] bool Take(const String& name) {
            return _usedNames.insert(name).second;
        }

        [[nodiscard]] String Unique(const String& tag) {
            // The names tried before are taken (an id of the document may be `div-7`), so counting goes on where the last call stopped: one call per element must not
            // start at 1 again
            int& suffix = _nextNameSuffix[tag];
            while (true) {
                String candidate = Format("{}-{}", tag.c_str(), ++suffix);
                if (Take(candidate)) {
                    return candidate;
                }
            }
        }

    private:
        HashSet<String> _usedNames;
        HashMap<String, int> _nextNameSuffix;  ///< per tag, where Unique goes on counting
    };

    /// What a variant changes of one node
    struct Override {
        int node = -1;
        Vector<Pair<String, String>> values;
    };

    struct VariantOutput {
        int media = -1;                         ///< index into the media blocks of the sheet, -1 none
        const UIWebStateSet* states = nullptr;  ///< null: none
        Vector<Override> overrides;
    };

}  // namespace BECore::UIWebDetail
