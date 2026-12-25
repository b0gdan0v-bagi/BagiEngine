#pragma once

#include <type_traits>

namespace BECore {

    class IComponent;
    class SceneNode;

    /**
     * A link is a raw pointer to a live object of a scene: a `SceneNode*`, or a pointer to `IComponent` or to a `BE_CLASS` derived from it, `const` or not.
     * It names the object and owns nothing, so content never holds one (`ISerializer::WriteNodeLink`).
     */
    namespace Detail {

        /// Whether a pointer to @p T is a component link. A pointee must be complete: a translation unit that did not see its bases would give another answer
        /// than the others, and the linker would keep one of the two
        template <typename T>
        consteval bool IsLinkedComponent() {
            if constexpr (std::is_same_v<T, SceneNode>) {
                return false;
            } else if constexpr (!requires { sizeof(T); }) {
                static_assert(
                    requires { sizeof(T); },
                    "A pointer in a reflected field or a BE_FUNCTION signature needs the whole pointee type: include the header that defines it (a reference needs none and stays not callable)");
                return false;
            } else if constexpr (std::is_base_of_v<IComponent, T>) {
                // A class with no BE_CLASS of its own would be checked as the parent it takes the meta from
                return std::is_same_v<typename T::ReflectedClass, T>;
            } else {
                return false;
            }
        }

        template <typename T>
        struct LinkTraits {
            static constexpr bool kNode = false;
            static constexpr bool kComponent = false;
        };

        template <typename T>
        requires std::is_class_v<T> struct LinkTraits<T*> {
            static constexpr bool kNode = std::is_same_v<std::remove_cv_t<T>, SceneNode>;
            static constexpr bool kComponent = IsLinkedComponent<std::remove_cv_t<T>>();
        };

        template <typename T>
        concept IsNodeLink = LinkTraits<std::remove_cv_t<T>>::kNode;

        template <typename T>
        concept IsComponentLink = LinkTraits<std::remove_cv_t<T>>::kComponent;

        template <typename T>
        concept IsLink = IsNodeLink<T> || IsComponentLink<T>;

    }  // namespace Detail

}  // namespace BECore
