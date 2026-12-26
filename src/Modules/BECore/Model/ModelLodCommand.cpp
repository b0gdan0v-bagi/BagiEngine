#include "ModelLodCommand.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <cstdio>

namespace BECore {

    namespace {

        constexpr StringView kInputFlag = "--make-model-lods";
        constexpr StringView kOutputFlag = "--model-lods-out";
        constexpr StringView kLevelsFlag = "--model-lods-levels";
        constexpr StringView kRatiosFlag = "--model-lods-ratios";
        constexpr StringView kScreensFlag = "--model-lods-screens";
        constexpr StringView kReplaceFlag = "--model-lods-replace";
        /// Every flag that is this mode's: one of an unknown name is a typo that would silently leave a default
        constexpr StringView kOptionPrefix = "--model-lods-";
        constexpr char kValueSeparator = '=';
        constexpr char kListSeparator = ',';

        [[nodiscard]] std::expected<Vector<float>, String> ParseList(StringView flag, StringView value) {
            Vector<float> numbers;
            for (const StringView part : StringUtils::Split(value, kListSeparator)) {
                const Optional<float> number = StringUtils::ParseNumber<float>(part);
                if (!number) {
                    return std::unexpected(Format("{}: '{}' is not a number", flag, part));
                }
                numbers.push_back(*number);
            }
            return numbers;
        }

    }  // namespace

    std::expected<Optional<ModelLodRequest>, String> ParseModelLodArguments(Span<const String> arguments) {
        Optional<StringView> input;
        Optional<StringView> output;
        Optional<StringView> levels;
        Optional<StringView> ratios;
        Optional<StringView> screens;
        const struct {
            StringView flag;
            Optional<StringView>& value;
        } flags[] = {{kInputFlag, input}, {kOutputFlag, output}, {kLevelsFlag, levels}, {kRatiosFlag, ratios}, {kScreensFlag, screens}};

        bool asked = false;
        bool replace = false;
        for (const String& argument : arguments) {
            const StringView view(argument.data(), argument.size());
            const size_t separator = view.find(kValueSeparator);
            const StringView name = view.substr(0, separator);
            if (name != kInputFlag && !name.starts_with(kOptionPrefix)) {
                continue;
            }
            asked = true;
            if (name == kReplaceFlag) {
                if (separator != StringView::npos || replace) {
                    return std::unexpected(Format("'{}': {} takes no value and is given once", view, kReplaceFlag));
                }
                replace = true;
                continue;
            }
            Optional<StringView>* target = nullptr;
            for (const auto& flag : flags) {
                if (flag.flag == name) {
                    target = &flag.value;
                }
            }
            if (!target) {
                return std::unexpected(Format("'{}' is not a flag of {}", view, kInputFlag));
            }
            if (target->has_value()) {
                return std::unexpected(Format("'{}': {} is given twice", view, name));
            }
            if (separator == StringView::npos || separator + 1 == view.size()) {
                return std::unexpected(Format("'{}' needs a value: {}=<value>", view, name));
            }
            *target = view.substr(separator + 1);
        }
        if (!asked) {
            return std::nullopt;
        }
        if (!input || !output) {
            return std::unexpected(Format("{}=<in.glb> and {}=<out.glb> go together", kInputFlag, kOutputFlag));
        }

        ModelLodRequest request;
        request.input = String(*input);
        request.output = String(*output);
        request.settings.replace = replace;
        if (levels) {
            request.settings.levels = StringUtils::ParseNumber<uint32_t>(*levels);
            if (!request.settings.levels) {
                return std::unexpected(Format("{}: '{}' is not a whole number", kLevelsFlag, *levels));
            }
        }
        if (ratios) {
            auto parsed = ParseList(kRatiosFlag, *ratios);
            if (!parsed) {
                return std::unexpected(std::move(parsed.error()));
            }
            request.settings.ratios = std::move(*parsed);
        }
        if (screens) {
            auto parsed = ParseList(kScreensFlag, *screens);
            if (!parsed) {
                return std::unexpected(std::move(parsed.error()));
            }
            request.settings.screenSizes = std::move(*parsed);
        }
        return request;
    }

    std::expected<ModelVerdict, String> MakeModelLodsFile(const ModelLodRequest& request) {
        const auto bytes = ReadFileBytes(request.input);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        const auto made = MakeModelLods({bytes->data(), bytes->size()}, request.settings);
        if (made) {
            const StringView content(reinterpret_cast<const char*>(made->bytes.data()), made->bytes.size());
            if (const auto written = WriteFileAtomicallyThroughLink(request.output, content); !written) {
                return std::unexpected(written.error());
            }
        }

        ModelVerdict verdict;
        JsonWriter writer(verdict.json);
        writer.BeginObject();
        writer.Member("ok", made.has_value());
        if (made) {
            WriteModelLevels(writer, {made->levels.data(), made->levels.size()});
            writer.Key("warnings");
            writer.BeginArray();
            for (const String& warning : made->warnings) {
                writer.Value(StringView(warning));
            }
            writer.EndArray();
        } else {
            writer.Member("error", StringView(made.error()));
            verdict.exitCode = kModelLodExitRefused;
        }
        writer.EndObject();
        return verdict;
    }

    int RunModelLodCommand(const ModelLodRequest& request) {
        const auto verdict = MakeModelLodsFile(request);
        if (!verdict) {
            std::fprintf(stderr, "%s\n", verdict.error().c_str());  //-NoStd: the loggers are not up, the message is the program's output
            return kModelLodExitUsage;
        }
        std::fwrite(verdict->json.data(), 1, verdict->json.size(), stdout);  //-NoStd: the verdict is the program's output
        std::fputc('\n', stdout);
        std::fflush(stdout);
        return verdict->exitCode;
    }

}  // namespace BECore
