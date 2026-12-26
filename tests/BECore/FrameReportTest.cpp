#include <BECore/Application/CommandLine.h>
#include <BECore/Profiler/FrameStats/FrameReport.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        [[nodiscard]] FrameStats MakeFrame(double cpuMs, double gpuMs, double frameMs, uint32_t drawCalls) {
            FrameStats stats;
            stats.cpuMs = cpuMs;
            stats.gpuMs = gpuMs;
            stats.frameMs = frameMs;
            stats.draws.drawCalls = drawCalls;
            stats.draws.triangles = uint64_t{drawCalls} * 2;
            return stats;
        }

        [[nodiscard]] std::expected<Optional<uint32_t>, String> FramesOfArgument(StringView argument) {
            const Vector<String> arguments{String("--headless"), String(argument)};
            CommandLine commandLine;
            commandLine.Set({arguments.data(), arguments.size()});
            return FrameReport::FramesOfCommandLine(commandLine);
        }

        /// Frames that must not count: their values would show in every percentile
        void WarmUp(FrameReport& report) {
            for (uint32_t i = 0; i < FrameReport::kWarmUpFrames; ++i) {
                EXPECT_FALSE(report.Add(MakeFrame(1000.0, 1000.0, 1000.0, 1000)));
            }
        }

    }  // namespace

    TEST(FrameReportTest, TheLineHoldsNearestRankPercentilesOfTheFramesAfterTheWarmUp) {
        constexpr uint32_t kFrames = 20;
        FrameReport report(kFrames);
        WarmUp(report);
        for (uint32_t i = kFrames; i > 1; --i) {
            EXPECT_FALSE(report.Add(MakeFrame(i, i * 10, i * 100, i)));
        }

        const String line = Require(report.Add(MakeFrame(1, 10, 100, 1)));
        // Of 1 .. 20 the nearest rank of p50 is the 10th value and of p95 the 19th
        EXPECT_EQ(line, "FrameReport: {\"frames\":20,\"gpuFrames\":20,\"cpuMs\":{\"p50\":10.000,\"p95\":19.000},\"gpuMs\":{\"p50\":100.000,\"p95\":190.000},"
                        "\"frameMs\":{\"p50\":1000.000,\"p95\":1900.000},\"drawCalls\":{\"p50\":10.000,\"p95\":19.000},\"triangles\":{\"p50\":20.000,\"p95\":38.000}}");

        EXPECT_FALSE(report.Add(MakeFrame(1, 10, 100, 1))) << "the line is given once";
    }

    TEST(FrameReportTest, FramesWithoutAGpuTimeAreLeftOutOfItAlone) {
        FrameReport report(3);
        WarmUp(report);
        EXPECT_FALSE(report.Add(MakeFrame(1, 0, 1, 1)));
        EXPECT_FALSE(report.Add(MakeFrame(1, 7, 1, 1)));
        const String line = Require(report.Add(MakeFrame(1, 0, 1, 1)));
        EXPECT_NE(line.find("\"frames\":3,\"gpuFrames\":1,"), String::npos) << line.c_str();
        EXPECT_NE(line.find("\"gpuMs\":{\"p50\":7.000,\"p95\":7.000}"), String::npos) << line.c_str();
    }

    TEST(FrameReportTest, ARunWithoutAnyGpuTimeSaysNullAndNotZero) {
        FrameReport report(1);
        WarmUp(report);
        const String line = Require(report.Add(MakeFrame(1, 0, 1, 1)));
        EXPECT_NE(line.find("\"gpuFrames\":0,"), String::npos) << line.c_str();
        EXPECT_NE(line.find("\"gpuMs\":null"), String::npos) << line.c_str();
    }

    TEST(FrameReportTest, HeldFramesOfAPausedAppAreNoFramesOfTheReport) {
        FrameReport report(1);
        WarmUp(report);
        FrameStats held = MakeFrame(1, 1, 1, 1);
        held.paused = true;
        EXPECT_FALSE(report.Add(held));
        EXPECT_TRUE(report.Add(MakeFrame(1, 1, 1, 1)));
    }

    TEST(FrameReportTest, TheQueryAsksForANumberOfFrames) {
        EXPECT_EQ(Require(FrameReport::FramesOfQuery("?stress-scene=cubes&frame-report=600")), Optional<uint32_t>(600));

        for (const StringView query : {StringView(""), StringView("?"), StringView("?frame-reports=5&a=frame-report")}) {
            EXPECT_EQ(Require(FrameReport::FramesOfQuery(query)), Optional<uint32_t>()) << String(query).c_str();
        }
        for (const StringView query : {StringView("?frame-report"), StringView("?frame-report="), StringView("?frame-report=0"), StringView("?frame-report=-1"), StringView("?frame-report=6x"),
                                       StringView("?frame-report=100001")}) {
            EXPECT_FALSE(FrameReport::FramesOfQuery(query)) << String(query).c_str();
        }
    }

    TEST(FrameReportTest, TheCommandLineAsksWithTheLimitsOfTheQuery) {
        EXPECT_EQ(Require(FramesOfArgument("--frame-report=600")), Optional<uint32_t>(600));
        EXPECT_EQ(Require(FramesOfArgument("--frame-reports=5")), Optional<uint32_t>());
        for (const StringView argument : {StringView("--frame-report"), StringView("--frame-report=0"), StringView("--frame-report=100001"), StringView("--frame-report=many")}) {
            EXPECT_FALSE(FramesOfArgument(argument)) << String(argument).c_str();
        }
    }

}  // namespace BECore::Tests
