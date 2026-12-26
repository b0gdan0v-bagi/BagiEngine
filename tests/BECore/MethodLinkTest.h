#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::MethodLinkData {

    // =========================================================================
    // Reflected test data of the links to nodes and components (MethodLinkTest). `SceneNode` stays forward-declared here: a link to it needs no
    // definition. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    class LinkProbeComponent : public IComponent {
        BE_CLASS(LinkProbeComponent)

    public:
        BE_REFLECT_FIELD int32_t probeValue = 0;
    };

    class LinkOtherComponent : public IComponent {
        BE_CLASS(LinkOtherComponent)

    public:
        BE_REFLECT_FIELD int32_t otherValue = 0;
    };

    struct LinkHolder {
        BE_CLASS(LinkHolder)

        BE_REFLECT_FIELD SceneNode* node = nullptr;
        BE_REFLECT_FIELD const IComponent* component = nullptr;
        BE_REFLECT_FIELD Vector<SceneNode*> nodes;
        BE_REFLECT_FIELD Optional<LinkProbeComponent*> probe;
        BE_REFLECT_FIELD int32_t count = 0;
    };

    /// Every method counts its runs, so a refused call is the one that leaves `calls` as it was
    struct LinkTool {
        BE_CLASS(LinkTool)

        BE_REFLECT_FIELD int32_t calls = 0;

        BE_FUNCTION SceneNode* Echo(SceneNode* node) {
            ++calls;
            return node;
        }

        BE_FUNCTION const SceneNode* Look(const SceneNode* node) {
            ++calls;
            return node;
        }

        BE_FUNCTION LinkProbeComponent* Probe(LinkProbeComponent* probe) {
            ++calls;
            return probe;
        }

        BE_FUNCTION const IComponent* Any(const IComponent* component) {
            ++calls;
            return component;
        }

        BE_FUNCTION void Maybe(Optional<SceneNode*> node) {
            ++calls;
            lastMaybe = node.value_or(nullptr);
        }

        BE_FUNCTION int32_t Many(const Vector<SceneNode*>& nodes) {
            ++calls;
            return static_cast<int32_t>(nodes.size());
        }

        BE_FUNCTION Vector<LinkProbeComponent*> Probes(const Vector<LinkProbeComponent*>& probes) {
            ++calls;
            return probes;
        }

        BE_FUNCTION void Twice(SceneNode* node, Vector<SceneNode*>& out) {
            ++calls;
            out.push_back(node);
            out.push_back(node);
        }

        BE_FUNCTION LinkHolder Hold(const LinkHolder& holder) {
            ++calls;
            return holder;
        }

        SceneNode* lastMaybe = nullptr;
    };

}  // namespace BECore::MethodLinkData
