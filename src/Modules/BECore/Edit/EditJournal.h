#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /**
     * @brief The place of one edited field in a scene, as the items of `InstanceOverrides` name it
     *
     * A node, a component by its class and its place among those of the class, the names of the canvas elements down to the one with the field, the UI
     * component of that element and the serialized field. A node's own field (`layer`) has no component. The names are those the elements had at the edit:
     * a later rename makes another element of it to a node file, so the keys of the old name are never asked for again.
     */
    struct EditKey {
        /// `SceneNode::GetRuntimeId()`
        uint64_t node = 0;
        /// The class of the component (static storage); empty for a field of the node
        StringView componentType;
        uint32_t componentOrdinal = 0;
        SmallVector<PoolString, 4> elements;
        /// The class of the UI component of that element; empty for a field of the element itself
        StringView part;
        /// The serialized name of the field (static storage)
        StringView field;

        [[nodiscard]] bool operator==(const EditKey& other) const;
    };

    struct EditKeyHash {
        [[nodiscard]] size_t operator()(const EditKey& key) const;
    };

    /**
     * @brief Which fields a person or a control client edited through the history of the scene
     *
     * A write that is no step (a draw, the code of a component in `Update`, a Play) is never in it: that tells an edit from a value the game wrote, which a
     * save of the scene would carry all the same. `SceneEditHistory` records into it where an edit becomes a command; it is no scan of the steps, which go at
     * their cap and at a node file swap. Undo and redo leave it: a field that was undone no longer differs, so nothing asks for its key. It is cleared when the
     * history is bound to another scene, and not by a node file swap, which keeps the runtime ids of the nodes it pairs. Main thread only.
     */
    class EditJournal {
    public:
        void Add(EditKey key) {
            _keys.insert(eastl::move(key));
        }

        [[nodiscard]] bool Has(const EditKey& key) const {
            return _keys.find(key) != _keys.end();
        }

        /// False when the key was not there
        bool Forget(const EditKey& key) {
            return _keys.erase(key) != 0;
        }

        void Clear() {
            _keys.clear();
        }

        [[nodiscard]] size_t Count() const {
            return _keys.size();
        }

    private:
        HashSet<EditKey, EditKeyHash> _keys;
    };

}  // namespace BECore
