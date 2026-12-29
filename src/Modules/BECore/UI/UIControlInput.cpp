#include "UIControlInput.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputControl.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Input/UITextInput.h>
#include <BECore/Lifecycle/AppLifecycle.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIChoice.h>
#include <BECore/UI/UIControl.h>
#include <BECore/UI/UIControlAnswers.h>
#include <BECore/UI/UIControlCanvases.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UIToggleComponent.h>
#include <BECore/UI/UITouchButtonComponent.h>
#include <BECore/UI/UITreeView.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>

namespace BECore {

    namespace {

        /// Why no element of this name can be clicked, kept while the canvases are searched so that the answer names the closest miss
        CORE_ENUM(ClickMiss, uint8_t, None, NotInteractive, Disabled, InTransition, Hidden, NoArea, ScrolledOut, UnderScrollBar, Covered, CanvasCannotTakeInput, NotLaidOut, ListHidden, ItemNotShown)

        struct ClickTarget {
            IntrusivePtr<UICanvasComponent> canvas;
            IntrusivePtr<UIElement> element;
            PoolString canvasNode;
            ClickMiss miss = ClickMiss::None;
            PoolString blocker;          ///< what the miss names: the element that covers it, the scroll view in the way, or the list
            Pair<float, float> point{};  ///< where to press, in canvas units
            uint32_t firstShown = 0;     ///< of the list of `ItemNotShown`, with `shownCount`
            uint32_t shownCount = 0;
        };

        /// The elements of @p root named @p searched in depth first order
        void CollectNamed(UIElement& root, PoolString searched, Vector<UIElement*>& out) {
            if (root.name == searched) {
                out.push_back(&root);
            }
            for (const auto& child : root.GetShownChildren()) {
                CollectNamed(*child, searched, out);
            }
        }

        /// The name a message tells an element under @p parent by: the rows of a table are a view with no name of its own, so they go by the table's
        PoolString ToldName(const UIElement& element, UIElement* parent) {
            UITable* table = parent != nullptr ? parent->AsTable() : nullptr;
            return table != nullptr && &element != table->GetHeader() ? table->name : element.name;
        }

        /// The lists on the screen, @p root (under @p parent) or below it, whose item template holds an element named @p searched, each with its told name
        void CollectListsNaming(UIElement& root, UIElement* parent, PoolString searched, Vector<Pair<UIListView*, PoolString>>& out) {
            if (UIListView* list = root.AsListView(); list != nullptr && !list->children.empty() && list->children.front()->FindByName(searched) != nullptr) {
                out.push_back({list, ToldName(root, parent)});
            }
            for (const auto& child : root.GetShownChildren()) {
                CollectListsNaming(*child, &root, searched, out);
            }
        }

        /// The element of item @p index, null when the list does not show it
        UIElement* FindShownItem(const UIListView& list, uint32_t index) {
            const auto shown = list.GetShownChildren();
            const uint32_t first = list.GetFirstShown();
            return index >= first && index - first < shown.size() ? shown[index - first].Get() : nullptr;
        }

        /// Why nothing of @p canvas can be pressed, None when something may be
        ClickMiss MissOfCanvas(const UICanvasComponent& canvas) {
            // A disabled canvas is never drawn: no step would lay it out
            if (!canvas.IsEnabled()) {
                return ClickMiss::CanvasCannotTakeInput;
            }
            if (!canvas.GetLayout().HasLayout()) {
                return ClickMiss::NotLaidOut;
            }
            return canvas.TakesInput() ? ClickMiss::None : ClickMiss::CanvasCannotTakeInput;
        }

        /// Whether a running transition would swallow a press on @p element
        bool IsPressLocked(const UICanvasComponent& canvas, const UIElement& element) {
            return element.inputLocked || canvas.IsInputLockedByTransition();
        }

        /// The dropdown that has @p option among its children (an option: `UIChoice::IsOption`), searched in @p root; null when @p option is not a child of any
        UIDropdown* FindDropdownOf(UIElement& root, const UIElement* option) {
            if (auto* dropdown = root.Cast<UIDropdown>()) {
                for (const auto& child : dropdown->children) {
                    if (child.Get() == option) {
                        return dropdown;
                    }
                }
            }
            for (const auto& child : root.GetShownChildren()) {
                if (UIDropdown* found = FindDropdownOf(*child, option)) {
                    return found;
                }
            }
            return nullptr;
        }

        /// Whether @p searched lies below @p parent with no hidden element and no closed popup on the way: each of the two empties the rect
        bool IsShownBelow(const UIElement& parent, const UIElement& searched) {
            if (parent.HasPopupChildren() && !parent.IsPopupOpen()) {
                return false;
            }
            for (const auto& child : parent.GetShownChildren()) {
                if (child->active.visible && (child.Get() == &searched || IsShownBelow(*child, searched))) {
                    return true;
                }
            }
            return false;
        }

        constexpr float kHalf = 0.5f;

        /// The press never lands on the very edge of a rect: the right and bottom edges are outside it for the hit test, and the round trip through output pixels may move a point by a
        /// rounding error. 0 and 1 of `at` are this far inside
        constexpr float kEdgeInset = 0.01f;
        constexpr float kDefaultAt = 0.5f;

