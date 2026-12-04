#pragma once

#include <BECore/Bindings/LinkedBindings.h>
#include <BECore/File/Path.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class ConfigManager;
    class IDeserializer;

    /**
     * @brief Reads a bindings document and links it; a refusal carries one message per problem
     *
     * Any error of @p deserializer refuses the whole document, and then nothing is linked; else the problems are those of `LinkBindings`. The read is strict about numbers and booleans, makes a
     * finding of the load diagnostics an error, runs under a `ValueLinkScope` named @p documentName and ends with `FinishLoad()`; what the deserializer collected is left in it.
     */
    [[nodiscard]] std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> ReadBindings(IDeserializer& deserializer, StringView documentName);

    /// `ReadBindings` of the config @p configName, with every problem logged. A config that is not there is a refusal, and so is one that is no bindings document: an XML one whose
    /// document element is not `Bindings`, a cooked one of another type
    [[nodiscard]] std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> LoadBindings(StringView configName);

    /// The same of a config of @p configs
    [[nodiscard]] std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> LoadBindings(const ConfigManager& configs, StringView configName);

    /**
     * @brief Reads and links every `*.xml` below @p configFolder whose document element is `Bindings`: the problems, each naming its file, and none when all is well
     *
     * For the test of a game's content: the types, methods and events the documents name must be registered in the program that asks. A file that is no XML is a problem too,
     * since what it is cannot be told.
     */
    [[nodiscard]] Vector<String> CheckBindingsFolder(const Path& configFolder);

}  // namespace BECore
