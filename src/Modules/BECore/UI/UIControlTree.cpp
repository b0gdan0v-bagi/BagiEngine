#include "UIControlTree.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/Utf8.h>
#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIChoice.h>
#include <BECore/UI/UIControl.h>
#include <BECore/UI/UIControlAnswers.h>
#include <BECore/UI/UIControlCanvases.h>
#include <BECore/UI/UICounterComponent.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIPages.h>
#include <BECore/UI/UIProgressBar.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UISegmented.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UITableColumnComponent.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UIToggleComponent.h>
#include <BECore/UI/UITouchButtonComponent.h>
#include <BECore/UI/UITouchLookComponent.h>
#include <BECore/UI/UITouchStickComponent.h>
#include <BECore/UI/UITreeView.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIWindowButtonComponent.h>
#include <BECore/UI/UIWindows.h>

namespace BECore {

    namespace {

        constexpr size_t kCornerCount = 4;

        UIShadowAnswer BuildShadow(const UIShadowSpec& shadow) {
            UIShadowAnswer answer;
            answer.blur = shadow.blur;
            answer.color = ToArenaString(UIText::FormatColor(shadow.color));
            answer.offsetX = shadow.offsetX;
            answer.offsetY = shadow.offsetY;
            answer.spread = shadow.spread;
            return answer;
        }

        /// The authored box style, each setting only when it differs from the default (the state shifts of a button are paint, not reported, like `color`). Nothing for the default style
        Optional<UIBoxAnswer> BuildBox(const UIBoxStyle& box) {
            const UIBoxStyle defaults;
            if (box == defaults) {
                return std::nullopt;
            }
            UIBoxAnswer answer;
            if (!(box.cornerRadius == defaults.cornerRadius)) {
                ArenaVector<double> radii;
                radii.reserve(kCornerCount);
                radii.push_back(box.cornerRadius.topLeft);
                radii.push_back(box.cornerRadius.topRight);
                radii.push_back(box.cornerRadius.bottomRight);
                radii.push_back(box.cornerRadius.bottomLeft);
                answer.cornerRadius = std::move(radii);
            }
            if (box.borderWidth != defaults.borderWidth) {
                answer.borderWidth = box.borderWidth;
            }
            if (!ColorsEqual(box.borderColor, defaults.borderColor)) {
                answer.borderColor = ToArenaString(UIText::FormatColor(box.borderColor));
            }
            if (box.gradientDirection != defaults.gradientDirection || !ColorsEqual(box.gradientColor, defaults.gradientColor)) {
                UIBoxGradientAnswer gradient;
                gradient.color = ToArenaString(UIText::FormatColor(box.gradientColor));
                gradient.direction = box.gradientDirection;
                answer.gradient = std::move(gradient);
            }
            if (!(box.shadow == defaults.shadow)) {
                answer.shadow = BuildShadow(box.shadow);
            }
            if (!(box.glow == defaults.glow)) {
                answer.glow = BuildShadow(box.glow);
            }
            if (!ColorsEqual(box.highlight, defaults.highlight)) {
                answer.highlight = ToArenaString(UIText::FormatColor(box.highlight));
            }
            return answer;
        }

        /// The first component of type `T` that `accept` takes, in the descendants of `element` (depth first, in the order of the children). It does not go through an element with a
        /// `UIInputClicker`: that is another button, and what it shows is its own
        template <class T, class Accept>
        const T* FindInDescendants(const UIElement& element, const Accept& accept) {
            for (const auto& child : element.GetShownChildren()) {
                if (child->GetComponent<UIInputClicker>() != nullptr) {
                    continue;
                }
                if (const auto* component = child->GetComponent<T>(); component != nullptr && accept(*component)) {
                    return component;
                }
                if (const T* found = FindInDescendants<T>(*child, accept)) {
                    return found;
                }
            }
            return nullptr;
        }

