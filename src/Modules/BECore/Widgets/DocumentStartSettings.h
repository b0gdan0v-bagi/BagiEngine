#pragma once

#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class JsonWriter;

    /**
     * @brief The warning that `doc_set` and `doc_save` answer for a config that decides how the program starts (`ApplicationConfig`), or nothing for any other document
     *
     * The write itself is allowed: the fields are read once at the start, so only the next start changes. @p documentId is client text, compared and never interned.
     */
    [[nodiscard]] Optional<TextView> StartSettingsWarning(StringView documentId);

    /// Writes the member `warning` of an answer under @p writer's open object when StartSettingsWarning has one for @p documentId
    void WriteStartSettingsWarning(JsonWriter& writer, StringView documentId);

}  // namespace BECore
