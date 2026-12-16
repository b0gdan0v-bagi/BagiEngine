#include "TodoContextControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <Widgets/Todo/TodoContextSource.h>

namespace BECore {

    namespace {

        constexpr StringView kMethod = "editor_context";

    }  // namespace

    void RegisterTodoContextControl(ControlService& service, TodoContextSource& source) {
        service.RegisterHandler(kMethod, [&source](ControlCall& call) {
            const String context = source.GatherJson();
            call.Reply([&context](JsonWriter& writer) { writer.Raw(context); });
        });
        service.DescribeMethod(kMethod, {"The context the Todo tab attaches to a new entry: the selected node and asset, the scene, the game, the engine branch and commit, the last Viewport "
                                         "capture's path and the log tail. Read only; keys with no value are left out",
                                         {},
                                         /*quiet=*/true});
    }

    void UnregisterTodoContextControl(ControlService& service) {
        service.UnregisterHandler(kMethod);
    }

}  // namespace BECore