        /// The button-like facts of an element that is composed (a button is not a class): the type names of its components and what its text, clicker, image and tooltip say.
        /// Only what the element has: a plain element gets nothing. A clicker element with no text or image of its own answers
        /// `text` and `icon` from the first descendant that has one (the caption and the icon child of a button made of children)
        void FillComponents(const UIElement& element, UITreeElement& out) {
            if (element.components.empty()) {
                return;
            }
            ArenaVector<TextView> types;
            types.reserve(element.components.size());
            for (const auto& component : element.components) {
                types.push_back(TextView(component->GetTypeMeta().typeName));
            }
            out.components = std::move(types);
            const bool hasClicker = element.GetComponent<UIInputClicker>() != nullptr;
            // The element the text stands on: what replaces the text (a dropdown's chosen caption, a counter) is asked from it
            const UIElement* captioned = hasClicker ? UIChoice::FindCaptionElement(element) : &element;
            if (const auto* caption = captioned != nullptr ? captioned->GetComponent<UITextComponent>() : nullptr) {
                out.text = ToArenaString(caption->GetDisplayText(*captioned));  // as shown
            }
            if (const auto* clicker = element.GetComponent<UIInputClicker>()) {
                out.action = clicker->action;
                out.disabled = element.IsDisabled();
                out.value = clicker->value;
                out.selected = element.selected;
            }
            const UIImageComponent* image = element.GetComponent<UIImageComponent>();
            if (image == nullptr && hasClicker) {
                image = FindInDescendants<UIImageComponent>(element, [](const UIImageComponent& found) { return !found.sprite.Empty(); });
            }
            if (image != nullptr && !image->sprite.Empty()) {
                out.icon = image->sprite;
            }
            const String& tooltip = element.GetTooltipText();
            if (!tooltip.empty()) {
                out.tooltip = TextView(tooltip);
            }
        }

        /// The badge and the counter of an element, as they are now
        void FillBadgeAndCounter(UIElement& element, UITreeElement& out) {
            if (auto* badge = element.GetComponent<UIBadgeComponent>()) {
                UIBadgeAnswer answer;
                answer.bind = badge->bind;
                answer.count = badge->GetCount();
                answer.kind = badge->kind;
                out.badge = std::move(answer);
            }
            if (auto* counter = element.GetComponent<UICounterComponent>()) {
                static_cast<void>(counter->GetTextOverride(element));  // brings the number to now, also with no text component to ask for it
                UICounterAnswer answer;
                answer.bind = counter->bind;
                // A counter with no rect keeps the state it left with, so it would be "rolling" for as long as it is hidden
                answer.rolling = !element.rect.IsEmpty() && counter->IsRolling();
                answer.target = TextView(UIChoice::GetBoundValue(counter->bind));
                out.counter = std::move(answer);
            }
        }

        /// What a chart says, read from the store now: no draw has to follow a new point
        UIChartAnswer BuildChart(UIChartComponent& chart) {
            UIChartAnswer answer;
            const UIChartData& data = CoreManager::GetUIChartData();
            const size_t count = std::min(chart.series.size(), UIChartComponent::kMaxShownSeries);
            answer.series.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                UIChartSeriesAnswer series;
                series.data = chart.series[i].data;
                series.label = ToArenaString(chart.GetSeriesName(i));
                const UIChartPoints points = data.Read(series.data);
                series.count = static_cast<uint32_t>(points.size());
                if (!points.empty()) {
                    const UIChartPoint& newest = points[points.size() - 1];
                    UIChartPointAnswer last;
                    last.x = newest.x;
                    last.y = newest.y;
                    series.last = last;
                }
                answer.series.push_back(std::move(series));
            }
            const UIChartComponent::Ranges ranges = chart.ResolveRanges();
            answer.x.min = ranges.x.min;
            answer.x.max = ranges.x.max;
            answer.y.min = ranges.y.min;
            answer.y.max = ranges.y.max;
            answer.moved = chart.IsViewMoved();
            if (!chart.heatmap.Empty()) {
                UIChartHeatmapAnswer heatmap;
                heatmap.data = chart.heatmap;
                const UIChartGrid grid = data.ReadGrid(chart.heatmap);
                heatmap.columns = grid.columns;
                heatmap.rows = grid.rows;
                if (const Optional<UIChartMath::Range> scale = chart.ResolveScale()) {
                    heatmap.min = scale->min;
                    heatmap.max = scale->max;
                }
                answer.heatmap = heatmap;
            }
            UIChartPointerAnswer pointer;
            const Optional<UIChartPoint> under = chart.ReadPointer(
                [&pointer](UIChartHeatmap::Index at, float value) {
                    UIChartCellAnswer cell;
                    cell.column = at.column;
                    cell.row = at.row;
                    cell.value = value;
                    pointer.cell = cell;
                },
                [&pointer, &chart](size_t index, const UIChartPoint& found) {
                    UIChartReadAnswer point;
                    point.data = chart.series[index].data;
                    point.x = found.x;
                    point.y = found.y;
                    pointer.points.push_back(point);
                });
            if (under) {
                pointer.x = under->x;
                pointer.y = under->y;
                answer.pointer = std::move(pointer);
            }
            return answer;
        }

