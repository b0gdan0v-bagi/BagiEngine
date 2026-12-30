#pragma once

#include <BECore/Reflection/NodeId.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>

namespace BECore::NodeIdListData {

    // =========================================================================
    // Reflected test data of the lists of node ids a call takes and gives (NodeIdListTest)
    // =========================================================================

    struct NodeIdBag {
        BE_CLASS(NodeIdBag)

        BE_REFLECT_FIELD Vector<NodeId> ids;
        BE_REFLECT_FIELD Optional<NodeId> one;
    };

    struct NodeIdTool {
        BE_CLASS(NodeIdTool)

        BE_REFLECT_FIELD Vector<NodeId> taken;

        BE_FUNCTION Vector<NodeId> Reverse(const Vector<NodeId>& ids) {
            taken = ids;
            return Vector<NodeId>(ids.rbegin(), ids.rend());
        }

        BE_FUNCTION NodeIdBag Pass(const NodeIdBag& bag) {
            taken = bag.ids;
            return bag;
        }
    };

}  // namespace BECore::NodeIdListData
