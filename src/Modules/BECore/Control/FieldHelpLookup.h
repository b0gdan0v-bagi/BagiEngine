#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    /**
     * @brief The help text of a component field, as `describe_type` offers it: the empty view when there is none
     *
     * `BECore` holds no help table (the Scene Editor owns it and reloads it), so the widget hands the service this lookup (`ControlService::SetFieldHelp`).
     * It is asked with the described class and the field's serialized name, runs on the main thread, and the text it returns must stay valid until the handler has written its reply.
     */
    using FieldHelpLookup = MoveOnlyFunction<StringView(StringView component, StringView field)>;

}  // namespace BECore
