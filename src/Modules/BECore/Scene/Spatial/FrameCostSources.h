#pragma once

#include <BECore/Model/ModelData.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Renderer/Render3D/FrameCosts.h>
#include <cstdint>

namespace BECore {

    class IComponent;

    /// The source of a frame cost report that @p component stands for, named by its node
    [[nodiscard]] FrameCostSource MakeFrameCostSource(FrameCostKind kind, const IComponent& component);

    /// The number of levels of detail of @p model, as CountModelLevels() lists them: the most any of its nodes has, 1 for a model without
    [[nodiscard]] uint32_t CountLodLevels(const ModelData& model);

}  // namespace BECore
