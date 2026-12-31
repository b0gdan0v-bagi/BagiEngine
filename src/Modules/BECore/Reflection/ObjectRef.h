#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Resource/ResourceRequest.h>
#include <BECore/Utils/EnumUtils.h>
#include <concepts>

namespace BECore {

    class AudioClip;
    class Font;
    class IComponent;
    class ITexture;
    class MaterialResource;
    class ModelResource;
    class SceneNode;
    class UIDocument;

    /// What a reflected reference refers to; `None` is a value that is no reference
    CORE_ENUM(ReferenceTarget, uint8_t, None, Node, Component, Asset)

    /// The kind of file a resource class is loaded from; a game specializes it for a resource class of its own
    template <typename T>
    struct AssetKindOf {
        static constexpr AssetKind kValue = AssetKind::Other;
    };

    template <>
    struct AssetKindOf<ITexture> {
        static constexpr AssetKind kValue = AssetKind::Texture;
    };

    template <>
    struct AssetKindOf<Font> {
        static constexpr AssetKind kValue = AssetKind::Font;
    };

    template <>
    struct AssetKindOf<AudioClip> {
        static constexpr AssetKind kValue = AssetKind::Sound;
    };

    template <>
    struct AssetKindOf<ModelResource> {
        static constexpr AssetKind kValue = AssetKind::Model;
    };

    template <>
    struct AssetKindOf<MaterialResource> {
        static constexpr AssetKind kValue = AssetKind::Material;
    };

    template <>
    struct AssetKindOf<UIDocument> {
        static constexpr AssetKind kValue = AssetKind::UiDocument;
    };

    /**
     * @brief The node @p text names, seen from @p from: the ids and the scopes of Scene/CLAUDE.md, "Object references". Null when it names none
     *
     * In a scene it reads the scene's index of ids, so it allocates nothing and walks the tree only after a change of it. A tree in no scene is walked from
     * its top, and its parents must be linked (`SceneNode::LinkParents`).
     */
    [[nodiscard]] SceneNode* FindReferencedNode(const SceneNode& from, StringView text);

    /// The component of exactly the class @p typeName of the node FindReferencedNode() answers
    [[nodiscard]] IComponent* FindReferencedComponent(const SceneNode& from, StringView text, StringView typeName);

    namespace Detail {

        /// The resource at @p path, loaded now (blocking) when the cache does not hold it; null when it cannot be loaded
        [[nodiscard]] IntrusivePtr<IResource> LoadReferencedAsset(PoolString path);

        /// The same without blocking (`ResourceManager::Request`)
        [[nodiscard]] AsyncHandle<IResource> RequestReferencedAsset(PoolString path);

        /// What a hard asset reference holds: the resource and the text it was loaded for, which a write past SetText() leaves behind
        struct HeldAsset {
            IntrusivePtr<IResource> resource;
            PoolString path;
        };

        /**
         * @brief The members of a reference: two layouts, as an empty member would take space for the MSVC ABI
         *
         * The text comes first: code that reads a `String`-kind field by offset takes the address of the reference for that of its text.
         */
        template <bool HoldsAsset>
        struct ReferenceStorage {
            PoolString text;
        };

        template <>
        struct ReferenceStorage<true> {
            PoolString text;
            mutable HeldAsset held;
        };

    }  // namespace Detail

    /**
     * @brief A reference of a reflected field to a node, a component of a node or an asset: a plain value, the text a file holds
     *
     * The text names the target and an empty text is no reference. A hard reference is checked after a load, and a hard asset is loaded then and held; a soft
     * one (@p Soft) is left alone until it is asked.
     *
     * Use the aliases below. The class of a component or an asset may be incomplete where a field is declared, and must be complete where it is reflected.
     */
    template <ReferenceTarget Target, bool Soft, typename TObject>
    class ObjectReference {
    public:
        using Object = TObject;
        static constexpr ReferenceTarget kTarget = Target;
        static constexpr bool kSoft = Soft;

        ObjectReference() = default;

        explicit ObjectReference(PoolString text) : _storage{.text = text} {}

        [[nodiscard]] PoolString GetText() const {
            return _storage.text;
        }

        void SetText(PoolString text) {
            _storage.text = text;
        }

        [[nodiscard]] bool IsEmpty() const {
            return _storage.text.Empty();
        }

        [[nodiscard]] bool operator==(const ObjectReference& other) const {
            return _storage.text == other._storage.text;
        }