        /// The point of a press: @p at (0..1) along the width of @p rect, moved into @p visible, the part of it the scroll views leave; the middle of the height of that part
        Pair<float, float> PointAt(const Rect& rect, const Rect& visible, float at) {
            const float travel = std::max(rect.w - 2.0f * kEdgeInset, 0.0f);
            const float x = rect.x + (rect.w - travel) * kHalf + travel * at;
            const float left = visible.x + kEdgeInset;
            return {std::clamp(x, left, std::max(left, visible.x + visible.w - kEdgeInset)), visible.y + visible.h * kHalf};
        }

        /// The told name of the scroll view to turn the wheel over so that @p path's last element, which none of it shows, comes into view: the innermost view that shows itself and whose axis the
        /// element lies past it along, else the innermost that shows itself. @p path is from the root down; empty when no view is in it
        PoolString FindViewToScroll(const UICanvasLayout& layout, const Vector<IntrusivePtr<UIElement>>& path) {
            const Rect& rect = path.back()->rect;
            Optional<PoolString> shown;
            for (size_t i = path.size() - 1; i-- > 0;) {
                const UIScrollView* view = path[i]->AsScrollView();
                const Rect visible = view != nullptr ? layout.VisibleRect(*view) : Rect{};
                if (visible.IsEmpty()) {
                    continue;  // the wheel cannot be turned over what is not seen
                }
                const bool past =
                    view->scrollAxis == UIScrollAxis::Vertical ? rect.y >= visible.y + visible.h || rect.y + rect.h <= visible.y : rect.x >= visible.x + visible.w || rect.x + rect.w <= visible.x;
                if (past) {
                    return ToldName(*path[i], i > 0 ? path[i - 1].Get() : nullptr);
                }
                if (!shown) {
                    shown = ToldName(*path[i], i > 0 ? path[i - 1].Get() : nullptr);
                }
            }
            return shown.value_or(PoolString{});
        }

        /// The told name of the view of @p path whose shown bar a press at (@p x, @p y) would take, nothing for none; the outermost wins, as for a pointer
        Optional<PoolString> FindBarAt(const Vector<IntrusivePtr<UIElement>>& path, float x, float y) {
            for (size_t i = 0; i < path.size(); ++i) {
                const UIScrollView* view = path[i]->AsScrollView();
                if (view != nullptr && view->TakesScroll() && view->IsOnThumbStrip(x, y)) {
                    return ToldName(*path[i], i > 0 ? path[i - 1].Get() : nullptr);
                }
            }
            return {};
        }

        /// Where a press on @p area, the part of @p element's rect to press, lands (@p point), and why it would not reach the element (@p blocker names what is in the way). With
        /// @p childrenToo a press that a descendant takes reaches it too
        ClickMiss Aim(const UICanvasLayout& layout, UIElement& element, const Rect& area, float at, bool childrenToo, Pair<float, float>& point, PoolString& blocker) {
            if (area.IsEmpty()) {
                return ClickMiss::NoArea;
            }
            Vector<IntrusivePtr<UIElement>> path;
            layout.root->FindPathTo(element, path);
            const Rect visible = UICanvasLayout::CutRect(area, layout.VisibleRect(element));
            if (visible.IsEmpty()) {
                blocker = FindViewToScroll(layout, path);
                return ClickMiss::ScrolledOut;
            }
            point = PointAt(area, visible, at);
            const auto [x, y] = point;
            if (const Optional<PoolString> bar = FindBarAt(path, x, y)) {
                blocker = *bar;
                return ClickMiss::UnderScrollBar;
            }
            const UIElement* top = layout.HitTest(x, y);
            if (top == &element || (childrenToo && top != nullptr && element.HasInSubtree(*top))) {
                return ClickMiss::None;
            }
            blocker = top != nullptr ? top->name : PoolString{};
            return ClickMiss::Covered;
        }

        /// The elements named @p name inside item @p index of the lists of @p entry. A list that has the item and does not show it is the miss of @p target, unless one was found already
        void CollectNamedInItems(const CanvasEntry& entry, PoolString name, uint32_t index, Vector<UIElement*>& named, ClickTarget& target, bool& anyNamed) {
            Vector<Pair<UIListView*, PoolString>> lists;
            CollectListsNaming(*entry.canvas->GetLayout().root, nullptr, name, lists);
            for (const auto& [list, listName] : lists) {
                if (UIElement* item = FindShownItem(*list, index)) {
                    CollectNamed(*item, name, named);
                    continue;
                }
                ClickMiss miss = MissOfCanvas(*entry.canvas);
                if (miss == ClickMiss::None) {
                    if (list->rect.IsEmpty()) {
                        miss = ClickMiss::ListHidden;
                    } else if (index < list->GetItemCount()) {
                        miss = ClickMiss::ItemNotShown;
                    } else {
                        continue;  // there is no such item: `not_found`, unless another list has it
                    }
                }
                anyNamed = true;
                if (target.miss == ClickMiss::None) {
                    target = {entry.canvas, {}, entry.node, miss, listName, {}, list->GetFirstShown(), static_cast<uint32_t>(list->GetShownChildren().size())};
                }
            }
        }