        /// The place of byte @p offset of @p text, counted in code points
        uint32_t CodePointAt(StringView text, size_t offset) {
            return static_cast<uint32_t>(Utf8::CountCodePoints(text.substr(0, offset)));
        }

        /// What a text field says: its value is the element's `text`, and its variable and action stand for those of the clicker beside it. Reads the variable now
        void FillTextField(const UIElement& element, const UITextFieldComponent& field, const UIElement* focused, UITreeElement& out) {
            const UITextEdit& edit = field.GetEdit();
            const StringView value = edit.GetText();
            out.text = ToArenaString(value);
            out.bind = field.bind;
            out.action = field.action;
            out.value.reset();
            out.disabled = element.IsDisabled();
            out.focused = &element == focused;
            out.caret = CodePointAt(value, edit.GetCaret());
            if (edit.HasSelection()) {
                out.anchor = CodePointAt(value, edit.GetAnchor());
            }
            if (!edit.GetComposition().empty()) {
                out.composition = ToArenaString(edit.GetComposition());
            }
            if (!field.placeholder.empty()) {
                out.placeholder = ToArenaString(field.GetShownPlaceholder());
            }
            if (field.maxLength > 0) {
                out.maxLength = field.maxLength;
            }
        }

        /// A deeper tree is cut at this depth: the generated writer fails the whole answer past `JsonWriter::kMaxDepth`, and a real screen is far from the cap, so it only
        /// protects against a hostile or broken file. An element with children at the cap has none left in the answer and `truncated`
        constexpr size_t kMaxElementDepth = 100;
        /// The containers above the elements (the answer, `canvases`, a canvas, `elements`): a margin, not a count
        constexpr size_t kContainersAboveElements = 8;
        static_assert(2 * kMaxElementDepth + kContainersAboveElements < JsonWriter::kMaxDepth, "the cap must leave the writer's depth to the answer around the tree");

        UIScrollAnswer BuildScroll(const UIScrollView& view) {
            UIScrollAnswer answer;
            answer.axis = view.scrollAxis;
            answer.contentExtent = view.GetContentExtent();
            answer.maxOffset = view.GetMaxOffset();
            answer.moving = view.GetMotion().IsMoving();
            answer.offset = view.GetOffset();
            answer.snap = view.snap;
            answer.viewExtent = view.GetViewExtent();
            return answer;
        }

        UIListAnswer BuildList(const UIListView& list) {
            UIListAnswer answer;
            answer.bind = list.bind;
            answer.columns = list.GetColumns();
            answer.count = list.GetItemCount();
            answer.first = list.GetFirstShown();
            answer.shown = static_cast<uint32_t>(list.GetShownChildren().size());
            return answer;
        }

        /// The words of `sort`
        struct SortNames {
            static constexpr auto ascending = "asc"_intern;
            static constexpr auto descending = "desc"_intern;
        };

