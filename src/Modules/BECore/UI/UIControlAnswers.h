#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UIBoxMesh.h>
#include <BECore/UI/UICanvasScaler.h>
#include <BECore/UI/UILayoutValidator.h>
#include <BECore/UI/UIScrollView.h>
#include <cstdint>

namespace BECore {

    // The answers of `ui_tree`, `ui_click`, `ui_type` and `ui_back` (`UIControlTree.cpp`, `UIControlInput.cpp`). A float of the engine is a double here, so the text of the widened float stays (`0.1f`
    // is `0.10000000149011612`). Text the handler formats or an element may rebuild is an `ArenaString`; a `TextView` looks at text the element, the variable table or the handler holds until the
    // answer is written

    /// A region the game published for a canvas, in canvas units
    struct UIRegionAnswer {
        BE_CLASS(UIRegionAnswer)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD Rect rect;
    };

    /// The view a `SceneView` canvas is laid out against: an empty `name` is the default view
    struct UICanvasViewAnswer {
        BE_CLASS(UICanvasViewAnswer)

        BE_REFLECT_FIELD double height = 0.0;
        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD double width = 0.0;
    };

    /// A finding of the layout validator: `UILayoutIssue` without the `source` pointer
    struct UILayoutIssueAnswer {
        BE_CLASS(UILayoutIssueAnswer)

        BE_REFLECT_FIELD PoolString element;
        BE_REFLECT_FIELD UILayoutIssueKind kind = UILayoutIssueKind::OutsideCanvas;
        BE_REFLECT_FIELD PoolString other;
        BE_REFLECT_FIELD Rect rect;
        /// The named state the finding needs; absent for one the canvas has as it stands
        BE_REFLECT_FIELD Optional<PoolString> state;
    };

    struct UIBoxGradientAnswer {
        BE_CLASS(UIBoxGradientAnswer)

        BE_REFLECT_FIELD ArenaString color;
        BE_REFLECT_FIELD UIGradientDirection direction = UIGradientDirection::None;
    };

    /// A shadow or a glow of a box
    struct UIShadowAnswer {
        BE_CLASS(UIShadowAnswer)

        BE_REFLECT_FIELD double blur = 0.0;
        BE_REFLECT_FIELD ArenaString color;
        BE_REFLECT_FIELD double offsetX = 0.0;
        BE_REFLECT_FIELD double offsetY = 0.0;
        BE_REFLECT_FIELD double spread = 0.0;
    };

    /// The authored box style of an element: each member only when it differs from the default `UIBoxStyle`
    struct UIBoxAnswer {
        BE_CLASS(UIBoxAnswer)

        BE_REFLECT_FIELD Optional<ArenaString> borderColor;
        BE_REFLECT_FIELD Optional<double> borderWidth;
        /// Top left, top right, bottom right, bottom left
        BE_REFLECT_FIELD Optional<ArenaVector<double>> cornerRadius;
        BE_REFLECT_FIELD Optional<UIShadowAnswer> glow;
        BE_REFLECT_FIELD Optional<UIBoxGradientAnswer> gradient;
        BE_REFLECT_FIELD Optional<ArenaString> highlight;
        BE_REFLECT_FIELD Optional<UIShadowAnswer> shadow;
    };

    /// The state of a scroll view (`UIScrollView`) as it is now: the offset and how far it goes, along `axis`, in canvas units. `moving`: it moves on by itself
    struct UIScrollAnswer {
        BE_CLASS(UIScrollAnswer)

        BE_REFLECT_FIELD UIScrollAxis axis = UIScrollAxis::Vertical;
        BE_REFLECT_FIELD double contentExtent = 0.0;
        BE_REFLECT_FIELD double maxOffset = 0.0;
        BE_REFLECT_FIELD bool moving = false;
        BE_REFLECT_FIELD double offset = 0.0;
        BE_REFLECT_FIELD UIScrollSnap snap = UIScrollSnap::None;
        BE_REFLECT_FIELD double viewExtent = 0.0;
    };

    /// The badge of an element (`UIBadgeComponent`): the count is that of the moment of the call, 0 draws nothing
    struct UIBadgeAnswer {
        BE_CLASS(UIBadgeAnswer)

        BE_REFLECT_FIELD PoolString bind;
        BE_REFLECT_FIELD uint32_t count = 0;
        BE_REFLECT_FIELD UIBadgeKind kind = UIBadgeKind::Dot;
    };

    /// The counter of an element (`UICounterComponent`): `target` is the variable as it is now, `rolling` whether the number shown is still on its way to it
    struct UICounterAnswer {
        BE_CLASS(UICounterAnswer)

        BE_REFLECT_FIELD PoolString bind;
        BE_REFLECT_FIELD bool rolling = false;
        BE_REFLECT_FIELD TextView target;
    };