        /**
         * @brief The live node or component the text names from @p from, the node whose component holds the reference; null when there is none
         *
         * Looked up at every call and never kept here, so a removed target answers null. Do not keep the pointer across scene edits.
         */
        [[nodiscard]] TObject* Get(const SceneNode& from) const requires(Target == ReferenceTarget::Node || Target == ReferenceTarget::Component) {
            if constexpr (Target == ReferenceTarget::Node) {
                return FindReferencedNode(from, _storage.text.ToStringView());
            } else {
                return static_cast<TObject*>(FindReferencedComponent(from, _storage.text.ToStringView(), TObject::GetStaticTypeName()));
            }
        }

        /**
         * @brief The asset the text names, loaded at the first call after a change of the text (blocking) and held by the reference; main thread only
         *
         * Null for an empty text and for a file that cannot be loaded as a @p TObject, which is not tried again while the text stays.
         */
        [[nodiscard]] TObject* Get() const requires(Target == ReferenceTarget::Asset && !Soft) {
            static_assert(std::derived_from<TObject, IResource>, "An AssetRef names a resource");
            if (_storage.held.path != _storage.text) {
                _storage.held.resource = _storage.text.Empty() ? IntrusivePtr<IResource>() : Detail::LoadReferencedAsset(_storage.text);
                _storage.held.path = _storage.text;
                // A loader answers a file it cannot read with a resource in the state Failed
                if (dynamic_cast<TObject*>(_storage.held.resource.Get()) == nullptr || _storage.held.resource->GetState() == ResourceState::Failed) {
                    _storage.held.resource.Reset();
                }
            }
            return static_cast<TObject*>(_storage.held.resource.Get());
        }

        /// A load of the asset the text names that does not block; empty for an empty text. Keep the handle: the reference holds nothing
        [[nodiscard]] auto Request() const requires(Target == ReferenceTarget::Asset && Soft) {
            static_assert(std::derived_from<TObject, IResource>, "A SoftAssetRef names a resource");
            return _storage.text.Empty() ? AsyncHandle<TObject>() : Detail::RequestReferencedAsset(_storage.text).template As<TObject>();
        }

    private:
        static constexpr bool kHoldsAsset = Target == ReferenceTarget::Asset && !Soft;

        Detail::ReferenceStorage<kHoldsAsset> _storage;
    };

    using NodeRef = ObjectReference<ReferenceTarget::Node, false, SceneNode>;
    using SoftNodeRef = ObjectReference<ReferenceTarget::Node, true, SceneNode>;

    /// The component of type @p T of the node the text names
    template <typename T>
    using ComponentRef = ObjectReference<ReferenceTarget::Component, false, T>;
    template <typename T>
    using SoftComponentRef = ObjectReference<ReferenceTarget::Component, true, T>;

    /// The asset of type @p T under the virtual path the text holds
    template <typename T>
    using AssetRef = ObjectReference<ReferenceTarget::Asset, false, T>;
    template <typename T>
    using SoftAssetRef = ObjectReference<ReferenceTarget::Asset, true, T>;

    namespace Detail {

        template <typename T>
        inline constexpr bool kIsObjectReference = false;

        template <ReferenceTarget Target, bool Soft, typename TObject>
        inline constexpr bool kIsObjectReference<ObjectReference<Target, Soft, TObject>> = true;

    }  // namespace Detail

    template <typename T>
    concept IsObjectReference = Detail::kIsObjectReference<T>;

    namespace Detail {

        /// The `ClassMeta` accessor of the class a reference type names; null for a node and for a class with no `BE_CLASS`
        template <IsObjectReference TReference>
        constexpr auto ReferenceObjectMeta() -> const ClassMeta& (*)() {
            if constexpr (TReference::kTarget != ReferenceTarget::Node) {
                using Object = typename TReference::Object;
                // An incomplete class would silently have no meta here and one in a unit that includes it
                static_assert(sizeof(Object) > 0, "Include the header of the class a ComponentRef or AssetRef names where its field is reflected");
                if constexpr (requires {
                                  {
                                      Object::GetStaticTypeMeta()
                                  } -> std::convertible_to<const ClassMeta&>;
                              }) {
                    return &Object::GetStaticTypeMeta;
                }
            }
            return nullptr;
        }

    }  // namespace Detail

}  // namespace BECore
