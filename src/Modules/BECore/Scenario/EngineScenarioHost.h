#pragma once

#include <BECore/Control/PlayControl.h>  // RunModeProvider
#include <BECore/Scenario/ScenarioHost.h>

namespace BECore {

    /// The host over the services of CoreManager
    class EngineScenarioHost final : public IScenarioHost {
    public:
        explicit EngineScenarioHost(RunModeProvider runMode) : _runMode(std::move(runMode)) {}

        [[nodiscard]] double GetFrameSeconds() const override;
        [[nodiscard]] Optional<double> GetLastGameFrameMs() const override;
        [[nodiscard]] String GetPictureFolder() const override;
        [[nodiscard]] bool IsEditorRunMode() const override;
        [[nodiscard]] bool IsPlayRunning() const override;
        void ClearTestValues() override;
        [[nodiscard]] String GetOpenScene() const override;
        [[nodiscard]] bool OpenScene(StringView name) override;

    private:
        mutable RunModeProvider _runMode;  // a MoveOnlyFunction is called as a non-const one
    };

}  // namespace BECore
