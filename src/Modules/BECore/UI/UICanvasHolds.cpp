#include "UICanvasHolds.h"

#include <BECore/UI/UIElement.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// Last in every ending: the component may call back into the table
        void Tell(const IntrusivePtr<UIElement>& element, uint32_t which) {
            if (element) {
                element->held = false;
                element->OnHoldEnd(which);
            }
        }

    }  // namespace

    bool UICanvasHolds::Add(uint32_t which, UIElement* element, uint32_t releaseCount) {
        if (_entries.size() == kMaxPointers) {
            return false;
        }
        Entry& entry = _entries.push_back();
        entry.which = which;
        entry.releaseCount = releaseCount;
        if (element == nullptr) {
            return false;
        }
        entry.element = IntrusivePtr<UIElement>(element);
        entry.recycleStamp = element->recycleStamp;
        element->held = true;
        return true;
    }

    bool UICanvasHolds::Owns(uint32_t which) const {
        return eastl::any_of(_entries.begin(), _entries.end(), [which](const Entry& entry) { return entry.which == which; });
    }

    IntrusivePtr<UIElement> UICanvasHolds::Find(uint32_t which) const {
        const auto it = eastl::find_if(_entries.begin(), _entries.end(), [which](const Entry& entry) { return entry.which == which; });
        return it != _entries.end() ? it->element : IntrusivePtr<UIElement>{};
    }

    bool UICanvasHolds::IsHeld(const UIElement& element) const {
        return eastl::any_of(_entries.begin(), _entries.end(), [&element](const Entry& entry) { return entry.element.Get() == &element; });
    }

    void UICanvasHolds::EndAt(size_t index) {
        const IntrusivePtr<UIElement> element = std::move(_entries[index].element);
        Tell(element, _entries[index].which);
    }

    void UICanvasHolds::End(uint32_t which) {
        for (size_t i = 0; i < _entries.size(); ++i) {
            if (_entries[i].which == which) {
                EndAt(i);
                return;
            }
        }
    }

    bool UICanvasHolds::Remove(uint32_t which) {
        const auto it = eastl::find_if(_entries.begin(), _entries.end(), [which](const Entry& entry) { return entry.which == which; });
        if (it == _entries.end()) {
            return false;
        }
        const IntrusivePtr<UIElement> element = std::move(it->element);
        _entries.erase(it);
        Tell(element, which);
        return true;
    }

    void UICanvasHolds::EndIf(FunctionRef<bool(const UIElement&)> gone) {
        for (size_t i = 0; i < _entries.size(); ++i) {
            if (_entries[i].element && gone(*_entries[i].element)) {
                EndAt(i);
            }
        }
    }

    void UICanvasHolds::EndStale(uint32_t releaseCount) {
        for (size_t i = 0; i < _entries.size(); ++i) {
            const Entry& entry = _entries[i];
            if (entry.element && (entry.releaseCount != releaseCount || entry.element->recycleStamp != entry.recycleStamp)) {
                EndAt(i);
            }
        }
    }

    void UICanvasHolds::EndAll() {
        for (size_t i = 0; i < _entries.size(); ++i) {
            EndAt(i);
        }
    }

}  // namespace BECore
