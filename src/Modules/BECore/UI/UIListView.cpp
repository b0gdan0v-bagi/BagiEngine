#include "UIListView.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UILayout.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UITreeLayout.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIVars.h>
#include <EASTL/algorithm.h>
#include <Generated/UIListView.gen.hpp>

namespace BECore {

    namespace {

        constexpr float kFitTolerance = 0.01f;  // a column is not lost to rounding noise

        /**
         * Gives @p item the active style and paint of @p from, the element of the template it copies; with @p itemVariants those its own states and @p parent's give it. `style.visible` of
         * the item (what a source writes) stands where no variant changed the template's. One that is not @p allowed is hidden whatever they say, and @p allowsChild says it of each
         * direct child. @return whether an element of the subtree became visible or hidden
         */
        bool ApplyTemplate(const UIElement& from, UIElement& item, Span<const UIVariant> itemVariants, const UIStateLineage* parent, bool allowed, FunctionRef<bool(size_t)> allowsChild) {
            // A state that code turned on for the element of the template holds for every copy of it
            const UIStateLineage authored{from, parent};
            const UIStateLineage lineage{item, &authored};
            const bool wasVisible = item.active.visible;
            if (itemVariants.empty()) {
                item.active = from.active;
                item.activePaint = from.activePaint;
                if (!item.activePaint.IsEmpty()) {
                    item.ResetTheme();  // a token among them has no channels yet
                }
            } else {
                UIVariants::ApplyToItem(from, lineage, itemVariants, item);
            }
            if (from.IsRepaintable()) {
                item.MarkRepaintable();
            }
            const bool decidedByVariant = item.active.visible != from.style.visible;
            item.active.visible = allowed && (decidedByVariant ? item.active.visible : item.style.visible);
            bool changed = item.active.visible != wasVisible;
            const size_t count = std::min(from.children.size(), item.children.size());
            for (size_t i = 0; i < count; ++i) {
                changed = ApplyTemplate(*from.children[i], *item.children[i], itemVariants, &lineage, allowsChild(i), [](size_t) { return true; }) || changed;
            }
            return changed;
        }

        void LockSubtree(UIElement& element, bool locked) {
            element.inputLocked = locked;
            for (const auto& child : element.GetShownChildren()) {
                LockSubtree(*child, locked);
            }
        }

        /// @return true when an open popup was closed on the way, which a draw list made before still holds
        bool RecycleSubtree(UIElement& element) {
            bool closed = element.IsPopupOpen();
            element.Recycle();
            for (const auto& child : element.GetShownChildren()) {
                closed = RecycleSubtree(*child) || closed;
            }
            return closed;
        }

        /// An item that is shown no more: who holds an element of it lets it go, and nothing takes the rect it had for a place on the screen
        void RemoveSubtree(UIElement& element) {
            ++element.recycleStamp;
            element.rect = {};
            for (const auto& child : element.GetShownChildren()) {
                RemoveSubtree(*child);
            }
        }

    }  // namespace

    void UIListView::SetSource(IntrusivePtr<UIListSource> source) {
        _source = std::move(source);
        _sourceChanged = true;
        ForgetItems();   // the same index of another source is another item
        WakeMainLoop();  // no event asked for the frame that shows it
    }

    void UIListView::FollowVariants(Span<const UIVariant> variants, const Rect& bounds, const UIStateLineage& view) {
        MarkTemplateStale();
        _itemVariants.clear();
        _itemStates.clear();
        if (const UIElement* itemTemplate = GetTemplate()) {
            UIVariants::CollectForItems(*itemTemplate, view, variants, bounds, _itemVariants);
        }
        for (const UIVariant& variant : _itemVariants) {
            for (const PoolString state : variant.when.states) {
                if (eastl::find(_itemStates.begin(), _itemStates.end(), state) == _itemStates.end()) {
                    _itemStates.push_back(state);
                }
            }
        }
    }

    void UIListView::LayoutItems(const Rect& contentBounds, const Rect& fullBounds) {
        BE_PROFILE_SCOPE("UIListView::LayoutItems");
        _contentBounds = contentBounds;
        _fullBounds = fullBounds;
        if (children.size() > 1 && !std::exchange(_warnedChildren, true)) {
            LOG_WARNING("UIListView '{}': the first child is the item template, the other {} are ignored", name.ToStringView(), children.size() - 1);
        }

        PrepareItems();
        bool rebind = std::exchange(_templateStale, false);
        if (rebind) {
            TakeTemplate();
        }
        _sourceChanged = false;
        _count = ReadCount();
        const DataVersion version = ReadVersion();
        if (version != _version) {
            rebind = true;
        }
        if (rebind) {
            _version = version;
            for (Slot& slot : _slots) {
                slot.stale = true;
            }
        }

        _metrics = MeasureItems();
        Measure({});
        PlaceWindow(true);
    }

