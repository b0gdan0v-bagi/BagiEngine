#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Todo/TodoWorkersSource.h>
#include <expected>
#include <utility>

namespace BECore::Tests {

    /// A source that answers when the test says so; `Cancel` drops what it would have answered, as the real one does
    class FakeTodoWorkersSource : public ITodoWorkersSource {
    public:
        [[nodiscard]] bool IsAvailable() const override {
            return available;
        }

        [[nodiscard]] std::expected<void, String> Start() override {
            if (!available || running) {
                return std::unexpected(String("refused"));
            }
            ++starts;
            running = true;
            return {};
        }

        [[nodiscard]] Optional<std::expected<String, String>> TakeAnswer() override {
            Optional<std::expected<String, String>> taken = std::move(answer);
            answer.reset();
            if (taken) {
                running = false;
            }
            return taken;
        }

        void Cancel() override {
            running = false;
            answer.reset();
            ++cancels;
        }

        [[nodiscard]] bool IsRunning() const override {
            return running;
        }

        void Finish(StringView text) {
            answer = std::expected<String, String>(String(text));
        }

        void Fail(StringView sentence) {
            answer = std::unexpected(String(sentence));
        }

        bool available = true;
        bool running = false;
        int starts = 0;
        int cancels = 0;
        Optional<std::expected<String, String>> answer;
    };

}  // namespace BECore::Tests
