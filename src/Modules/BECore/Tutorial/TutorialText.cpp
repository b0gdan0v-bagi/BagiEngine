#include "TutorialText.h"

#include <BECore/Tutorial/TutorialRead.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/Values/Explain/TooltipStrings.h>
#include <BECore/Values/Explain/ValueTooltip.h>
#include <bit>

namespace BECore {

    bool TutorialText::Refresh(const TutorialStep& step, const Context* context) {
        bool moved = _step != &step || _stringsVersion != _strings.GetVersion();
        _step = &step;
        _stringsVersion = _strings.GetVersion();
        _shown.resize(step.args.size());
        for (size_t index = 0; index < step.args.size(); ++index) {
            const Shown now = Read(step.args[index], context);
            if (now != _shown[index]) {
                _shown[index] = now;
                moved = true;
            }
        }
        if (!moved) {
            return false;
        }
        String text = Make(step, context);
        if (text == _text) {
            return false;
        }
        _text = std::move(text);
        return true;
    }

    void TutorialText::Clear() {
        _step = nullptr;
        _text.clear();
    }

    TutorialText::Shown TutorialText::Read(const TutorialTextArg& arg, const Context* context) {
        Shown shown;
        LevelMask reads = 0;
        if (arg.integer.has_value()) {
            const Optional<int32_t> value = ReadTutorialValue(*arg.integer, context);
            shown.known = value.has_value();
            shown.number = std::bit_cast<uint32_t>(value.value_or(0));
            reads = arg.integer->Reads();
        } else if (arg.number.has_value()) {
            const Optional<float> value = ReadTutorialValue(*arg.number, context);
            shown.known = value.has_value();
            shown.number = std::bit_cast<uint32_t>(value.value_or(0.0f));
            reads = arg.number->Reads();
        } else if (arg.word.has_value()) {
            const Optional<PoolString> value = ReadTutorialValue(*arg.word, context);
            shown.known = value.has_value();
            shown.word = value.value_or(PoolString{});
        }
        // The parts of a formula may change while its value does not, which only the counters of its levels can tell
        if (arg.explain && context != nullptr && context->IsVersioned(reads)) {
            shown.levels = context->VersionKey(reads);
        }
        return shown;
    }

    ValueExplanation TutorialText::Describe(const TutorialTextArg& arg, const Shown& shown, const Context* context) const {
        if (!shown.known) {
            return {};
        }
        if (arg.explain && context != nullptr) {
            return arg.integer.has_value() ? ExplainValue(*arg.integer, *context, _declaration) : ExplainValue(*arg.number, *context, _declaration);
        }
        // A `Const` explanation with no trace is a value alone to the tooltip
        ValueExplanation plain;
        plain.hasValue = true;
        if (arg.integer.has_value()) {
            plain.valueText = FormatValue(std::bit_cast<int32_t>(shown.number));
        } else if (arg.number.has_value()) {
            plain.valueText = FormatValue(std::bit_cast<float>(shown.number));
        } else {
            plain.valueText = arg.key ? Translate(shown.word) : String(shown.word.ToStringView());
        }
        return plain;
    }

    String TutorialText::Make(const TutorialStep& step, const Context* context) const {
        if (step.text.Empty()) {
            return {};
        }
        Vector<ValueExplanation> explanations;
        explanations.reserve(step.args.size());
        Vector<TooltipBinding> bindings;
        bindings.reserve(step.args.size());
        for (size_t index = 0; index < step.args.size(); ++index) {
            explanations.push_back(Describe(step.args[index], _shown[index], context));
            bindings.push_back(TooltipBinding{step.args[index].name.ToStringView(), &explanations.back()});
        }
        return FormatTooltip(Translate(step.text), Span<const TooltipBinding>(bindings.data(), bindings.size()), MakeTooltipWords(_strings));
    }

    String TutorialText::Translate(PoolString key) const {
        return key.Empty() ? String() : _strings.Resolve(Format("{{#{}}}", key.ToStringView()));
    }

}  // namespace BECore
