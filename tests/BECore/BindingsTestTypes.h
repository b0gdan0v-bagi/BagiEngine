#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/StringUtils.h>
#include <Events/EventBase.h>
#include <cstdint>

namespace BECore::BindingsData {

    // =========================================================================
    // The objects and events a bindings document of the tests names. The .gen.hpp is generated from this header and included in
    // BindingsLoadTest.cpp only. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    CORE_ENUM(BndScreen, uint8_t, Menu, Options, Over)

    /// The payload of an event member
    struct BndPress {
        BE_EVENT(BndPress)

        BE_REFLECT_FIELD int32_t times = 0;
        BE_REFLECT_FIELD String label;
    };

    /// A global event
    struct BndScored : EventBase<BndScored> {
        BE_EVENT(BndScored)

        BE_REFLECT_FIELD int32_t points = 0;
        BE_REFLECT_FIELD PoolString who;
        BE_REFLECT_FIELD String note;

        BndScored() = default;
        BndScored(int32_t points, PoolString who, StringView note = {}) : points(points), who(who), note(note) {}
    };

    /// A payload that no registry holds: it answers as a reflected type does, and the generator never saw it
    struct BndUnlisted {
        static const ClassMeta& GetStaticTypeMeta() {
            static constexpr ClassMeta kMeta{StringUtils::GetHash("BndUnlisted"), "BndUnlisted"};
            return kMeta;
        }
    };

    struct BndButton {
        BE_CLASS(BndButton)

        BE_REFLECT_FIELD int32_t flashed = 0;
        BE_EVENT_FIELD ObjectEvent<BndPress> _pressed;
        BE_EVENT_FIELD ObjectEvent<BndPress> _released;

        BE_FUNCTION void Flash(int32_t times) {
            flashed += times;
        }
    };

    struct BndLost {
        BE_CLASS(BndLost)

        BE_EVENT_FIELD ObjectEvent<BndUnlisted> _gone;
    };

    struct BndPanel {
        BE_CLASS(BndPanel)

        BE_REFLECT_FIELD int32_t width = 0;
        BE_REFLECT_FIELD BndButton ok;
        BE_REFLECT_FIELD Vector<BndButton> rows;
        BE_REFLECT_FIELD BndLost lost;
    };

    struct BndFacts {
        BE_CLASS(BndFacts)

        BE_REFLECT_FIELD int32_t count = 0;
        BE_REFLECT_FIELD bool over = false;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD PoolString key;
        BE_REFLECT_FIELD Vector<int32_t> scores;
    };

    /// What the bindings of the tests call; every method keeps what it was given
    struct BndUi {
        BE_CLASS(BndUi)

        BE_REFLECT_FIELD BndPanel panel;

        PoolString name;
        int32_t number = 0;
        String title;
        BndScreen screen = BndScreen::Menu;
        Vector<int32_t> scores;
        int32_t opened = 0;

        BE_FUNCTION void Open() {
            ++opened;
        }
        BE_FUNCTION void SetNumber(PoolString key, int32_t value) {
            name = key;
            number = value;
        }
        BE_FUNCTION void SetTitle(const String& text) {
            title = text;
        }
        BE_FUNCTION void SetScreen(BndScreen value) {
            screen = value;
        }
        BE_FUNCTION void SetScores(const Vector<int32_t>& values) {
            scores = values;
        }
        BE_FUNCTION void Watch(int32_t* out) {
            *out = number;
        }
        BE_FUNCTION void Steal(String&& text) {
            title = std::move(text);
        }
        BE_FUNCTION void Nine(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f, int32_t g, int32_t h, int32_t i) {
            number = a + b + c + d + e + f + g + h + i;
        }
    };

    /// Keeps the order of the calls made to it and runs what a case put into it, so that a call can do whatever a method of a game could
    struct BndProbe {
        BE_CLASS(BndProbe)

        BE_REFLECT_FIELD bool ready = true;

        Vector<PoolString> notes;
        mutable int32_t looks = 0;
        /// Runs inside `Note`, after the text is kept
        MoveOnlyFunction<void(PoolString)> hook;

        BE_FUNCTION void Note(PoolString text) {
            notes.push_back(text);
            if (hook) {
                hook(text);
            }
        }
        BE_FUNCTION void Look() const {
            ++looks;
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

}  // namespace BECore::BindingsData