        /// Looks for the element to click, with @p index inside that item of a list. A candidate that cannot be clicked is remembered only until a better miss or a hit turns up
        bool FindClickable(const Vector<CanvasEntry>& canvases, PoolString name, Optional<PoolString> onlyNode, Optional<uint32_t> index, float at, ClickTarget& target, bool& anyNamed) {
            anyNamed = false;
            for (const CanvasEntry& entry : canvases) {
                if (onlyNode && entry.node != *onlyNode) {
                    continue;
                }
                Vector<UIElement*> named;
                if (index) {
                    CollectNamedInItems(entry, name, *index, named, target, anyNamed);
                } else {
                    CollectNamed(*entry.canvas->GetLayout().root, name, named);
                }
                for (UIElement* element : named) {
                    anyNamed = true;
                    ClickMiss miss = MissOfCanvas(*entry.canvas);
                    PoolString blocker;
                    Pair<float, float> point{};
                    const UICanvasLayout& layout = entry.canvas->GetLayout();
                    if (miss != ClickMiss::None) {
                        // the canvas says why
                    } else if (!element->IsInteractive()) {
                        miss = ClickMiss::NotInteractive;
                    } else if (element->rect.IsEmpty()) {
                        miss = IsShownBelow(*layout.root, *element) ? ClickMiss::NoArea : ClickMiss::Hidden;
                    } else {
                        miss = Aim(layout, *element, element->rect, at, /*childrenToo=*/false, point, blocker);
                        if (miss == ClickMiss::None && IsPressLocked(*entry.canvas, *element)) {
                            miss = ClickMiss::InTransition;
                        }
                    }
                    if (miss == ClickMiss::None) {
                        target = {entry.canvas, IntrusivePtr<UIElement>(element), entry.node, ClickMiss::None, {}, point};
                        return true;
                    }
                    if (target.miss == ClickMiss::None) {  // the first miss is the one reported
                        target = {entry.canvas, IntrusivePtr<UIElement>(element), entry.node, miss, blocker, point};
                    }
                }
            }
            return false;
        }

        String DescribeMiss(const ClickTarget& target, PoolString name, Optional<uint32_t> index) {
            const auto text = name.ToStringView();
            switch (target.miss) {
                case ClickMiss::NotInteractive:
                    return Format("'{}' is not interactive (not a button)", text);
                case ClickMiss::Disabled:
                    return Format("'{}' is disabled", text);
                case ClickMiss::InTransition:
                    return Format("'{}' takes no input while its transition runs: step until it ends and ask again", text);
                case ClickMiss::Hidden:
                    return Format("'{}' is hidden", text);
                case ClickMiss::NoArea:
                    return Format("'{}' has no area: set its width and height", text);
                case ClickMiss::ScrolledOut:
                    return Format("'{}' is scrolled out of view: turn wheel_at over the scroll view '{}', step and ask again", text, target.blocker.ToStringView());
                case ClickMiss::UnderScrollBar:
                    return Format("'{}' is under the bar of the scroll view '{}' there, which would take the press: step until the bar fades, or ask with another 'at'", text,
                                  target.blocker.ToStringView());
                case ClickMiss::Covered:
                    return Format("'{}' is covered by '{}' in its canvas", text, target.blocker.ToStringView());
                case ClickMiss::CanvasCannotTakeInput:
                    return Format("the canvas '{}' of '{}' is hidden or disabled, has input off or is in a scene that is not active", target.canvasNode.ToStringView(), text);
                case ClickMiss::NotLaidOut:
                    return Format("the canvas '{}' of '{}' has not been drawn yet: step a frame first", target.canvasNode.ToStringView(), text);
                case ClickMiss::ListHidden:
                    return Format("'{}' is in the list '{}', which is hidden", text, target.blocker.ToStringView());
                case ClickMiss::ItemNotShown: {
                    const String shown = target.shownCount == 0 ? String("it shows none") : Format("it shows items {} to {}", target.firstShown, target.firstShown + target.shownCount - 1);
                    return Format("item {} of the list '{}' is not shown ({}): turn wheel_at over the list, step and ask again", index.value_or(0), target.blocker.ToStringView(), shown);
                }
                case ClickMiss::None:
                    break;
            }
            return Format("'{}' cannot be clicked", text);
        }

        /// The optional `canvas` param; false when the call was failed
        bool ReadCanvasParam(ControlCall& call, Optional<PoolString>& onlyNode) {
            const JsonView params = call.Params();
            if (!FindGivenParam(params, "canvas")) {
                return true;
            }
            const auto nodeText = GetParamString(params, "canvas");
            if (!nodeText) {
                call.Fail(ControlErrors::kInvalidParams, "'canvas' has to be the name of a scene node");
                return false;
            }
            // A name that was never interned belongs to no node; client text does not go into the pool
            onlyNode = PoolString::Find(StringView(nodeText->c_str(), nodeText->size())).value_or(PoolString{});
            return true;
        }

