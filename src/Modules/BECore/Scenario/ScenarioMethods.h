#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /**
     * @brief Refuses a call a scenario may not make.
     *
     * A scenario is a file of a project that may be somebody else's, and a person runs it with one click: only the methods that play, give input and
     * read are allowed, and the one path a line can name stays in the scenario's folder. @p params is the line's, a view that is not valid when it has none.
     */
    [[nodiscard]] std::expected<void, String> CheckScenarioCall(StringView method, JsonView params);

}  // namespace BECore
