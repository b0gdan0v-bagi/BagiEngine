#pragma once

#include <BECore/UI/UIHtmlParser.h>
#include <BECore/Utils/EnumUtils.h>

/// The tree `UIWebCompiler` builds of a page and the attributes it gives each node, between the style sheets and the XML
namespace BECore::UIWebDetail {

    constexpr StringView kCssSource = "css";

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

    // What `data-badge` and `data-counter` become. Among the attributes of a node the keys have names of their own (`bind` and `color` are the element's), and the writers move
    // them into the component; the first key of each is what makes the component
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
    constexpr StringView kSeriesColorKey = "series background ";

}  // namespace BECore::UIWebDetail
