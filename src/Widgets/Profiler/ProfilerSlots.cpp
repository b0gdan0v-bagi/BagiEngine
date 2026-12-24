#include "ProfilerSlots.h"

#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Profiler/FrameStats/FrameStatsText.h>
#include <Widgets/Profiler/ProfilerPanelModel.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kFramesSlotName = "profilerFrames";
        constexpr StringView kTimelineSlotName = "profilerTimeline";
        constexpr StringView kZonesSlotName = "profilerZones";
        constexpr StringView kSpikesSlotName = "profilerSpikes";
        constexpr StringView kMemorySlotName = "profilerMemory";
        constexpr StringView kAssetsSlotName = "profilerAssets";
        constexpr StringView kZoneAllocsSlotName = "profilerZoneAllocs";

        /// The budget the view's combo (and its custom field) says, in ms
        double BudgetMs(const ProfilerPanelView& view) {
            switch (static_cast<ProfilerBudget>(view.budget)) {
                case ProfilerBudget::Fps60:
                    return kFrameBudgetMs;
                case ProfilerBudget::Fps30:
                    return ProfilerFramePlot::kBudget30Ms;
                case ProfilerBudget::Custom:
                    break;
            }
            return static_cast<double>(view.customBudgetMs);
        }

        ProfilerFramePlot::Settings PlotSettingsOf(const ProfilerPanelView& view) {
            ProfilerFramePlot::Settings settings;
            settings.budgetMs = BudgetMs(view);
            settings.barMode = static_cast<ProfilerBarMode>(view.barMode);
            settings.workOnly = view.workOnly;
            return settings;
        }

    }  // namespace

    void ProfilerSlots::Register() {
        PanelSlots& slots = PanelSlots::GetInstance();
        _framesSlot = slots.Register(kFramesSlotName, [this] { DrawFrames(); });
        _timelineSlot = slots.Register(kTimelineSlotName, [this] { DrawTimeline(); });
        _zonesSlot = slots.Register(kZonesSlotName, [this] { DrawZones(); });
        _spikesSlot = slots.Register(kSpikesSlotName, [this] { DrawSpikes(); });
        _memorySlot = slots.Register(kMemorySlotName, [this] { DrawMemory(); });
        _zoneAllocsSlot = slots.Register(kZoneAllocsSlotName, [this] { DrawZoneAllocs(); });
        _assetsSlot = slots.Register(kAssetsSlotName, [this] { DrawAssets(); });
    }

    void ProfilerSlots::DrawFrames() {
        const Vector<FrameStats>& history = _model.GetHistory();
        if (const Optional<uint64_t> clicked = _framePlot.DrawBars(history, _model.GetSnapshot(), _model.GetSelectedFrame(), PlotSettingsOf(_model.GetView()))) {
            _model.SelectFrame(*clicked);
        }
        if (history.empty()) {
            return;
        }
        // The overlay's text: one place says what a frame cost
        FormatOverlayLinesTo(history.back(), AllocTracker::GetTotals(), AllocTracker::kEnabled, [](StringView line) { ImGui::TextUnformatted(line.data(), line.data() + line.size()); });
    }

    void ProfilerSlots::DrawTimeline() {
        // What the model changed since the last draw: a spike opened or closed (the view starts again), a zone to mark
        const ProfilerTimelineRequest request = _model.TakeTimelineRequest();
        if (request.reset) {
            _timeline.Reset();
        }
        if (request.mark) {
            _timeline.ShowZone(*request.mark);
        }
        if (_model.GetOpenedSpike()) {
            _timeline.Draw(_model.GetSpikeSnapshot(), std::nullopt);
        } else {
            _timeline.Draw(_model.GetSnapshot(), _model.GetSelectedFrame());
        }
    }

    void ProfilerSlots::DrawZones() {
        const ProfilerPanelView& view = _model.GetView();
        if (const ProfileSite* site = _zoneTable.DrawTable(_model.GetSnapshot(), _model.GetSnapshotVersion(), _model.GetSelectedFrame(), view.zoneWindow, view.zoneFilter)) {
            _model.ShowWorstCall(*site);
        }
    }

    void ProfilerSlots::DrawSpikes() {
        if (const Optional<size_t> opened = _spikePanel.DrawList(_model.GetSpikes(), _model.GetOpenedSpike())) {
            _model.OpenSpike(*opened);
        }
    }

    void ProfilerSlots::DrawMemory() {
        _memoryPanel.DrawMemory(_model.GetView().allocTracked, _model.GetHistory(), _model.GetArenas(), _model.GetPools());
    }

    void ProfilerSlots::DrawAssets() {
        _memoryPanel.DrawAssets(_model.GetAssets());
    }

    void ProfilerSlots::DrawZoneAllocs() {
        _memoryPanel.DrawZoneTree(_model.GetAllocTree(), _model.GetAllocTreeDropped());
    }

}  // namespace BECore