        /// The optional `index` param; false when the call was failed
        bool ReadIndexParam(ControlCall& call, Optional<uint32_t>& index) {
            const JsonView params = call.Params();
            if (!FindGivenParam(params, "index")) {
                return true;
            }
            const auto number = GetParamInt(params, "index");
            if (!number || *number < 0 || *number > std::numeric_limits<uint32_t>::max()) {
                call.Fail(ControlErrors::kInvalidParams, "'index' has to be the index of an item of a list, a whole number from 0");
                return false;
            }
            index = static_cast<uint32_t>(*number);
            return true;
        }

        /// The element a method presses: the first of that name that can take a click, with @p index in that item of a list. False when the call was failed with `not_found` or `not_clickable`
        bool FindTarget(ControlCall& call, const Scene& scene, const Vector<CanvasEntry>& canvases, const String& nameText, Optional<PoolString> onlyNode, Optional<uint32_t> index, float at,
                        ClickTarget& target) {
            const auto name = PoolString::Find(StringView(nameText.c_str(), nameText.size()));
            bool anyNamed = false;
            if (name && FindClickable(canvases, *name, onlyNode, index, at, target, anyNamed)) {
                return true;
            }
            if (anyNamed) {
                call.Fail(UIControlErrors::kNotClickable, DescribeMiss(target, *name, index));
            } else if (index) {
                call.Fail(UIControlErrors::kNotFound, Format("no list of scene '{}' has an item {} with an element named '{}'", scene.GetName().ToStringView(), *index, nameText.c_str()));
            } else {
                call.Fail(UIControlErrors::kNotFound, Format("no element named '{}' in the canvases of scene '{}'", nameText.c_str(), scene.GetName().ToStringView()));
            }
            return false;
        }

        struct Press {
            float x = 0.0f;  ///< output pixels
            float y = 0.0f;
            bool consumed = false;
            /// A handler above the element (a scene target, a modal canvas) took the press and left the element nothing to do
            bool takenAbove = false;
        };

        /// The target's point in output pixels
        Pair<float, float> OutputPoint(const ClickTarget& target) {
            const auto [x, y] = target.point;
            const Rect output = target.canvas->GetLayout().GetResolved().transform.ToOutput(x, y, 0.0f, 0.0f);
            return {output.x, output.y};
        }

        /// A click through UIInput at the target's point. It may switch the scene and destroy the canvas, so its point is taken before
        Press PressTarget(const ClickTarget& target) {
            Press press;
            const auto [outputX, outputY] = OutputPoint(target);
            press.x = outputX;
            press.y = outputY;
            const IUIInputHandler* const canvasHandler = target.canvas.Get();
            const PointClick click = ClickOutputPoint(CoreManager::GetUIInput(), press.x, press.y, SDL_BUTTON_LEFT, kControlPointerId);
            press.consumed = click.consumed;
            press.takenAbove = click.consumed && click.taker != canvasHandler;
            return press;
        }

        /// The words of `takenBy`: lower case, so not the names of a reflected enum
        struct TakenBy {
            static constexpr auto element = "element"_intern;
            static constexpr auto target = "target"_intern;
        };

        /// What `ui_click` asks of a node of a tree view. With none of `expand`, `choice` and `rename` the node's row is pressed
        struct NodeRequest {
            String node;
            Optional<bool> expand;
            Optional<UITreeChoice> choice;
            bool rename = false;
        };

        /// The words of `select`
        struct ChoiceWord {
            StringView word;
            UITreeChoice choice;
        };
        constexpr ChoiceWord kChoiceWords[] = {{"add", UITreeChoice::Add}, {"remove", UITreeChoice::Remove}, {"toggle", UITreeChoice::Toggle}, {"range", UITreeChoice::Range}};

        /// The params of a click on a tree node, none without `node`; false when the call was failed
        bool ReadNodeRequest(ControlCall& call, Optional<NodeRequest>& request) {
            const JsonView params = call.Params();
            const bool expands = FindGivenParam(params, "expand").has_value();
            const bool selects = FindGivenParam(params, "select").has_value();
            const bool renames = FindGivenParam(params, "rename").has_value();
            if (!FindGivenParam(params, "node")) {
                if (expands || selects || renames) {
                    call.Fail(ControlErrors::kInvalidParams, "'expand', 'select' and 'rename' need 'node', the key of a node of a tree view");
                    return false;
                }
                return true;
            }
            auto node = GetParamString(params, "node");
            if (!node || node->empty()) {
                call.Fail(ControlErrors::kInvalidParams, "'node' has to be the key of a node of a tree view");
                return false;
            }
            if (FindGivenParam(params, "index")) {
                call.Fail(ControlErrors::kInvalidParams, "'node' finds its row itself: 'index' does not go with it");
                return false;
            }
            NodeRequest read;
            read.node = std::move(*node);
            const auto expand = ReadOptionalParam<bool>(params, "expand");
            if (!expand) {
                call.Fail(expand.error());
                return false;
            }
            read.expand = *expand;
            if (selects) {
                const auto word = GetParamString(params, "select");
                const auto* found =
                    eastl::find_if(eastl::begin(kChoiceWords), eastl::end(kChoiceWords), [&word](const ChoiceWord& entry) { return word && StringView(word->c_str(), word->size()) == entry.word; });
                if (found == eastl::end(kChoiceWords)) {
                    call.Fail(ControlErrors::kInvalidParams, "'select' takes add, remove, toggle and range");
                    return false;
                }
                read.choice = found->choice;
            }
            const auto rename = ReadOptionalParam<bool>(params, "rename");
            if (!rename) {
                call.Fail(rename.error());
                return false;
            }
            read.rename = rename->value_or(false);
            if ((read.expand && (read.choice || read.rename)) || (read.choice && read.rename)) {
                call.Fail(ControlErrors::kInvalidParams, "one of 'expand', 'select' and 'rename' at a time");
                return false;
            }
            request = std::move(read);
            return true;
        }

