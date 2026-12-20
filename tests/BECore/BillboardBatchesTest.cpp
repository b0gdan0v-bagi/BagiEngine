#include <BECore/Renderer/Render3D/BillboardBatches.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr Vec3 kEye{0.0f, 0.0f, 10.0f};
        constexpr Vec3 kForward{0.0f, 0.0f, -1.0f};

        /// A billboard at @p z, the depth of which is 10 - z from kEye; @p mark names it in its width
        Billboard At(float z, float mark) {
            return Billboard{.position = Vec3{0.0f, 0.0f, z}, .size = Vec2{mark, 1.0f}};
        }

        Vector<float> Marks(const BillboardBatches& batches) {
            Vector<float> marks;
            for (const BillboardInstance& instance : batches.Instances()) {
                marks.push_back(instance.size.x);
            }
            return marks;
        }

        class BillboardBatchesTest : public ::testing::Test {
        protected:
            BillboardBatchesTest() {
                const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
                _smoke = _renderer.CreateTexture(pixel.data(), 1, 1);
                _spark = _renderer.CreateTexture(pixel.data(), 1, 1);
            }

            void Build(Span<const BillboardGroup> groups) {
                _batches.Build(groups, kEye, kForward);
            }

            RecordingRenderer _renderer;
            IntrusivePtr<ITexture> _smoke;
            IntrusivePtr<ITexture> _spark;
            BillboardBatches _batches;
        };

    }  // namespace

    TEST_F(BillboardBatchesTest, FarToNearAcrossGroupsAndAsDeepAsEachOtherInTheOrderOfTheLists) {
        const Array<Billboard, 3> first{At(1.0f, 1.0f), At(-3.0f, 2.0f), At(0.0f, 3.0f)};
        const Array<Billboard, 3> second{At(0.0f, 4.0f), At(2.0f, 5.0f), At(-1.0f, 6.0f)};
        const Array<BillboardGroup, 2> groups{BillboardGroup{{first.data(), first.size()}, _smoke.Get()}, BillboardGroup{{second.data(), second.size()}, _spark.Get()}};
        Build({groups.data(), groups.size()});

        EXPECT_EQ(Marks(_batches), (Vector<float>{2.0f, 6.0f, 3.0f, 4.0f, 1.0f, 5.0f}));
    }

    TEST_F(BillboardBatchesTest, NeighboursOfOneTextureAndBlendAreOneDraw) {
        const Array<Billboard, 2> far{At(-5.0f, 1.0f), At(-4.0f, 2.0f)};
        const Array<Billboard, 1> middle{At(-3.0f, 3.0f)};
        const Array<Billboard, 1> glow{At(-2.0f, 4.0f)};
        const Array<Billboard, 2> near{At(-1.0f, 5.0f), At(-6.0f, 6.0f)};
        const Array<BillboardGroup, 4> groups{BillboardGroup{{far.data(), far.size()}, _smoke.Get()}, BillboardGroup{{middle.data(), middle.size()}, _smoke.Get()},
                                              BillboardGroup{{glow.data(), glow.size()}, _smoke.Get(), BlendMode::Add}, BillboardGroup{{near.data(), near.size()}, _spark.Get()}};
        Build({groups.data(), groups.size()});

        const Span<const BillboardDraw> draws = _batches.Draws();
        ASSERT_EQ(draws.size(), 4u);
        // The farthest of all is of the last group, which cuts it from the rest of that group
        EXPECT_EQ(draws[0].texture, _spark.Get());
        EXPECT_EQ(draws[0].instanceCount, 1u);
        EXPECT_EQ(draws[1].texture, _smoke.Get());
        EXPECT_EQ(draws[1].blend, BlendMode::Alpha);
        EXPECT_EQ(draws[1].firstInstance, 1u);
        EXPECT_EQ(draws[1].instanceCount, 3u);
        EXPECT_EQ(draws[2].blend, BlendMode::Add);
        EXPECT_EQ(draws[2].firstInstance, 4u);
        EXPECT_EQ(draws[3].texture, _spark.Get());
        EXPECT_EQ(draws[3].firstInstance, 5u);
    }

    TEST_F(BillboardBatchesTest, ALitGroupAndAnUnlitOneAreNotOneDraw) {
        const Array<Billboard, 1> far{At(-1.0f, 1.0f)};
        const Array<Billboard, 1> near{At(1.0f, 2.0f)};
        const Array<BillboardGroup, 2> groups{BillboardGroup{{far.data(), far.size()}, _smoke.Get()}, BillboardGroup{{near.data(), near.size()}, _smoke.Get(), BlendMode::Alpha, true}};
        Build({groups.data(), groups.size()});

        const Span<const BillboardDraw> draws = _batches.Draws();
        ASSERT_EQ(draws.size(), 2u);
        EXPECT_FALSE(draws[0].lit);
        EXPECT_TRUE(draws[1].lit);
    }

    TEST_F(BillboardBatchesTest, ADepthThatIsNotANumberLeavesTheBillboardOut) {
        const Array<Billboard, 3> billboards{At(0.0f, 1.0f), At(std::numeric_limits<float>::quiet_NaN(), 2.0f), At(1.0f, 3.0f)};
        const BillboardGroup group{{billboards.data(), billboards.size()}};
        Build({&group, 1});

        EXPECT_EQ(Marks(_batches), (Vector<float>{1.0f, 3.0f}));
    }

    TEST_F(BillboardBatchesTest, MovingBillboardsAllocateNothing) {
        Vector<Billboard> smoke;
        Vector<Billboard> sparks;
        for (int i = 0; i < 32; ++i) {
            smoke.push_back(At(static_cast<float>(-i), 1.0f));
            sparks.push_back(At(static_cast<float>(-i - 32), 2.0f));
        }
        const Array<BillboardGroup, 2> groups{BillboardGroup{{smoke.data(), smoke.size()}, _smoke.Get()}, BillboardGroup{{sparks.data(), sparks.size()}, _spark.Get()}};
        Build({groups.data(), groups.size()});
        ASSERT_EQ(_batches.Draws().size(), 2u);

        ExpectNoAllocations([&] {
            // Turn and turn about, which is the most draws there can be
            for (int i = 0; i < 32; ++i) {
                smoke[i].position.z = static_cast<float>(-2 * i);
                sparks[i].position.z = static_cast<float>(-2 * i - 1);
            }
            Build({groups.data(), groups.size()});
        });
        EXPECT_EQ(_batches.Draws().size(), 64u);
    }

}  // namespace BECore::Tests
