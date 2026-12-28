#pragma once

#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceCache.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Common/AsksForAFrame.h>
#include <Common/LiveCounts.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <cstddef>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The product under ReturnsToBaseline()
    struct BaselineProbe {
        const RecordingRenderer& renderer;
        const RecordingGpuDevice* device = nullptr;
        MoveOnlyFunction<void()> frame;  ///< one frame of the product: its update and its draw
    };

    namespace Detail {

        inline constexpr int kBaselineRounds = 10;

        struct BaselineReading {
            Array<LiveCounts::Totals, kLiveKindCount> live{};
            size_t cachedResources = 0;
            size_t fontAtlases = 0;
            bool asksForFrames = false;

            bool operator==(const BaselineReading&) const = default;

            [[nodiscard]] String Describe() const {
                String text;
                for (size_t i = 0; i < kLiveKindCount; ++i) {
                    text += Format("{} {} ({} bytes), ", EnumUtils<LiveKind>::ToString(static_cast<LiveKind>(i)), live[i].count, live[i].bytes);
                }
                text += Format("cached resources {}, font atlases {}, asks for frames {}", cachedResources, fontAtlases, asksForFrames);
                return text;
            }
        };

        inline BaselineReading ReadBaseline(BaselineProbe& probe) {
            probe.frame();  // what the product frees a frame after it was let go of
            BaselineReading reading;
            // The game time, or a deadline of this very moment reads as one still ahead
            reading.asksForFrames = AsksForAFrame(CoreManager::GetFrameDemand(), probe.frame, {.gameTime = CoreManager::GetTime().GetTotalTime()});
            for (size_t i = 0; i < kLiveKindCount; ++i) {
                const LiveKind kind = static_cast<LiveKind>(i);
                reading.live[i] = probe.renderer.GetLive().Of(kind);
                if (probe.device != nullptr) {
                    reading.live[i].count += probe.device->GetLive().Of(kind).count;
                    reading.live[i].bytes += probe.device->GetLive().Of(kind).bytes;
                }
            }
            reading.cachedResources = CoreManager::GetResourceManager().GetCache().GetCount();
            reading.fontAtlases = CoreManager::GetFontAtlasLibrary().GetAtlasCount();
            return reading;
        }

    }  // namespace Detail

    /**
     * @brief Turns something on and off ten times; after each @p turnOff what is alive, the resource cache, the font atlases and the frame demand are as before the first @p turnOn.
     *
     * @p setUp runs once before that first reading: it brings the product to its off state and makes what the product keeps for good. A round that changes nothing while it is on fails too, since
     * it would prove nothing (or says that @p setUp left it behind). Needs the core services of EngineEnvironment.
     */
    template <typename TSetUp, typename TTurnOn, typename TTurnOff>
    ::testing::AssertionResult ReturnsToBaseline(BaselineProbe probe, TSetUp&& setUp, TTurnOn&& turnOn, TTurnOff&& turnOff) {
        FrameDemand& demand = CoreManager::GetFrameDemand();
        const FramePacingParams saved = demand.GetParams();
        demand.Configure({.mode = FramePacingMode::OnDemand});

        ::testing::AssertionResult result = ::testing::AssertionSuccess();
        setUp();
        const Detail::BaselineReading baseline = Detail::ReadBaseline(probe);
        for (int round = 0; round < Detail::kBaselineRounds && result; ++round) {
            turnOn();
            const Detail::BaselineReading on = Detail::ReadBaseline(probe);
            turnOff();
            const Detail::BaselineReading off = Detail::ReadBaseline(probe);
            if (on == baseline) {
                result = ::testing::AssertionFailure() << "round " << round << ": nothing changed while it was on: " << on.Describe().c_str();
            } else if (off != baseline) {
                result = ::testing::AssertionFailure() << "round " << round << " did not return\n  before: " << baseline.Describe().c_str() << "\n  after:  " << off.Describe().c_str();
            }
        }

        demand.Configure(saved);
        return result;
    }

}  // namespace BECore::Tests
