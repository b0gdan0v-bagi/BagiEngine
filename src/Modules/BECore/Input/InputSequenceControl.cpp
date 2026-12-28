#include "InputSequenceControl.h"

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputAnswers.h>
#include <BECore/Input/InputMapControl.h>
#include <BECore/Time/PlayPause.h>
#include <cmath>

namespace BECore {

    namespace {

        /// What a step holds: nothing, a key, or an action or axis with its value
        struct SequenceNamedPress {
            ControlNamedInput input;
            float value = 1.0f;
        };
        using SequencePress = Variant<std::monostate, SDL_Scancode, SequenceNamedPress>;

        struct SequenceStep {
            SequencePress press;
            uint32_t hold = 1;
            uint32_t wait = 1;
            uint32_t times = 1;
        };

        /// What the call holds now. Its end releases it, so a call dropped with no answer (a shutdown) leaves nothing down
        class SequenceHold {
        public:
            explicit SequenceHold(InputMap& map) : _map(map) {}
            SequenceHold(const SequenceHold&) = delete;
            SequenceHold& operator=(const SequenceHold&) = delete;

            ~SequenceHold() {
                Release();
            }

            /// Marked as held before the press: a handler of the press may end the Play or fail, and the key is down by then
            void Press(const SequencePress& press) {
                _held = press;
                Set(press, true);
            }

            void Release() {
                const SequencePress held = std::exchange(_held, SequencePress{});
                Set(held, false);
            }

        private:
            void Set(const SequencePress& press, bool down) {
                if (const SDL_Scancode* const scancode = std::get_if<SDL_Scancode>(&press)) {
                    SetControlKey(_map, *scancode, down);
                } else if (const SequenceNamedPress* const named = std::get_if<SequenceNamedPress>(&press)) {
                    HoldControlInput(_map, named->input, down ? named->value : 0.0f);
                }
            }

            InputMap& _map;
            SequencePress _held;
        };

        /// The state of an `input_play` that runs, kept by the continuation of the call
        struct SequenceState {
            explicit SequenceState(InputMap& map) : hold(map) {}

            Vector<SequenceStep> steps;
            SequenceHold hold;
            double seconds = kDefaultStepSeconds;
            uint64_t errorMark = 0;
            size_t step = 0;
            uint32_t repeat = 0;
            uint32_t frame = 0;  // frames run of this repeat of the step
            uint32_t frames = 0;
            bool pressed = false;  // this repeat has pressed what it presses
        };