    /// The windows a click opens and closes (`UIWindowButtonComponent`), "" for none
    struct UIWindowButtonAnswer {
        BE_CLASS(UIWindowButtonAnswer)

        BE_REFLECT_FIELD PoolString close;
        BE_REFLECT_FIELD PoolString open;
    };

    /// A list (`UIListView`) as the last layout left it: of its `count` items the `shown` ones from item `first` on exist, `columns` of them side by side
    struct UIListAnswer {
        BE_CLASS(UIListAnswer)

        BE_REFLECT_FIELD PoolString bind;
        BE_REFLECT_FIELD uint32_t columns = 0;
        BE_REFLECT_FIELD uint32_t count = 0;
        BE_REFLECT_FIELD uint32_t first = 0;
        BE_REFLECT_FIELD uint32_t shown = 0;
    };

    /// A column of a table (`UITable`): `name` is its header cell's, `width` what the last layout found (0 for a hidden column and before a layout), `sort` "asc" or "desc" while `sortBind`
    /// names `sortKey`
    struct UITableColumnAnswer {
        BE_CLASS(UITableColumnAnswer)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD bool resizable = false;
        BE_REFLECT_FIELD Optional<PoolString> sort;
        BE_REFLECT_FIELD Optional<PoolString> sortKey;
        BE_REFLECT_FIELD double width = 0.0;
    };

    /// A table (`UITable`): a column per header cell, in their order
    struct UITableAnswer {
        BE_CLASS(UITableAnswer)

        BE_REFLECT_FIELD ArenaVector<UITableColumnAnswer> columns;
    };

    /// A tree view (`UITreeView`), beside its `list`; `renaming` is the node whose row shows the rename field
    struct UITreeViewAnswer {
        BE_CLASS(UITreeViewAnswer)

        BE_REFLECT_FIELD bool multiSelect = false;
        BE_REFLECT_FIELD Optional<PoolString> renaming;
    };

    struct UIChartPointAnswer {
        BE_CLASS(UIChartPointAnswer)

        BE_REFLECT_FIELD double x = 0.0;
        BE_REFLECT_FIELD double y = 0.0;
    };

    struct UIChartRangeAnswer {
        BE_CLASS(UIChartRangeAnswer)

        BE_REFLECT_FIELD double max = 0.0;
        BE_REFLECT_FIELD double min = 0.0;
    };

    /// A series a chart draws, as the store holds it: `label` is what the legend calls it, `last` its newest point, absent without one
    struct UIChartSeriesAnswer {
        BE_CLASS(UIChartSeriesAnswer)

        BE_REFLECT_FIELD uint32_t count = 0;
        BE_REFLECT_FIELD PoolString data;
        BE_REFLECT_FIELD ArenaString label;
        BE_REFLECT_FIELD Optional<UIChartPointAnswer> last;
    };

    /// A cell of a chart's heat map, counted from 0 at the bottom left
    struct UIChartCellAnswer {
        BE_CLASS(UIChartCellAnswer)

        BE_REFLECT_FIELD uint32_t column = 0;
        BE_REFLECT_FIELD uint32_t row = 0;
        BE_REFLECT_FIELD double value = 0.0;
    };

    /// The grid a chart draws as a heat map: no columns when the store has none of that name; `max` and `min`, the ends of the colour scale, absent while nothing gives them
    struct UIChartHeatmapAnswer {
        BE_CLASS(UIChartHeatmapAnswer)

        BE_REFLECT_FIELD uint32_t columns = 0;
        BE_REFLECT_FIELD PoolString data;
        BE_REFLECT_FIELD Optional<double> max;
        BE_REFLECT_FIELD Optional<double> min;
        BE_REFLECT_FIELD uint32_t rows = 0;
    };

    /// The point of a series that is read under the pointer
    struct UIChartReadAnswer {
        BE_CLASS(UIChartReadAnswer)

        BE_REFLECT_FIELD PoolString data;
        BE_REFLECT_FIELD double x = 0.0;
        BE_REFLECT_FIELD double y = 0.0;
    };

    /// What is under the pointer on a chart's plot: `x` and `y` in the units of the data
    struct UIChartPointerAnswer {
        BE_CLASS(UIChartPointerAnswer)

        BE_REFLECT_FIELD Optional<UIChartCellAnswer> cell;
        BE_REFLECT_FIELD ArenaVector<UIChartReadAnswer> points;
        BE_REFLECT_FIELD double x = 0.0;
        BE_REFLECT_FIELD double y = 0.0;
    };

    /// A chart (`UIChartComponent`): its series and the ranges `x` and `y` the axes show for the data of this moment, drawn or not
    struct UIChartAnswer {
        BE_CLASS(UIChartAnswer)

