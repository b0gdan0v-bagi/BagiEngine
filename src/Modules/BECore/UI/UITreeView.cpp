#include "UITreeView.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIVars.h>
#include <EASTL/sort.h>
#include <Events/InputEvents.h>
#include <Generated/UITreeView.gen.hpp>

namespace BECore {

    void UITreeView::SetTreeSource(IntrusivePtr<UITreeSource> source) {
        if (source.Get() == _treeSource.Get()) {
            return;
        }
        _treeSource = std::move(source);
        ForgetItems();  // the same key of another source is another node
        _anchor = {};
        _lastClicked = {};
        _renaming = {};
        _renameWaiting = false;
        Refresh();
    }

    void UITreeView::SetExpanded(PoolString node, bool expanded) {
        if (_rows.SetExpanded(node, expanded)) {
            Refresh();
        }
    }

    bool UITreeView::Reveal(PoolString node) {
        SyncSource();
        _rows.ExpandAncestors(node);
        Refresh();
        const Optional<uint32_t> row = _rows.FindRow(node);
        if (!row) {
            return false;
        }
        if (!rect.IsEmpty() && GetColumns() != 0) {
            const Rect item = GetItemRect(*row);
            const float top = item.y - rect.y;
            const float below = item.y + item.h - (rect.y + rect.h);
            if (top < 0.0f) {
                ScrollToItem(*row);
            } else if (below > 0.0f) {
                ScrollTo(GetShownOffset() + std::min(below, top));  // the top of a row taller than the view stays
            }
        }
        return true;
    }

    bool UITreeView::BeginRename(PoolString node) {
        if (node.Empty() || IsDisabled() || rect.IsEmpty()) {
            return false;
        }
        SyncSource();
        if (!CanRename(node) || !Reveal(node)) {
            return false;
        }
        if (node != _renaming) {
            _renaming = node;
            _renameWaiting = true;
            Rebind();
        }
        return true;
    }

    void UITreeView::CancelRename() {
        if (_renaming.Empty()) {
            return;
        }
        _renaming = {};
        _renameWaiting = false;
        Rebind();
    }

    StringView UITreeView::GetNodeName(PoolString node) const {
        const UITreeSource* source = _rows.GetSource();
        return source ? source->GetName(node) : StringView{};
    }

    UIElement* UITreeView::TakeRenameField(PassKey<UICanvasTextFocus>) {
        _renameWaiting = false;
        const Optional<uint32_t> row = _rows.FindRow(_renaming);
        const Span<const IntrusivePtr<UIElement>> shown = GetShownChildren();
        if (!row || *row < GetFirstShown() || *row - GetFirstShown() >= shown.size()) {
            return nullptr;
        }
        return FindRenameField(*shown[*row - GetFirstShown()]);
    }

    void UITreeView::CommitRename(PoolString node, StringView name, PassKey<UICanvasTextFocus>) {
        if (node.Empty() || node != _renaming) {
            return;
        }
        _renaming = {};
        _rows.GetSource()->Rename(node, name);
        Rebind();
        // Last, and from a copy: the handler may destroy the canvas
        const PoolString action = renameAction;
        if (!action.Empty()) {
            InputEvents::ActionEvent::Emit(action, node, canvasNode);
        }
    }

    UIElement* UITreeView::FindRenameField(const UIElement& row) {
        for (const auto& child : row.children) {
            if (child->GetComponent<UITextFieldComponent>()) {
                return child.Get();
            }
            if (UIElement* found = FindRenameField(*child)) {
                return found;
            }
        }
        return nullptr;
    }

    bool UITreeView::CanRename(PoolString node) const {
        const UIElement* itemTemplate = GetTemplate();
        const UIElement* field = itemTemplate ? FindRenameField(*itemTemplate) : nullptr;
        const UITreeSource* source = _rows.GetSource();
        if (!field || !source) {
            return false;
        }
        // The app of a tree of variables reads the name from the variable of the field, told by the action
        return source->CanRename(node) || (!_treeSource && !renameAction.Empty() && !field->GetComponent<UITextFieldComponent>()->bind.Empty());
    }

    Optional<PoolString> UITreeView::FindKey(StringView text) {
        SyncSource();
        return _rows.GetSource()->FindKey(text);
    }

