#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Scene/SceneControlPutComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class SceneNode;

    /// What a put writes into one node that is in the scene
    struct NodePut {
        SceneNode* node = nullptr;
        Optional<PoolString> name;
        Optional<int32_t> layer;
    };

    /// Everything a put changes, found before the first change
    struct ScenePutPlan {
        Vector<NodePut> nodes;
        Vector<ComponentPut> components;

        [[nodiscard]] bool IsEmpty() const {
            return nodes.empty() && components.empty();
        }
    };

    /**
     * @brief Compares @p given, a snapshot entry of @p target, with its entry now, @p live, and says what a put writes; changes nothing
     *
     * The shapes, the rules and the codes: `.claude/rules/control-scene-api.md`.
     *
     * @param isRoot @p target is the root of the scene, whose entry is its `children` alone
     * @param live What WriteSceneNodeSnapshot() or WriteSceneRootSnapshot() writes of @p target now, at all levels
     * @param names How a name the pool does not hold is treated. Only Intern adds one, so it is the mode of a put that has passed the check under
     * SkipUnknown, whose plan is not one to apply
     */
    [[nodiscard]] std::expected<ScenePutPlan, ControlError> PlanScenePut(SceneNode& target, bool isRoot, JsonView live, JsonView given, PoolNameMode names);

}  // namespace BECore
