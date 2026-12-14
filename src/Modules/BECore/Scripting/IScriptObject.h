#pragma once

#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief An object a script holds that may die while its handle lives, and whose owner hears of the writes
     *
     * `IScriptHost::Follow` makes a handle over it. The host holds a reference until `Detach`, and one more for the length of an
     * access, so what `Resolve` gave stays usable while a method of it ends the handle.
     */
    class IScriptObject : public RefCountedNonAtomic {
    public:
        /// The object now, or an empty one once it is gone. Asked at every access; it must not call the host
        [[nodiscard]] virtual TypedRef Resolve() = 0;

        /**
         * @brief A write through the handle, or through a child of it, succeeded
         *
         * @p field is the serialized name of the object's own field the write went through (`items` for `items[1].name`), valid
         * during the call. It may call the host.
         */
        virtual void OnWritten(StringView field) = 0;
    };

}  // namespace BECore
