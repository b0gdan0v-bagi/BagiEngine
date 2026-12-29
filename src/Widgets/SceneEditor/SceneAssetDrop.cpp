#include "SceneAssetDrop.h"

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/File/Path.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Text/TextComponent.h>

namespace BECore {

    namespace {

        // The box of the text a dropped font makes, in scene units: room for a file name at the default font size
        constexpr float kTextBoxWidth = 240.0f;
        constexpr float kTextBoxHeight = 40.0f;

        /// The top left corner of a box of @p size whose middle is at @p middle
        Vec2 CornerAround(Vec2 middle, Vec2 size) {
            return middle - size * 0.5f;
        }

        void AddCentredBox(SceneNode& node, Vec2 middle, Vec2 size) {
            const Vec2 corner = CornerAround(middle, size);
            AddNodeBox(node, {corner.x, corner.y, size.x, size.y});
        }

        /// An empty authored node at the top of @p scene, named after the file
        IntrusivePtr<SceneNode> MakeNode(Scene& scene, StringView path) {
            const PoolString name = scene.MakeUniqueSiblingName(scene.GetRootNode(), PathStem(path));
            IntrusivePtr<SceneNode> node = scene.CreateNode(name);
            node->SetGenerated(false);
            return node;
        }

        std::expected<SceneNode*, String> AddInstance(Scene& scene, const SceneAssetDrop& drop, NodeFileLoaderRef loader) {
            const StringView ref = NodeRefOfPath(drop.path.ToStringView());
            if (ref.empty()) {
                return std::unexpected(Format("'{}' is not a node file under config", drop.path.CStr()));
            }
            const std::expected<SceneNode*, String> added = AddNodeFileInstance(scene, ref, nullptr, loader);
            if (!added) {
                return added;
            }
            SceneNode* const node = *added;
            if (drop.keepFilePosition) {
                return node;
            }
            if (const IntrusivePtr<TransformComponent> transform = node->GetComponent<TransformComponent>()) {
                // Where the middle of the box is seen from a position of (0, 0): the file's scale and turn move it about the pivot. The node is at the top of
                // the scene, so its parent's space is the scene's
                transform->SetPosition2D({});
                const Vec2 middle = transform->GetWorld2D().TransformPoint(GetNodeSize(*node).value_or(Vec2{}) * 0.5f);
                transform->SetPosition2D(drop.position - middle);
            }
            return node;
        }

    }  // namespace

    std::expected<SceneNode*, String> AddNodeFileInstance(Scene& scene, StringView ref, SceneNode* parent, NodeFileLoaderRef loader) {
        pugi::xml_document reference;
        reference.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(String(ref).c_str());
        // Expanded here first: the reason reaches the caller, and InstantiateNode has nothing left to refuse
        pugi::xml_document expanded;
        String error;
        NestedNodeFindings nested;
        if (!ExpandNodeReference(reference.document_element(), loader, true, expanded, error, nullptr, &nested)) {
            return std::unexpected(Format("'{}': {}", ref, error));
        }
        // An instance of it would lack what was cut, and the scene would take no save from then on
        if (nested.cutByLimit) {
            return std::unexpected(Format("'{}': {}", ref, nested.errors.front()));
        }
        const IntrusivePtr<SceneNode> node = scene.InstantiateNode(reference.document_element(), loader, parent);
        if (!node) {
            return std::unexpected(Format("'{}' cannot be instantiated", ref));
        }
        node->SetGenerated(false);
        return node.Get();
    }

    bool MakesSceneNode(AssetKind kind) {
        switch (kind) {
            case AssetKind::Texture:
            case AssetKind::Font:
            case AssetKind::Sound:
            case AssetKind::Node:
                return true;
            case AssetKind::None:
            case AssetKind::Scene:
            case AssetKind::UiDocument:
            case AssetKind::Config:
            case AssetKind::Model:
            case AssetKind::Material:
            case AssetKind::Other:
            case AssetKind::HeightMap:
                break;
        }
        return false;
    }

    std::expected<SceneNode*, String> AddSceneNodeOfAsset(Scene& scene, const SceneAssetDrop& drop, NodeFileLoaderRef loader) {
        if (!MakesSceneNode(drop.kind)) {
            return std::unexpected(Format("'{}' makes no node", drop.path.CStr()));
        }
        if (drop.kind == AssetKind::Node) {
            return AddInstance(scene, drop, loader);
        }
        if (drop.kind == AssetKind::Texture && (drop.textureSize.x <= 0.0f || drop.textureSize.y <= 0.0f)) {
            return std::unexpected(Format("'{}' did not load as a picture", drop.path.CStr()));
        }

        const StringView path = drop.path.ToStringView();
        const IntrusivePtr<SceneNode> node = MakeNode(scene, path);
        // The fields are set before AddComponent: attaching is where a component loads its file
        if (drop.kind == AssetKind::Texture) {
            AddCentredBox(*node, drop.position, drop.textureSize);
            IntrusivePtr<SpriteRendererComponent> sprite = New<SpriteRendererComponent>();
            sprite->_texturePath = drop.path;
            node->AddComponent(std::move(sprite));
        } else if (drop.kind == AssetKind::Font) {
            AddCentredBox(*node, drop.position, Vec2{kTextBoxWidth, kTextBoxHeight});
            IntrusivePtr<TextComponent> text = New<TextComponent>();
            text->_text = String(PathStem(path));
            text->_fontPath = drop.path;
            node->AddComponent(std::move(text));
        } else {
            IntrusivePtr<AudioSourceComponent> audio = New<AudioSourceComponent>();
            audio->_clip = drop.path;
            node->AddComponent(std::move(audio));
        }
        return node.Get();
    }

}  // namespace BECore
