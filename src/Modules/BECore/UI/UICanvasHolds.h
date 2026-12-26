#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class UIElement;

    /**
     * @brief The pointers of one canvas that went down on an element that holds its pointer (`UIComponent::HoldsPointer`), apart from the canvas's one press, hover and click. A member of the canvas.
     *
     * A pointer stays here from its press to its release. Its hold can end sooner (the element is gone or covered): the pointer then holds nothing and is still not the canvas's press. A hold ends
     * exactly once, and has left the table when the element is told. `UIElement::held` is true while it lasts.
     */
    class UICanvasHolds {
    public:
        static constexpr size_t kMaxPointers = 16;

        /// Takes the pointer @p which, which the table must not have. @p element null: the pointer holds nothing. A full table takes nothing
        /// @param releaseCount `InputMap::GetPointerReleaseCount()` now, for EndStale()
        /// @return true when a hold of @p element began
        bool Add(uint32_t which, UIElement* element, uint32_t releaseCount);

        [[nodiscard]] bool Owns(uint32_t which) const;
        /// The element @p which holds, null for none
        [[nodiscard]] IntrusivePtr<UIElement> Find(uint32_t which) const;
        [[nodiscard]] bool IsHeld(const UIElement& element) const;
        [[nodiscard]] bool Empty() const {
            return _entries.empty();
        }

        /// Ends the hold of @p which, which stays the table's
        void End(uint32_t which);
        /// The release: ends the hold and forgets the pointer. False when the table did not have it
        bool Remove(uint32_t which);
        /// Ends the holds whose element @p gone answers true for
        void EndIf(FunctionRef<bool(const UIElement&)> gone);
        /// Ends the holds that began before InputMap released every pointer, and those whose element shows another item of a list now
        void EndStale(uint32_t releaseCount);
        void EndAll();

    private:
        struct Entry {
            IntrusivePtr<UIElement> element;  // null: the pointer holds nothing
            uint32_t which = 0;
            uint32_t recycleStamp = 0;
            uint32_t releaseCount = 0;
        };

        void EndAt(size_t index);

        FixedVector<Entry, kMaxPointers> _entries;
    };

}  // namespace BECore
