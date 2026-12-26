#include "UITable.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/UI/UIChoice.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UILayout.h>
#include <BECore/UI/UITableColumnComponent.h>
#include <BECore/UI/UITreeLayout.h>
#include <BECore/UI/UIValueText.h>
#include <Generated/UITable.gen.hpp>

namespace BECore {

    UITable::UITable() : _body(New<UITableBody>()) {
        scrollAxis = UIScrollAxis::Horizontal;
        _parts.reserve(2);
    }

    void UITable::SetSource(IntrusivePtr<UIListSource> source) {
        _body->SetSource(std::move(source));
    }

    bool UITable::SetColumnWidth(PoolString column, float width) {
        UITableColumnComponent* found = FindColumn(column);
        if (!found) {
            return false;
        }
        found->SetWidth(width);
        WakeMainLoop();  // no event asked for the frame that shows it
        return true;
    }

    void UITable::ResetColumnWidth(PoolString column) {
        if (UITableColumnComponent* found = FindColumn(column)) {
            found->SetWidth({});
            WakeMainLoop();
        }
    }

    float UITable::GetColumnWidth(PoolString column) const {
        const UIElement* header = GetHeader();
        if (!header) {
            return 0.0f;
        }
        for (size_t i = 0; i < header->children.size(); ++i) {
            if (header->children[i]->name == column) {
                return GetColumnWidthAt(i);
            }
        }
        return 0.0f;
    }

    float UITable::GetColumnWidthAt(size_t index) const {
        const Vector<UITableColumn>& columns = _body->EditColumns();
        return index < columns.size() ? columns[index].width : 0.0f;
    }

    UITableColumnComponent* UITable::FindColumn(PoolString column) const {
        if (const UIElement* header = GetHeader()) {
            for (const auto& cell : header->children) {
                if (cell->name == column) {
                    return cell->GetComponent<UITableColumnComponent>();
                }
            }
        }
        return nullptr;
    }

    uint64_t UITable::ReadWidthRevision() const {
        uint64_t revision = 0;
        if (const UIElement* header = GetHeader()) {
            for (const auto& cell : header->children) {
                if (const auto* column = cell->GetComponent<UITableColumnComponent>()) {
                    revision += column->GetWidthRevision();
                }
            }
        }
        return revision;
    }

    bool UITable::Poll() {
        // A hidden table is laid out when it is shown, which takes an `Invalidate()` anyway
        if (rect.IsEmpty() || ReadWidthRevision() == _placedWidthRevision) {
            return false;
        }
        // `LayoutParts` would take in new rows with no canvas layout, and the draw list would not hear of them
        if (_body->Poll()) {
            return true;
        }
        LayoutParts(_contentBounds, _fullBounds);
        return false;
    }

    void UITable::SyncParts() {
        const UIElement* rowTemplate = children.size() > 1 ? children[1].Get() : nullptr;
        if ((_body->children.empty() ? nullptr : _body->children.front().Get()) != rowTemplate) {
            _body->children.clear();
            if (rowTemplate) {
                _body->children.push_back(children[1]);
            }
            _body->MarkTemplateStale();
        }
        _parts.clear();
        if (!children.empty()) {
            _parts.push_back(children.front());
        }
        _parts.push_back(_body);
    }

    void UITable::DrawSelf(IRenderer& renderer) {
        UIElement::DrawSelf(renderer);
        SyncState();  // before the draw list reaches the header cells and the rows
    }

    void UITable::SyncState() {
        if (const UIElement* header = GetHeader()) {
            for (const auto& cell : header->children) {
                if (const auto* column = cell->GetComponent<UITableColumnComponent>(); column && !column->sortKey.Empty()) {
                    cell->selected = column->GetSort() != UITableSort::None;
                }
            }
        }
        if (selectionBind.Empty()) {
            return;  // whoever fills the rows says which is selected
        }
        const Optional<double> chosen = UIText::ParseFiniteDouble(UIChoice::GetBoundValue(selectionBind));
        const Span<const IntrusivePtr<UIElement>> rows = _body->GetShownChildren();
        for (size_t i = 0; i < rows.size(); ++i) {
            rows[i]->selected = chosen && *chosen == static_cast<double>(_body->GetFirstShown() + i);
        }
    }