        BE_REFLECT_FIELD Optional<UIChartHeatmapAnswer> heatmap;
        BE_REFLECT_FIELD bool moved = false;  ///< an axis holds a range a person zoomed or dragged it to
        BE_REFLECT_FIELD Optional<UIChartPointerAnswer> pointer;
        BE_REFLECT_FIELD ArenaVector<UIChartSeriesAnswer> series;
        BE_REFLECT_FIELD UIChartRangeAnswer x;
        BE_REFLECT_FIELD UIChartRangeAnswer y;
    };

    /**
     * @brief An element of `ui_tree` with its children.
     *
     * An `Optional` is set exactly where the facts exist: `visible`, `rect` and `outputRect` once the canvas is laid out, the rest by the components and the control class of the
     * element. A slider's number is `sliderValue`, not `value`: `value` is the string of a clicker. `caret` and `anchor` count code points of a text field's `text`.
     */
    struct UITreeElement {
        BE_CLASS(UITreeElement)

        BE_REFLECT_FIELD Optional<PoolString> action;
        BE_REFLECT_FIELD Optional<uint32_t> anchor;
        /// Of a touch stick: the axes it feeds, "" for none
        BE_REFLECT_FIELD Optional<PoolString> axisX;
        BE_REFLECT_FIELD Optional<PoolString> axisY;
        BE_REFLECT_FIELD Optional<UIBadgeAnswer> badge;
        BE_REFLECT_FIELD Optional<PoolString> bind;
        BE_REFLECT_FIELD bool blocksInput = false;
        BE_REFLECT_FIELD Optional<UIBoxAnswer> box;
        BE_REFLECT_FIELD Optional<uint32_t> caret;
        BE_REFLECT_FIELD Optional<UIChartAnswer> chart;
        BE_REFLECT_FIELD Optional<bool> checked;
        /// The element has a rect and all of it is cut away by a scroll view above it
        BE_REFLECT_FIELD Optional<bool> clipped;
        BE_REFLECT_FIELD ArenaVector<UITreeElement> children;
        /// Of a header cell and a row cell of a table: the `name` of its column
        BE_REFLECT_FIELD Optional<PoolString> column;
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> components;
        BE_REFLECT_FIELD Optional<ArenaString> composition;
        BE_REFLECT_FIELD Optional<UICounterAnswer> counter;
        /// Of a row of a tree view: its level, 0 for a child of the root
        BE_REFLECT_FIELD Optional<uint32_t> depth;
        BE_REFLECT_FIELD Optional<bool> disabled;
        /// Of a row of a tree view whose node has children
        BE_REFLECT_FIELD Optional<bool> expanded;
        BE_REFLECT_FIELD Optional<bool> focused;
        BE_REFLECT_FIELD Optional<double> fraction;
        BE_REFLECT_FIELD bool hovered = false;
        BE_REFLECT_FIELD Optional<PoolString> icon;
        /// Of the root element of a list's item: which item it shows
        BE_REFLECT_FIELD Optional<uint32_t> index;
        BE_REFLECT_FIELD bool interactive = false;
        /// Of a list alone; its `children` are the shown items
        BE_REFLECT_FIELD Optional<UIListAnswer> list;
        BE_REFLECT_FIELD Optional<uint32_t> maxLength;
        BE_REFLECT_FIELD Optional<double> maxValue;
        BE_REFLECT_FIELD Optional<double> minValue;
        BE_REFLECT_FIELD PoolString name;
        /// Of a row of a tree view: the key of its node
        BE_REFLECT_FIELD Optional<PoolString> node;
        BE_REFLECT_FIELD Optional<PoolString> offValue;
        BE_REFLECT_FIELD Optional<PoolString> onValue;
        BE_REFLECT_FIELD Optional<bool> open;
        BE_REFLECT_FIELD Optional<Rect> outputRect;
        BE_REFLECT_FIELD Optional<ArenaString> placeholder;
        BE_REFLECT_FIELD bool pressed = false;
        BE_REFLECT_FIELD Optional<Rect> rect;
        BE_REFLECT_FIELD Optional<PoolString> region;
        /// Of a scroll view, once the canvas is laid out
        BE_REFLECT_FIELD Optional<UIScrollAnswer> scroll;
        BE_REFLECT_FIELD Optional<bool> selected;
        BE_REFLECT_FIELD Optional<TextView> selectedValue;
        /// Of a look area: its mouse movement for each canvas unit of a drag
        BE_REFLECT_FIELD Optional<float> sensitivity;
        BE_REFLECT_FIELD Optional<double> sliderValue;
        /// The named states that are on for this element itself, sorted by name
        BE_REFLECT_FIELD Optional<ArenaVector<PoolString>> states;
        BE_REFLECT_FIELD Optional<double> step;
        /// Of a table alone
        BE_REFLECT_FIELD Optional<UITableAnswer> table;
        BE_REFLECT_FIELD Optional<ArenaString> text;
        BE_REFLECT_FIELD Optional<TextView> tooltip;
        /// Of a tree view alone
        BE_REFLECT_FIELD Optional<UITreeViewAnswer> treeView;
        /// The element is at `kMaxElementDepth` and has children: they are left out
        BE_REFLECT_FIELD Optional<bool> truncated;
        BE_REFLECT_FIELD TextView type;
        BE_REFLECT_FIELD Optional<PoolString> value;
        BE_REFLECT_FIELD Optional<bool> visible;
        BE_REFLECT_FIELD Optional<UIWindowButtonAnswer> window;
    };

