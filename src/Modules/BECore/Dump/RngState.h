#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class IDeserializer;
    class ISerializer;
    class Rng;

    /// Writes the state of @p rng as the object @p name, for what a state dump keeps of a component or of the app
    void WriteRng(ISerializer& serializer, StringView name, const Rng& rng);

    /// Reads what WriteRng() wrote: @p rng then draws what the written one drew next. False, with @p rng as it was, when the object is not there or not whole
    [[nodiscard]] bool ReadRng(IDeserializer& deserializer, StringView name, Rng& rng);

}  // namespace BECore