        UITableAnswer BuildTable(const UITable& table) {
            UITableAnswer answer;
            const UIElement* header = table.GetHeader();
            if (header == nullptr) {
                return answer;
            }
            answer.columns.reserve(header->children.size());
            for (size_t i = 0; i < header->children.size(); ++i) {
                const auto& cell = header->children[i];
                UITableColumnAnswer column;
                column.name = cell->name;
                column.width = table.GetColumnWidthAt(i);
                if (const auto* component = cell->GetComponent<UITableColumnComponent>()) {
                    column.resizable = component->resizable && !cell->IsDisabled();
                    if (!component->sortKey.Empty()) {
                        column.sortKey = component->sortKey;
                    }
                    if (const UITableSort sort = component->GetSort(); sort != UITableSort::None) {
                        column.sort = sort == UITableSort::Ascending ? PoolString(SortNames::ascending) : PoolString(SortNames::descending);
                    }
                }
                answer.columns.push_back(std::move(column));
            }
            return answer;
        }

        /// Says of each cell of @p row, described in @p out, which column of @p header it stands in
        void MarkColumns(const UIElement& header, const UIElement& row, UITreeElement& out) {
            const size_t count = std::min({header.children.size(), row.children.size(), out.children.size()});
            for (size_t i = 0; i < count; ++i) {
                out.children[i].column = header.children[i]->name;
            }
        }

        /// What only the table knows of the header cells and the rows: the columns of their cells and what it marks as `selected`, for elements with no clicker too. @p out describes the table,
        /// as deep as the cap let it go
        void MarkTableParts(const UITable& table, UITreeElement& out) {
            const UIElement* header = table.GetHeader();
            if (header == nullptr) {
                return;
            }
            const auto parts = table.GetShownChildren();
            for (size_t i = 0; i < std::min(parts.size(), out.children.size()); ++i) {
                const UIElement& part = *parts[i];
                UITreeElement& described = out.children[i];
                if (&part == header) {
                    MarkColumns(*header, *header, described);
                    for (size_t k = 0; k < std::min(header->children.size(), described.children.size()); ++k) {
                        const UIElement& cell = *header->children[k];
                        if (const auto* column = cell.GetComponent<UITableColumnComponent>(); column != nullptr && !column->sortKey.Empty()) {
                            described.children[k].selected = cell.selected;
                        }
                    }
                    continue;
                }
                const auto rows = part.GetShownChildren();
                for (size_t k = 0; k < std::min(rows.size(), described.children.size()); ++k) {
                    MarkColumns(*header, *rows[k], described.children[k]);
                    if (!table.selectionBind.Empty()) {
                        described.children[k].selected = rows[k]->selected;
                    }
                }
            }
        }

        UITreeViewAnswer BuildTreeView(const UITreeView& tree) {
            UITreeViewAnswer answer;
            answer.multiSelect = tree.multiSelect;
            if (const PoolString renaming = tree.GetRenaming(); !renaming.Empty()) {
                answer.renaming = renaming;
            }
            return answer;
        }

        /// What only the tree knows of its rows, described in @p out as deep as the cap let it go
        void MarkTreeRows(const UITreeView& tree, UITreeElement& out) {
            const auto rows = tree.GetRows();
            const auto shown = tree.GetShownChildren();
            const size_t first = tree.GetFirstShown();
            for (size_t i = 0; i < std::min(shown.size(), out.children.size()) && first + i < rows.size(); ++i) {
                const UITreeRow& row = rows[first + i];
                UITreeElement& described = out.children[i];
                described.node = row.key;
                described.depth = row.depth;
                described.selected = shown[i]->selected;
                if (row.hasChildren) {
                    described.expanded = row.expanded;
                }
            }
        }

        void FillStates(const UIElement& element, UITreeElement& out) {
            element.ForEachStateOn([&out](PoolString state) {
                if (!out.states) {
                    out.states.emplace();
                }
                if (eastl::find(out.states->begin(), out.states->end(), state) == out.states->end()) {
                    out.states->push_back(state);
                }
            });
            if (out.states) {
                eastl::sort(out.states->begin(), out.states->end(), [](PoolString a, PoolString b) { return a.ToStringView() < b.ToStringView(); });
            }
        }