    uint32_t UIListView::ReadCount() const {
        if (_source) {
            return std::min(_source->GetCount(), kMaxItemCount);
        }
        return bind.Empty() ? 0 : ParseCount(CoreManager::GetUIVars().Get(bind));
    }

    uint32_t UIListView::ParseCount(StringView text) {
        const Optional<double> number = UIText::ParseFiniteDouble(text);
        if (!number || *number < 1.0 || *number != std::floor(*number)) {
            return 0;
        }
        return static_cast<uint32_t>(std::min(*number, static_cast<double>(kMaxItemCount)));
    }

    UIListView::DataVersion UIListView::ReadVersion() const {
        const bool readsVariables = !_source || !bind.Empty();
        return {_source ? _source->GetVersion() : 0, readsVariables ? CoreManager::GetUIVars().GetVersion() : 0};
    }

    bool UIListView::HasOtherItems() const {
        return _sourceChanged || ReadCount() != _count;
    }

    bool UIListView::Poll() {
        if (rect.IsEmpty()) {
            return false;  // it is laid out when it is shown, which takes an `Invalidate()` anyway
        }
        if (HasOtherItems()) {
            return true;
        }
        const DataVersion version = ReadVersion();
        const bool newData = version != _version;
        if (newData) {
            _version = version;
            for (Slot& slot : _slots) {
                slot.stale = true;
            }
        }
        if (MarkRestatedItems() || newData) {
            PlaceWindow(false);
        }
        return false;
    }

    bool UIListView::MarkRestatedItems() {
        if (_itemStates.empty()) {
            return false;
        }
        const uint64_t revision = CoreManager::GetUIEnvironment().GetStateRevision();
        const uint64_t varsVersion = CoreManager::GetUIVars().GetVersion();
        if (revision == _stateRevision && varsVersion == _statesVarsVersion) {
            return false;
        }
        _stateRevision = revision;
        _statesVarsVersion = varsVersion;
        bool shownMoved = false;
        // Past the shown ones too: one of those comes back with its index and is not bound again
        for (uint32_t i = 0; i < _slots.size(); ++i) {
            _statesScratch.clear();
            UIVariants::CollectStatesOn(*_items[i], _itemStates, _statesScratch);
            if (_statesScratch != _slots[i].states) {
                _slots[i].stale = true;
                shownMoved = shownMoved || i < _shownCount;
            }
        }
        return shownMoved;
    }

    void UIListView::PlaceItems() {
        if (rect.IsEmpty()) {
            return;  // the layout that shows the view places them
        }
        _sourceChanged = false;
        _count = ReadCount();
        _version = ReadVersion();
        for (Slot& slot : _slots) {
            slot.stale = true;
        }
        Measure({});
        PlaceWindow(true);
        ++_drawListRevision;  // another number of items, or one that shows or hides an element
        WakeMainLoop();
    }

    void UIListView::ForgetItems() {
        for (Slot& slot : _slots) {
            slot.item = kNoItem;
        }
    }

    void UIListView::MoveContent(float delta) {
        if (rect.IsEmpty() || _metrics.columns == 0) {
            return;
        }
        if (HasOtherItems()) {
            // No index may be bound that the source does not have any more: the next layout makes the window
            UIScrollView::MoveContent(delta);
            WakeMainLoop();
            return;
        }
        PlaceWindow(false);
    }

