#pragma once

#include <BECore/Control/ControlJobs.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

namespace BECore::Tests {

    /// The fields of the Export panel a long row's `watch` reads, as a source object of a fixture panel
    struct EditorLongRowProbe {
        BE_CLASS(EditorLongRowProbe)

        BE_REFLECT_FIELD String status;
        BE_REFLECT_FIELD String countsText;
        BE_REFLECT_FIELD bool canCancel = false;
    };

    /// A job kind a test registers under the name of a long row: `Start()` is what the panel's model does when it takes the command
    class FakeJobKind final : public IControlJobKind {
    public:
        void Start() {
            ++operation;
            running = true;
        }

        [[nodiscard]] uint64_t GetOperation() const override {
            return operation;
        }

        [[nodiscard]] bool IsRunning() const override {
            return running;
        }

        void Read(ControlJobReading& reading) override {
            reading.text = "working";
            reading.state = running ? ControlJobState::Running : ControlJobState::Succeeded;
        }

        ControlJobLineWindow ReadLines(uint64_t /*from*/, size_t /*max*/, Vector<ControlJobLine>& /*out*/) override {
            return {};
        }

        void Cancel() override {}

        uint64_t operation = 0;
        bool running = false;
    };

}  // namespace BECore::Tests