    PoolString UITreeView::Select(PoolString node, UITreeChoice how) {
        if (node.Empty() || IsDisabled()) {
            return {};
        }
        SyncSource();
        if (!multiSelect && how != UITreeChoice::Remove) {
            how = UITreeChoice::Only;
        }
        if (how == UITreeChoice::Toggle) {
            how = IsMarked(node) ? UITreeChoice::Remove : UITreeChoice::Add;
        }
        Optional<uint32_t> from;
        Optional<uint32_t> to;
        if (how == UITreeChoice::Range) {
            Refresh();
            from = _anchor.Empty() ? Optional<uint32_t>{} : _rows.FindRow(_anchor);
            to = _rows.FindRow(node);
            if (!from || !to) {
                how = UITreeChoice::Only;
            }
        }
        UITreeSource& source = *_rows.GetSource();
        if (how == UITreeChoice::Range) {
            const Span<const UITreeRow> rows = _rows.GetRows();
            source.Select(_anchor, UITreeSelect::Only);
            for (uint32_t row = *from; row != *to;) {
                row = *to > row ? row + 1 : row - 1;
                source.Select(rows[row].key, UITreeSelect::Add);
            }
        } else {
            _anchor = node;
            source.Select(node, how == UITreeChoice::Only ? UITreeSelect::Only : how == UITreeChoice::Add ? UITreeSelect::Add : UITreeSelect::Remove);
        }
        WakeMainLoop();  // the marks are read at a draw, and code may choose with no event

        if (selectAction.Empty()) {
            return {};
        }
        PoolString value = node;
        if (how != UITreeChoice::Only) {
            const String signedKey = Format("{}{}", how == UITreeChoice::Remove ? "-" : "+", node.ToStringView());
            value = PoolString::Intern(StringView(signedKey));
        }
        // Last, and from copies: the handler may destroy the canvas
        const PoolString action = selectAction;
        InputEvents::ActionEvent::Emit(action, value, canvasNode);
        return value;
    }

    void UITreeView::SyncState() {
        const Span<const UITreeRow> rows = _rows.GetRows();
        const Span<const IntrusivePtr<UIElement>> shown = GetShownChildren();
        const bool isDisabled = IsDisabled();
        for (size_t i = 0; i < shown.size() && GetFirstShown() + i < rows.size(); ++i) {
            shown[i]->selected = IsMarked(rows[GetFirstShown() + i].key);
            shown[i]->groupDisabled = isDisabled;
        }
    }

