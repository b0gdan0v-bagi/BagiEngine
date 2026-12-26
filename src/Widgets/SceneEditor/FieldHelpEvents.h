#pragma once

#include <Events/EventBase.h>

namespace BECore {

    /// The Field Help panel wrote a help file, so a table read before is stale. Needed besides `ConfigChangedEvent`, which for a file the save has
    /// just made comes only while the files are watched, and later than the save
    struct FieldHelpSavedEvent : public EventBase<FieldHelpSavedEvent> {};

}  // namespace BECore
