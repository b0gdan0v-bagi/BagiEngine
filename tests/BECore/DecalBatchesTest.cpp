#include <BECore/Renderer/Render3D/DecalBatches.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        /// Two textures and a list of boxes of side 1 whose place along X names each
        class DecalBatchesTest : public ::testing::Test {
        protected:
            DecalBatchesTest() {
                const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
                _wood = _renderer.CreateTexture(pixel.data(), 1, 1);
                _stone = _renderer.CreateTexture(pixel.data(), 1, 1);
            }

            Decal& Add(const IntrusivePtr<ITexture>& texture = {}, int32_t order = 0) {
                Decal decal;
                decal.model = Mat4::Translation(Vec3{static_cast<float>(_list.size()), 0.0f, 0.0f});
                decal.material.texture = texture;
                decal.order = order;
                _list.push_back(decal);
                return _list.back();
            }

            void Build(const Optional<Frustum>& view = std::nullopt, const Vec3& eye = {}, LocalLightSelection* lights = nullptr) {
                _batches.Build({_list.data(), _list.size()}, view, eye, lights);
            }

            /// The places along X of the boxes, none of them turned, in draw order
            Vector<int> Order() const {
                Vector<int> places;
                for (const DecalInstanceData& data : _batches.Instances()) {
                    places.push_back(static_cast<int>(std::lround(-data.toLocal[0].w / data.toLocal[0].x)));
                }
                return places;
            }

            /// Where the box of instance @p instance has the world point @p point
            Vec3 InBox(size_t instance, const Vec3& point) const {
                const Array<Vec4, 3>& rows = _batches.Instances()[instance].toLocal;
                const Vec4 whole(point, 1.0f);
                return {Dot(rows[0], whole), Dot(rows[1], whole), Dot(rows[2], whole)};
            }

            RecordingRenderer _renderer;
            IntrusivePtr<ITexture> _wood;
            IntrusivePtr<ITexture> _stone;
            Vector<Decal> _list;
            DecalBatches _batches;
        };

    }  // namespace

    TEST_F(DecalBatchesTest, LeavesOutWhatTheViewMissesAndWhatIsWhollyPastItsDrawDistance) {
        Add();
        Add();
        Add().model = Mat4::Translation(Vec3{50.0f, 0.0f, 0.0f});
        // Its middle is past the distance, one side within it
        Add().model = Mat4::Translation(Vec3{3.0f, 0.0f, 0.0f}) * Mat4::Scale(Vec3{4.0f, 1.0f, 1.0f});
        for (const size_t limited : {0u, 1u, 3u}) {
            _list[limited].drawDistance = 2.5f;
        }
        const Mat4 view = Mat4::LookAt({0.0f, 0.0f, 20.0f}, {}, {0.0f, 1.0f, 0.0f});
        const Frustum frustum = Frustum::FromViewProjection(Mat4::Orthographic(-10.0f, 10.0f, -10.0f, 10.0f, 1.0f, 100.0f) * view);

        Build(frustum);
        EXPECT_EQ(Order(), (Vector<int>{0, 1, 3})) << "the one at 50 misses the view";

        Build(std::nullopt, {-1.0f, 0.0f, 0.0f});
        ASSERT_EQ(_batches.Instances().size(), 4u) << "no view culls nothing, and from x = -1 each limited box has a side within 2.5";
        EXPECT_FLOAT_EQ(At(_batches.Instances(), 0).fade.z, 2.5f);

        Build(std::nullopt, {-10.0f, 0.0f, 0.0f});
        ASSERT_EQ(_batches.Instances().size(), 1u) << "only the decal without a limit";
    }

    TEST_F(DecalBatchesTest, ABoxOfNoVolumeOrOfNoPlaceIsNotDrawn) {
        Add().model = Mat4::Scale(Vec3{1.0f, 0.0f, 1.0f});
        Add();
        Add().model = Mat4::Translation(Vec3{std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f});
        // Small is not flat
        Add().model = Mat4::Translation(Vec3{3.0f, 0.0f, 0.0f}) * Mat4::Scale(Vec3{0.001f, 0.001f, 0.001f});

        Build();

        ASSERT_EQ(_batches.Instances().size(), 2u);
        ASSERT_EQ(_batches.Draws().size(), 1u);
        EXPECT_EQ(_batches.Draws()[0].instanceCount, 2u);
    }

    TEST_F(DecalBatchesTest, ATurnedAndMirroredBoxLeadsItsCornersBackToTheBoxOfSideOne) {
        const Mat4 model = Mat4::Translation(Vec3{3.0f, -2.0f, 5.0f}) * Mat4::RotationY(0.7f) * Mat4::RotationX(-0.4f) * Mat4::Scale(Vec3{-2.0f, 0.5f, 3.0f});
        Add().model = model;

        Build();

        ASSERT_EQ(_batches.Instances().size(), 1u);
        for (const Vec3& corner : {Vec3{0.5f, 0.5f, 0.5f}, Vec3{-0.5f, 0.5f, -0.5f}, Vec3{0.5f, -0.5f, -0.5f}, Vec3{0.0f, 0.0f, 0.0f}}) {
            const Vec3 back = InBox(0, model.TransformPoint(corner));
            EXPECT_NEAR(back.x, corner.x, 1.0e-4f);
            EXPECT_NEAR(back.y, corner.y, 1.0e-4f);
            EXPECT_NEAR(back.z, corner.z, 1.0e-4f);
        }
    }

    TEST_F(DecalBatchesTest, AHigherOrderComesLaterAndOneOrderIsGatheredByWhatItBinds) {
        Add(_stone, 1);
        Add(_wood);
        Add(_stone);
        Add(_wood, -1);
        Add(_wood);
        Add(_stone);

        Build();

        EXPECT_EQ(Order(), (Vector<int>{3, 1, 4, 2, 5, 0})) << "wood first at 0, being first in the list there";
        ASSERT_EQ(_batches.Draws().size(), 2u) << "the wood of two orders is one draw, and so is the stone";
        EXPECT_EQ(_batches.Draws()[0].texture, _wood.Get());
        EXPECT_EQ(_batches.Draws()[0].instanceCount, 3u);
        EXPECT_EQ(_batches.Draws()[1].texture, _stone.Get());
        EXPECT_EQ(_batches.Draws()[1].firstInstance, 3u);
        EXPECT_EQ(_batches.Draws()[1].instanceCount, 3u);
    }

    TEST_F(DecalBatchesTest, ADrawEndsWhereTheBlendAMapOrTheWrapOfAMapChanges) {
        Add(_wood);
        Add(_wood).blend = BlendMode::Multiply;
        Add(_wood).material.normalMap = _stone;
        Add(_wood).material.wraps.baseColor = {TextureWrap::Repeat, TextureWrap::Repeat};
        // The wrap of a map it has not: nothing to bind otherwise
        Add(_wood).material.wraps.normal = {TextureWrap::Repeat, TextureWrap::Repeat};
        // The values of a material are instance data
        Add(_wood).material.tint = Color{255, 0, 0, 255};

        Build();

        EXPECT_EQ(Order(), (Vector<int>{0, 4, 5, 1, 2, 3}));
        ASSERT_EQ(_batches.Draws().size(), 4u);
        EXPECT_EQ(_batches.Draws()[0].instanceCount, 3u);
        EXPECT_EQ(_batches.Draws()[1].blend, BlendMode::Multiply);
        EXPECT_EQ(_batches.Draws()[2].normalMap, _stone.Get());
        EXPECT_EQ(_batches.Draws()[3].wraps.baseColor.u, TextureWrap::Repeat);
    }

    TEST_F(DecalBatchesTest, ABoxTakesTheLightsThatReachIt) {
        Add();
        Add().model = Mat4::Translation(Vec3{8.0f, 0.0f, 0.0f});
        const Array<LocalLight, 1> lamps{LocalLight{.position = {0.0f, 1.0f, 0.0f}, .range = 2.0f}};
        LocalLightSelection selection;
        const Mat4 view = Mat4::LookAt({0.0f, 0.0f, 20.0f}, {}, {0.0f, 1.0f, 0.0f});
        selection.ChoosePicture({lamps.data(), lamps.size()}, Frustum::FromViewProjection(Mat4::Orthographic(-10.0f, 10.0f, -10.0f, 10.0f, 1.0f, 100.0f) * view), {0.0f, 0.0f, 20.0f});

        Build(std::nullopt, {}, &selection);

        ASSERT_EQ(_batches.Instances().size(), 2u);
        EXPECT_EQ(_batches.Instances()[0].extra.x, 1.0f);
        EXPECT_EQ(_batches.Instances()[1].extra.x, 0.0f);
    }

    TEST_F(DecalBatchesTest, ABuildOfNoMoreDecalsThanOneBeforeAllocatesNothing) {
        for (int i = 0; i < 40; ++i) {
            Add(i % 3 == 0 ? _wood : _stone, i % 4);
        }
        Build();

        ExpectNoAllocations([this] {
            // Another order cuts the same decals into more draws
            for (size_t i = 0; i < _list.size(); ++i) {
                _list[i].order = static_cast<int32_t>(i);
            }
            Build();
            Build();
        });
    }

}  // namespace BECore::Tests
