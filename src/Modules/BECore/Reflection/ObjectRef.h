#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Utils/EnumUtils.h>
#include <concepts>

namespace BECore {

    class AudioClip;
    class Font;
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
     * @brief A reference of a reflected field to a node, a component of a node or an asset: a plain value, the text a file holds
     *
     * The text names the target and an empty text is no reference. A hard reference is checked after a load, a soft one (@p Soft) is not.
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

        explicit ObjectReference(PoolString text) : _text(text) {}

        [[nodiscard]] PoolString GetText() const {
            return _text;
        }

        void SetText(PoolString text) {
            _text = text;
        }

        [[nodiscard]] bool IsEmpty() const {
            return _text.Empty();
        }

        [[nodiscard]] bool operator==(const ObjectReference& other) const {
            return _text == other._text;
        }

    private:
        /// The first member: code that reads a `String`-kind field by offset takes the address of the reference for that of its text
        PoolString _text;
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
                if constexpr (requires { {Object::GetStaticTypeMeta()}->std::convertible_to<const ClassMeta&>; }) {
                    return &Object::GetStaticTypeMeta;
                }
            }
            return nullptr;
        }

    }  // namespace Detail

}  // namespace BECore
