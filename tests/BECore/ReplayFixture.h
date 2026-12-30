#pragma once

// The set-up of a suite that records or plays a session of ReplayTestGame

#include <Apps/AppManager.h>
#include <Apps/SessionRecorder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/ReplayTestGame.h>
#include <BECore/Time/Time.h>
#include <Common/ControlledCalls.h>
#include <Common/EngineEnvironment.h>
#include <Common/JsonDoc.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// ReplayTestGame active on a clock that starts at zero; `_path` is a file of the test case, removed after it
    class ReplayFixture : public ::testing::Test {
    protected:
        static constexpr double kFrameSeconds = 0.25;  // exact in binary, so gaps compare with EXPECT_EQ
        static constexpr int kLockFrames = 2;          // kFrameSeconds * kLockFrames is the lock of `arm`

        /// @p filePrefix keeps the files of suites with equal case names apart
        explicit ReplayFixture(StringView filePrefix) : _filePrefix(filePrefix) {}

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _path = TestTempPath(Format("{}_{}", _filePrefix, ::testing::UnitTest::GetInstance()->current_test_info()->name()));
            CoreManager::GetTime().Reset();
            ReplayTestGame::RestartSeedCounter();
            AppManager::GetInstance().Initialize();
            AppManager::GetInstance().SwitchTo("ReplayTest"_intern);
        }

        void TearDown() override {
            SessionRecorder::DestroyInstance();
            AppManager::GetInstance().Shutdown();
            CoreManager::GetTime().Reset();
            RemoveFileIfPresent(_path);
        }

        static ReplayTestGame& Game() {
            return *AppManager::GetInstance().GetActive()->Cast<ReplayTestGame>();
        }

        /// One frame of game time on the recorded game, the way an application loop would pass it
        static void Frame() {
            CoreManager::GetTime().Advance(kFrameSeconds);
            Game().Update(kFrameSeconds);
        }

        [[nodiscard]] String ReadRecording() const {
            return ReadFile(_path);
        }

        /// reset, roll, arm, a wait of the lock, roll, set_state, roll: the arm / timer gap is in the file (6 entries). Returns the file
        String RecordSession(int seed, StringView title) {
            EXPECT_TRUE(SessionRecorder::GetInstance().Start(_path.View(), *AppManager::GetInstance().GetActive(), title).has_value());
            EXPECT_TRUE(ControlledReset(Game(), JsonDoc(Format("{{\"seed\":{}}}", seed))).has_value());
            Frame();
            EXPECT_TRUE(ControlledAction(Game(), JsonDoc(R"({"type":"roll"})")).has_value());
            EXPECT_TRUE(ControlledAction(Game(), JsonDoc(R"({"type":"arm"})")).has_value());
            for (int i = 0; i < kLockFrames; ++i) {
                Frame();
            }
            EXPECT_TRUE(ControlledAction(Game(), JsonDoc(R"({"type":"roll"})")).has_value());
            EXPECT_TRUE(ControlledSetState(Game(), JsonDoc(R"({"rolls":[6,6]})")).has_value());
            EXPECT_TRUE(ControlledAction(Game(), JsonDoc(R"({"type":"roll"})")).has_value());
            SessionRecorder::GetInstance().Stop();
            return ReadRecording();
        }

        Path _path;

    private:
        StringView _filePrefix;
    };

}  // namespace BECore::Tests