    /// A canvas of `ui_tree`. `scale`, `bounds`, `safeBounds` and `contentBounds` exist once the canvas is laid out, `view` for a `SceneView` canvas; `issues` is empty before the layout
    struct UICanvasAnswer {
        BE_CLASS(UICanvasAnswer)

        BE_REFLECT_FIELD Optional<Rect> bounds;
        BE_REFLECT_FIELD Optional<Rect> contentBounds;
        BE_REFLECT_FIELD ArenaVector<UITreeElement> elements;
        BE_REFLECT_FIELD bool inputEnabled = false;
        BE_REFLECT_FIELD int32_t inputOrder = 0;
        BE_REFLECT_FIELD ArenaVector<UILayoutIssueAnswer> issues;
        BE_REFLECT_FIELD bool laidOut = false;
        BE_REFLECT_FIELD bool modal = false;
        BE_REFLECT_FIELD PoolString node;
        BE_REFLECT_FIELD ArenaVector<UIRegionAnswer> regions;
        BE_REFLECT_FIELD Optional<Rect> safeBounds;
        BE_REFLECT_FIELD Optional<double> scale;
        BE_REFLECT_FIELD CanvasSpace space = CanvasSpace::Screen;
        BE_REFLECT_FIELD bool takesInput = false;
        BE_REFLECT_FIELD Optional<UICanvasViewAnswer> view;
        BE_REFLECT_FIELD bool visible = false;
    };

    /// A pop-up that waits in the queue of `UIWindows`
    struct UIQueuedWindowAnswer {
        BE_CLASS(UIQueuedWindowAnswer)

        BE_REFLECT_FIELD PoolString value;
        BE_REFLECT_FIELD PoolString window;
    };

    /// `UIWindows` as it is now: the open windows with the top one last, the pop-ups with the next one first
    struct UIWindowsAnswer {
        BE_CLASS(UIWindowsAnswer)

        BE_REFLECT_FIELD ArenaVector<UIQueuedWindowAnswer> queue;
        BE_REFLECT_FIELD ArenaVector<PoolString> stack;
    };

    /// `ui_tree`
    struct UITreeAnswer {
        BE_CLASS(UITreeAnswer)

        BE_REFLECT_FIELD ArenaVector<UICanvasAnswer> canvases;
        BE_REFLECT_FIELD PoolString scene;
        BE_REFLECT_FIELD UIWindowsAnswer windows;
    };

    /// `ui_back`: whether a window or a Back handler of the app took it
    struct UIBackAnswer {
        BE_CLASS(UIBackAnswer)

        BE_REFLECT_FIELD bool taken = false;
    };

    /// `ui_click`. `action` and `value` are both set or both absent: set for a button, a toggle, a slider, an option of a dropdown and a choice of a tree node, empty when nothing was emitted.
    /// `node` and `index` (the node's row) are of a click on a tree node, `expanded` of one with children
    struct UIClickAnswer {
        BE_CLASS(UIClickAnswer)

        BE_REFLECT_FIELD Optional<PoolString> action;
        BE_REFLECT_FIELD PoolString canvas;
        BE_REFLECT_FIELD TextView clicked;
        BE_REFLECT_FIELD bool consumed = false;
        BE_REFLECT_FIELD Optional<bool> expanded;
        BE_REFLECT_FIELD Optional<uint32_t> index;
        BE_REFLECT_FIELD Optional<PoolString> node;
        /// `none`, `element` or `target`
        BE_REFLECT_FIELD PoolString takenBy;
        BE_REFLECT_FIELD Optional<PoolString> value;
        BE_REFLECT_FIELD double x = 0.0;
        BE_REFLECT_FIELD double y = 0.0;
    };

    /// `ui_type`: the field typed into, as it is after the last key
    struct UITypeAnswer {
        BE_CLASS(UITypeAnswer)

        BE_REFLECT_FIELD PoolString canvas;
        BE_REFLECT_FIELD PoolString element;
        BE_REFLECT_FIELD bool focused = false;
        BE_REFLECT_FIELD ArenaString text;
    };

}  // namespace BECore