        /// What every element says of itself, whatever it is made of: its flags, where the last draw put it, its box and states
        void FillBasics(const UIElement& element, const UICanvasResolved* resolved, const Optional<Rect>& cut, UITreeElement& out) {
            out.type = TextView(element.GetTypeMeta().typeName);
            out.name = element.name;
            out.interactive = element.IsInteractive();
            out.blocksInput = element.blocksInput;
            out.hovered = element.hovered;
            out.pressed = element.pressed || element.held;
            if (resolved != nullptr) {
                const Rect& rect = element.rect;
                out.visible = !rect.IsEmpty();
                out.rect = rect;
                out.outputRect = resolved->transform.ToOutput(rect.x, rect.y, rect.w, rect.h);
                if (!rect.IsEmpty() && UICanvasLayout::CutRect(rect, cut).IsEmpty()) {
                    out.clipped = true;
                }
                if (const UIScrollView* view = element.AsScrollView()) {
                    out.scroll = BuildScroll(*view);
                }
            }
            if (!element.active.rect.region.Empty()) {
                // The name, published or not: a client reads the cause of a MissingRegion in `issues` here
                out.region = element.active.rect.region;
            }
            out.box = BuildBox(element.box);
            FillStates(element, out);
        }

        /// The window button and the chart of an element, as they are now
        void FillWindowButtonAndChart(UIElement& element, UITreeElement& out) {
            if (const auto* button = element.GetComponent<UIWindowButtonComponent>()) {
                UIWindowButtonAnswer answer;
                answer.close = button->close;
                answer.open = button->open;
                out.window = answer;
            }
            if (auto* chart = element.GetComponent<UIChartComponent>()) {
                out.chart = BuildChart(*chart);
            }
        }

        /// The controls that are classes of their own: pages, a choice group, a dropdown, a progress bar. A group and a dropdown apply their variable to their children, so the
        /// children are described after this
        void FillClassControls(UIElement& element, UITreeElement& out) {
            if (auto* pages = element.AsPages()) {
                out.bind = pages->bind;
                out.selectedValue = TextView(UIChoice::GetBoundValue(pages->bind));
            }
            if (auto* group = element.Cast<UISegmented>()) {
                // The segments take `selected` and `groupDisabled` at the draw; apply them now so the tree shows the variable as it is, not as of the last draw
                group->SyncChildren();
                out.bind = group->bind;
                out.selectedValue = TextView(group->GetSelectedValue());
                out.disabled = group->disabled;
            }
            if (auto* dropdown = element.Cast<UIDropdown>()) {
                // Like the group: the options take `selected` now, and the children below are described after this, so they show the variable as it is
                dropdown->SyncChildren();
                out.bind = dropdown->bind;
                out.selectedValue = TextView(dropdown->GetSelectedValue());
                out.open = dropdown->IsPopupOpen();
                out.action = dropdown->action;
                out.disabled = dropdown->disabled;
            }
            if (const auto* bar = element.Cast<UIProgressBar>()) {
                out.bind = bar->bind;
                out.minValue = bar->minValue;
                out.maxValue = bar->maxValue;
                out.fraction = bar->GetFraction();
            }
        }

