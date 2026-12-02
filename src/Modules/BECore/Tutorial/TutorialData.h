#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Formulas/NamedFormulas.h>
#include <BECore/Values/Value.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    struct TutorialNames {
        /// The `next` of a step or the `to` of a branch that finishes the tutorial; no step may take it as its id
        static constexpr auto end = "end"_intern;
    };

    /// Where a finished step leads when `when` holds
    struct TutorialBranch {
        BE_CLASS(TutorialBranch)

        BE_REFLECT_FIELD Value<bool> when = true;
        /// The id of a step of the same tutorial, or `TutorialNames::end`
        BE_REFLECT_FIELD PoolString to;
    };

    /// A fixed situation a step asks the game for (`ITutorialHost`); an empty name asks for none
    struct TutorialSituation {
        BE_CLASS(TutorialSituation)

        BE_REFLECT_FIELD PoolString name;
        /// What the game makes of it; the tutorial does not read it
        BE_REFLECT_FIELD String argument;
    };

    /// A value the text of a step shows as `{name}`: exactly one of `integer`, `number` and `word`
    struct TutorialTextArg {
        BE_CLASS(TutorialTextArg)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD Optional<Value<int32_t>> integer;
        BE_REFLECT_FIELD Optional<Value<float>> number;
        BE_REFLECT_FIELD Optional<Value<PoolString>> word;
        /// The word is a key of the string table
        BE_REFLECT_FIELD bool key = false;
        /// The number is followed by the parts of its formula
        BE_REFLECT_FIELD bool explain = false;
    };

    /// One step: what it waits for, what ends it and where it leads (`Tutorial/CLAUDE.md`)
    struct TutorialStep {
        BE_CLASS(TutorialStep)

        BE_REFLECT_FIELD PoolString id;
        /// The step waits until this holds
        BE_REFLECT_FIELD Value<bool> when = true;
        /// The name of an event the step waits for before it starts
        BE_REFLECT_FIELD PoolString startEvent;
        /// The step is done once this holds. Empty means "not written", which a `false` that never ends the step is not
        BE_REFLECT_FIELD Optional<Value<bool>> done;
        /// The name of an event that ends the step
        BE_REFLECT_FIELD PoolString doneEvent;
        /// The player may end the step by confirming it
        BE_REFLECT_FIELD bool confirm = false;
        /// The step is shown even when an earlier run has shown it
        BE_REFLECT_FIELD bool repeat = false;
        /// What the game prepares when the step begins to wait
        BE_REFLECT_FIELD TutorialSituation situation;
        /// The key of the step's text in the string table
        BE_REFLECT_FIELD PoolString text;
        BE_REFLECT_FIELD Vector<TutorialTextArg> args;
        /// Where the step leads when no branch holds: a step id or `TutorialNames::end`; empty is the step that follows
        BE_REFLECT_FIELD PoolString next;
        /// Tried in order when the step ends; the first whose `when` holds decides
        BE_REFLECT_FIELD Vector<TutorialBranch> branches;
    };

    struct TutorialDefinition {
        BE_CLASS(TutorialDefinition)

        BE_REFLECT_FIELD PoolString id;
        BE_REFLECT_FIELD Vector<TutorialStep> steps;

        /// The position of the first step with this id
        [[nodiscard]] Optional<size_t> FindStep(PoolString stepId) const;
    };

    /// A tutorial document: the context its conditions read and its tutorials
    struct TutorialLibrary {
        BE_CLASS(TutorialLibrary)

        // The order of these three is the order of a load: a condition links against the context and the formulas that were read before it
        BE_REFLECT_FIELD ContextDecl context;
        BE_REFLECT_FIELD NamedFormulas formulas;
        BE_REFLECT_FIELD Vector<TutorialDefinition> tutorials;

        /// Compares text, so a name that comes from a client or a save is never interned
        [[nodiscard]] const TutorialDefinition* Find(StringView tutorialId) const;
    };

}  // namespace BECore