    void UITable::LayoutParts(const Rect& contentBounds, const Rect& fullBounds) {
        BE_PROFILE_SCOPE("UITable::LayoutParts");
        _contentBounds = contentBounds;
        _fullBounds = fullBounds;
        _placedWidthRevision = ReadWidthRevision();
        SyncParts();
        WarnAboutParts();

        scrollAxis = UIScrollAxis::Horizontal;
        snap = UIScrollSnap::None;

        UIElement* header = GetHeader();
        if (header) {
            for (const auto& cell : header->children) {
                if (auto* column = cell->GetComponent<UITableColumnComponent>()) {
                    column->Connect(sortAction, sortBind);
                }
            }
        }
        const float headerHeight = MeasureHeader();
        _columnsExtent = PlaceColumns();
        const float width = std::max(rect.w, _columnsExtent);
        const float gap = headerHeight > 0.0f ? std::max(UIBounds::Bound(active.stack.spacing), 0.0f) : 0.0f;
        const float bodyTop = rect.y + headerHeight + gap;
        if (header) {
            header->rect = UIBounds::Bound(Rect{rect.x, rect.y, width, headerHeight});
        }
        _body->rect = UIBounds::Bound(Rect{rect.x, bodyTop, width, std::max(rect.y + rect.h - bodyTop, 0.0f)});
        _body->bind = bind;
        _body->active.stack.spacing = active.stack.spacing;
        _body->scrollBar = scrollBar;
        _body->thumbColor = thumbColor;
        _body->ResetTheme();  // a token is copied with channels the table may not have resolved yet

        UIElement* placed[2];
        size_t count = 0;
        if (header && header->active.visible) {
            placed[count++] = header;
        }
        placed[count++] = _body.Get();
        PlaceContent(Span<UIElement* const>(placed, count));
        _body->SetView(GetShownOffset(), rect.w);

        if (header && header->active.visible) {
            const Vector<UITableColumn>& columns = _body->EditColumns();
            for (size_t i = 0; i < header->children.size(); ++i) {
                UIElement& cell = *header->children[i];
                cell.rect = UIBounds::Bound(Rect{header->rect.x + columns[i].offset, header->rect.y, columns[i].width, header->rect.h});
                UITreeLayout::LayoutSubtree(cell, contentBounds, fullBounds);
            }
        } else if (header) {
            UITreeLayout::LayoutSubtree(*header, contentBounds, fullBounds);  // clears the rects
        }
        _body->LayoutItems(contentBounds, fullBounds);
    }

    float UITable::MeasureContentExtent(Span<UIElement* const> /*visibleChildren*/) const {
        return _columnsExtent;
    }

    void UITable::MoveContent(float delta) {
        UIScrollView::MoveContent(delta);
        _body->SetView(GetShownOffset(), rect.w);
    }

    void UITable::BringItemToStart(size_t index, bool animated) {
        _body->ScrollToItem(index, animated);
    }

    float UITable::MeasureHeader() const {
        const UIElement* header = GetHeader();
        if (!header || !header->active.visible) {
            return 0.0f;
        }
        UIRectSpec spec = header->active.rect;
        spec.flex = 0.0f;
        Rect placed;
        UILayout::LayoutStack(rect, UIStackSpec{}, Span<const UIRectSpec>(&spec, 1), Span<Rect>(&placed, 1));
        return placed.h;
    }

    float UITable::PlaceColumns() {
        Vector<UITableColumn>& columns = _body->EditColumns();
        columns.clear();
        const UIElement* header = GetHeader();
        if (!header) {
            return 0.0f;
        }
        columns.resize(header->children.size());

        const ScratchScope scratch;
        ArenaVector<UIRectSpec> specs;
        ArenaVector<size_t> shown;
        specs.reserve(columns.size());
        shown.reserve(columns.size());
        for (size_t i = 0; i < header->children.size(); ++i) {
            const UIElement& cell = *header->children[i];
            if (!cell.active.visible) {
                continue;
            }
            UIRectSpec spec = cell.active.rect;
            if (spec.flex <= 0.0f && spec.width == UILength{}) {
                spec.flex = 1.0f;
            }
            if (!spec.minWidth) {
                spec.minWidth = UILength::Px(kMinColumnWidth);
            }
            spec.aspectRatio = 0.0f;
            // After the fill default: a width of 0 is a width here
            if (const auto* column = cell.GetComponent<UITableColumnComponent>()) {
                if (const Optional<float> width = column->GetWidth()) {
                    spec.width = UILength::Px(*width);
                    spec.flex = 0.0f;
                }
            }
            specs.push_back(spec);
            shown.push_back(i);
        }

        UIStackSpec stack;
        stack.direction = UIStackDirection::Horizontal;
        stack.spacing = std::max(UIBounds::Bound(header->active.stack.spacing), 0.0f);
        ArenaVector<Rect> rects(specs.size());
        UILayout::LayoutStack(Rect{0.0f, 0.0f, rect.w, 0.0f}, stack, Span<const UIRectSpec>(specs.data(), specs.size()), Span<Rect>(rects.data(), rects.size()));

        float extent = 0.0f;
        for (size_t k = 0; k < rects.size(); ++k) {
            columns[shown[k]] = {rects[k].x, rects[k].w, true};
            extent = std::max(extent, rects[k].x + rects[k].w);
        }
        return UIBounds::Bound(extent);
    }

    void UITable::WarnAboutParts() {
        if (children.size() != 2) {
            if (!std::exchange(_warnedParts, true)) {
                LOG_WARNING("UITable '{}': it takes a header row and a row template as its two children, and has {}", name.ToStringView(), children.size());
            }
            if (children.size() < 2) {
                return;
            }
        }
        const size_t columns = children[0]->children.size();
        const size_t cells = children[1]->children.size();
        if (cells != columns && !std::exchange(_warnedCells, true)) {
            LOG_WARNING("UITable '{}': the header has {} cells and the row template {}", name.ToStringView(), columns, cells);
        }
    }

}  // namespace BECore
