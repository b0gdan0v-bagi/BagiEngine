#include "PhoneLayoutModel.h"

#include <Generated/PhoneLayoutModel.gen.hpp>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/PhonePanelTable.h>

namespace BECore {

    namespace {

        bool Contains(Span<const PoolString> ids, PoolString id) {
            for (const PoolString& known : ids) {
                if (known == id) {
                    return true;
                }
            }
            return false;
        }

        bool Contains(const Vector<PoolString>& ids, PoolString id) {
            return Contains(Span<const PoolString>(ids.data(), ids.size()), id);
        }

    }  // namespace

    void PhoneLayoutModel::SetOpenPanels(Span<const PoolString> open) {
        PoolString opened;
        if (_known) {
            for (const PoolString& id : open) {
                if (!Contains(_open, id)) {
                    opened = id;
                }
            }
        }
        _known = true;
        if (open.size() == _open.size() && eastl::equal(open.begin(), open.end(), _open.begin())) {
            return;
        }
        _open.assign(open.begin(), open.end());
        RebuildPages();
        if (!opened.Empty()) {
            NotifyOpened(opened);
        }
        KeepCurrentOffered();
    }

    void PhoneLayoutModel::NotifyOpened(PoolString id) {
        if (GetPhonePolicy(id) == PhonePolicy::Hidden) {
            return;
        }
        if (!Contains(_open, id)) {
            _open.push_back(id);
            RebuildPages();
        }
        _current = id;
    }

    bool PhoneLayoutModel::Open(PoolString id) {
        if (!Contains(_pages, id)) {
            return false;
        }
        _current = id;
        return true;
    }

    void PhoneLayoutModel::FillView(PhonePagesView& view) const {
        FillPages(view, Span<const PoolString>(_pages.data(), _pages.size()));
    }

    void PhoneLayoutModel::FillView(PhonePagesView& view, Span<const PoolString> panels) const {
        Vector<PoolString> offered;
        Offer(panels, offered);
        FillPages(view, Span<const PoolString>(offered.data(), offered.size()));
    }

    void PhoneLayoutModel::FillPages(PhonePagesView& view, Span<const PoolString> pages) const {
        view.pages.clear();
        view.title.clear();
        for (const PoolString& id : pages) {
            PhonePageRow& page = view.pages.emplace_back();
            const PhonePanelRow* const row = FindPhonePanelRow(id);
            page.id = String(id.ToStringView());
            page.title = row != nullptr ? String(row->title) : String(id.ToStringView());
            page.icon = row != nullptr ? String(row->icon) : String();
            page.current = id == _current;
            if (page.current) {
                view.title = page.title;
            }
        }
    }

    void PhoneLayoutModel::Offer(Span<const PoolString> ids, Vector<PoolString>& pages) {
        pages.clear();
        for (const PhonePanelRow& row : GetPhonePanelTable()) {
            if (row.policy != PhonePolicy::Hidden && Contains(ids, row.id)) {
                pages.push_back(row.id);
            }
        }
        for (const PoolString& id : ids) {
            if (FindPhonePanelRow(id) == nullptr && !Contains(pages, id)) {
                pages.push_back(id);
            }
        }
    }

    void PhoneLayoutModel::RebuildPages() {
        Offer(Span<const PoolString>(_open.data(), _open.size()), _pages);
    }

    void PhoneLayoutModel::KeepCurrentOffered() {
        if (Contains(_pages, _current)) {
            return;
        }
        if (Contains(_pages, EditorPanelIds::kViewport) || _pages.empty()) {
            _current = EditorPanelIds::kViewport;
        } else {
            _current = _pages.front();
        }
    }

}  // namespace BECore
