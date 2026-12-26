#include "TerminalRevert.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>

namespace BECore {

    size_t FindRevertableSteps(const SceneEditHistory& history, Scene* scene, StringView client) {
        if (scene == nullptr || client.empty() || RemoteSessionRegistry::GetInstance().GetRemote() != nullptr) {
            return 0;
        }
        if (!history.IsBoundTo(*scene) || history.GetOpenGroup() != nullptr) {
            return 0;
        }
        const CommandHistory& steps = history.GetSteps();
        const size_t position = steps.GetPosition();
        size_t count = 0;
        while (count < position) {
            const EditStep& step = steps.GetStep(position - 1 - count);
            if (step.kept || StringView(step.author) != client) {
                break;
            }
            ++count;
        }
        return count;
    }

    bool RevertClientSteps(SceneEditHistory& history, Scene& scene, size_t count) {
        const size_t position = history.GetSteps().GetPosition();
        if (count == 0 || count > position) {
            return false;
        }
        return history.JumpTo(scene, position - count) != EditResult::NothingToDo;
    }

}  // namespace BECore
