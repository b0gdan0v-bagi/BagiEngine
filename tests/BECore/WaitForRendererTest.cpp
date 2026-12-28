#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Renderer/WaitForRenderer.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class WaitCountingRenderer : public RecordingRenderer {
        public:
            void WaitIdle() override {
                ++waits;
            }

            int waits = 0;
        };

        class WaitForRendererTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _before = CoreManager::GetRenderer();
            }

            void TearDown() override {
                CoreManager::GetRendererManager().SetRenderer(_before);
            }

        private:
            IntrusivePtr<IRenderer> _before;
        };

    }  // namespace

    TEST_F(WaitForRendererTest, TheRendererOfTheIdWaitsOnce) {
        const auto renderer = New<WaitCountingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(renderer);

        WaitForRenderer(renderer->GetId());

        EXPECT_EQ(renderer->waits, 1);
    }

    TEST_F(WaitForRendererTest, AnotherIdDoesNotWait) {
        const auto earlier = New<WaitCountingRenderer>();
        const auto renderer = New<WaitCountingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(renderer);

        WaitForRenderer(earlier->GetId());

        EXPECT_EQ(renderer->waits, 0);
        EXPECT_EQ(earlier->waits, 0);
    }

    TEST_F(WaitForRendererTest, WithoutARendererThereIsNothingToWaitFor) {
        const auto renderer = New<WaitCountingRenderer>();
        CoreManager::GetRendererManager().SetRenderer({});

        WaitForRenderer(renderer->GetId());

        EXPECT_EQ(renderer->waits, 0);
    }

}  // namespace BECore::Tests
