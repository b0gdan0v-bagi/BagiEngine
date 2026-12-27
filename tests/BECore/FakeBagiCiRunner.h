#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/Projects/Builds/BagiCiRunner.h>

namespace BECore::Tests {

    /// Stands for the program: keeps what it was started with and answers what the test hands it
    class FakeBagiCiRunner final : public IBagiCiRunner {
    public:
        std::expected<void, String> Start(Vector<String> arguments) override {
            if (refusal) {
                return std::unexpected(*refusal);
            }
            started.push_back(std::move(arguments));
            running = true;
            cancelled = false;
            if (onStart) {
                onStart(started.back());
            }
            return {};
        }

        Optional<BagiCiAnswer> Poll() override {
            if (!running || !answer) {
                return std::nullopt;
            }
            running = false;
            Optional<BagiCiAnswer> ended = std::move(answer);
            answer.reset();
            return ended;
        }

        BagiCiProgress GetProgress() const override {
            return progress;
        }

        void Cancel() override {
            cancelled = true;
        }

        bool IsRunning() const override {
            return running;
        }

        Vector<Vector<String>> started;
        MoveOnlyFunction<void(const Vector<String>&)> onStart;
        Optional<BagiCiAnswer> answer;
        /// Makes Start fail with this text
        Optional<String> refusal;
        BagiCiProgress progress;
        bool running = false;
        bool cancelled = false;
    };

}  // namespace BECore::Tests
