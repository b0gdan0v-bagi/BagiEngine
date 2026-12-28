#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/InputPointerHold.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kPointer = 1;
        constexpr uint32_t kOtherPointer = 2;

        // Jump is an action of the shipped bindings
        class InputPointerHoldTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                CoreManager::GetInputMap().Reload();
            }

            void TearDown() override {
                CoreManager::GetInputMap().Reload();
            }

            static void Feed(InputPointerHold& hold, uint32_t which) {
                hold.Begin(which);
                CoreManager::GetInputMap().SetPointerAction(which, "Jump"_intern, true);
            }

            static bool IsDown() {
                return CoreManager::GetInputMap().IsDown("Jump"_intern);
            }
        };

        TEST_F(InputPointerHoldTest, ReleaseTakesTheHeldActionBackOnce) {
            InputPointerHold hold;
            EXPECT_FALSE(hold.Release());

            Feed(hold, kPointer);
            ASSERT_TRUE(IsDown());

            EXPECT_TRUE(hold.Release());
            EXPECT_FALSE(IsDown());
            EXPECT_FALSE(hold.Release());
        }

        TEST_F(InputPointerHoldTest, TheEndOfAnotherPointerKeepsTheHold) {
            InputPointerHold hold;
            Feed(hold, kPointer);

            EXPECT_FALSE(hold.End(kOtherPointer));
            EXPECT_TRUE(IsDown());

            EXPECT_TRUE(hold.End(kPointer));
            EXPECT_FALSE(IsDown());
        }

        TEST_F(InputPointerHoldTest, AHoldFromBeforeAReleaseOfAllPointersLeavesANewOneOfTheSamePointer) {
            InputPointerHold old;
            Feed(old, kPointer);
            CoreManager::GetInputMap().ReleasePointers();
            InputPointerHold fresh;
            Feed(fresh, kPointer);

            EXPECT_TRUE(old.Release());
            EXPECT_TRUE(IsDown());

            fresh.Release();
            EXPECT_FALSE(IsDown());
        }

    }  // namespace

}  // namespace BECore::Tests
