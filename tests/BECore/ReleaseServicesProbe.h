#pragma once

#include <Widgets/EditorLayout/ReleaseCheck.h>

namespace BECore::Tests {

    /// Stands in for `curl` and the browser: answers what the test puts into `answer` and records what it was asked and told to open
    class ProbeReleaseServices final : public IReleaseServices {
    public:
        std::expected<void, String> Ask(StringView address) override {
            asked.emplace_back(address.data(), address.size());
            return {};
        }
        Optional<std::expected<String, String>> TakeAnswer() override {
            Optional<std::expected<String, String>> taken = std::move(answer);
            answer.reset();
            return taken;
        }
        void OpenLink(const String& url) override {
            opened.push_back(url);
        }

        Vector<String> asked;
        Vector<String> opened;
        Optional<std::expected<String, String>> answer;
    };

    /// A process-wide check that has not asked yet, over a probe it owns. `ReleaseCheck::DestroyInstance()` ends it
    inline ProbeReleaseServices& FreshReleaseCheck() {
        ReleaseCheck::DestroyInstance();
        auto services = MakeUnique<ProbeReleaseServices>();
        ProbeReleaseServices& probe = *services;
        ReleaseCheck::GetInstance().SetServices(std::move(services));
        return probe;
    }

}  // namespace BECore::Tests
