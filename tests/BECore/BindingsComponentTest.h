#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore::BindingsData {

    /// A component a bindings document reaches by its type: it keeps what it was told and runs what a case put into it
    class BndSpyComponent : public IComponent {
        BE_CLASS(BndSpyComponent)
    public:
        BE_REFLECT_FIELD PoolString _tag;
        BE_REFLECT_FIELD bool _over = false;

        Vector<PoolString> notes;
        /// Runs inside `Note`, after the text is kept
        MoveOnlyFunction<void(PoolString)> hook;

        BE_FUNCTION void Note(PoolString text) {
            notes.push_back(text);
            if (hook) {
                hook(text);
            }
        }

        bool HasOnDraw() const override {
            return false;
        }

        /// The notes so far, separated by blanks
        [[nodiscard]] String Notes() const {
            String text;
            for (const PoolString note : notes) {
                text += text.empty() ? "" : " ";
                const StringView word = note.ToStringView();
                text.append(word.data(), word.size());
            }
            return text;
        }
    };

    /// A second type of component, for a level that the node of the bindings does not have
    class BndFarComponent : public IComponent {
        BE_CLASS(BndFarComponent)
    public:
        BE_REFLECT_FIELD PoolString _tag;

        Vector<PoolString> notes;

        BE_FUNCTION void Note(PoolString text) {
            notes.push_back(text);
        }

        bool HasOnDraw() const override {
            return false;
        }
    };

}  // namespace BECore::BindingsData