        /// The first tree view named @p nameText that is shown and enabled, in `target.element`; false when the call was failed
        bool FindTree(ControlCall& call, const Scene& scene, const Vector<CanvasEntry>& canvases, const String& nameText, Optional<PoolString> onlyNode, ClickTarget& target) {
            const auto name = PoolString::Find(StringView(nameText.c_str(), nameText.size()));
            for (const CanvasEntry& entry : canvases) {
                if (!name || (onlyNode && entry.node != *onlyNode)) {
                    continue;
                }
                const UICanvasLayout& layout = entry.canvas->GetLayout();
                Vector<UIElement*> named;
                CollectNamed(*layout.root, *name, named);
                for (UIElement* element : named) {
                    if (element->AsTreeView() == nullptr) {
                        continue;
                    }
                    ClickMiss miss = MissOfCanvas(*entry.canvas);
                    if (miss != ClickMiss::None) {
                        // the canvas says why
                    } else if (element->rect.IsEmpty()) {
                        miss = IsShownBelow(*layout.root, *element) ? ClickMiss::NoArea : ClickMiss::Hidden;
                    } else if (element->IsDisabled()) {
                        miss = ClickMiss::Disabled;
                    }
                    if (miss == ClickMiss::None) {
                        target = {entry.canvas, IntrusivePtr<UIElement>(element), entry.node, miss, {}, {}};
                        return true;
                    }
                    if (target.miss == ClickMiss::None) {  // the first miss is the one reported
                        target = {entry.canvas, IntrusivePtr<UIElement>(element), entry.node, miss, {}, {}};
                    }
                }
            }
            if (target.miss != ClickMiss::None) {
                call.Fail(UIControlErrors::kNotClickable, DescribeMiss(target, *name, {}));
            } else {
                call.Fail(UIControlErrors::kNotFound, Format("no tree view named '{}' in the canvases of scene '{}'", nameText.c_str(), scene.GetName().ToStringView()));
            }
            return false;
        }

        /// `ui_click` with `node`: brings the node into view, then does with its row what @p request asks
        void ClickTreeNode(ControlCall& call, ControlService& service, const Scene& scene, const Vector<CanvasEntry>& canvases, const String& nameText, Optional<PoolString> onlyNode, float at,
                           const NodeRequest& request) {
            ClickTarget target;
            if (!FindTree(call, scene, canvases, nameText, onlyNode, target)) {
                return;
            }
            const IntrusivePtr<UIElement> held = target.element;  // a handler may destroy the canvas
            UITreeView& tree = *held->AsTreeView();
            const Optional<PoolString> node = tree.FindKey(StringView(request.node.c_str(), request.node.size()));
            if (!node || !tree.Reveal(*node)) {
                call.Fail(UIControlErrors::kNotFound, Format("'{}' has no node '{}'", nameText.c_str(), request.node.c_str()));
                return;
            }
            const auto rows = tree.GetRows();
            const auto index = static_cast<size_t>(eastl::find_if(rows.begin(), rows.end(), [&node](const UITreeRow& row) { return row.key == *node; }) - rows.begin());
            const UITreeRow row = rows[index];
            const auto shown = tree.GetShownChildren();
            const bool laidOut = index >= tree.GetFirstShown() && index - tree.GetFirstShown() < shown.size();
            const IntrusivePtr<UIElement> element = laidOut ? shown[index - tree.GetFirstShown()] : IntrusivePtr<UIElement>{};
            const bool presses = !request.expand && !request.choice && !request.rename;
            const bool disabled = element && element->IsDisabled();
            const UICanvasLayout& layout = target.canvas->GetLayout();
            if (!element) {
                target.miss = ClickMiss::NoArea;
            } else if (disabled && !presses) {
                target.miss = ClickMiss::Disabled;
            } else {
                // Right of the indent: a press left of it toggles
                const Rect gutter = tree.GetGutter(element->rect, row.depth);
                const float left = std::min(gutter.x + gutter.w, element->rect.x + element->rect.w);
                const Rect content{left, element->rect.y, element->rect.x + element->rect.w - left, element->rect.h};
                target.miss = Aim(layout, *element, content, at, /*childrenToo=*/!presses, target.point, target.blocker);
                if (target.miss == ClickMiss::None && presses && IsPressLocked(*target.canvas, *element)) {
                    target.miss = ClickMiss::InTransition;
                }
            }
            if (target.miss != ClickMiss::None) {
                call.Fail(UIControlErrors::kNotClickable, DescribeMiss(target, tree.name, {}));
                return;
            }

            UIClickAnswer answer;
            answer.clicked = TextView(StringView(nameText.c_str(), nameText.size()));
            answer.canvas = target.canvasNode;
            answer.node = *node;
            answer.index = static_cast<uint32_t>(index);
            const auto [outputX, outputY] = OutputPoint(target);
            answer.x = outputX;
            answer.y = outputY;
            answer.takenBy = PoolString(ClickNames::takenByNone);
            const uint64_t canvasNodeId = target.canvas->GetNode().GetRuntimeId();
            const StringView canvasType = target.canvas->GetTypeMeta().typeName;
            const PoolString action = tree.selectAction;
            if (request.expand) {
                tree.SetExpanded(*node, *request.expand);
            } else if (request.rename) {
                if (!tree.BeginRename(*node)) {
                    call.Fail(UIControlErrors::kNotClickable, Format("the node '{}' of '{}' cannot be renamed", request.node.c_str(), nameText.c_str()));
                    return;
                }
            } else if (request.choice) {
                const PoolString value = tree.Select(*node, *request.choice);
                answer.action = value.Empty() ? PoolString{} : action;
                answer.value = value;
            } else {
                const Press press = PressTarget(target);
                const bool chose = !disabled && !press.takenAbove && target.canvas->LastPressReached(*element) && !action.Empty();
                answer.consumed = press.consumed;
                answer.takenBy = !press.consumed ? PoolString(ClickNames::takenByNone) : press.takenAbove ? PoolString(TakenBy::target) : PoolString(TakenBy::element);
                answer.action = chose ? action : PoolString{};
                answer.value = chose ? *node : PoolString{};
            }
            service.ReportTouch(canvasNodeId, canvasType);
            if (row.hasChildren) {
                answer.expanded = tree.IsExpanded(*node);
            }
            call.ReplyObject(answer);
        }