    UIListView::Metrics UIListView::MeasureItems() {
        const UIElement* itemTemplate = GetTemplate();
        if (!itemTemplate || !itemTemplate->active.visible || rect.IsEmpty()) {
            return {};
        }
        const Rect content = UILayout::Inset(rect, active.stack.padding);
        if (content.w <= 0.0f || content.h <= 0.0f) {
            return {};
        }

        const bool vertical = IsVertical();
        const bool grid = active.stack.wrap;
        UIRectSpec spec = itemTemplate->active.rect;
        spec.flex = 0.0f;
        UILength& across = vertical ? spec.width : spec.height;
        // A list's item that names no size across takes the view's; an aspect ratio gives that side from the other one
        if (!grid && spec.aspectRatio <= 0.0f && across.unit == UIUnit::Pixels && across.value == 0.0f) {
            across = UILength::Percent(100.0f);
        }
        UIStackSpec stack;
        stack.direction = vertical ? UIStackDirection::Vertical : UIStackDirection::Horizontal;
        stack.padding = active.stack.padding;
        Rect placed;
        UILayout::LayoutStack(rect, stack, Span<const UIRectSpec>(&spec, 1), Span<Rect>(&placed, 1));

        Metrics metrics;
        metrics.itemAlong = vertical ? placed.h : placed.w;
        metrics.itemAcross = vertical ? placed.w : placed.h;
        if (metrics.itemAlong <= 0.0f || metrics.itemAcross <= 0.0f) {
            if (!std::exchange(_warnedSize, true)) {
                LOG_WARNING("UIListView '{}': the item template has no size, nothing is shown", name.ToStringView());
            }
            return {};
        }
        metrics.spacing = std::max(UIBounds::Bound(active.stack.spacing), 0.0f);
        const UIEdges& padding = active.stack.padding;
        metrics.startAlong = UIBounds::Bound(vertical ? padding.top : padding.left);
        metrics.startAcross = UIBounds::Bound(vertical ? padding.left : padding.top);
        metrics.endAlong = UIBounds::Bound(vertical ? padding.bottom : padding.right);

        // In float until it is cut: a tiny item asks for more than an integer holds
        constexpr float kMost = static_cast<float>(kMaxPoolItems);
        float columns = 1.0f;
        if (grid) {
            const float contentAcross = vertical ? content.w : content.h;
            columns = std::clamp(std::floor((contentAcross + metrics.spacing + kFitTolerance) / (metrics.itemAcross + metrics.spacing)), 1.0f, kMost);
        }
        metrics.columns = static_cast<uint32_t>(columns);
        const float viewAlong = vertical ? rect.h : rect.w;
        const float rows = std::clamp(std::ceil(viewAlong / (metrics.itemAlong + metrics.spacing)) + 1.0f, 1.0f, kMost);
        metrics.poolSize = static_cast<uint32_t>(std::min(rows * columns, kMost));
        return metrics;
    }

    float UIListView::MeasureContentExtent(Span<UIElement* const> /*visibleChildren*/) const {
        const uint32_t rows = GetRows();
        if (rows == 0) {
            return 0.0f;
        }
        const float items = static_cast<float>(rows) * (_metrics.itemAlong + _metrics.spacing) - _metrics.spacing;
        return std::max(UIBounds::Bound(_metrics.startAlong + items + _metrics.endAlong), 0.0f);
    }

    void UIListView::AppendSnapPoints(Span<UIElement* const> /*visibleChildren*/, Vector<float>& points) const {
        const uint32_t rows = GetRows();
        const float centred = _metrics.startAlong + (_metrics.itemAlong - GetViewExtent()) * 0.5f;
        const float first = snap == UIScrollSnap::Start ? 0.0f : centred;
        points.reserve(rows);
        for (uint32_t row = 0; row < rows; ++row) {
            points.push_back(UIBounds::Bound(first + static_cast<float>(row) * (_metrics.itemAlong + _metrics.spacing)));
        }
    }

    void UIListView::BringItemToStart(size_t index, bool animated) {
        if (index >= _count || _metrics.columns == 0 || rect.IsEmpty()) {
            return;
        }
        ScrollTo(static_cast<float>(index / _metrics.columns) * (_metrics.itemAlong + _metrics.spacing), animated);
    }

    UIListView::Window UIListView::FindWindow() const {
        if (_count == 0 || _metrics.columns == 0) {
            return {};
        }
        const uint32_t count = std::min(_count, _metrics.poolSize);
        const float row = std::floor((GetShownOffset() - _metrics.startAlong) / (_metrics.itemAlong + _metrics.spacing));
        const auto firstRow = static_cast<uint32_t>(std::clamp(row, 0.0f, static_cast<float>(GetRows())));
        // Cut so that every shown element has an item: the last window may start within a row
        return {std::min(firstRow * _metrics.columns, _count - count), count};
    }

    Rect UIListView::GetItemRect(uint32_t index) const {
        const bool vertical = IsVertical();
        const uint32_t row = index / _metrics.columns;
        const uint32_t column = index % _metrics.columns;
        const float along = (vertical ? rect.y : rect.x) + _metrics.startAlong + static_cast<float>(row) * (_metrics.itemAlong + _metrics.spacing) - GetShownOffset();
        const float across = (vertical ? rect.x : rect.y) + _metrics.startAcross + static_cast<float>(column) * (_metrics.itemAcross + _metrics.spacing);
        return UIBounds::Bound(vertical ? Rect{across, along, _metrics.itemAcross, _metrics.itemAlong} : Rect{along, across, _metrics.itemAlong, _metrics.itemAcross});
    }

