#include "AssetDetailSlot.h"

#include <EASTL/algorithm.h>

namespace BECore {

    AssetInspectorDetail& AssetDetailSlot::Replace(UniquePtr<AssetInspectorDetail> detail) {
        Close();
        _current = std::move(detail);
        return *_current;
    }

    void AssetDetailSlot::Close() {
        if (_current) {
            Hide(*_current);
            _retired.push_back(std::move(_current));
        }
    }

    void AssetDetailSlot::ApplyPending() {
        eastl::erase_if(_retired, [](const UniquePtr<AssetInspectorDetail>& detail) { return !eastl::exchange(detail->drawn, false); });
        if (_current && !eastl::exchange(_current->drawn, false)) {
            Hide(*_current);
        }
    }

    void AssetDetailSlot::Hide(AssetInspectorDetail& detail) {
        detail.focused = false;
        if (detail.inspector) {
            detail.inspector->OnHidden();
        }
        if (detail.asConfig) {
            detail.asConfig->OnHidden();
        }
    }

}  // namespace BECore
