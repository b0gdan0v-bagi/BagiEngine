#include "FrameCostSources.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>

namespace BECore {

    FrameCostSource MakeFrameCostSource(FrameCostKind kind, const IComponent& component) {
        FrameCostSource source{.kind = kind};
        const SceneNode& node = component.GetNode();
        source.name = String(node.GetName().ToStringView());
        AppendSceneNodePath(source.node, node);
        return source;
    }

    uint32_t CountLodLevels(const ModelData& model) {
        size_t levels = 1;
        for (const ModelLod& lod : model.lods) {
            levels = std::max(levels, lod.levels.size() + 1);
        }
        return static_cast<uint32_t>(levels);
    }

}  // namespace BECore
