#pragma once

#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/XmlResource.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/SceneReferencesTest.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// References of every strength, and what OnAttached() sees of them
    class SrProbeComponent : public IComponent {
    public:
        BE_CLASS(SrProbeComponent)

        void OnAttached() override;

        BE_REFLECT_FIELD NodeRef target;
        BE_REFLECT_FIELD Vector<NodeRef> targets;
        BE_REFLECT_FIELD SoftNodeRef soft;
        BE_REFLECT_FIELD ComponentRef<SrLinkComponent> link;
        BE_REFLECT_FIELD AssetRef<XmlResource> asset;
        BE_REFLECT_FIELD SoftAssetRef<XmlResource> softAsset;

        /// The name of the node `target` named at OnAttached(), empty for none
        PoolString attachedTarget;
        /// The children the root of the scene had then
        size_t rootChildren = 0;
    };

}  // namespace BECore::Tests