        /// The params of `ui_click`
        struct ClickRequest {
            String name;
            Optional<PoolString> onlyNode;
            Optional<uint32_t> index;
            Optional<NodeRequest> node;  ///< set: the click is on a node of the tree view `name`
            float at = kDefaultAt;
        };

        /// Reads every param of `ui_click` before anything is done; false when the call was failed
        bool ReadClickRequest(ControlCall& call, ClickRequest& request) {
            const JsonView params = call.Params();
            auto name = GetParamString(params, "name");
            if (!name || name->empty()) {
                call.Fail(ControlErrors::kInvalidParams, "'name' has to be the name of an element");
                return false;
            }
            request.name = std::move(*name);
            if (!ReadCanvasParam(call, request.onlyNode) || !ReadIndexParam(call, request.index) || !ReadNodeRequest(call, request.node)) {
                return false;
            }
            if (FindGivenParam(params, "at")) {
                const auto atNumber = GetParamNumber(params, "at");
                if (!atNumber || !(*atNumber >= 0.0 && *atNumber <= 1.0)) {
                    call.Fail(ControlErrors::kInvalidParams, "'at' has to be a number from 0 to 1 (the horizontal position inside the element)");
                    return false;
                }
                request.at = static_cast<float>(*atNumber);
            }
            return true;
        }

