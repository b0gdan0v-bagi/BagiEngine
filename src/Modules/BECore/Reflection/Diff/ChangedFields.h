#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/TypedRef.h>
#include <type_traits>

namespace BECore {

    /**
     * @brief Writes into the current scope of @p serializer what `Serialize` of @p object writes, without the fields that save as those of @p base
     *
     * @p base is an object of the same dynamic type in the state the load goes into. False, with nothing written, when the types differ or a
     * handle is empty. What is written and left out: `Reflection/Diff/CLAUDE.md`.
     */
    bool SaveChangedFields(ISerializer& serializer, const TypedRef& object, const TypedRef& base);

    /**
     * @brief SaveChangedFields against a default-made object of the dynamic type of @p object: what a load into a default-made object needs
     *
     * The default one is made by the type's factory, or as a `T` when that is the dynamic type; an object of a type that neither makes is
     * written whole.
     */
    template <typename T>
    requires Detail::HasStaticTypeMeta<T> void SaveNonDefaultFields(ISerializer& serializer, const T& object) {
        const TypedRef ref = TypedRef::Of(object);
        if (ref && ref.type->create != nullptr) {
            const OwnedObject made = ref.type->create();
            SaveChangedFields(serializer, ref, TypedRef{made.Get(), ref.type, false});
            return;
        }
        if constexpr (std::is_default_constructible_v<T>) {
            if (ref && ref.type->Hash() == T::GetStaticTypeMeta().typeHash) {
                if constexpr (requires(const T& counted) { counted.AddRef(); }) {
                    const IntrusivePtr<T> made = New<T>();
                    SaveChangedFields(serializer, ref, TypedRef::Of(*made));
                } else {
                    T made{};
                    SaveChangedFields(serializer, ref, TypedRef::Of(made));
                }
                return;
            }
        }
        object.Serialize(serializer);
    }

}  // namespace BECore
