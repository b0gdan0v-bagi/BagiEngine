#pragma once

#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IDeserializer;

    /**
     * @brief Reads a tutorial document and checks it; a refusal carries one message per problem
     *
     * Any error of @p deserializer refuses the whole document, and so does any problem of the checks (`Tutorial/CLAUDE.md`). The read is strict about numbers and booleans, makes a finding of the
     * load diagnostics an error, runs under a `ValueLinkScope` named @p documentName and ends with `FinishLoad()`; what the deserializer collected is left in it for the caller to log.
     */
    [[nodiscard]] std::expected<TutorialLibrary, Vector<String>> ReadTutorialLibrary(IDeserializer& deserializer, StringView documentName);

    /// `ReadTutorialLibrary` of the config @p configName, with every problem logged; a config that is not there is a refusal too
    [[nodiscard]] std::expected<TutorialLibrary, Vector<String>> LoadTutorialLibrary(StringView configName);

}  // namespace BECore