        /// Presses the element of @p target and answers what it emitted for the press
        void ClickElement(ControlCall& call, ControlService& service, const ClickTarget& target, const String& nameText) {
            // Copy what the answer needs first: a click may switch the scene and destroy the canvas
            const PoolString canvasNode = target.canvasNode;
            const uint64_t canvasNodeId = target.canvas->GetNode().GetRuntimeId();
            // A composed button answers as a button; a disabled one emits nothing, so the answer carries nothing
            const auto* clicker = target.element->GetComponent<UIInputClicker>();
            const bool clickerEmits = clicker != nullptr && !target.element->IsDisabled();
            const PoolString clickerAction = clickerEmits ? clicker->action : PoolString{};
            const PoolString clickerValue = clickerEmits ? clicker->value : PoolString{};
            // A toggle reports the value it asks for, read before the click (a handler may set the variable at once); one that emits nothing reports nothing
            const auto* toggleComponent = target.element->GetComponent<UIToggleComponent>();
            PoolString toggleAction;
            PoolString toggleValue;
            if (toggleComponent != nullptr && !target.element->IsDisabled() && !toggleComponent->action.Empty()) {
                toggleAction = toggleComponent->action;
                toggleValue = toggleComponent->IsOn() ? toggleComponent->offValue : toggleComponent->onValue;
            }
            // The slider: what the press emitted is read after the click. A disabled one is not asked, its last value is of an earlier press
            const auto* sliderComponent = target.element->GetComponent<UISliderComponent>();
            const bool sliderCanEmit = sliderComponent != nullptr && !target.element->IsDisabled();
            // A touch button holds its action for the press: a name the map does not have emits nothing. A held control is no click, so its clicker emits nothing either
            const auto* touchButton = target.element->GetComponent<UITouchButtonComponent>();
            const bool touchEmits = touchButton != nullptr && !target.element->IsDisabled() && CoreManager::GetInputMap().HasAction(touchButton->action);
            const PoolString touchAction = touchEmits ? touchButton->action : PoolString{};
            const bool holds = target.element->HoldsPointer();
            // An option of a dropdown emits the dropdown's action with its own value (the option's `action` is empty), nothing when the choice is refused; the header emits nothing
            const UIDropdown* owner = UIChoice::IsOption(*target.element) ? FindDropdownOf(*target.canvas->GetLayout().root, target.element.Get()) : nullptr;
            const bool optionEmits = owner != nullptr && owner->EmitsOnChoice(*target.element);
            const PoolString optionAction = optionEmits ? owner->action : PoolString{};
            const PoolString optionValue = optionEmits ? UIChoice::GetValue(*target.element) : PoolString{};

            const Press press = PressTarget(target);
            service.ReportTouch(canvasNodeId, target.canvas->GetTypeMeta().typeName);

            UIClickAnswer answer;
            answer.clicked = TextView(StringView(nameText.c_str(), nameText.size()));
            answer.canvas = canvasNode;
            answer.x = press.x;
            answer.y = press.y;
            answer.consumed = press.consumed;
            answer.takenBy = !press.consumed ? PoolString(ClickNames::takenByNone) : press.takenAbove ? PoolString(TakenBy::target) : PoolString(TakenBy::element);
            if (holds) {
                answer.action = touchAction;
                answer.value = PoolString{};
            } else if (owner != nullptr) {
                answer.action = optionAction;
                answer.value = optionValue;
            } else if (toggleComponent != nullptr) {
                answer.action = toggleAction;
                answer.value = toggleValue;
            } else if (sliderComponent != nullptr) {
                const PoolString emitted = sliderCanEmit ? sliderComponent->GetLastEmittedValue() : PoolString{};
                answer.action = emitted.Empty() ? PoolString{} : sliderComponent->action;
                answer.value = emitted;
            } else if (clicker != nullptr) {
                // After the toggle and the slider: their clicker has no action of its own, and must not shadow them
                answer.action = clickerAction;
                answer.value = clickerValue;
            }
            if ((press.takenAbove || !target.canvas->LastPressReached(*target.element)) && answer.action) {
                // A handler above took the press, or the canvas swallowed it (an open list closed, a scroll stopped): the element emitted nothing
                answer.action = PoolString{};
                answer.value = PoolString{};
            }
            call.ReplyObject(answer);
        }

        /// A key `ui_type` knows by name, as SDL gives it to UITextInput
        struct TypedKey {
            StringView name;
            SDL_Keycode key;
            SDL_Keymod mod;
        };
        constexpr TypedKey kTypedKeys[] = {
            {"Backspace", SDLK_BACKSPACE, SDL_KMOD_NONE}, {"Delete", SDLK_DELETE, SDL_KMOD_NONE},     {"Left", SDLK_LEFT, SDL_KMOD_NONE},           {"Right", SDLK_RIGHT, SDL_KMOD_NONE},
            {"Home", SDLK_HOME, SDL_KMOD_NONE},           {"End", SDLK_END, SDL_KMOD_NONE},           {"Enter", SDLK_RETURN, SDL_KMOD_NONE},        {"Escape", SDLK_ESCAPE, SDL_KMOD_NONE},
            {"SelectAll", SDLK_A, SDL_KMOD_LCTRL},        {"Shift+Left", SDLK_LEFT, SDL_KMOD_LSHIFT}, {"Shift+Right", SDLK_RIGHT, SDL_KMOD_LSHIFT}, {"Shift+Home", SDLK_HOME, SDL_KMOD_LSHIFT},
            {"Shift+End", SDLK_END, SDL_KMOD_LSHIFT},
        };

        struct TypeRequest {
            Optional<String> name;
            Optional<PoolString> onlyNode;
            Optional<uint32_t> index;
            String text;
            Vector<const TypedKey*> keys;
            bool clear = false;
        };

        /// Reads every param of `ui_type` before anything is done; false when the call was failed
        bool ReadTypeRequest(ControlCall& call, TypeRequest& request) {
            const JsonView params = call.Params();
            if (FindGivenParam(params, "name")) {
                request.name = GetParamString(params, "name");
                if (!request.name || request.name->empty()) {
                    call.Fail(ControlErrors::kInvalidParams, "'name' has to be the name of an element");
                    return false;
                }
            }
            if (!ReadCanvasParam(call, request.onlyNode) || !ReadIndexParam(call, request.index)) {
                return false;
            }
            if (request.index && !request.name) {
                call.Fail(ControlErrors::kInvalidParams, "'index' needs the 'name' of the field in that item");
                return false;
            }
            auto text = ReadOptionalParam<String>(params, "text");
            if (!text) {
                call.Fail(text.error());
                return false;
            }
            if (text->has_value()) {
                request.text = std::move(**text);
            }
            const auto clear = ReadOptionalParam<bool>(params, "clear");
            if (!clear) {
                call.Fail(clear.error());
                return false;
            }
            request.clear = clear->value_or(false);
            const auto keys = FindGivenParam(params, "keys");
            if (!keys) {
                return true;
            }
            if (!keys->IsArray()) {
                call.Fail(ControlErrors::kInvalidParams, "'keys' has to be an array of key names");
                return false;
            }
            request.keys.reserve(keys->Size());
            for (const JsonView item : keys->Items()) {
                const auto* key = eastl::find_if(eastl::begin(kTypedKeys), eastl::end(kTypedKeys), [&item](const TypedKey& entry) { return item.TextEquals(entry.name); });
                if (key == eastl::end(kTypedKeys)) {
                    call.Fail(ControlErrors::kInvalidParams, "'keys' takes Backspace, Delete, Left, Right, Home, End, Enter, Escape, SelectAll, Shift+Left, Shift+Right, Shift+Home and Shift+End");
                    return false;
                }
                request.keys.push_back(key);
            }
            return true;
        }

