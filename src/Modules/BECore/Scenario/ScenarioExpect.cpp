#include "ScenarioExpect.h"

#include <BECore/Control/JsonViewOps.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Text/Utf8.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kError = "error";
        constexpr StringView kResult = "result";
        constexpr StringView kEqual = "equal";
        constexpr StringView kPointers = "pointers";
        constexpr StringView kFind = "find";
        constexpr StringView kAtMost = "atMost";
        constexpr StringView kAtLeast = "atLeast";
        constexpr StringView kReference = "reference";
        constexpr StringView kVersionStep = "versionStep";
        constexpr StringView kEvent = "event";
        constexpr StringView kLogClean = "logClean";
        constexpr StringView kLogNoErrors = "logNoErrors";

        constexpr StringView kExpectMembers[] = {kError, kResult, kEqual, kPointers, kFind, kAtMost, kAtLeast, kReference, kVersionStep, kEvent, kLogClean, kLogNoErrors};
        constexpr StringView kFindMembers[] = {"where", "equal", "count"};
        constexpr StringView kEventMembers[] = {"name", "equal", "timeout"};
        constexpr StringView kReferenceMembers[] = {"png", "threshold", "maxShare", "region"};
        constexpr int64_t kMaxChannelValue = 255;
        constexpr size_t kRegionCorners = 4;
        constexpr size_t kEventsShown = 3;

        // =============================================================================
        // Texts
        // =============================================================================

        String Shown(JsonView value) {
            if (!value.IsValid()) {
                return "<absent>";
            }
            String text;
            JsonWriter writer(text);
            WriteJson(writer, value);
            return CutScenarioText(text);
        }

        String ErrorText(const ControlError& error) {
            return CutScenarioText(error.message.empty() ? error.code : "{}: {}"_format(error.code, error.message));
        }

        /// A part of the answer; a failed call has none, and the error says why
        String AnswerText(const ScenarioOutcome& outcome, JsonView value) {
            return outcome.error != nullptr ? "the call failed: {}"_format(ErrorText(*outcome.error)) : Shown(value);
        }

        String LogText(Span<const String> lines) {
            String text = "{} line(s):"_format(lines.size());
            for (size_t i = 0; i < lines.size() && i < kScenarioLogLinesShown; ++i) {
                text += "\n    ";
                text += CutScenarioText(lines[i]);
            }
            return text;
        }

        String EventsNote(Span<const String> events) {
            if (events.empty()) {
                return " (none arrived)";
            }
            String note = " (arrived: ";
            for (size_t i = 0; i < events.size() && i < kEventsShown; ++i) {
                if (i != 0) {
                    note += ", ";
                }
                note += CutScenarioText(events[i]);
            }
            note += ")";
            return note;
        }

        ScenarioFailure Fail(StringView expectation, String expected, String actual) {
            return ScenarioFailure{expectation, std::move(expected), std::move(actual)};
        }

        // =============================================================================
        // Reading the answer
        // =============================================================================

        /// The member of an object, or a view that is not valid: absent, which no value equals
        JsonView MemberOf(JsonView object, StringView name) {
            return object.Find(name).value_or(JsonView{});
        }

        JsonView AtPointer(JsonView document, StringView pointer) {
            // A token that is not an index of an array is as absent as a missing key: the syntax was checked when the file was read
            const auto found = FindJsonPointer(document, pointer);
            return found && *found ? **found : JsonView{};
        }

        bool HasMembers(JsonView object, JsonView wanted) {
            String scratch;
            for (const JsonMember member : wanted.Members()) {
                if (!JsonEquals(MemberOf(object, DecodedJsonText(member.key, scratch)), member.value)) {
                    return false;
                }
            }
            return true;
        }

        struct Matches {
            JsonView first;
            int64_t count = 0;
        };

        /// Every object of @p node, itself included, in document order; the tape bounds the depth
        void FindObjects(JsonView node, JsonView where, Matches& matches) {
            if (node.IsObject()) {
                if (HasMembers(node, where)) {
                    if (matches.count == 0) {
                        matches.first = node;
                    }
                    ++matches.count;
                }
                for (const JsonMember member : node.Members()) {
                    FindObjects(member.value, where, matches);
                }
                return;
            }
            for (const JsonView item : node.Items()) {
                FindObjects(item, where, matches);
            }
        }

        Optional<ScenarioFailure> JudgeFind(JsonView find, const ScenarioOutcome& outcome) {
            size_t index = 0;
            for (const JsonView entry : find.Items()) {
                const JsonView where = MemberOf(entry, "where");
                const JsonView equal = MemberOf(entry, "equal");
                const JsonView count = MemberOf(entry, "count");
                const String name = "find[{}] where {}"_format(index++, Shown(where));
                Matches matches;
                FindObjects(outcome.result, where, matches);
                if (outcome.error != nullptr) {
                    return Fail(kFind, name, AnswerText(outcome, {}));
                }
                if (count.IsValid() && matches.count != count.AsInt64().value_or(0)) {
                    return Fail(kFind, "{}: count {}"_format(name, Shown(count)), "{} object(s) match"_format(matches.count));
                }
                if ((!count.IsValid() || equal.IsValid()) && matches.count == 0) {
                    return Fail(kFind, name, "no object matches");
                }
                String scratch;
                for (const JsonMember member : equal.Members()) {
                    const StringView key = DecodedJsonText(member.key, scratch);
                    const JsonView actual = MemberOf(matches.first, key);
                    if (!JsonEquals(actual, member.value)) {
                        return Fail(kFind, "{}: {} = {}"_format(name, CutScenarioText(key), Shown(member.value)), "{} = {}"_format(CutScenarioText(key), Shown(actual)));
                    }
                }
            }
            return {};
        }

        Optional<ScenarioFailure> JudgeBounds(JsonView bounds, const ScenarioOutcome& outcome, bool isUpper) {
            const StringView expectation = isUpper ? kAtMost : kAtLeast;
            String scratch;
            for (const JsonMember member : bounds.Members()) {
                const StringView pointer = DecodedJsonText(member.key, scratch);
                const JsonView actual = AtPointer(outcome.result, pointer);
                const Optional<double> value = actual.AsDouble();
                const double limit = member.value.AsDouble().value_or(0.0);
                if (!value || (isUpper ? *value > limit : *value < limit)) {
                    return Fail(expectation, "{} {} {}"_format(CutScenarioText(pointer), isUpper ? "<=" : ">=", Shown(member.value)),
                                "{} = {}"_format(CutScenarioText(pointer), AnswerText(outcome, actual)));
                }
            }
            return {};
        }

        // =============================================================================
        // The shape of an expect
        // =============================================================================

        std::expected<void, String> Refuse(String message) {
            return std::unexpected(std::move(message));
        }

        /// A number an `expect` or a header gives: finite
        Optional<double> FiniteNumber(JsonView value) {
            const Optional<double> number = value.AsDouble();
            return number && std::isfinite(*number) ? number : Optional<double>{};
        }

        /// The `png` of a reference stays in the scenario's folder
        std::expected<void, String> CheckReference(JsonView reference) {
            if (!reference.IsObject()) {
                return Refuse("expect.reference has to be an object");
            }
            if (auto members = CheckScenarioMembers(reference, kReferenceMembers, "expect.reference"); !members) {
                return members;
            }
            String png;
            if (!MemberOf(reference, "png").ReadText(png) || png.empty()) {
                return Refuse("expect.reference needs \"png\", the reference picture as a path relative to the scenario file");
            }
            if (!IsConfinedVirtualPath(png)) {
                return Refuse("expect.reference.png has to be a path inside the scenario's folder, not '{}'"_format(CutScenarioText(png)));
            }
            if (const JsonView threshold = MemberOf(reference, "threshold"); threshold.IsValid()) {
                const Optional<int64_t> value = threshold.AsInt64();
                if (!value || *value < 0 || *value > kMaxChannelValue) {
                    return Refuse("expect.reference.threshold has to be a whole number from 0 to {}"_format(kMaxChannelValue));
                }
            }
            if (const JsonView maxShare = MemberOf(reference, "maxShare"); maxShare.IsValid()) {
                const Optional<double> value = FiniteNumber(maxShare);
                if (!value || *value < 0.0 || *value > 1.0) {
                    return Refuse("expect.reference.maxShare has to be a number from 0 to 1 (the share of changed pixels)");
                }
            }
            if (const JsonView region = MemberOf(reference, "region"); region.IsValid()) {
                bool whole = region.IsArray() && region.Size() == kRegionCorners;
                for (const JsonView corner : region.Items()) {
                    whole = whole && corner.AsInt64().has_value();
                }
                if (!whole) {
                    return Refuse("expect.reference.region has to be four whole numbers [x0, y0, x1, y1]");
                }
            }
            return {};
        }

        std::expected<void, String> CheckEvent(JsonView event) {
            if (!event.IsObject()) {
                return Refuse("expect.event has to be an object");
            }
            if (auto members = CheckScenarioMembers(event, kEventMembers, "expect.event"); !members) {
                return members;
            }
            String name;
            if (!MemberOf(event, "name").ReadText(name) || name.empty()) {
                return Refuse("expect.event needs \"name\", the name of the push as a string");
            }
            if (const JsonView equal = MemberOf(event, "equal"); equal.IsValid() && !equal.IsObject()) {
                return Refuse("expect.event.equal has to be an object");
            }
            if (const JsonView timeout = MemberOf(event, "timeout"); timeout.IsValid()) {
                const Optional<double> seconds = FiniteNumber(timeout);
                if (!seconds || *seconds < 0.0) {
                    return Refuse("expect.event.timeout has to be a number of seconds, 0 or more");
                }
            }
            return {};
        }

        std::expected<void, String> CheckFind(JsonView find) {
            if (!find.IsArray()) {
                return Refuse("expect.find has to be an array of objects");
            }
            for (const JsonView entry : find.Items()) {
                if (!entry.IsObject()) {
                    return Refuse("expect.find has to be an array of objects");
                }
                if (auto members = CheckScenarioMembers(entry, kFindMembers, "expect.find"); !members) {
                    return members;
                }
                const JsonView where = MemberOf(entry, "where");
                if (!where.IsObject() || where.Size() == 0) {
                    return Refuse("expect.find needs \"where\", an object of member to value");
                }
                const JsonView equal = MemberOf(entry, "equal");
                if (equal.IsValid() && !equal.IsObject()) {
                    return Refuse("expect.find.equal has to be an object");
                }
                if (const JsonView count = MemberOf(entry, "count"); count.IsValid()) {
                    const Optional<int64_t> value = count.AsInt64();
                    if (!value || *value < 0) {
                        return Refuse("expect.find.count has to be a whole number, 0 or more");
                    }
                    if (*value == 0 && equal.IsValid()) {
                        return Refuse("expect.find with count 0 takes no \"equal\": there is no object to judge");
                    }
                }
            }
            return {};
        }

        std::expected<void, String> CheckPointerMap(JsonView map, StringView name, bool wantsNumbers) {
            if (!map.IsObject()) {
                return Refuse("expect.{} has to be an object of JSON pointer to value"_format(name));
            }
            String scratch;
            for (const JsonMember member : map.Members()) {
                if (const auto pointer = CheckJsonPointer(DecodedJsonText(member.key, scratch)); !pointer) {
                    return Refuse("expect.{}: {}"_format(name, pointer.error().message));
                }
                if (wantsNumbers && !FiniteNumber(member.value)) {
                    return Refuse("expect.{} takes numbers"_format(name));
                }
            }
            return {};
        }

    }  // namespace

    String CutScenarioText(StringView text) {
        const StringView cut = Utf8::CutToBytes(text, kScenarioTextLimit);
        String result(cut.begin(), cut.end());
        if (cut.size() < text.size()) {
            result += "...";
        }
        return result;
    }

    Optional<int64_t> ScenarioVersionOf(JsonView result) {
        return MemberOf(result, "version").AsInt64();
    }

    Optional<int64_t> ScenarioVersionTracker::StepOf(JsonView result) {
        const Optional<int64_t> version = ScenarioVersionOf(result);
        if (!version) {
            return {};
        }
        Optional<int64_t> step;
        if (_last) {
            // Unsigned arithmetic: two versions of a client's document may be further apart than int64_t holds
            step = static_cast<int64_t>(static_cast<uint64_t>(*version) - static_cast<uint64_t>(*_last));
        }
        _last = version;
        return step;
    }

    bool MatchScenarioEvent(JsonView expectEvent, JsonView push) {
        if (!JsonEquals(MemberOf(push, "event"), MemberOf(expectEvent, "name"))) {
            return false;
        }
        return HasMembers(MemberOf(push, "data"), MemberOf(expectEvent, "equal"));
    }

    std::expected<void, String> CheckScenarioMembers(JsonView object, Span<const StringView> known, StringView where) {
        String scratch;
        for (const JsonMember member : object.Members()) {
            const StringView name = DecodedJsonText(member.key, scratch);
            bool isKnown = false;
            for (const StringView candidate : known) {
                isKnown = isKnown || candidate == name;
            }
            if (!isKnown) {
                String list;
                for (const StringView candidate : known) {
                    if (!list.empty()) {
                        list += ", ";
                    }
                    list.append(candidate.begin(), candidate.end());
                }
                return Refuse("unknown member \"{}\" in {} (known: {})"_format(CutScenarioText(name), where, list));
            }
        }
        return {};
    }

    std::expected<void, String> CheckScenarioExpect(JsonView expect) {
        if (!expect.IsObject()) {
            return Refuse("\"expect\" has to be an object");
        }
        if (auto members = CheckScenarioMembers(expect, kExpectMembers, "\"expect\""); !members) {
            return members;
        }
        if (const JsonView error = MemberOf(expect, kError); error.IsValid() && !error.IsString()) {
            return Refuse("expect.error has to be a string (an error code)");
        }
        if (const JsonView equal = MemberOf(expect, kEqual); equal.IsValid() && !equal.IsObject()) {
            return Refuse("expect.equal has to be an object");
        }
        if (const JsonView pointers = MemberOf(expect, kPointers); pointers.IsValid()) {
            if (auto checked = CheckPointerMap(pointers, kPointers, false); !checked) {
                return checked;
            }
        }
        if (const JsonView find = MemberOf(expect, kFind); find.IsValid()) {
            if (auto checked = CheckFind(find); !checked) {
                return checked;
            }
        }
        for (const StringView name : {kAtMost, kAtLeast}) {
            if (const JsonView bounds = MemberOf(expect, name); bounds.IsValid()) {
                if (auto checked = CheckPointerMap(bounds, name, true); !checked) {
                    return checked;
                }
            }
        }
        if (const JsonView reference = MemberOf(expect, kReference); reference.IsValid()) {
            if (auto checked = CheckReference(reference); !checked) {
                return checked;
            }
        }
        if (const JsonView step = MemberOf(expect, kVersionStep); step.IsValid() && !step.AsInt64()) {
            return Refuse("expect.versionStep has to be an integer");
        }
        if (const JsonView event = MemberOf(expect, kEvent); event.IsValid()) {
            if (auto checked = CheckEvent(event); !checked) {
                return checked;
            }
        }
        for (const StringView name : {kLogClean, kLogNoErrors}) {
            if (const JsonView flag = MemberOf(expect, name); flag.IsValid() && !flag.IsBool()) {
                return Refuse("expect.{} has to be true or false"_format(name));
            }
        }
        return {};
    }

    Optional<ScenarioFailure> JudgeScenarioExpect(JsonView expect, const ScenarioOutcome& outcome) {
        const ControlError* error = outcome.error;
        if (const JsonView wanted = MemberOf(expect, kError); wanted.IsValid()) {
            String code;
            wanted.ReadText(code);
            if (error == nullptr) {
                return Fail(kError, CutScenarioText(code), "no error (the call succeeded)");
            }
            if (error->code != code) {
                return Fail(kError, CutScenarioText(code), ErrorText(*error));
            }
        } else if (error != nullptr) {
            return Fail(kError, "no error", ErrorText(*error));
        }

        const JsonView answer = error != nullptr ? JsonView{} : outcome.result;
        if (const JsonView wanted = MemberOf(expect, kResult); wanted.IsValid() && !JsonEquals(answer, wanted)) {
            return Fail(kResult, Shown(wanted), AnswerText(outcome, answer));
        }
        String scratch;
        for (const JsonMember member : MemberOf(expect, kEqual).Members()) {
            const StringView key = DecodedJsonText(member.key, scratch);
            const JsonView actual = MemberOf(answer, key);
            if (!JsonEquals(actual, member.value)) {
                return Fail(kEqual, "{} = {}"_format(CutScenarioText(key), Shown(member.value)), "{} = {}"_format(CutScenarioText(key), AnswerText(outcome, actual)));
            }
        }
        for (const JsonMember member : MemberOf(expect, kPointers).Members()) {
            const StringView pointer = DecodedJsonText(member.key, scratch);
            const JsonView actual = AtPointer(answer, pointer);
            if (!JsonEquals(actual, member.value)) {
                return Fail(kPointers, "{} = {}"_format(CutScenarioText(pointer), Shown(member.value)), "{} = {}"_format(CutScenarioText(pointer), AnswerText(outcome, actual)));
            }
        }
        if (const JsonView find = MemberOf(expect, kFind); find.IsValid()) {
            if (auto failure = JudgeFind(find, outcome)) {
                return failure;
            }
        }
        if (auto failure = JudgeBounds(MemberOf(expect, kAtMost), outcome, true)) {
            return failure;
        }
        if (auto failure = JudgeBounds(MemberOf(expect, kAtLeast), outcome, false)) {
            return failure;
        }
        if (MemberOf(expect, kReference).IsValid() && outcome.reference != nullptr && !outcome.reference->ok) {
            return Fail(kReference, outcome.reference->expected, outcome.reference->actual);
        }
        if (const JsonView wanted = MemberOf(expect, kVersionStep); wanted.IsValid()) {
            if (!outcome.versionStep && !ScenarioVersionOf(answer)) {
                return Fail(kVersionStep, Shown(wanted), error != nullptr ? ErrorText(*error) : String("no version in the answer"));
            }
            if (outcome.versionStep && *outcome.versionStep != wanted.AsInt64()) {
                return Fail(kVersionStep, Shown(wanted), "{}"_format(*outcome.versionStep));
            }
        }
        if (const JsonView wanted = MemberOf(expect, kEvent); wanted.IsValid()) {
            JsonTape tape;
            bool arrived = false;
            for (const String& push : outcome.events) {
                arrived = arrived || (tape.Parse(push) && MatchScenarioEvent(wanted, JsonView(tape, 0)));
            }
            if (!arrived) {
                return Fail(kEvent, Shown(wanted), "no such push arrived{}"_format(EventsNote(outcome.events)));
            }
        }
        if (MemberOf(expect, kLogClean).AsBool().value_or(false) && !outcome.logProblems.empty()) {
            return Fail(kLogClean, "no Warning, Error or Fatal line in the log", LogText(outcome.logProblems));
        }
        if (MemberOf(expect, kLogNoErrors).AsBool().value_or(false) && !outcome.logErrors.empty()) {
            return Fail(kLogNoErrors, "no Error or Fatal line in the log", LogText(outcome.logErrors));
        }
        return {};
    }

}  // namespace BECore
