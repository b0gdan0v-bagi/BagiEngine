#include "FieldHelpControl.h"

#include <BECore/Control/ControlService.h>
#include <Widgets/SceneEditor/FieldHelp.h>

namespace BECore {

    void RegisterFieldHelpControl(ControlService& service, const FieldHelp& help) {
        service.SetFieldHelp([&help](StringView component, StringView field) {
            const FieldHelpAnswer answer = help.Find(component, field);
            return answer.source == FieldHelpSource::Engine || answer.source == FieldHelpSource::Game ? answer.text : StringView();
        });
    }

    void UnregisterFieldHelpControl(ControlService& service) {
        service.SetFieldHelp({});
    }

}  // namespace BECore
