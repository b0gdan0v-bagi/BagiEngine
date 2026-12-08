#pragma once

#include <BECore/Memory/MemTag.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Renderer/RenderCounters.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <EASTL/array.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The timed stages of a frame (CoreManager::OnGameCycle, Scene::Draw, the present in Application::RunFrame). Wait is timed by the
    /// renderer backend (the fence and the swapchain acquire), a sibling of the others: a wait inside the present is taken out of it.
    /// Submit is the batcher's submissions to the backend (IRenderer::Flush), nested inside whichever stage flushed
    CORE_ENUM(FrameStage, uint8_t, Update, SceneUpdate, Render, SceneDraw, Present, Wait, Submit)

    inline constexpr size_t kFrameStageCount = 7;
    static_assert(kFrameStageCount == EnumUtils<FrameStage>::Count(), "kFrameStageCount follows FrameStage");
    inline constexpr size_t kMaxFrameCounters = 16;
    /// The 60 fps frame budget: fixed in the editor's status bar, the default of the profiler views
    inline constexpr double kFrameBudgetMs = 1000.0 / 60.0;

    struct FrameCounter {
        PoolString name;
        double value = 0.0;
    };

    /// What one frame cost
    struct FrameStats {
        uint64_t frame = 0;                         // 1, 2, ... in the order the collector saw them
        bool paused = false;                        // a held frame: the game did not advance (a stepped frame is a game frame)
        double frameMs = 0.0;                       // to the end of this frame, from the end of the one before or of a later LoopWaited (the first: its cpuMs)
        double cpuMs = 0.0;                         // from BeginFrame to EndFrame
        Array<double, kFrameStageCount> stageMs{};  // by FrameStage; SceneUpdate is inside Update, SceneDraw inside Render, Wait part of none of them, Submit inside any
        /// The GPU time of the newest frame the backend saw finish, so some frames older than the rest of these statistics (the GPU runs
        /// behind the CPU); 0: no value
        double gpuMs = 0.0;
        RenderCounters draws;
        uint64_t allocCount = 0;  // the allocations of the frame without the driver's below (ENGINE_PROFILER_ALLOC; 0 without it)
        uint64_t allocBytes = 0;
        uint64_t driverAllocCount = 0;  // what the graphics driver and the system allocated inside its calls (MemTag::Driver)
        uint64_t driverAllocBytes = 0;
        uint64_t liveBytes = 0;                         // at the end of the frame
        Array<uint64_t, kMemTagCount> tagAllocCount{};  // the allocations of the frame per MemTag (Alloc/CLAUDE.md, "Tags"); zeros without ENGINE_PROFILER_ALLOC
        Array<uint64_t, kMemTagCount> tagLiveBytes{};   // per MemTag at the end of the frame
        uint64_t arenaUsedBytes = 0;                    // the arenas, summed, at the end of the frame (Memory/CLAUDE.md, "Counters")
        uint64_t arenaPeakBytes = 0;
        uint64_t arenaOverflows = 0;  // the overflows so far, not per frame
        /// Bytes used of the main thread's frame arena at the end of the frame, before the arena is given back. Other threads reset theirs only
        /// at their next use, so their numbers say nothing about one frame
        uint64_t frameArenaUsedBytes = 0;
        uint64_t poolLiveBlocks = 0;  // the block pools, summed, at the end of the frame; a concurrent pool's count lags (Memory/CLAUDE.md, "Pools")
        uint64_t poolPageBytes = 0;
        FixedVector<FrameCounter, kMaxFrameCounters> counters;

        [[nodiscard]] double GetStageMs(FrameStage stage) const {
            return stageMs[+stage];
        }
        /// The value of the counter @p name this frame, nullopt when nobody set it
        [[nodiscard]] Optional<double> FindCounter(PoolString name) const;
    };

    /**
     * @brief The statistics of the last kFrameHistory frames: times of the stages, draws, allocations and named counters.
     *
     * Always on (it costs a few clock reads per frame), main thread only. Application::RunFrame opens and closes the frame and times
     * the present; CoreManager::OnGameCycle and Scene::Draw time their stages through StageScope; a module adds a named value with
     * SetCounter during the frame (ImGuiWidget: its own draw calls, which the renderer's counters do not see).
     * Read by the control method `frame_stats` and the overlays.
     */
    class FrameStatsCollector {
    public:
        static constexpr size_t kFrameHistory = 240;

        using NowFn = uint64_t (*)();  // nanoseconds of a monotonic clock

        FrameStatsCollector();

        /// Times StageScope with @p now instead of the real clock (tests); nullptr: the real clock
        void SetClock(NowFn now);

        /// Opens a frame; @p held marks one in which the game stood still (FrameKind::Held), so tools do not average it with game frames
        void BeginFrame(bool held = false);
        void BeginStage(FrameStage stage);
        void EndStage(FrameStage stage);
        /// Sets @p name to @p value for the open frame (the last value wins); dropped past kMaxFrameCounters names
        void SetCounter(PoolString name, double value);
        /// Sets FrameStats::gpuMs of the open frame (the last value wins); ignored when no frame is open
        void SetGpuTime(double ms);
        /// A wait of the main loop ended, between two frames: the frameMs of the next one is measured from now, so the wait is no part of it
        void LoopWaited();
        /// Closes the frame with what the renderer counted and the allocation totals now; no effect without BeginFrame
        void EndFrame(const RenderCounters& draws, const AllocTotals& allocs);

        /// The last @p count frames (fewer when fewer were seen), the oldest first
        [[nodiscard]] Vector<FrameStats> GetHistory(size_t count) const;
        /// GetHistory into @p out, which keeps its capacity: a panel that reads the history every frame allocates once
        void GetHistoryInto(size_t count, Vector<FrameStats>& out) const;
        /// How many frames GetHistory(@p count) returns
        [[nodiscard]] size_t RecentCount(size_t count) const;
        /// Calls @p fn for the last @p count frames (fewer when fewer were seen), the oldest first, without copying them; @p fn must not call back into the collector
        void ForEachRecent(size_t count, FunctionRef<void(const FrameStats&)> fn) const;
        /// The last finished frame, nullptr before the first
        [[nodiscard]] const FrameStats* GetLast() const;
        [[nodiscard]] uint64_t GetFrameCount() const {
            return _frames;
        }
        /// The FrameStats::frame that the open frame will get at its end; between two frames, that of the next one
        [[nodiscard]] uint64_t GetOpenFrameNumber() const {
            return _frames + 1;
        }

        /// Times one stage of the collector for the length of a scope
        class StageScope {
        public:
            StageScope(FrameStatsCollector& collector, FrameStage stage) : _collector(collector), _stage(stage) {
                _collector.BeginStage(_stage);
            }
            ~StageScope() {
                _collector.EndStage(_stage);
            }
            StageScope(const StageScope&) = delete;
            StageScope& operator=(const StageScope&) = delete;

        private:
            FrameStatsCollector& _collector;
            FrameStage _stage;
        };

    private:
        [[nodiscard]] uint64_t Now() const;

        NowFn _now = nullptr;
        Vector<FrameStats> _ring;  // kFrameHistory entries, the newest at (_frames - 1) % kFrameHistory
        uint64_t _frames = 0;
        bool _open = false;
        FrameStats _current;
        uint64_t _frameBegin = 0;
        uint64_t _lastFrameEnd = 0;
        Array<uint64_t, kFrameStageCount> _stageBegin{};
        bool _inPresent = false;
        AllocTotals _allocsAtBegin;
        Array<AllocTagTotals, kMemTagCount> _tagsAtBegin{};
    };

}  // namespace BECore
