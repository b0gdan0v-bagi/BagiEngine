#pragma once

#include <BECore/Application/CommandLine.h>
#include <BECore/Types/Types.h>

// What the app needs of a browser's page, which has no command line, no stdout to read and nothing to quit to
namespace BECore::Stress {

    /**
     * @brief The `--stress-*` arguments the query of a page's address asks for (`location.search`, with or without its `?`): `stress-ramp` is
     *        `--stress-ramp`, `stress-scene=ui` is `--stress-scene=ui`.
     *
     * Every other parameter is dropped, so an address cannot hand the engine a flag of its own (`--editor`). Nothing is percent-decoded: no value
     * of a stress flag needs it, and the parser refuses an encoded one by name.
     */
    Vector<String> StressArgumentsOfQuery(StringView query);

    /// @p commandLine with the arguments of the page's address after its own, so the program's win; a copy where there is no page (a native build)
    CommandLine WithPageArguments(const CommandLine& commandLine);

    /// Shows @p text and the browser's user agent over the page, as text that can be selected; false where there is no page, and nothing is shown
    bool ShowOnPage(StringView text);

}  // namespace BECore::Stress
