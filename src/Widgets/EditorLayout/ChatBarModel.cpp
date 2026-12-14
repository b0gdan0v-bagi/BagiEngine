#include "ChatBarModel.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <Generated/ChatBarModel.gen.hpp>
#include <Widgets/Viewport/ViewportToolbarState.h>

namespace BECore {

    TypedRef ChatBarModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ChatBarModel::Update() {
        const ViewportInputMode chosen = ViewportToolbarRegistry::GetInstance().GetOrDefault().GetInputMode();
        _view.pointing = EffectiveInputMode(chosen, CoreManager::GetPlaySession().IsEditing()) == ViewportInputMode::Edit;
    }

    bool ChatBarModel::RunCommand(StringView /*id*/, StringView /*argument*/) {
        return false;
    }

}  // namespace BECore
