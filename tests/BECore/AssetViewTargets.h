#pragma once

#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <Common/RecordingRenderer.h>
#include <cstddef>
#include <cstdint>
#include <imgui.h>

namespace BECore::Tests {

    /// What a case sees of the targets its renderers made
    struct TargetTally {
        int asked = 0;
        int alive = 0;
        int releasedInTheFrameThatShowedIt = 0;
    };

    class ProbeTarget : public IRenderTarget {
    public:
        ProbeTarget(uint32_t width, uint32_t height, TargetTally& tally) : _tally(tally), _width(width), _height(height) {
            ++_tally.alive;
        }
        ~ProbeTarget() override {
            --_tally.alive;
            if (ImGui::GetCurrentContext() != nullptr && _shownFrame == ImGui::GetFrameCount()) {
                ++_tally.releasedInTheFrameThatShowedIt;
            }
        }

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        ColorFormat GetColorFormat() const override {
            return ColorFormat::Output;
        }
        void* GetImGuiTextureId() const override {
            if (ImGui::GetCurrentContext() != nullptr) {
                _shownFrame = ImGui::GetFrameCount();
            }
            return const_cast<ProbeTarget*>(this);
        }

    private:
        TargetTally& _tally;
        uint32_t _width;
        uint32_t _height;
        mutable int _shownFrame = -1;
    };

    /// A recording renderer whose render targets are tallied and can be refused
    class TargetRenderer : public RecordingRenderer {
    public:
        explicit TargetRenderer(TargetTally& tally) : _tally(tally) {}

        IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t targetWidth, uint32_t targetHeight) override {
            ++_tally.asked;
            if (refuses) {
                return {};
            }
            return New<ProbeTarget>(targetWidth, targetHeight, _tally);
        }
        void SetRenderTarget(IRenderTarget* target) override {
            RecordingRenderer::SetRenderTarget(target);
            bound = target;
            firstCallOfThePass = calls.size();
            ++passes;
        }
        void UnsetRenderTarget() override {
            RecordingRenderer::UnsetRenderTarget();
            bound = nullptr;
            callsAfterThePass = calls.size();
        }

        bool refuses = false;
        const IRenderTarget* bound = nullptr;
        size_t firstCallOfThePass = 0;
        size_t callsAfterThePass = 0;
        int passes = 0;

    private:
        TargetTally& _tally;
    };

}  // namespace BECore::Tests
