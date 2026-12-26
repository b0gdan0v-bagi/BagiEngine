#include "ScenarioFile.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/TextReader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scenario/ScenarioExpect.h>
#include <BECore/Scenario/ScenarioMethods.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kHeaderMembers[] = {"scenario", "app", "flags", "title", "scene", "state", "maxFrameMs"};
        constexpr StringView kStepMembers[] = {"method", "params", "expect", "within", "note"};
        constexpr StringView kBlanks = " \t\r\n\f\v";

        using Checked = std::expected<void, String>;

        Checked Refuse(String message) {
            return std::unexpected(std::move(message));
        }

        /// An optional member that is a string with text in it
        Checked ReadName(JsonView object, StringView key, Optional<String>& out) {
            const Optional<JsonView> value = object.Find(key);
            if (!value) {
                return {};
            }
            String text;
            if (!value->ReadText(text) || text.empty()) {
                return Refuse("\"{}\" has to be a string that is not empty"_format(key));
            }
            out = std::move(text);
            return {};
        }

        /// `title` and `note`: a string, or null for none
        Checked ReadNote(JsonView object, StringView key, Optional<String>& out) {
            const Optional<JsonView> value = object.Find(key);
            if (!value || value->IsNull()) {
                return {};
            }
            String text;
            if (!value->ReadText(text)) {
                return Refuse("\"{}\" has to be a string"_format(key));
            }
            out = std::move(text);
            return {};
        }

        Checked ReadHeader(JsonView line, ScenarioHeader& header) {
            if (auto members = CheckScenarioMembers(line, kHeaderMembers, "the header"); !members) {
                return members;
            }
            const Optional<int64_t> version = line.Find("scenario").value_or(JsonView{}).AsInt64();
            if (!version) {
                return Refuse("the first line has to be the header with an integer \"scenario\" (the format version)");
            }
            if (*version != kScenarioFormatVersion) {
                return Refuse("scenario format version {} is not known (this engine reads version {}); use a newer one"_format(*version, kScenarioFormatVersion));
            }
            if (!line.Find("app").value_or(JsonView{}).ReadText(header.app) || header.app.empty()) {
                return Refuse("the header needs \"app\", the name of the app as a string");
            }
            if (const Optional<JsonView> flags = line.Find("flags")) {
                if (!flags->IsArray()) {
                    return Refuse("\"flags\" has to be a list of strings");
                }
                for (const JsonView flag : flags->Items()) {
                    if (!flag.ReadText(header.flags.emplace_back())) {
                        return Refuse("\"flags\" has to be a list of strings");
                    }
                }
            }
            if (auto title = ReadNote(line, "title", header.title); !title) {
                return title;
            }
            if (auto scene = ReadName(line, "scene", header.scene); !scene) {
                return scene;
            }
            if (auto state = ReadName(line, "state", header.state); !state) {
                return state;
            }
            if (header.state && !IsConfinedVirtualPath(*header.state)) {
                return Refuse("\"state\" has to be a file inside the scenario's folder");
            }
            if (const Optional<JsonView> maxFrame = line.Find("maxFrameMs")) {
                const Optional<double> milliseconds = maxFrame->AsDouble();
                if (!milliseconds || !std::isfinite(*milliseconds) || *milliseconds <= 0.0) {
                    return Refuse("\"maxFrameMs\" has to be a number above 0");
                }
                header.maxFrameMs = *milliseconds;
            }
            return {};
        }

        Checked ReadStep(JsonView line, ScenarioStep& step) {
            if (auto members = CheckScenarioMembers(line, kStepMembers, "a call"); !members) {
                return members;
            }
            if (!line.Find("method").value_or(JsonView{}).ReadText(step.method) || step.method.empty()) {
                return Refuse("a call needs \"method\", the name of the control method as a string");
            }
            if (const Optional<JsonView> params = line.Find("params")) {
                if (!params->IsObject()) {
                    return Refuse("\"params\" has to be an object");
                }
                const StringView raw = params->Raw();
                step.params.assign(raw.begin(), raw.end());
            }
            const Optional<JsonView> expect = line.Find("expect");
            if (expect) {
                if (auto checked = CheckScenarioExpect(*expect); !checked) {
                    return checked;
                }
                const StringView raw = expect->Raw();
                step.expect.assign(raw.begin(), raw.end());
                if (expect->Find("reference") && step.method != "screenshot" && step.method != "viewport_screenshot") {
                    return Refuse("expect.reference belongs to a \"screenshot\" or \"viewport_screenshot\" call, not to \"{}\""_format(CutScenarioText(step.method)));
                }
            }
            if (auto call = CheckScenarioCall(step.method, line.Find("params").value_or(JsonView{})); !call) {
                return call;
            }
            if (auto note = ReadNote(line, "note", step.note); !note) {
                return note;
            }
            if (const Optional<JsonView> within = line.Find("within")) {
                const Optional<double> seconds = within->AsDouble();
                if (!seconds || !(*seconds > 0.0 && *seconds <= ScenarioLimits::kMaxWithinSeconds)) {
                    return Refuse("\"within\" has to be a number of seconds above 0 and at most {}"_format(ScenarioLimits::kMaxWithinSeconds));
                }
                step.within = *seconds;
            }
            return {};
        }

        void WriteOptional(JsonWriter& writer, StringView key, const Optional<String>& value) {
            if (value) {
                writer.Member(key, StringView(*value));
            }
        }

    }  // namespace

    std::expected<Scenario, ScenarioFileError> ParseScenario(StringView text) {
        const auto fail = [](uint32_t line, String message) { return std::unexpected(ScenarioFileError{line, std::move(message)}); };
        if (text.size() > ScenarioLimits::kMaxFileBytes) {
            return fail(0, "the file is over {} bytes"_format(ScenarioLimits::kMaxFileBytes));
        }
        Scenario scenario;
        bool hasHeader = false;
        TextReader reader(text);
        JsonTape tape;
        uint32_t number = 0;
        while (const Optional<StringView> line = reader.ReadLine()) {
            ++number;
            if (line->find_first_not_of(kBlanks.data(), 0, kBlanks.size()) == StringView::npos) {
                continue;
            }
            if (line->size() > ScenarioLimits::kMaxLineBytes) {
                return fail(number, "the line is over {} bytes"_format(ScenarioLimits::kMaxLineBytes));
            }
            if (const auto parsed = tape.Parse(*line); !parsed) {
                return fail(number, "not JSON ({} at column {})"_format(parsed.error().message, parsed.error().offset + 1));
            }
            const JsonView value(tape, 0);
            if (!value.IsObject()) {
                return fail(number, "a line has to be a JSON object");
            }
            Checked checked;
            if (!hasHeader) {
                hasHeader = true;
                checked = ReadHeader(value, scenario.header);
            } else if (scenario.steps.size() == ScenarioLimits::kMaxSteps) {
                return fail(number, "a scenario has at most {} calls"_format(ScenarioLimits::kMaxSteps));
            } else {
                ScenarioStep& step = scenario.steps.emplace_back();
                step.line = number;
                checked = ReadStep(value, step);
            }
            if (!checked) {
                return fail(number, std::move(checked.error()));
            }
        }
        if (!hasHeader) {
            return fail(0, "the file is empty: the first line has to be the header");
        }
        return scenario;
    }

    String WriteScenario(const Scenario& scenario) {
        String out;
        {
            const ScenarioHeader& header = scenario.header;
            JsonWriter writer(out);
            writer.BeginObject();
            writer.Member("scenario", kScenarioFormatVersion);
            writer.Member("app", StringView(header.app));
            writer.Key("flags");
            writer.BeginArray();
            for (const String& flag : header.flags) {
                writer.Value(StringView(flag));
            }
            writer.EndArray();
            WriteOptional(writer, "title", header.title);
            WriteOptional(writer, "scene", header.scene);
            WriteOptional(writer, "state", header.state);
            if (header.maxFrameMs) {
                writer.Member("maxFrameMs", *header.maxFrameMs);
            }
            writer.EndObject();
        }
        out += '\n';
        for (const ScenarioStep& step : scenario.steps) {
            JsonWriter writer(out);
            writer.BeginObject();
            writer.Member("method", StringView(step.method));
            if (!step.params.empty()) {
                writer.Key("params");
                writer.Raw(step.params);
            }
            if (!step.expect.empty()) {
                writer.Key("expect");
                writer.Raw(step.expect);
            }
            if (step.within) {
                writer.Member("within", *step.within);
            }
            WriteOptional(writer, "note", step.note);
            writer.EndObject();
            out += '\n';
        }
        return out;
    }

    String DescribeScenarioError(StringView file, const ScenarioFileError& error) {
        return error.line == 0 ? "{}: {}"_format(file, error.message) : "{}:{}: {}"_format(file, error.line, error.message);
    }

}  // namespace BECore
