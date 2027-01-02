#include "TutorialLibrary.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/TypedConfig.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Values/ValueLinkScope.h>
#include <EASTL/algorithm.h>
#include <Events/EventsByName.h>

namespace BECore {

    namespace {

        /// How a message names a tutorial or a step: by its id, or by its place when it has none
        String NameOf(StringView kind, PoolString id, size_t index) {
            return id.Empty() ? Format("{} #{}", kind, index + 1) : Format("{} '{}'", kind, id.ToStringView());
        }

        void CheckEvent(StringView where, StringView key, PoolString event, Vector<String>& problems) {
            if (event.Empty()) {
                return;
            }
            if (const auto found = FindEventType(event.ToStringView()); !found.has_value()) {
                problems.push_back(Format("{}: {}: {}", where, key, found.error().message));
            }
        }

        void CheckDestination(const TutorialDefinition& tutorial, StringView where, StringView key, PoolString destination, Vector<String>& problems) {
            if (destination != TutorialNames::end && !tutorial.FindStep(destination).has_value()) {
                const PoolString end = TutorialNames::end;
                problems.push_back(Format("{}: {} '{}' names no step of the tutorial and is not '{}'", where, key, destination.ToStringView(), end.ToStringView()));
            }
        }

        void CheckNamedThing(const TutorialTarget& thing, StringView key, StringView where, Vector<String>& problems) {
            if (int{!thing.element.empty()} + int{!thing.node.empty()} + int{!thing.rect.Empty()} > 1) {
                problems.push_back(Format("{}: the {} names more than one of 'element', 'node' and 'rect'", where, key));
            }
            if (thing.canvas.empty() != thing.element.empty()) {
                problems.push_back(Format("{}: the {} has one of 'canvas' and 'element' without the other", where, key));
            }
        }

        void CheckTargets(const TutorialStep& step, StringView where, Vector<String>& problems) {
            CheckNamedThing(step.target, "target", where, problems);
            CheckNamedThing(step.keepClear, "keepClear", where, problems);
            if (step.input == TutorialInput::Target && step.target.IsEmpty()) {
                problems.push_back(Format("{}: input 'Target' needs a target", where));
            }
        }

        void CheckArgs(const TutorialStep& step, StringView stepName, Vector<String>& problems) {
            for (size_t index = 0; index < step.args.size(); ++index) {
                const TutorialTextArg& arg = step.args[index];
                const String where = Format("{}, {}", stepName, NameOf("arg", arg.name, index));
                if (arg.name.Empty()) {
                    problems.push_back(Format("{}: has no name", where));
                } else if (eastl::find_if(step.args.begin(), step.args.end(), [&arg](const TutorialTextArg& other) { return other.name == arg.name; }) != &arg) {
                    problems.push_back(Format("{}: an earlier arg has this name", where));
                }
                const int values = int{arg.integer.has_value()} + int{arg.number.has_value()} + int{arg.word.has_value()};
                if (values != 1) {
                    problems.push_back(Format("{}: needs exactly one of 'integer', 'number' and 'word'", where));
                }
                if (arg.key && !arg.word.has_value()) {
                    problems.push_back(Format("{}: 'key' is for a 'word'", where));
                }
                if (arg.explain && !arg.integer.has_value() && !arg.number.has_value()) {
                    problems.push_back(Format("{}: 'explain' is for an 'integer' or a 'number'", where));
                }
            }
        }

        void CheckStep(const TutorialDefinition& tutorial, StringView tutorialName, size_t index, Vector<String>& problems) {
            const TutorialStep& step = tutorial.steps[index];
            const String where = Format("{}, {}", tutorialName, NameOf("step", step.id, index));
            if (step.id.Empty()) {
                problems.push_back(Format("{}: has no id", where));
            } else if (step.id == TutorialNames::end) {
                problems.push_back(Format("{}: the id is reserved for the target that finishes a tutorial", where));
            } else if (tutorial.FindStep(step.id) != index) {
                problems.push_back(Format("{}: an earlier step has this id", where));
            }
            if (!step.done.has_value() && step.doneEvent.Empty() && !step.confirm) {
                problems.push_back(Format("{}: nothing ends the step, it needs 'done', 'doneEvent' or 'confirm'", where));
            }
            if (step.situation.name.Empty() && !step.situation.argument.empty()) {
                problems.push_back(Format("{}: the situation has an argument and no name", where));
            }
            CheckTargets(step, where, problems);
            CheckArgs(step, where, problems);
            CheckEvent(where, "startEvent", step.startEvent, problems);
            CheckEvent(where, "doneEvent", step.doneEvent, problems);
            if (!step.next.Empty()) {
                CheckDestination(tutorial, where, "next", step.next, problems);
            }
            for (const TutorialBranch& branch : step.branches) {
                CheckDestination(tutorial, where, "branch to", branch.to, problems);
            }
        }

        Vector<String> FindProblems(const TutorialLibrary& library) {
            Vector<String> problems;
            for (size_t index = 0; index < library.tutorials.size(); ++index) {
                const TutorialDefinition& tutorial = library.tutorials[index];
                const String name = NameOf("tutorial", tutorial.id, index);
                if (tutorial.id.Empty()) {
                    problems.push_back(Format("{}: has no id", name));
                } else if (library.Find(tutorial.id.ToStringView()) != &tutorial) {
                    problems.push_back(Format("{}: an earlier tutorial has this id", name));
                }
                if (tutorial.steps.empty()) {
                    problems.push_back(Format("{}: has no step", name));
                }
                for (size_t step = 0; step < tutorial.steps.size(); ++step) {
                    CheckStep(tutorial, name, step, problems);
                }
            }
            return problems;
        }

    }  // namespace

    std::expected<TutorialLibrary, Vector<String>> ReadTutorialLibrary(IDeserializer& deserializer, StringView documentName) {
        TutorialLibrary library;
        // A boolean that is not one would read as false in silence, and the document is refused on any error anyway
        deserializer.SetStrictValues(true);
        // So is a misspelt key: what it was meant to write keeps its default
        deserializer.SetDiagnostics(DiagnosticsMode::Error);
        {
            const ValueLinkScope scope(documentName);
            library.Deserialize(deserializer);
            deserializer.FinishLoad();
        }
        Vector<String> problems;
        for (const DeserializeError& error : deserializer.GetErrors()) {
            problems.push_back(DescribeReadError(error));
        }
        // What failed to load keeps its default, so the checks of a half-read document would only add noise
        if (problems.empty()) {
            problems = FindProblems(library);
        }
        if (!problems.empty()) {
            return std::unexpected(std::move(problems));
        }
        return library;
    }

    std::expected<TutorialLibrary, Vector<String>> LoadTutorialLibrary(StringView configName) {
        const UniquePtr<IDeserializer> deserializer = CoreManager::GetConfigManager().CreateDeserializer(configName);
        if (!deserializer) {
            Vector<String> problems{Format("There is no config '{}'", configName)};
            LOG_ERROR("{}", problems.front());
            return std::unexpected(std::move(problems));
        }
        auto loaded = ReadTutorialLibrary(*deserializer, configName);
        LogDeserializeErrors(configName, *deserializer);
        // The checks of a document that loaded without an error are in no deserializer
        if (!loaded.has_value() && !deserializer->HasErrors()) {
            for (const String& problem : loaded.error()) {
                LOG_ERROR("Config '{}': {}", configName, problem);
            }
        }
        return loaded;
    }

}  // namespace BECore
