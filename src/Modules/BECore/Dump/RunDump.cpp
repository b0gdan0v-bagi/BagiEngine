#include "RunDump.h"

#include <BECore/Dump/StateDumpFile.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/UI/UIVars.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr const char* kVarName = "var";
        constexpr const char* kOpenName = "open";
        constexpr const char* kQueuedName = "queued";

        constexpr const char* kTotalTimeAttribute = "totalTime";
        constexpr const char* kFrameCountAttribute = "frameCount";
        constexpr const char* kAccumulatorAttribute = "accumulator";
        constexpr const char* kFixedDeltaTimeAttribute = "fixedDeltaTime";
        constexpr const char* kTimeScaleAttribute = "timeScale";
        constexpr const char* kNameAttribute = "name";
        constexpr const char* kValueAttribute = "value";
        constexpr const char* kWindowAttribute = "window";
        constexpr const char* kFromQueueAttribute = "fromQueue";

        constexpr StringView kClockAttributes[] = {kTotalTimeAttribute, kFrameCountAttribute, kAccumulatorAttribute, kFixedDeltaTimeAttribute, kTimeScaleAttribute};
        constexpr StringView kVarAttributes[] = {kNameAttribute, kValueAttribute};
        constexpr StringView kOpenAttributes[] = {kWindowAttribute, kFromQueueAttribute};
        constexpr StringView kQueuedAttributes[] = {kWindowAttribute, kValueAttribute};

        /// In the shortest text that reads back equal
        template <typename T>
        void AppendNumber(pugi::xml_node element, const char* name, T value) {
            element.append_attribute(name).set_value(Format("{}", value).c_str());
        }

        std::expected<pugi::xml_node, StateDumpError> FindPart(pugi::xml_node body, const char* name) {
            const pugi::xml_node part = body.child(name);
            if (!part) {
                return RefuseStateDump(Format("the dump has no <{}>", name));
            }
            return part;
        }

        /// An element of a list part: empty, with each of @p names once and nothing else
        std::expected<void, StateDumpError> CheckRow(pugi::xml_node row, Span<const StringView> names) {
            if (row.first_child()) {
                return RefuseStateDump(Format("<{}> of the dump is not empty", row.name()));
            }
            return CheckStateDumpAttributes(row, names);
        }

        template <typename T>
        std::expected<void, StateDumpError> ReadNumber(pugi::xml_node element, const char* name, T& value) {
            const StringView text = element.attribute(name).value();
            if (StrictText::ParseNumber(text, value) != StrictText::Status::Ok) {
                return RefuseStateDump(Format("'{}' of <{}> is not a number: '{}'", name, element.name(), QuoteStateDumpText(text)));
            }
            return {};
        }

        /// A number from @p min to @p max, which a NaN is not
        std::expected<void, StateDumpError> ReadWithin(pugi::xml_node element, const char* name, double min, double max, double& value) {
            if (auto read = ReadNumber(element, name, value); !read) {
                return read;
            }
            if (!(value >= min && value <= max)) {
                return RefuseStateDump(Format("'{}' of <{}> is not from {} to {}: {}", name, element.name(), min, max, value));
            }
            return {};
        }

        /// The text of an attribute that the load interns, so its size is bounded
        std::expected<PoolString, StateDumpError> ReadName(pugi::xml_node element, const char* name) {
            const StringView text = element.attribute(name).value();
            if (text.size() > ReaderLimits::kMaxPoolStringBytes) {
                return RefuseStateDump(Format("'{}' of <{}> is too long: '{}'", name, element.name(), QuoteStateDumpText(text)));
            }
            return PoolString::Intern(text);
        }

        std::expected<void, StateDumpError> ReadClock(pugi::xml_node clock, Time::State& state) {
            if (auto checked = CheckRow(clock, kClockAttributes); !checked) {
                return checked;
            }
            constexpr double kMaxSeconds = std::numeric_limits<double>::max();
            if (auto read = ReadWithin(clock, kTotalTimeAttribute, 0.0, kMaxSeconds, state.totalTime); !read) {
                return read;
            }
            if (auto read = ReadNumber(clock, kFrameCountAttribute, state.frameCount); !read) {
                return read;
            }
            // Rounding leaves the remainder a hair below zero, and a step made shorter leaves more than one of it
            if (auto read = ReadWithin(clock, kAccumulatorAttribute, -kMinDumpFixedDeltaTime, kMaxDumpFixedDeltaTime, state.accumulator); !read) {
                return read;
            }
            if (auto read = ReadWithin(clock, kFixedDeltaTimeAttribute, kMinDumpFixedDeltaTime, kMaxDumpFixedDeltaTime, state.fixedDeltaTime); !read) {
                return read;
            }
            return ReadWithin(clock, kTimeScaleAttribute, Time::kMinTimeScale, Time::kMaxTimeScale, state.timeScale);
        }

        std::expected<void, StateDumpError> ReadVars(pugi::xml_node part, Vector<Pair<PoolString, String>>& vars) {
            if (auto checked = CheckStateDumpAttributes(part, {}); !checked) {
                return checked;
            }
            HashSet<PoolString> names;
            for (const pugi::xml_node row : part.children()) {
                if (StringView{row.name()} != kVarName) {
                    return RefuseStateDump(Format("<{}> of the dump holds something but <{}> elements", kStateDumpVarsPart, kVarName));
                }
                if (auto checked = CheckRow(row, kVarAttributes); !checked) {
                    return checked;
                }
                const auto name = ReadName(row, kNameAttribute);
                if (!name) {
                    return std::unexpected(name.error());
                }
                if (!names.insert(*name).second) {
                    return RefuseStateDump(Format("the dump has the variable '{}' twice", QuoteStateDumpText(name->ToStringView())));
                }
                vars.push_back({*name, String(row.attribute(kValueAttribute).value())});
            }
            return {};
        }

        std::expected<void, StateDumpError> ReadWindows(pugi::xml_node part, Vector<UIOpenWindow>& stack, Vector<UIQueuedWindow>& queue) {
            if (auto checked = CheckStateDumpAttributes(part, {}); !checked) {
                return checked;
            }
            HashSet<PoolString> open;
            for (const pugi::xml_node row : part.children()) {
                const bool opened = StringView{row.name()} == kOpenName;
                if (!opened && StringView{row.name()} != kQueuedName) {
                    return RefuseStateDump(Format("<{}> of the dump holds something but <{}> and <{}> elements", kStateDumpWindowsPart, kOpenName, kQueuedName));
                }
                if (auto checked = CheckRow(row, opened ? Span<const StringView>{kOpenAttributes} : Span<const StringView>{kQueuedAttributes}); !checked) {
                    return checked;
                }
                const auto window = ReadName(row, kWindowAttribute);
                if (!window) {
                    return std::unexpected(window.error());
                }
                if (window->Empty()) {
                    return RefuseStateDump(Format("<{}> of the dump names no window", row.name()));
                }
                if (!opened) {
                    const auto value = ReadName(row, kValueAttribute);
                    if (!value) {
                        return std::unexpected(value.error());
                    }
                    queue.push_back({*window, *value});
                    continue;
                }
                UIOpenWindow entry{.window = *window};
                if (StrictText::Parse(StringView{row.attribute(kFromQueueAttribute).value()}, entry.fromQueue) != StrictText::Status::Ok) {
                    return RefuseStateDump(Format("'{}' of the window '{}' of the dump is not a flag", kFromQueueAttribute, QuoteStateDumpText(window->ToStringView())));
                }
                if (!open.insert(*window).second) {
                    return RefuseStateDump(Format("the dump has the window '{}' open twice", QuoteStateDumpText(window->ToStringView())));
                }
                stack.push_back(entry);
            }
            return {};
        }

    }  // namespace

    void AppendRunDump(pugi::xml_node body) {
        const Time::State state = CoreManager::GetTime().GetState();
        pugi::xml_node clock = body.append_child(kStateDumpClockPart);
        AppendNumber(clock, kTotalTimeAttribute, state.totalTime);
        AppendNumber(clock, kFrameCountAttribute, state.frameCount);
        AppendNumber(clock, kAccumulatorAttribute, state.accumulator);
        AppendNumber(clock, kFixedDeltaTimeAttribute, state.fixedDeltaTime);
        AppendNumber(clock, kTimeScaleAttribute, state.timeScale);

        const UIVars& vars = CoreManager::GetUIVars();
        pugi::xml_node varsEl = body.append_child(kStateDumpVarsPart);
        for (const PoolString name : vars.GetSortedNames()) {
            // Content's, not the run's: a dump would put a stale number back over a changed sheet
            if (vars.IsPublished(name)) {
                continue;
            }
            pugi::xml_node row = varsEl.append_child(kVarName);
            row.append_attribute(kNameAttribute).set_value(name.CStr());
            row.append_attribute(kValueAttribute).set_value(String(vars.Get(name)).c_str());
        }

        const UIWindows& windows = CoreManager::GetUIWindows();
        pugi::xml_node windowsEl = body.append_child(kStateDumpWindowsPart);
        for (const UIOpenWindow& open : windows.GetStack()) {
            pugi::xml_node row = windowsEl.append_child(kOpenName);
            row.append_attribute(kWindowAttribute).set_value(open.window.CStr());
            row.append_attribute(kFromQueueAttribute).set_value(open.fromQueue);
        }
        for (const UIQueuedWindow& queued : windows.GetQueue()) {
            pugi::xml_node row = windowsEl.append_child(kQueuedName);
            row.append_attribute(kWindowAttribute).set_value(queued.window.CStr());
            row.append_attribute(kValueAttribute).set_value(queued.value.CStr());
        }
    }

    std::expected<RunDump, StateDumpError> RunDump::Read(pugi::xml_node body) {
        const auto clock = FindPart(body, kStateDumpClockPart);
        if (!clock) {
            return std::unexpected(clock.error());
        }
        const auto vars = FindPart(body, kStateDumpVarsPart);
        if (!vars) {
            return std::unexpected(vars.error());
        }
        const auto windows = FindPart(body, kStateDumpWindowsPart);
        if (!windows) {
            return std::unexpected(windows.error());
        }

        RunDump dump;
        if (auto read = ReadClock(*clock, dump._clock); !read) {
            return std::unexpected(read.error());
        }
        if (auto read = ReadVars(*vars, dump._vars); !read) {
            return std::unexpected(read.error());
        }
        if (auto read = ReadWindows(*windows, dump._stack, dump._queue); !read) {
            return std::unexpected(read.error());
        }
        return dump;
    }

    void RunDump::ApplyClock() const {
        CoreManager::GetTime().SetState(_clock);
    }

    void RunDump::ApplyUi() const {
        UIVars& vars = CoreManager::GetUIVars();
        vars.Clear();
        for (const auto& [name, value] : _vars) {
            vars.Set(name, StringView{value});
        }
        CoreManager::GetUIWindows().Restore({_stack.data(), _stack.size()}, {_queue.data(), _queue.size()});
    }

}  // namespace BECore
