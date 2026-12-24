#include "ArtGenInputValue.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonViewOps.h>
#include <EASTL/sort.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <cstdio>

namespace BECore {

    namespace {

        /// A member of `inputs` before it is read: its name, what is said of it and its place in the document
        struct DescribedInput {
            String name;
            JsonView described;
            size_t order = 0;
        };

    }  // namespace

    Vector<ArtGenWorkflowInput> ReadArtGenWorkflowInputs(JsonView inputs) {
        Vector<ArtGenWorkflowInput> read;
        if (!inputs.IsObject()) {
            return read;
        }
        Vector<DescribedInput> ordered;
        ordered.reserve(inputs.Size());
        for (const JsonMember member : inputs.Members()) {
            DescribedInput& entry = ordered.emplace_back();
            member.key.ReadText(entry.name);
            entry.described = member.value;
            entry.order = ordered.size();
        }
        eastl::sort(ordered.begin(), ordered.end(), [](const DescribedInput& a, const DescribedInput& b) {
            const int byName = StringView(a.name).compare(StringView(b.name));
            return byName != 0 ? byName < 0 : a.order < b.order;
        });
        for (size_t i = 0; i < ordered.size(); ++i) {
            if (i > 0 && ordered[i].name == ordered[i - 1].name) {
                continue;
            }
            ArtGenWorkflowInput& input = read.emplace_back();
            input.name = ordered[i].name;
            const JsonView described = ordered[i].described;
            if (const Optional<JsonView> value = FindParam(described, "default")) {
                input.defaultValue = ArtGenInputValue::Read(*value);
            }
            if (const Optional<JsonView> choices = FindParam(described, "choices"); choices && choices->IsArray()) {
                for (const JsonView choice : choices->Items()) {
                    input.choices.push_back(ArtGenInputValue::Read(choice));
                }
            }
        }
        return read;
    }

    const ArtGenWorkflowInput* FindArtGenWorkflowInput(const Vector<ArtGenWorkflowInput>& inputs, StringView name) {
        for (const ArtGenWorkflowInput& input : inputs) {
            if (StringView(input.name) == name) {
                return &input;
            }
        }
        return nullptr;
    }

    ArtGenInputValue ArtGenInputValue::FromBool(bool value) {
        ArtGenInputValue result;
        result.kind = ArtGenInputKind::Bool;
        result.flag = value;
        return result;
    }

    ArtGenInputValue ArtGenInputValue::FromInteger(int64_t value) {
        ArtGenInputValue result;
        result.kind = ArtGenInputKind::Integer;
        result.integer = value;
        return result;
    }

    ArtGenInputValue ArtGenInputValue::FromNumber(double value) {
        ArtGenInputValue result;
        result.kind = ArtGenInputKind::Number;
        result.number = value;
        return result;
    }

    ArtGenInputValue ArtGenInputValue::FromText(StringView value) {
        ArtGenInputValue result;
        result.kind = ArtGenInputKind::Text;
        result.text = String(value);
        return result;
    }

    ArtGenInputValue ArtGenInputValue::Read(JsonView value) {
        if (!value.IsValid() || value.IsNull()) {
            return {};
        }
        if (const Optional<bool> flag = value.AsBool()) {
            return FromBool(*flag);
        }
        if (value.IsInteger()) {
            if (const Optional<int64_t> integer = value.AsInt64()) {
                return FromInteger(*integer);
            }
        } else if (value.IsNumber()) {
            if (const Optional<double> number = value.AsDouble()) {
                return FromNumber(*number);
            }
        } else if (value.IsString()) {
            ArtGenInputValue result;
            result.kind = ArtGenInputKind::Text;
            value.ReadText(result.text);
            return result;
        }
        ArtGenInputValue other;
        other.kind = ArtGenInputKind::Other;
        other.text = SortedTextOf(value);
        return other;
    }

    void ArtGenInputValue::Write(JsonWriter& writer) const {
        switch (kind) {
            case ArtGenInputKind::None:
                writer.Null();
                break;
            case ArtGenInputKind::Bool:
                writer.Value(flag);
                break;
            case ArtGenInputKind::Integer:
                writer.Value(integer);
                break;
            case ArtGenInputKind::Number:
                writer.Value(number);
                break;
            case ArtGenInputKind::Text:
                writer.Value(StringView(text));
                break;
            case ArtGenInputKind::Other:
                writer.Raw(StringView(text));
                break;
        }
    }

    void ArtGenInputValue::ToText(char* out, size_t size) const {
        switch (kind) {
            case ArtGenInputKind::Text:
                std::snprintf(out, size, "%.*s", static_cast<int>(text.size()), text.data());
                break;
            case ArtGenInputKind::Integer:
                std::snprintf(out, size, "%lld", static_cast<long long>(integer));
                break;
            case ArtGenInputKind::Number:
                std::snprintf(out, size, "%g", number);
                break;
            case ArtGenInputKind::Bool:
                std::snprintf(out, size, "%s", flag ? "true" : "false");
                break;
            case ArtGenInputKind::None:
            case ArtGenInputKind::Other:
                out[0] = '\0';
                break;
        }
    }

    bool ArtGenInputValue::SameStored(const ArtGenInputValue& other) const {
        if (kind == ArtGenInputKind::Other && other.kind == ArtGenInputKind::Other) {
            return text == other.text;
        }
        return *this == other;
    }

    bool ArtGenInputValue::operator==(const ArtGenInputValue& other) const {
        const bool numeric = kind == ArtGenInputKind::Integer || kind == ArtGenInputKind::Number;
        const bool otherNumeric = other.kind == ArtGenInputKind::Integer || other.kind == ArtGenInputKind::Number;
        if (numeric && otherNumeric) {
            if (kind == other.kind) {
                return kind == ArtGenInputKind::Integer ? integer == other.integer : number == other.number;
            }
            const double asDouble = kind == ArtGenInputKind::Integer ? static_cast<double>(integer) : number;
            const double otherAsDouble = other.kind == ArtGenInputKind::Integer ? static_cast<double>(other.integer) : other.number;
            return asDouble == otherAsDouble;
        }
        if (kind != other.kind) {
            return false;
        }
        switch (kind) {
            case ArtGenInputKind::None:
                return true;
            case ArtGenInputKind::Bool:
                return flag == other.flag;
            case ArtGenInputKind::Text:
                return text == other.text;
            case ArtGenInputKind::Other:
                return text == other.text || SameJsonText(text, other.text);
            case ArtGenInputKind::Integer:
            case ArtGenInputKind::Number:
                break;
        }
        return false;
    }

}  // namespace BECore
