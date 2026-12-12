#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// What the scripts of ScriptComponentTest reach: it keeps their notes and takes away what runs them
    class ScriptProbeComponent : public IComponent {
        BE_CLASS(ScriptProbeComponent)
    public:
        Vector<String> notes;
        BE_REFLECT_FIELD int32_t _number = 0;

        BE_FUNCTION void Note(const String& text) {
            notes.push_back(text);
        }

        /// Removes the ScriptComponent of this node
        BE_FUNCTION void RemoveScript();

        /// Takes this node out of the tree
        BE_FUNCTION void RemoveNode();
    };

}  // namespace BECore::Tests