    void UITreeView::ClickRow(UIElement& row, float canvasX, SDL_Keymod mod, uint8_t clicks, PassKey<UICanvasComponent>) {
        const Span<const UITreeRow> rows = _rows.GetRows();
        const Span<const IntrusivePtr<UIElement>> shown = GetShownChildren();
        size_t index = rows.size();
        for (size_t i = 0; i < shown.size(); ++i) {
            if (shown[i].Get() == &row) {
                index = GetFirstShown() + i;
            }
        }
        if (index >= rows.size()) {
            row.OnClick();
            return;
        }
        if (IsDisabled() || row.IsDisabled()) {
            return;
        }
        const UITreeRow node = rows[index];
        if (node.hasChildren && canvasX < GetItemContentArea(static_cast<uint32_t>(index), row.rect).x) {
            _lastClicked = {};
            SetExpanded(node.key, !node.expanded);
            return;
        }
        UITreeChoice how = UITreeChoice::Only;
        if (multiSelect && (mod & SDL_KMOD_SHIFT) != 0) {
            how = UITreeChoice::Range;
        } else if (multiSelect && (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0) {
            how = UITreeChoice::Toggle;
        }
        const bool doubled = clicks == 2 && how == UITreeChoice::Only && node.key == _lastClicked;
        _lastClicked = node.key;
        const uint32_t stamp = row.recycleStamp;
        if (!doubled || !BeginRename(node.key)) {
            if (doubled && node.hasChildren) {
                SetExpanded(node.key, !node.expanded);
            } else {
                Select(node.key, how);
            }
        }
        if (row.recycleStamp == stamp) {
            row.OnClick();  // what a handler gave another node since keeps its click to itself
        }
    }

    Rect UITreeView::GetGutter(const Rect& row, uint32_t depth) const {
        const float step = GetIndentStep();
        return UIBounds::Bound(Rect{row.x + step * static_cast<float>(depth), row.y, step, row.h});
    }

    bool UITreeView::Poll() {
        if (!rect.IsEmpty()) {
            Refresh();
        }
        return UIListView::Poll();
    }

    void UITreeView::DrawSelf(IRenderer& renderer) {
        UIListView::DrawSelf(renderer);
        SyncState();  // before the draw list reaches the rows
    }

    void UITreeView::DrawOverlay(IRenderer& renderer) {
        const Color color = arrowColor.a > 0 ? Color(arrowColor) : kArrowFallback;
        const Span<const UITreeRow> rows = _rows.GetRows();
        const Span<const IntrusivePtr<UIElement>> shown = GetShownChildren();
        for (size_t i = 0; i < shown.size() && GetFirstShown() + i < rows.size(); ++i) {
            const UITreeRow& row = rows[GetFirstShown() + i];
            const Rect& item = shown[i]->rect;
            if (row.hasChildren && !item.IsEmpty()) {
                DrawArrow(renderer, GetGutter(item, row.depth), row.expanded, color);
            }
        }
        UIListView::DrawOverlay(renderer);
    }

    uint32_t UITreeView::ReadCount() const {
        return static_cast<uint32_t>(_rows.GetRows().size());
    }

    UIListView::DataVersion UITreeView::ReadVersion() const {
        const UITreeSource* source = _rows.GetSource();
        const bool readsVariables = !_treeSource || !bind.Empty();
        return {source ? source->GetVersion() : 0, readsVariables ? CoreManager::GetUIVars().GetVersion() : 0};
    }

    void UITreeView::PrepareItems() {
        scrollAxis = UIScrollAxis::Vertical;
        active.stack.wrap = false;
        UpdateRows();
    }

    uint64_t UITreeView::GetItemIdentity(uint32_t index) const {
        // One address per key: the pool keeps a string once
        return reinterpret_cast<uintptr_t>(_rows.GetRows()[index].key.CStr());
    }

    void UITreeView::FillItem(uint32_t index, UIElement& item) {
        const PoolString node = _rows.GetRows()[index].key;
        if (const UIElement* itemTemplate = GetTemplate()) {
            BindTemplateTokens(*itemTemplate, item, UIListItemScope(bind, node));
        }
        _rows.GetSource()->BindItem(node, item);
        // After the source: which row shows the field is the tree's word
        if (UIElement* field = FindRenameField(item)) {
            const UIElement* authored = FindRenameField(*GetTemplate());
            field->style.visible = node == _renaming || (authored && authored->style.visible);
        }
    }

    Rect UITreeView::GetItemContentArea(uint32_t index, const Rect& itemRect) const {
        const float levels = static_cast<float>(_rows.GetRows()[index].depth + 1);
        const float inset = std::min(GetIndentStep() * levels, itemRect.w);
        return {itemRect.x + inset, itemRect.y, itemRect.w - inset, itemRect.h};
    }

    void UITreeView::ApplyTheme(UIThemes& themes) {
        UIListView::ApplyTheme(themes);
        themes.Resolve(arrowColor);
    }

    void UITreeView::OnItemMade(UIElement& item) {
        item.interactive = true;
        item.stateOwner = true;
    }

    bool UITreeView::IsMarked(PoolString node) {
        if (selectionBind.Empty()) {
            const UITreeSource* source = _rows.GetSource();
            return source && source->IsSelected(node);
        }
        ReadMarks();
        return eastl::binary_search(_marks.begin(), _marks.end(), node.ToStringView());
    }

    void UITreeView::ReadMarks() {
        const UIVars& variables = CoreManager::GetUIVars();
        if (selectionBind == _marksBind && variables.GetVersion() == _marksVersion) {
            return;
        }
        _marksVersion = variables.GetVersion();
        const StringView text = variables.Get(selectionBind);
        if (selectionBind == _marksBind && text == StringView(_marksText)) {
            return;
        }
        _marksBind = selectionBind;
        _marksText.assign(text.data(), text.size());
        _marks.clear();
        const StringView kept(_marksText);
        for (size_t begin = 0; begin < kept.size();) {
            const size_t end = std::min(kept.find(' ', begin), kept.size());
            if (end > begin) {
                _marks.push_back(kept.substr(begin, end - begin));
            }
            begin = end + 1;
        }
        eastl::sort(_marks.begin(), _marks.end());
    }

    float UITreeView::GetIndentStep() const {
        return std::max(UIBounds::Bound(indent), 0.0f);
    }

    void UITreeView::SyncSource() {
        if (_treeSource) {
            _rows.SetSource(_treeSource);
            return;
        }
        if (!_variables || _variables->GetBind() != bind) {
            _variables = New<UITreeVariables>(bind);
        }
        _rows.SetSource(_variables);
    }

    bool UITreeView::UpdateRows() {
        SyncSource();
        if (!_rows.Update()) {
            return false;
        }
        if (!_renaming.Empty() && !_rows.FindRow(_renaming)) {
            _renaming = {};  // the canvas lets the keyboard go at its next look
            _renameWaiting = false;
        }
        return true;
    }

    void UITreeView::Rebind() {
        UpdateRows();
        PlaceItems();
    }

    void UITreeView::Refresh() {
        if (UpdateRows()) {
            PlaceItems();
        }
    }

    void UITreeView::DrawArrow(IRenderer& renderer, const Rect& gutter, bool expanded, const Color& color) const {
        const float side = std::min(gutter.w, gutter.h) * kArrowShare;
        const float width = expanded ? side : side * kArrowDepth;
        const float height = expanded ? side * kArrowDepth : side;
        const Rect box{gutter.x + (gutter.w - width) * 0.5f, gutter.y + (gutter.h - height) * 0.5f, width, height};
        // The triangle that points right is the one that points down with its axes swapped
        for (Rect strip : UIDropdown::GetArrowStrips(expanded ? box : Rect{box.y, box.x, box.h, box.w}, false)) {
            if (!expanded) {
                strip = {strip.y, strip.x, strip.h, strip.w};
            }
            const float left = std::max(strip.x, rect.x);
            const float top = std::max(strip.y, rect.y);
            const float right = std::min(strip.x + strip.w, rect.x + rect.w);
            const float bottom = std::min(strip.y + strip.h, rect.y + rect.h);
            if (right > left && bottom > top) {
                renderer.DrawFilledRect(left, top, right - left, bottom - top, color);
            }
        }
    }

}  // namespace BECore
