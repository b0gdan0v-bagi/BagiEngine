#include <BECore/Skeleton2D/SkeletonAnimator.h>
#include <BECore/Skeleton2D/SkeletonBatch.h>
#include <BECore/Skeleton2D/SkeletonSkinning.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-4f;

        /// The frames of the allocation case: two turns of the one-second `wave`, so every key of it is passed before the count starts
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr uint32_t kFramesPerTurn = 60;
        constexpr uint32_t kWarmUpTurns = 2;

        constexpr uint32_t kPlateVertices = 4;
        constexpr uint32_t kQuadVertexCount = 4;
        constexpr uint32_t kArmFirstVertex = 4;
        constexpr uint32_t kHandFirstVertex = 8;

        const Array<int, 6> kQuadIndices = {0, 1, 2, 0, 2, 3};

        /// The arm skeleton with `Plate`, `Arm` and `Hand` cut from one atlas and `ArmGold` on a texture of its own
        class SkeletonBatchTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _atlas = ResourceHandle<ITexture>(MakeTexture(_renderer, 256, 128));
                _other = ResourceHandle<ITexture>(MakeTexture(_renderer, 64, 64));
                _plate = _arm = _hand = _atlas;
            }

            SkeletonSource Resolve(PoolString name) const {
                if (name == "Plate"_intern) {
                    return {_plate, Rect{0.0f, 0.0f, 128.0f, 64.0f}};
                }
                if (name == "Arm"_intern) {
                    return {_arm, Rect{16.0f, 32.0f, 64.0f, 32.0f}};
                }
                if (name == "Hand"_intern) {
                    return {_hand, Rect{128.0f, 64.0f, 128.0f, 64.0f}};
                }
                if (name == "ArmGold"_intern) {
                    return {_other, Rect{}};
                }
                return {};
            }

            /// Binds the sprites and makes the builder; call after the textures of the case are chosen
            void Setup(const SkeletonData& data) {
                _data = data;
                _sprites = MakeUnique<SkeletonSpriteSet>(_data);
                _sprites->Bind([&](PoolString name) { return Resolve(name); });
                _builder = MakeUnique<SkeletonBatchBuilder>(_data, *_sprites);
                _pose = MakeUnique<SkeletonPose>(_data);
                _pose->ResetToSetup();
                _pose->ComputeWorld();
            }

            void Build(const Affine2D& placement = Affine2D{}) {
                _builder->Build(*_pose, placement);
            }

            const SkeletonBatchRun& Run(size_t index) const {
                return At(_builder->Runs(), index);
            }

            RecordingRenderer _renderer;
            ResourceHandle<ITexture> _atlas;
            ResourceHandle<ITexture> _other;
            ResourceHandle<ITexture> _plate;
            ResourceHandle<ITexture> _arm;
            ResourceHandle<ITexture> _hand;
            SkeletonData _data;
            UniquePtr<SkeletonSpriteSet> _sprites;
            UniquePtr<SkeletonBatchBuilder> _builder;
            UniquePtr<SkeletonPose> _pose;
        };

        void ExpectColor(Color actual, Color expected) {
            EXPECT_EQ(actual.r, expected.r);
            EXPECT_EQ(actual.g, expected.g);
            EXPECT_EQ(actual.b, expected.b);
            EXPECT_EQ(actual.a, expected.a);
        }

        void ExpectIndices(Span<const int> actual, size_t first, const Array<int, 6>& expected, int base) {
            ASSERT_GE(actual.size(), first + expected.size());
            for (size_t i = 0; i < expected.size(); ++i) {
                EXPECT_EQ(actual[first + i], expected[i] + base) << i;
            }
        }

    }  // namespace

    TEST_F(SkeletonBatchTest, TheSetupPoseIsTwelveVerticesInTwoRunsOfOneAtlas) {
        Setup(MakeArmSkeleton());
        Build();

        // Plate and arm are Alpha on the atlas, the hand is Add: two runs
        ASSERT_EQ(_builder->Runs().size(), 2u);
        EXPECT_EQ(_builder->Vertices().size(), 12u);
        EXPECT_EQ(_builder->Indices().size(), 18u);
        const SkeletonBatchRun& first = Run(0);
        EXPECT_EQ(first.texture, _atlas.Get());
        EXPECT_EQ(first.blend, BlendMode::Alpha);
        EXPECT_EQ(first.firstVertex, 0u);
        EXPECT_EQ(first.vertexCount, 8u);
        EXPECT_EQ(first.firstIndex, 0u);
        EXPECT_EQ(first.indexCount, 12u);
        const SkeletonBatchRun& second = Run(1);
        EXPECT_EQ(second.texture, _atlas.Get());
        EXPECT_EQ(second.blend, BlendMode::Add);
        EXPECT_EQ(second.firstVertex, 8u);
        EXPECT_EQ(second.vertexCount, 4u);
        EXPECT_EQ(second.firstIndex, 12u);
        EXPECT_EQ(second.indexCount, 6u);
    }

    TEST_F(SkeletonBatchTest, TheVerticesAreTheAttachmentVerticesOfThePose) {
        Setup(MakeArmSkeleton());
        Build();
        const Span<const GeometryVertex> vertices = _builder->Vertices();
        ASSERT_EQ(vertices.size(), 12u);

        // The plate: an unweighted mesh on the shoulder at the origin
        const float plateX[] = {0.0f, 8.0f, 8.0f, 0.0f};
        const float plateY[] = {-2.0f, -2.0f, 2.0f, 2.0f};
        for (uint32_t i = 0; i < kPlateVertices; ++i) {
            EXPECT_EQ(vertices[i].x, plateX[i]) << i;
            EXPECT_EQ(vertices[i].y, plateY[i]) << i;
        }
        // The arm: a region on the elbow at (10, 0), turned 90 degrees and doubled along x
        const float armX[] = {17.0f, 17.0f, 13.0f, 13.0f};
        const float armY[] = {-10.0f, 10.0f, 10.0f, -10.0f};
        for (uint32_t i = 0; i < 4; ++i) {
            EXPECT_NEAR(vertices[kArmFirstVertex + i].x, armX[i], kTolerance) << i;
            EXPECT_NEAR(vertices[kArmFirstVertex + i].y, armY[i], kTolerance) << i;
        }
        // The hand: a mesh weighted between the elbow and the hand
        const float handX[] = {20.0f, 20.0f, 24.0f, 24.0f};
        const float handY[] = {-2.0f, 2.0f, 2.0f, -2.0f};
        for (uint32_t i = 0; i < 4; ++i) {
            EXPECT_NEAR(vertices[kHandFirstVertex + i].x, handX[i], kTolerance) << i;
            EXPECT_NEAR(vertices[kHandFirstVertex + i].y, handY[i], kTolerance) << i;
        }

        Vec2 expected[4];
        const SkeletonAttachment& arm = _data.skins[0].entries[ArmSkeleton::kArmSlot].attachment;
        ASSERT_TRUE(ComputeAttachmentVertices(_data, *_pose, ArmSkeleton::kArmSlot, arm, expected));
        for (uint32_t i = 0; i < 4; ++i) {
            EXPECT_EQ(vertices[kArmFirstVertex + i].x, expected[i].x) << i;
            EXPECT_EQ(vertices[kArmFirstVertex + i].y, expected[i].y) << i;
        }
    }

    TEST_F(SkeletonBatchTest, TheUvsAreTheCornersOfTheRectOfTheSprite) {
        Setup(MakeArmSkeleton());
        Build();
        const Span<const GeometryVertex> vertices = _builder->Vertices();
        ASSERT_EQ(vertices.size(), 12u);

        // Plate {0, 0, 128, 64} and arm {16, 32, 64, 32} on 256 x 128, hand {128, 64, 128, 64}: written out by hand
        const float plateU[] = {0.0f, 0.5f, 0.5f, 0.0f};
        const float plateV[] = {0.0f, 0.0f, 0.5f, 0.5f};
        const float armU[] = {0.0625f, 0.3125f, 0.3125f, 0.0625f};
        const float armV[] = {0.25f, 0.25f, 0.5f, 0.5f};
        const float handU[] = {0.5f, 1.0f, 1.0f, 0.5f};
        const float handV[] = {0.5f, 0.5f, 1.0f, 1.0f};
        for (uint32_t i = 0; i < 4; ++i) {
            EXPECT_EQ(vertices[i].u, plateU[i]) << i;
            EXPECT_EQ(vertices[i].v, plateV[i]) << i;
            EXPECT_EQ(vertices[kArmFirstVertex + i].u, armU[i]) << i;
            EXPECT_EQ(vertices[kArmFirstVertex + i].v, armV[i]) << i;
            EXPECT_EQ(vertices[kHandFirstVertex + i].u, handU[i]) << i;
            EXPECT_EQ(vertices[kHandFirstVertex + i].v, handV[i]) << i;
        }
    }

    TEST_F(SkeletonBatchTest, TheColourIsTheSlotColourTimesTheAttachmentColour) {
        SkeletonData data = MakeArmSkeleton();
        data.skins[0].entries[ArmSkeleton::kArmSlot].attachment.color = Color{128, 255, 255, 128};
        Setup(data);
        _pose->SlotColors()[ArmSkeleton::kArmSlot] = Color{200, 128, 64, 255};
        Build();
        const Span<const GeometryVertex> vertices = _builder->Vertices();
        ASSERT_EQ(vertices.size(), 12u);

        // 255 x 255 stays 255
        ExpectColor(vertices[0].color, (Color{255, 255, 255, 255}));
        // 200 x 128 is 100, 128 x 255 is 128, 64 x 255 is 64, 255 x 128 is 128: straight alpha, no premultiplication
        ExpectColor(vertices[kArmFirstVertex].color, (Color{100, 128, 64, 128}));
        // The hand mesh has its own colour on a white slot
        ExpectColor(vertices[kHandFirstVertex].color, (Color{200, 200, 255, 128}));
    }

    TEST_F(SkeletonBatchTest, TheIndicesOfARunCountFromItsFirstVertex) {
        Setup(MakeArmSkeleton());
        Build();
        const Span<const int> indices = _builder->Indices();
        ASSERT_EQ(indices.size(), 18u);

        // The plate is a mesh whose triangles are the quad, the arm a region: both after the plate's four vertices
        ExpectIndices(indices, 0, kQuadIndices, 0);
        ExpectIndices(indices, 6, kQuadIndices, 4);
        // The second run (the hand, Add) starts again at 0
        ExpectIndices(indices, 12, kQuadIndices, 0);
    }

    TEST_F(SkeletonBatchTest, TheDrawOrderSetsWhichSlotIsBehind) {
        Setup(MakeArmSkeleton());
        const Span<uint32_t> order = _pose->DrawOrder();
        order[0] = ArmSkeleton::kHandSlot;
        order[1] = ArmSkeleton::kArmSlot;
        order[2] = ArmSkeleton::kBackSlot;
        Build();

        // The hand (Add) is behind and alone in its run; the arm and the plate are one Alpha run after it
        ASSERT_EQ(_builder->Runs().size(), 2u);
        EXPECT_EQ(Run(0).blend, BlendMode::Add);
        EXPECT_EQ(Run(0).vertexCount, 4u);
        EXPECT_EQ(Run(1).blend, BlendMode::Alpha);
        EXPECT_EQ(Run(1).vertexCount, 8u);
        EXPECT_NEAR(_builder->Vertices()[0].x, 20.0f, kTolerance);
        EXPECT_EQ(_builder->Vertices()[4 + 4].x, 0.0f);
        ExpectIndices(_builder->Indices(), 6, kQuadIndices, 0);
        ExpectIndices(_builder->Indices(), 12, kQuadIndices, 4);
    }

    TEST_F(SkeletonBatchTest, AnotherTextureSplitsARunAndTheFirstTextureComesBack) {
        _arm = _other;
        Setup(MakeArmSkeleton());
        Build();

        // plate (atlas, Alpha), arm (other, Alpha), hand (atlas, Add)
        ASSERT_EQ(_builder->Runs().size(), 3u);
        EXPECT_EQ(Run(0).texture, _atlas.Get());
        EXPECT_EQ(Run(1).texture, _other.Get());
        EXPECT_EQ(Run(2).texture, _atlas.Get());
        EXPECT_EQ(Run(1).firstVertex, 4u);
        EXPECT_EQ(Run(1).firstIndex, 6u);
        ExpectIndices(_builder->Indices(), 6, kQuadIndices, 0);
    }

    TEST_F(SkeletonBatchTest, AHiddenSlotBetweenTwoRunsOfOneTextureAndBlendLeavesThemOne) {
        SkeletonData data = MakeArmSkeleton();
        data.slots[ArmSkeleton::kHandSlot].blend = BlendMode::Alpha;
        _arm = _other;
        Setup(data);
        Build();
        ASSERT_EQ(_builder->Runs().size(), 3u);

        _pose->SlotAttachments()[ArmSkeleton::kArmSlot] = PoolString{};
        Build();

        ASSERT_EQ(_builder->Runs().size(), 1u);
        EXPECT_EQ(Run(0).vertexCount, 8u);
        EXPECT_EQ(Run(0).indexCount, 12u);
        ExpectIndices(_builder->Indices(), 6, kQuadIndices, 4);
    }

    TEST_F(SkeletonBatchTest, ASkinSwapsTheSpriteAndTheSkinsAreAskedAgain) {
        Setup(MakeArmSkeleton());
        Build();
        ASSERT_EQ(_builder->Runs().size(), 2u);

        const uint32_t gold[] = {ArmSkeleton::kGoldSkin};
        _builder->SetSkins(gold);
        Build();
        // The gold arm is on another texture, between the atlas runs: plate, arm, hand
        ASSERT_EQ(_builder->Runs().size(), 3u);
        EXPECT_EQ(Run(1).texture, _other.Get());
        EXPECT_EQ(_builder->Vertices()[kArmFirstVertex].u, 0.0f);
        EXPECT_EQ(_builder->Vertices()[kArmFirstVertex + 1].u, 1.0f);

        _builder->SetSkins(Span<const uint32_t>{});
        Build();
        // No skin listed is the default skin alone
        ASSERT_EQ(_builder->Runs().size(), 2u);
        EXPECT_EQ(Run(0).texture, _atlas.Get());
    }

    TEST_F(SkeletonBatchTest, AnAttachmentNoSkinHasDrawsNothing) {
        Setup(MakeArmSkeleton());
        _pose->SlotAttachments()[ArmSkeleton::kArmSlot] = "nowhere"_intern;
        Build();

        EXPECT_EQ(_builder->Vertices().size(), 8u);
        ASSERT_EQ(_builder->Runs().size(), 2u);
        EXPECT_EQ(Run(0).vertexCount, 4u);
    }

    TEST_F(SkeletonBatchTest, ASpriteThatDidNotResolveIsSkippedAndAfterABindItDraws) {
        _hand = ResourceHandle<ITexture>{};
        Setup(MakeArmSkeleton());
        Build();
        ASSERT_EQ(_builder->Runs().size(), 1u);
        EXPECT_EQ(Run(0).vertexCount, 8u);

        _hand = _atlas;
        _sprites->Bind([&](PoolString name) { return Resolve(name); });
        Build();
        EXPECT_EQ(_builder->Runs().size(), 2u);
        EXPECT_EQ(_builder->Vertices().size(), 12u);
    }

    TEST_F(SkeletonBatchTest, ThePlacementMovesEveryVertexToSceneSpace) {
        Setup(MakeArmSkeleton());
        Build(Affine2D{{2.0f, 0.0f}, {0.0f, 2.0f}, {100.0f, 50.0f}});
        const Span<const GeometryVertex> vertices = _builder->Vertices();
        ASSERT_EQ(vertices.size(), 12u);

        // Plate corner (0, -2) is (100, 46) and (8, 2) is (116, 54)
        EXPECT_EQ(vertices[0].x, 100.0f);
        EXPECT_EQ(vertices[0].y, 46.0f);
        EXPECT_EQ(vertices[2].x, 116.0f);
        EXPECT_EQ(vertices[2].y, 54.0f);
        // The uvs and the colour are not the placement's
        EXPECT_EQ(vertices[2].u, 0.5f);
        EXPECT_EQ(vertices[2].v, 0.5f);
    }

    TEST_F(SkeletonBatchTest, AMirroredPlacementKeepsTheIndexListAndMirrorsThePositions) {
        Setup(MakeArmSkeleton());
        Build();
        const Vector<int> plain(_builder->Indices().begin(), _builder->Indices().end());
        const float x = _builder->Vertices()[1].x;

        Build(Affine2D{{-1.0f, 0.0f}, {0.0f, 1.0f}, {}});

        // The renderers cull no faces, so the winding is left as it is
        ASSERT_EQ(_builder->Indices().size(), plain.size());
        for (size_t i = 0; i < plain.size(); ++i) {
            EXPECT_EQ(_builder->Indices()[i], plain[i]) << i;
        }
        EXPECT_EQ(_builder->Vertices()[1].x, -x);
    }

    TEST_F(SkeletonBatchTest, APlacementThatIsNotANumberLeavesNothing) {
        Setup(MakeArmSkeleton());
        const float nan = std::numeric_limits<float>::quiet_NaN();
        Build(Affine2D{{nan, 0.0f}, {0.0f, 1.0f}, {}});

        EXPECT_TRUE(_builder->Runs().empty());
        EXPECT_TRUE(_builder->Vertices().empty());
        EXPECT_TRUE(_builder->Indices().empty());
    }

    TEST_F(SkeletonBatchTest, AnAttachmentThatOverflowsIsSkippedWholeAndTheOthersStay) {
        SkeletonData data = MakeArmSkeleton();
        // Finite in the file, infinite after the placement: the plate's second vertex
        data.skins[0].entries[ArmSkeleton::kBackSlot].attachment.positions[2] = 1e38f;
        Setup(data);
        Build(Affine2D{{10.0f, 0.0f}, {0.0f, 10.0f}, {}});

        // Nothing of the plate is written, not even its first vertex that was fine
        EXPECT_EQ(_builder->Vertices().size(), 8u);
        EXPECT_EQ(_builder->Indices().size(), 12u);
        ASSERT_EQ(_builder->Runs().size(), 2u);
        EXPECT_EQ(Run(0).firstVertex, 0u);
        EXPECT_NEAR(_builder->Vertices()[0].x, 170.0f, kTolerance);
        ExpectIndices(_builder->Indices(), 0, kQuadIndices, 0);
    }

    TEST_F(SkeletonBatchTest, ABuildClearsWhatTheLastOneWroteAndKeepsTheStorage) {
        Setup(MakeArmSkeleton());
        Build();
        const GeometryVertex* storage = _builder->Vertices().data();
        const Vector<GeometryVertex> first(_builder->Vertices().begin(), _builder->Vertices().end());

        Build();
        Build();

        ASSERT_EQ(_builder->Vertices().size(), first.size());
        EXPECT_EQ(_builder->Vertices().data(), storage);
        EXPECT_EQ(_builder->Indices().size(), 18u);
        EXPECT_EQ(_builder->Runs().size(), 2u);
        for (size_t i = 0; i < first.size(); ++i) {
            EXPECT_EQ(_builder->Vertices()[i].x, first[i].x) << i;
            EXPECT_EQ(_builder->Vertices()[i].u, first[i].u) << i;
        }
    }

    TEST_F(SkeletonBatchTest, TheArmWithItsAddHandIsTwoCallsAndTheBlendModeComesBack) {
        Setup(MakeArmSkeleton());
        Build();
        _renderer.SetBlendMode(BlendMode::Multiply);

        _builder->Draw(_renderer);

        ASSERT_EQ(_renderer.calls.size(), 2u);
        EXPECT_EQ(_renderer.calls[0].kind, DrawKind::Geometry);
        EXPECT_EQ(_renderer.calls[0].blend, BlendMode::Alpha);
        EXPECT_EQ(_renderer.calls[0].vertices.size(), 8u);
        EXPECT_EQ(_renderer.calls[1].kind, DrawKind::Geometry);
        EXPECT_EQ(_renderer.calls[1].blend, BlendMode::Add);
        EXPECT_EQ(_renderer.calls[1].vertices.size(), 4u);
        EXPECT_EQ(_renderer.GetBlendMode(), BlendMode::Multiply);
    }

    TEST_F(SkeletonBatchTest, OneTextureAndOneBlendModeIsOneCallWithTheBuiltBuffers) {
        SkeletonData data = MakeArmSkeleton();
        data.slots[ArmSkeleton::kHandSlot].blend = BlendMode::Alpha;
        Setup(data);
        Build();

        _builder->Draw(_renderer);

        // The view transform is the identity, so the output pixels are the scene units
        ASSERT_EQ(_renderer.calls.size(), 1u);
        const DrawCall& call = _renderer.calls[0];
        EXPECT_EQ(call.texture, _atlas.Get());
        ASSERT_EQ(call.vertices.size(), _builder->Vertices().size());
        for (size_t i = 0; i < call.vertices.size(); ++i) {
            const GeometryVertex& expected = _builder->Vertices()[i];
            EXPECT_EQ(call.vertices[i].x, expected.x) << i;
            EXPECT_EQ(call.vertices[i].y, expected.y) << i;
            EXPECT_EQ(call.vertices[i].u, expected.u) << i;
            EXPECT_EQ(call.vertices[i].v, expected.v) << i;
            ExpectColor(call.vertices[i].color, expected.color);
        }
        ASSERT_EQ(call.indices.size(), _builder->Indices().size());
        for (size_t i = 0; i < call.indices.size(); ++i) {
            EXPECT_EQ(call.indices[i], _builder->Indices()[i]) << i;
        }
    }

    TEST_F(SkeletonBatchTest, TwoHeroesOnOneAtlasAndBlendAreOneBatchOfTheRenderer) {
        SkeletonData data = MakeArmSkeleton();
        data.slots[ArmSkeleton::kHandSlot].blend = BlendMode::Alpha;
        Setup(data);
        SkeletonBatchBuilder second(_data, *_sprites);
        _renderer.SetBatchingEnabled(true);

        Build();
        _builder->Draw(_renderer);
        second.Build(*_pose, Affine2D{{1.0f, 0.0f}, {0.0f, 1.0f}, {100.0f, 0.0f}});
        second.Draw(_renderer);
        _renderer.Flush();

        ASSERT_EQ(_renderer.calls.size(), 1u);
        const DrawCall& batch = _renderer.calls[0];
        EXPECT_EQ(batch.kind, DrawKind::Batch);
        EXPECT_EQ(batch.texture, _atlas.Get());
        ASSERT_EQ(batch.vertices.size(), 2u * 3u * kQuadVertexCount);
        ASSERT_EQ(batch.indices.size(), 2u * 18u);
        // The second hero's first quad starts after the 12 vertices of the first one
        EXPECT_EQ(batch.vertices[12].x, _builder->Vertices()[0].x + 100.0f);
        for (size_t i = 0; i < kQuadIndices.size(); ++i) {
            EXPECT_EQ(batch.indices[18 + i], kQuadIndices[i] + 12) << i;
        }
        const RenderCounters counters = _renderer.TakeRenderCounters();
        EXPECT_EQ(counters.primitives, 2u);
        EXPECT_EQ(counters.drawCalls, 1u);
    }

    TEST_F(SkeletonBatchTest, TheClipInEffectIsOnTheCall) {
        Setup(MakeArmSkeleton());
        Build();
        _renderer.PushClipRect(Rect{10.0f, 20.0f, 300.0f, 200.0f});

        _builder->Draw(_renderer);
        _renderer.PopClipRect();

        ASSERT_EQ(_renderer.calls.size(), 2u);
        for (const DrawCall& call : _renderer.calls) {
            const Rect& clip = Require(call.clip);
            EXPECT_EQ(clip.x, 10.0f);
            EXPECT_EQ(clip.y, 20.0f);
            EXPECT_EQ(clip.w, 300.0f);
            EXPECT_EQ(clip.h, 200.0f);
        }
    }

    TEST_F(SkeletonBatchTest, AMirroredPlacementDrawsTheSameTriangles) {
        Setup(MakeArmSkeleton());
        Build();
        _builder->Draw(_renderer);
        const RenderCounters upright = _renderer.TakeRenderCounters();
        _renderer.ClearCalls();

        Build(Affine2D{{-1.0f, 0.0f}, {0.0f, 1.0f}, {}});
        _builder->Draw(_renderer);
        const RenderCounters mirrored = _renderer.TakeRenderCounters();

        EXPECT_EQ(_renderer.calls.size(), 2u);
        EXPECT_EQ(mirrored.triangles, upright.triangles);
        EXPECT_EQ(upright.triangles, 6u);
    }

    TEST_F(SkeletonBatchTest, APlacementThatIsNotANumberMakesNoCall) {
        Setup(MakeArmSkeleton());
        Build(Affine2D{{std::numeric_limits<float>::quiet_NaN(), 0.0f}, {0.0f, 1.0f}, {}});

        _builder->Draw(_renderer);

        EXPECT_TRUE(_renderer.calls.empty());
    }

    TEST_F(SkeletonBatchTest, ASteadyFrameOfAPlayingClipAllocatesNothing) {
        Setup(MakeArmSkeleton());
        SkeletonAnimator animator(*_pose);
        SkeletonPlayback playback;
        playback.clip = ArmSkeleton::kWaveClip;
        animator.Play(0, playback);
        const Affine2D placement{{1.0f, 0.0f}, {0.0f, 1.0f}, {50.0f, 25.0f}};

        const auto frame = [&] {
            animator.Advance(kFrameSeconds);
            animator.Evaluate();
            _builder->Build(*_pose, placement);
            _builder->Draw(_renderer);
            _renderer.ClearCalls();
        };
        for (uint32_t i = 0; i < kWarmUpTurns * kFramesPerTurn; ++i) {
            frame();
        }

        // The wave swaps the arm's attachment and the draw order, so the runs change shape inside the turn
        ExpectNoAllocations([&] {
            for (uint32_t i = 0; i < kFramesPerTurn; ++i) {
                frame();
            }
        });
    }

}  // namespace BECore::Tests
