#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Format/Format.h>
#include <BECore/Scenario/ScenarioExpect.h>

namespace BECore {

    /// The member of an object, or a view that is not valid: absent, which no value equals
    [[nodiscard]] inline JsonView MemberOf(JsonView object, StringView name) {
        return object.Find(name).value_or(JsonView{});
    }

    /// The error of a call as a scenario's failure quotes it
    [[nodiscard]] inline String ErrorText(const ControlError& error) {
        return CutScenarioText(error.message.empty() ? error.code : "{}: {}"_format(error.code, error.message));
    }

}  // namespace BECore
