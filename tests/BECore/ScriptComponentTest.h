#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore::Tests {

    CORE_ENUM(ScriptMood, uint8_t, Calm, Loud)

    struct ScriptPokePart {
        BE_EVENT(ScriptPokePart)

        BE_REFLECT_FIELD int32_t depth = 0;
        BE_REFLECT_FIELD Vec2 at;
    };

    /// The payload of a probe's `poked`: a field of every shape a handler's table has
    struct ScriptPoke {
        BE_EVENT(ScriptPoke)

        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD ScriptMood mood = ScriptMood::Calm;
        BE_REFLECT_FIELD Vec3 place;
        BE_REFLECT_FIELD Color tint;
        BE_REFLECT_FIELD ScriptPokePart part;
        BE_REFLECT_FIELD Vector<int32_t> values;
        BE_REFLECT_FIELD Vector<Vec2> path;
        BE_REFLECT_FIELD Vec3d precise;
    };

    /// What the scripts of ScriptComponentTest reach: it keeps their notes and takes away what runs them
    class ScriptProbeComponent : public IComponent {
        BE_CLASS(ScriptProbeComponent)
    public:
        Vector<String> notes;
        MoveOnlyFunction<void()> onDrop;  ///< what `Drop` runs
        BE_REFLECT_FIELD int32_t _number = 0;
        BE_EVENT_FIELD ObjectEvent<ScriptPoke> _poked;

        BE_FUNCTION void Note(const String& text) {
            notes.push_back(text);
        }

        /// Removes the ScriptComponent of this node
        BE_FUNCTION void RemoveScript();

        /// Takes this node out of the tree
        BE_FUNCTION void RemoveNode();

        /// Emits the action `Poke` with @p value
        BE_FUNCTION void Act(const String& value);

        BE_FUNCTION void Drop() {
            onDrop();
        }
    };

}  // namespace BECore::Tests
