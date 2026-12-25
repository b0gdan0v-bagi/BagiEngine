#pragma once

#include <BECore/Reflection/NodeId.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    class LuauCallComponent;

    struct LuauCallOrder {
        BE_CLASS(LuauCallOrder)

        BE_REFLECT_FIELD int32_t count = 1;
        BE_REFLECT_FIELD SceneNode* at = nullptr;

        [[nodiscard]] static LuauCallOrder Of(int32_t count, SceneNode* at) {
            LuauCallOrder order;
            order.count = count;
            order.at = at;
            return order;
        }
    };

    struct LuauCallAnswer {
        BE_CLASS(LuauCallAnswer)

        BE_REFLECT_FIELD SceneNode* at = nullptr;
        BE_REFLECT_FIELD LuauCallComponent* target = nullptr;
        BE_REFLECT_FIELD Vector<SceneNode*> nodes;
        BE_REFLECT_FIELD NodeId id;
    };

    /// What the scripts of LuauCallTest call: the methods have nothing written for scripts but the marker
    class LuauCallComponent : public IComponent {
        BE_CLASS(LuauCallComponent)

    public:
        BE_REFLECT_FIELD int32_t calls = 0;

        /// A struct in, a list out
        BE_FUNCTION Vector<LuauCallOrder> Split(const LuauCallOrder& order) {
            ++calls;
            Vector<LuauCallOrder> parts;
            for (int32_t i = 0; i < order.count; ++i) {
                parts.push_back(LuauCallOrder::Of(i + 1, order.at));
            }
            return parts;
        }

        /// A node out
        BE_FUNCTION SceneNode* Home() {
            ++calls;
            return TryGetNode();
        }

        BE_FUNCTION LuauCallAnswer Answer(const LuauCallOrder& order) {
            ++calls;
            LuauCallAnswer answer;
            answer.at = order.at;
            answer.target = this;
            answer.nodes = {TryGetNode(), order.at};
            if (order.at != nullptr) {
                answer.id = NodeId{order.at->GetRuntimeId()};
            }
            return answer;
        }

        BE_FUNCTION LuauCallComponent* Itself() {
            ++calls;
            return this;
        }

        BE_FUNCTION NodeId Name(SceneNode* node) {
            ++calls;
            return NodeId{node->GetRuntimeId()};
        }

        BE_FUNCTION void Collect(const LuauCallOrder& order, Vector<LuauCallOrder>& out) {
            ++calls;
            for (int32_t i = 0; i < order.count; ++i) {
                out.push_back(LuauCallOrder::Of(i, nullptr));
            }
        }
    };

}  // namespace BECore::Tests