        /// The element that is typed into, in the first canvas that holds the text focus (of the node @p onlyNode, when given)
        bool FindFocused(const Vector<CanvasEntry>& canvases, Optional<PoolString> onlyNode, ClickTarget& target) {
            for (const CanvasEntry& entry : canvases) {
                if (onlyNode && entry.node != *onlyNode) {
                    continue;
                }
                if (UIElement* focused = entry.canvas->GetTextFocus()) {
                    target = {entry.canvas, IntrusivePtr<UIElement>(focused), entry.node, ClickMiss::None, {}, {}};
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    void HandleUIClick(ControlCall& call, ControlService& service) {
        ClickRequest request;
        if (!ReadClickRequest(call, request) || FailClickWhileEditing(call)) {
            return;
        }
        Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
        if (scene == nullptr) {
            call.Fail(UIControlErrors::kNoScene, "there is no active scene");
            return;
        }
        Vector<CanvasEntry> canvases;
        CollectCanvases(scene->GetRootNode(), canvases);
        if (request.node) {
            ClickTreeNode(call, service, *scene, canvases, request.name, request.onlyNode, request.at, *request.node);
            return;
        }

        ClickTarget target;
        if (FindTarget(call, *scene, canvases, request.name, request.onlyNode, request.index, request.at, target)) {
            ClickElement(call, service, target, request.name);
        }
    }

    void HandleUIType(ControlCall& call, ControlService& service) {
        TypeRequest request;
        if (!ReadTypeRequest(call, request)) {
            return;
        }
        Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
        if (scene == nullptr) {
            call.Fail(UIControlErrors::kNoScene, "there is no active scene");
            return;
        }
        Vector<CanvasEntry> canvases;
        CollectCanvases(scene->GetRootNode(), canvases);

        ClickTarget target;
        if (request.name) {
            if (!FindTarget(call, *scene, canvases, *request.name, request.onlyNode, request.index, kDefaultAt, target)) {
                return;
            }
            if (target.element->GetComponent<UITextFieldComponent>() == nullptr) {
                call.Fail(UIControlErrors::kNotTextField, Format("'{}' is not a text field", request.name->c_str()));
                return;
            }
        } else if (!FindFocused(canvases, request.onlyNode, target)) {
            call.Fail(UIControlErrors::kNoFocus, "no text field holds the focus: give the 'name' of one to click it");
            return;
        }
        // The canvas and the element are held: a click or Enter may switch the scene
        service.ReportTouch(target.canvas->GetNode().GetRuntimeId(), target.canvas->GetTypeMeta().typeName);
        UITextInput& input = CoreManager::GetUIInput().GetTextInput();
        const auto holds = [&target] { return target.canvas->GetTextFocus() == target.element.Get(); };
        if (request.name) {
            const Press press = PressTarget(target);
            if (!holds()) {
                const char* why = press.takenAbove ? "a handler above it took the press" : target.element->IsDisabled() ? "it is disabled" : "the click gave it no focus";
                call.Fail(UIControlErrors::kNotClickable, Format("'{}' did not take the text focus: {}", request.name->c_str(), why));
                return;
            }
            input.DispatchKeyDown(SDLK_END, SDL_KMOD_NONE, false);
        }
        if (request.clear && holds()) {
            input.DispatchKeyDown(SDLK_A, SDL_KMOD_LCTRL, false);
            input.DispatchKeyDown(SDLK_BACKSPACE, SDL_KMOD_NONE, false);
        }
        if (!request.text.empty() && holds()) {
            input.DispatchText(StringView(request.text));
        }
        for (const TypedKey* key : request.keys) {
            if (!holds()) {
                break;
            }
            input.DispatchKeyDown(key->key, key->mod, false);
        }

        UITypeAnswer answer;
        answer.canvas = target.canvasNode;
        answer.element = target.element->name;
        answer.focused = holds();
        if (const auto* field = target.element->GetComponent<UITextFieldComponent>()) {
            answer.text = ToArenaString(field->GetValue());
        }
        call.ReplyObject(answer);
    }

    void HandleUIBack(ControlCall& call) {
        if (FailClickWhileEditing(call)) {
            return;
        }
        // Not HandleBack(): a client that finds nothing to close must not quit the app it drives
        UIBackAnswer answer;
        answer.taken = CoreManager::GetLifecycle().OfferBack();
        call.ReplyObject(answer);
    }

}  // namespace BECore
