#include "UITreeVariables.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIVars.h>

namespace BECore {

    uint32_t UITreeVariables::GetChildCount(PoolString node) const {
        if (_bind.Empty()) {
            return 0;
        }
        const UIVars& variables = CoreManager::GetUIVars();
        if (node.Empty()) {
            return UIListView::ParseCount(variables.Get(_bind));
        }
        const ScratchScope scratch;
        ArenaString name;
        FormatTo(eastl::back_inserter(name), "{}.{}", _bind.ToStringView(), node.ToStringView());
        // Find: a node nobody gave a count to leaves no name in the pool
        const Optional<PoolString> known = PoolString::Find({name.data(), name.size()});
        return known ? UIListView::ParseCount(variables.Get(*known)) : 0;
    }

    PoolString UITreeVariables::GetChild(PoolString node, uint32_t index) const {
        const ScratchScope scratch;
        ArenaString key;
        if (node.Empty()) {
            FormatTo(eastl::back_inserter(key), "{}", index);
        } else {
            FormatTo(eastl::back_inserter(key), "{}.{}", node.ToStringView(), index);
        }
        return PoolString::Intern({key.data(), key.size()});
    }

    PoolString UITreeVariables::GetParent(PoolString node) const {
        const StringView key = node.ToStringView();
        const size_t dot = key.rfind('.');
        return dot == StringView::npos ? PoolString{} : PoolString::Intern(key.substr(0, dot));
    }

    StringView UITreeVariables::GetName(PoolString node) const {
        const ScratchScope scratch;
        ArenaString name;
        FormatTo(eastl::back_inserter(name), "{}.{}.name", _bind.ToStringView(), node.ToStringView());
        const Optional<PoolString> known = PoolString::Find({name.data(), name.size()});
        return known ? CoreManager::GetUIVars().Get(*known) : StringView{};
    }

    uint64_t UITreeVariables::GetVersion() const {
        return CoreManager::GetUIVars().GetVersion();
    }

}  // namespace BECore