    void UIListView::TakeTemplate() {
        UIScreenContent content;
        if (!children.empty()) {
            content.elements.push_back(children.front());
        }
        BinarySerializer writer;
        content.Serialize(writer);
        if (writer.GetData() == _templateBytes && bind == _itemsBind) {
            return;
        }
        _templateBytes = writer.GetData();
        _itemsBind = bind;
        _internedNames.clear();  // the names are of the other `bind`
        for (uint32_t i = 0; i < _shownCount; ++i) {
            RemoveSubtree(*_items[i]);  // a press or a focus may still hold one of them
        }
        _items.clear();
        _slots.clear();
        _first = 0;
        _shownCount = 0;
    }

    IntrusivePtr<UIElement> UIListView::MakeItem() const {
        BinaryDeserializer reader;
        UIScreenContent content;
        if (reader.LoadFromView(_templateBytes.data(), _templateBytes.size())) {
            content.Deserialize(reader);
        }
        for (const auto& error : reader.GetErrors()) {
            LOG_ERROR("UIListView '{}': the item template cannot be copied: {} ({})", name.ToStringView(), error.errorMessage, error.path);
        }
        return content.elements.empty() ? IntrusivePtr<UIElement>{} : content.elements.front();
    }

    void UIListView::PlaceWindow(bool layoutAll) {
        const Window window = FindWindow();
        while (_items.size() < window.count) {
            IntrusivePtr<UIElement> item = MakeItem();
            if (!item) {
                break;
            }
            OnItemMade(*item);
            _items.push_back(std::move(item));
            _slots.emplace_back();
        }
        const uint32_t shown = std::min(window.count, static_cast<uint32_t>(_items.size()));

        // The elements whose items stay keep them: the shown part of the pool turns with the window
        const int64_t moved = static_cast<int64_t>(window.first) - static_cast<int64_t>(_first);
        if (moved != 0 && std::abs(moved) < static_cast<int64_t>(shown)) {
            const auto turn = static_cast<ptrdiff_t>(moved > 0 ? moved : shown + moved);
            eastl::rotate(_items.begin(), _items.begin() + turn, _items.begin() + shown);
            eastl::rotate(_slots.begin(), _slots.begin() + turn, _slots.begin() + shown);
            ++_drawListRevision;  // a draw list holds the items in the order of the pool
        }
        for (uint32_t i = shown; i < _shownCount; ++i) {
            RemoveSubtree(*_items[i]);
        }
        _first = window.first;
        _shownCount = shown;

        for (uint32_t i = 0; i < shown; ++i) {
            UIElement& item = *_items[i];
            Slot& slot = _slots[i];
            const uint32_t index = window.first + i;
            if (const uint64_t identity = GetItemIdentity(index); slot.item != identity) {
                if (RecycleSubtree(item)) {
                    ++_drawListRevision;
                }
                slot.item = identity;
                slot.stale = true;
            }
            const bool bound = std::exchange(slot.stale, false);
            if (bound) {
                BindItem(item, index);
                slot.states.clear();
                UIVariants::CollectStatesOn(item, _itemStates, slot.states);
            }
            const Rect target = GetItemRect(index);
            if (layoutAll || bound) {
                const Rect area = GetItemContentArea(index, target);
                item.rect = area;
                LayoutItemContent(item, _contentBounds, _fullBounds);
                if (area != target && item.active.visible) {
                    item.rect = target;  // the children alone keep to the area
                }
                LockSubtree(item, inputLocked);
            } else if (item.rect != Rect{}) {
                // From where its index is, so no error adds up however far a list scrolls
                ShiftSubtree(item, target.x - item.rect.x, target.y - item.rect.y);
            }
        }
    }

    void UIListView::BindTemplateTokens(const UIElement& from, UIElement& item, const UIListItemScope& scope) {
        item.BindItemTokens(from, scope);
        const size_t count = std::min(from.children.size(), item.children.size());
        for (size_t i = 0; i < count; ++i) {
            BindTemplateTokens(*from.children[i], *item.children[i], scope);
        }
    }

    void UIListView::FillItem(uint32_t index, UIElement& item) {
        if (const UIElement* itemTemplate = GetTemplate()) {
            BindTemplateTokens(*itemTemplate, item, UIListItemScope(bind, index, _count, _internedNames));
        }
        if (_source) {
            _source->BindItem(index, item);
        }
    }

    void UIListView::BindItem(UIElement& item, uint32_t index) {
        FillItem(index, item);
        const UIElement* itemTemplate = GetTemplate();
        if (itemTemplate && ApplyTemplate(*itemTemplate, item, _itemVariants, nullptr, true, [this](size_t child) { return ShowsItemPart(child); })) {
            ++_drawListRevision;
        }
    }

    void UIListView::LayoutItemContent(UIElement& item, const Rect& contentBounds, const Rect& fullBounds) {
        UITreeLayout::LayoutSubtree(item, contentBounds, fullBounds);
    }

}  // namespace BECore
