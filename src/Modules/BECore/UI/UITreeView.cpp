#include "UITreeView.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIVars.h>
#include <Generated/UITreeView.gen.hpp>

namespace BECore {

    void UITreeView::SetTreeSource(IntrusivePtr<UITreeSource> source) {
        if (source.Get() == _treeSource.Get()) {
            return;
        }
        _treeSource = std::move(source);
        ForgetItems();  // the same key of another source is another node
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
        return _rows.Update();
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
