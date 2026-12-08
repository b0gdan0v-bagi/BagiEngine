#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Types/Types.h>
#include <EASTL/unordered_set.h>

namespace BECore {

    /// The action names that components declare, which the editor offers to pick from. The program's one list is `CoreManager::GetActionsLibrary()`
    class ActionsLibrary {
    public:
        ActionsLibrary() = default;
        ActionsLibrary(const ActionsLibrary&) = delete;
        ActionsLibrary& operator=(const ActionsLibrary&) = delete;

        [[deprecated("use CoreManager::GetActionsLibrary()")]] static ActionsLibrary& GetInstance();

        const Vector<PoolString>& GetAll() const {
            return _entries;
        }

        bool Contains(PoolString name) const {
            return _index.count(name) > 0;
        }

        void Add(PoolString name) {
            if (name.Empty() || Contains(name)) {
                return;
            }
            _entries.push_back(name);
            _index.insert(name);
        }

        void Remove(PoolString name) {
            if (!Contains(name)) {
                return;
            }
            _entries.erase(eastl::remove(_entries.begin(), _entries.end(), name), _entries.end());
            _index.erase(name);
        }

    private:
        Vector<PoolString> _entries;
        HashSet<PoolString> _index;
    };

}  // namespace BECore