        /// The controls that are components: toggle, slider, touch controls, text field. After `FillComponents`, whose clicker fields they replace
        void FillControlComponents(const UIElement& element, const UIElement* focused, UITreeElement& out) {
            // The toggle and the slider read the variable now, not as of the last draw. After `FillComponents`, so the `action` they carry replaces the empty one of the clicker beside
            // them. A toggle's `text` is its caption, found by `FillComponents` below the row's clicker
            if (const auto* toggle = element.GetComponent<UIToggleComponent>()) {
                out.bind = toggle->bind;
                out.onValue = toggle->onValue;
                out.offValue = toggle->offValue;
                out.checked = toggle->IsOn();
                out.action = toggle->action;
                out.disabled = element.IsDisabled();
            }
            if (const auto* slider = element.GetComponent<UISliderComponent>()) {
                out.bind = slider->bind;
                out.minValue = slider->minValue;
                out.maxValue = slider->maxValue;
                out.step = slider->step;
                out.value.reset();  // a slider's number is `sliderValue`: `value` is the string of the clicker beside it
                out.sliderValue = slider->GetValue();
                out.fraction = slider->GetFraction();
                out.action = slider->action;
                out.disabled = element.IsDisabled();
            }
            if (const auto* stick = element.GetComponent<UITouchStickComponent>()) {
                out.axisX = stick->axisX;
                out.axisY = stick->axisY;
                out.disabled = element.IsDisabled();
            }
            if (const auto* touch = element.GetComponent<UITouchButtonComponent>()) {
                out.action = touch->action;
                out.disabled = element.IsDisabled();
            }
            if (const auto* look = element.GetComponent<UITouchLookComponent>()) {
                out.sensitivity = look->sensitivity;
                out.disabled = element.IsDisabled();
            }
            if (const auto* field = element.GetComponent<UITextFieldComponent>()) {
                FillTextField(element, *field, focused, out);
            }
        }

        /// The views of many items an element is, each null when it is none
        struct ItemViews {
            const UIListView* list = nullptr;
            UITable* table = nullptr;
            UITreeView* tree = nullptr;
        };

        /// Describes the list, the table and the tree view the element is, before its children: a table makes and marks them first
        ItemViews FillItemViews(UIElement& element, const UICanvasResolved* resolved, UITreeElement& out) {
            ItemViews views;
            views.list = element.AsListView();
            if (views.list != nullptr) {
                out.list = BuildList(*views.list);
            }
            views.table = element.AsTable();
            if (views.table != nullptr) {
                if (resolved == nullptr) {
                    views.table->SyncParts();  // no layout has made the header row and the rows its shown children yet
                }
                // Like the group: the header cells and the rows take `selected` at the draw, apply it now
                views.table->SyncState();
                out.table = BuildTable(*views.table);
            }
            views.tree = element.AsTreeView();
            if (views.tree != nullptr) {
                // Like the table: the rows take `selected` at the draw, apply it now
                views.tree->SyncState();
                out.treeView = BuildTreeView(*views.tree);
            }
            return views;
        }

        /// Fills @p out from @p element and its subtree; @p depth is 1 for an element of the canvas, @p focused the element of the canvas that is typed into, @p cut the clip of the scroll
        /// views the element is in (UICanvasLayout::CutBelow)
        void BuildElement(UIElement& element, const UICanvasResolved* resolved, const UIElement* focused, const Optional<Rect>& cut, size_t depth, UITreeElement& out) {
            FillBasics(element, resolved, cut, out);
            FillComponents(element, out);
            FillBadgeAndCounter(element, out);
            FillWindowButtonAndChart(element, out);
            FillClassControls(element, out);
            FillControlComponents(element, focused, out);
            const ItemViews views = FillItemViews(element, resolved, out);
            const auto shown = element.GetShownChildren();
            if (depth >= kMaxElementDepth) {
                if (!shown.empty()) {
                    out.truncated = true;
                }
                return;
            }
            out.children.reserve(shown.size());
            const Optional<Rect> below = UICanvasLayout::CutBelow(element, cut);
            for (size_t i = 0; i < shown.size(); ++i) {
                out.children.emplace_back();
                if (views.list != nullptr) {
                    out.children.back().index = views.list->GetFirstShown() + static_cast<uint32_t>(i);
                }
                BuildElement(*shown[i], resolved, focused, below, depth + 1, out.children.back());
            }
            if (views.table != nullptr) {
                MarkTableParts(*views.table, out);
            }
            if (views.tree != nullptr) {
                MarkTreeRows(*views.tree, out);
            }
        }

        UILayoutIssueAnswer BuildIssue(const UILayoutIssue& issue) {
            UILayoutIssueAnswer answer;
            answer.element = issue.element;
            answer.kind = issue.kind;
            answer.other = issue.other;
            answer.rect = issue.rect;
            if (!issue.state.Empty()) {
                answer.state = issue.state;
            }
            return answer;
        }