        std::unexpected<ControlError> Refused(size_t index, StringView why) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("steps[{}]: {}", index, why)));
        }

        /// The integer member @p key of @p step, @p fallback when absent; none when it is not an integer from @p lowest to kMaxInputSequenceFrames
        Optional<uint32_t> ReadCount(JsonView step, StringView key, uint32_t lowest, uint32_t fallback) {
            if (!FindGivenParam(step, key)) {
                return fallback;
            }
            const auto count = GetParamInt(step, key);
            if (!count || *count < lowest || *count > kMaxInputSequenceFrames) {
                return std::nullopt;
            }
            return static_cast<uint32_t>(*count);
        }

        std::expected<SequencePress, ControlError> ReadPress(const InputMap& map, JsonView step, size_t index) {
            const bool hasKey = FindGivenParam(step, "key").has_value();
            const bool hasName = FindGivenParam(step, "name").has_value();
            const bool hasValue = FindGivenParam(step, "value").has_value();
            if (hasKey && hasName) {
                return Refused(index, "a step holds a 'key' or a 'name', not both");
            }
            if (hasValue && !hasName) {
                return Refused(index, "'value' goes with the 'name' of an axis");
            }
            if (hasKey) {
                const auto text = GetParamString(step, "key");
                if (!text) {
                    return Refused(index, "'key' has to be a string");
                }
                const auto scancode = FindControlKey(*text);
                if (!scancode) {
                    return Refused(index, scancode.error().message);
                }
                return SequencePress{*scancode};
            }
            if (!hasName) {
                return SequencePress{};
            }

            const auto text = GetParamString(step, "name");
            if (!text) {
                return Refused(index, "'name' has to be a string");
            }
            const auto input = FindControlInput(map, *text);
            if (!input) {
                return Refused(index, input.error().message);
            }
            SequenceNamedPress press{*input};
            if (input->kind == ControlNameKind::Axis) {
                const auto value = GetParamNumber(step, "value");
                if (!value || !(std::fabs(*value) <= 1.0)) {
                    return Refused(index, Format("'{}' is an axis: it takes 'value', a number from -1 to 1", input->name.ToStringView()));
                }
                press.value = static_cast<float>(*value);
            } else if (hasValue) {
                return Refused(index, Format("'{}' is an action and takes no 'value'", input->name.ToStringView()));
            }
            return SequencePress{press};
        }

        /// The steps of the request into @p state, or the first thing wrong with them; nothing is pressed here
        std::expected<void, ControlError> ReadSteps(const InputMap& map, JsonView params, SequenceState& state) {
            const Optional<JsonView> steps = FindParam(params, "steps");
            if (!steps || !steps->IsArray() || steps->Size() == 0 || steps->Size() > kMaxInputSequenceSteps) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'steps' has to be an array of 1 to {} steps", kMaxInputSequenceSteps)));
            }

            uint64_t frames = 0;
            state.steps.reserve(steps->Size());
            for (const JsonView item : steps->Items()) {
                const size_t index = state.steps.size();
                if (!item.IsObject()) {
                    return Refused(index, "a step is an object");
                }
                for (const JsonMember member : item.Members()) {
                    const bool known = member.key.TextEquals("key") || member.key.TextEquals("name") || member.key.TextEquals("value") || member.key.TextEquals("hold") ||
                                       member.key.TextEquals("wait") || member.key.TextEquals("times");
                    if (!known) {
                        return Refused(index, "a step takes 'key', 'name', 'value', 'hold', 'wait' and 'times' only");
                    }
                }
                auto press = ReadPress(map, item, index);
                if (!press) {
                    return std::unexpected(std::move(press.error()));
                }
                const Optional<uint32_t> hold = ReadCount(item, "hold", 1, 1);
                const Optional<uint32_t> wait = ReadCount(item, "wait", 0, 1);
                const Optional<uint32_t> times = ReadCount(item, "times", 1, 1);
                if (!hold || !wait || !times) {
                    return Refused(index, Format("'hold' and 'times' are integers from 1, 'wait' from 0, each at most {}", kMaxInputSequenceFrames));
                }
                frames += static_cast<uint64_t>(*hold + *wait) * *times;
                state.steps.push_back(SequenceStep{*press, *hold, *wait, *times});
            }
            if (frames > kMaxInputSequenceFrames) {
                return std::unexpected(
                    MakeControlError(ControlErrors::kInvalidParams, Format("the steps take {} frames, at most {} in one call: (hold + wait) * times, summed", frames, kMaxInputSequenceFrames)));
            }
            return {};
        }

        void ReplyPlayed(ControlService& service, ControlCall& call, SequenceState& state, bool done) {
            state.hold.Release();  // before the answer, which carries the errors the release may cause
            InputPlayAnswer answer;
            static_cast<ControlClock&>(answer) = ControlClock::Read();
            answer.done = done;
            answer.frames = state.frames;
            const PlayPause* const pause = service.GetPause();
            answer.paused = pause != nullptr && pause->IsPaused();
            answer.played = static_cast<uint32_t>(state.step);
            if (!done) {
                answer.stoppedAt = static_cast<uint32_t>(state.step);
            }
            call.ReplyObject(answer);
        }

        /// Presses and releases what is due before the next frame, then waits for that frame or answers. One frame at a time, so a failure stops the call at once
        void AdvanceSequence(ControlService& service, ControlCall& call, UniquePtr<SequenceState> state) {
            for (;;) {
                if (state->step == state->steps.size()) {
                    ReplyPlayed(service, call, *state, true);
                    return;
                }
                if (CoreManager::GetPlaySession().IsEditing() || service.HasScriptErrorsSince(state->errorMark)) {
                    ReplyPlayed(service, call, *state, false);
                    return;
                }

                const SequenceStep& step = state->steps[state->step];
                if (!state->pressed) {
                    state->pressed = true;
                    state->hold.Press(step.press);
                    continue;
                }
                if (state->frame >= step.hold) {
                    state->hold.Release();
                }
                if (state->frame < step.hold + step.wait) {
                    break;
                }
                state->frame = 0;
                state->pressed = false;
                if (++state->repeat == step.times) {
                    state->repeat = 0;
                    ++state->step;
                }
            }

            const double seconds = state->seconds;
            service.DeferSteppedFrames(call, 1, seconds, [&service, state = std::move(state)](ControlCall& again) mutable {
                ++state->frame;
                ++state->frames;
                AdvanceSequence(service, again, std::move(state));
            });
        }

        void HandleInputPlay(ControlCall& call, ControlService& service, InputMap& map) {
            auto state = MakeUnique<SequenceState>(map);
            if (const auto read = ReadSteps(map, call.Params(), *state); !read) {
                call.Fail(read.error());
                return;
            }
            const auto seconds = ReadControlFrameSeconds(call.Params());
            if (!seconds) {
                call.Fail(seconds.error());
                return;
            }
            if (FailPressWhileEditing(call)) {
                return;
            }
            state->seconds = *seconds;
            state->errorMark = service.GetScriptErrorMark();
            AdvanceSequence(service, call, std::move(state));
        }

    }  // namespace

    void RegisterInputSequenceControl(ControlService& service, InputMap& map) {
        service.RegisterHandler("input_play", [&service, &map](ControlCall& call) { HandleInputPlay(call, service, map); });
        service.DescribeMethod(
            "input_play",
            {"Plays a list of steps in one call: each holds a key, an action or an axis, or nothing, for some frames; stops at a script error",
             {{"steps", "array", true,
               Format("1 to {} objects {{key | name, value?, hold?, wait?, times?}}: hold frames held (default 1), wait frames after the release (default 1), times (default 1); at most {} frames "
                      "in all",
                      kMaxInputSequenceSteps, kMaxInputSequenceFrames)},
              {"dt", "number", false, "Seconds each frame lasts, as in step"}},
             /*quiet=*/false,
             /*movesApp=*/true});
    }

}  // namespace BECore
