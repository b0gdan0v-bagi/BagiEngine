#include "TutorialHub.h"

#include <BECore/Tutorial/TutorialRunner.h>

namespace BECore {

    TutorialHub::~TutorialHub() {
        if (_runner != nullptr) {
            _runner->LoseHub({});
        }
    }

    void TutorialHub::Hold(PassKey<TutorialRunner>, TutorialRunner& runner) {
        if (_runner != nullptr) {
            _runner->LoseHub({});
        }
        _runner = &runner;
    }

}  // namespace BECore