        /// The regions the game published, also before the first draw (they do not depend on one), sorted by name
        ArenaVector<UIRegionAnswer> BuildRegions(const UIRegionSet& regions) {
            ArenaVector<UIRegionAnswer> answer;
            answer.reserve(regions.Size());
            for (const UIRegionSet::Entry& entry : regions) {
                UIRegionAnswer region;
                region.name = entry.name;
                region.rect = entry.rect;
                answer.push_back(std::move(region));
            }
            eastl::sort(answer.begin(), answer.end(), [](const UIRegionAnswer& a, const UIRegionAnswer& b) { return a.name.ToStringView() < b.name.ToStringView(); });
            return answer;
        }

        UICanvasAnswer BuildCanvas(const CanvasEntry& entry, const Scene& scene) {
            // Before anything is described: the check of the states lays the canvas out again, which may rewrite the texts of list items that the answer views
            const auto issues = entry.canvas->ValidateLayoutStates();
            const UICanvasComponent& canvas = *entry.canvas;
            const UICanvasLayout& layout = canvas.GetLayout();
            UICanvasAnswer answer;
            answer.node = entry.node;
            answer.space = canvas._space;
            answer.visible = canvas.IsShown() && canvas.IsEnabled();
            answer.modal = canvas._modal;
            answer.inputEnabled = canvas._inputEnabled;
            answer.takesInput = canvas.TakesInput();
            answer.inputOrder = canvas.GetInputOrder();
            answer.laidOut = layout.HasLayout();
            answer.regions = BuildRegions(layout.regions);
            if (canvas._space == CanvasSpace::SceneView) {
                // The view the scene drew with last: the canvas is laid out against it
                const ActiveSceneView view = scene.GetActiveView();
                UICanvasViewAnswer viewAnswer;
                viewAnswer.height = view.height;
                viewAnswer.name = view.name;
                viewAnswer.width = view.width;
                answer.view = std::move(viewAnswer);
            }

            const UICanvasResolved* resolved = layout.HasLayout() ? &layout.GetResolved() : nullptr;
            if (resolved != nullptr) {
                answer.scale = resolved->scale;
                answer.bounds = resolved->bounds;
                answer.safeBounds = resolved->safeBounds;
                answer.contentBounds = resolved->contentBounds;
            }
            answer.elements.reserve(layout.root->children.size());
            const UIElement* focused = canvas.GetTextFocus();
            const Optional<Rect> cut = UICanvasLayout::CutBelow(*layout.root, {});
            for (const auto& child : layout.root->children) {
                answer.elements.emplace_back();
                BuildElement(*child, resolved, focused, cut, 1, answer.elements.back());
            }

            answer.issues.reserve(issues.size());
            for (const UILayoutIssue& issue : issues) {
                answer.issues.push_back(BuildIssue(issue));
            }
            return answer;
        }

        UIWindowsAnswer BuildWindows(const UIWindows& windows) {
            UIWindowsAnswer answer;
            answer.stack.reserve(windows.GetStack().size());
            for (const UIOpenWindow& open : windows.GetStack()) {
                answer.stack.push_back(open.window);
            }
            answer.queue.reserve(windows.GetQueue().size());
            for (const UIQueuedWindow& queued : windows.GetQueue()) {
                UIQueuedWindowAnswer entry;
                entry.value = queued.value;
                entry.window = queued.window;
                answer.queue.push_back(entry);
            }
            return answer;
        }
    }  // namespace

    void HandleUITree(ControlCall& call) {
        Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
        if (scene == nullptr) {
            call.Fail(UIControlErrors::kNoScene, "there is no active scene");
            return;
        }
        Vector<CanvasEntry> canvases;
        CollectCanvases(scene->GetRootNode(), canvases);

        UITreeAnswer answer;
        answer.scene = scene->GetName();
        answer.canvases.reserve(canvases.size());
        for (const CanvasEntry& entry : canvases) {
            answer.canvases.push_back(BuildCanvas(entry, *scene));
        }
        answer.windows = BuildWindows(CoreManager::GetUIWindows());
        call.ReplyObject(answer);
    }

}  // namespace BECore
