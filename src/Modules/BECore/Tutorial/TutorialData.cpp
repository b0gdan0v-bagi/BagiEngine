#include "TutorialData.h"

#include <Generated/TutorialData.gen.hpp>

namespace BECore {

    Optional<size_t> TutorialDefinition::FindStep(PoolString stepId) const {
        for (size_t index = 0; index < steps.size(); ++index) {
            if (steps[index].id == stepId) {
                return index;
            }
        }
        return {};
    }

    const TutorialDefinition* TutorialLibrary::Find(StringView tutorialId) const {
        for (const TutorialDefinition& tutorial : tutorials) {
            if (tutorial.id.ToStringView() == tutorialId) {
                return &tutorial;
            }
        }
        return nullptr;
    }

}  // namespace BECore
