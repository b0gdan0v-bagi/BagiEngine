#include "SceneNodeControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneNodeControl.gen.hpp>

namespace BECore {

    namespace {

        void HandleSceneSetNode(ControlCall& call, ControlService& service, SceneProvider& activeScene, SceneEditHistory* editHistory) {
            auto ref = RequireParamNode(call.Params());
            if (!ref) {
                call.Fail(ref.error());
                return;
            }
            constexpr int64_t kLowest = std::numeric_limits<int32_t>::min();
            constexpr int64_t kHighest = std::numeric_limits<int32_t>::max();
            const Optional<int64_t> layer = GetParamInt(call.Params(), "layer");
            if (!layer || *layer < kLowest || *layer > kHighest) {
                call.Fail(ControlErrors::kInvalidParams, Format("'layer' has to be an integer from {} to {}", kLowest, kHighest));
                return;
            }
            Scene* const scene = activeScene ? activeScene() : nullptr;
            if (scene == nullptr) {
                call.Fail(SceneControlErrors::kNoScene, "there is no active scene");
                return;
            }
            const auto named = RequireSceneNode(*scene, std::move(*ref));
            if (!named) {
                call.Fail(named.error());
                return;
            }
            const int32_t newLayer = static_cast<int32_t>(*layer);
            // Not a write of the reflected field: only SetLayer() tells the scene to order its draw list again, which the history's step does too
            if (RequireAuthoredNode(*named).has_value()) {
                SceneEditHistory& history = editHistory != nullptr ? *editHistory : CoreManager::GetSceneEditHistory();
                history.SetNodeLayer(*scene, *named->node, newLayer);
            } else {
                // What a save leaves out is no edit of the scene: no step and no unsaved mark
                named->node->SetLayer(newLayer);
                SceneEvents::SceneNodeEditedEvent::Emit(scene, named->node);
            }
            ReportNodeTouched(service, *named->node);
            SceneSetNodeAnswer answer;
            answer.id = named->id;
            answer.layer = named->node->GetLayer();
            answer.node = TextView(StringView(named->path));
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterSceneNodeControl(ControlService& service, SceneProvider activeScene, SceneEditHistory* history) {
        service.RegisterHandler("scene_set_node", [&service, history, scene = std::move(activeScene)](ControlCall& call) mutable { HandleSceneSetNode(call, service, scene, history); });
        service.DescribeMethod("scene_set_node", {"Sets the draw layer of a node of the active scene, as an edit in the inspector does",
                                                  {{"node", "any", true, "The path (a string) or the id (an integer) of the node, as in scene_get"},
                                                   {"layer", "integer", true, "The draw layer: a lower one is drawn first"}}});
    }

}  // namespace BECore
