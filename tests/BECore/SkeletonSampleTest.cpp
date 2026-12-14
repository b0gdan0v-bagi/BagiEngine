#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Skeleton2D/SkeletonAnimator.h>
#include <BECore/Skeleton2D/SkeletonBatch.h>
#include <BECore/SkeletonTest/SkeletonImportExpected.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <algorithm>
#include <gtest/gtest.h>

// The engine's sample (`assets/skeleton/`) and the sprite entries of its guide example, as `tools/skeleton/make_sample_skeleton.py` wrote
// them (ctest `BagiSkeletonSample` holds the files to the script).

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-3f;
        constexpr uint32_t kStepsPerClip = 8;
        /// The bytes of a PNG before its width: the signature and the head of the first chunk
        constexpr size_t kPngWidthAt = 16;

        Path EngineRoot() {
            return Path(__FILE__).Parent().Parent().Parent();
        }

        uint32_t BigEndian(const Vector<uint8_t>& bytes, size_t at) {
            uint32_t value = 0;
            for (size_t i = 0; i < sizeof(value); ++i) {
                value = (value << 8) | At(bytes, at + i);
            }
            return value;
        }

        /// The atlas at its true size, so that a rectangle of the library outside it shows as a uv outside 0 to 1
        class SkeletonSampleTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _data = ReadCleanSkeleton(EngineRoot() / "assets" / "skeleton" / "puppet.skeleton.xml");
                ASSERT_FALSE(_data.bones.empty());

                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromFile(EngineRoot() / "docs" / "guide" / "examples" / "skeleton" / "config" / "TextureLibrary.xml"));
                _library.Load(deserializer);

                const Vector<uint8_t> png = ReadFileBytes(EngineRoot() / "assets" / "skeleton" / "puppet.png");
                _atlas = ResourceHandle<ITexture>(MakeTexture(_renderer, BigEndian(png, kPngWidthAt), BigEndian(png, kPngWidthAt + sizeof(uint32_t))));

                _sprites = MakeUnique<SkeletonSpriteSet>(_data);
                _sprites->Bind([this](PoolString name) {
                    const SpriteEntry* const entry = _library.GetSprite(name);
                    return entry != nullptr ? SkeletonSource{_atlas, entry->srcRect} : SkeletonSource{};
                });
                _builder = MakeUnique<SkeletonBatchBuilder>(_data, *_sprites);
                _pose = MakeUnique<SkeletonPose>(_data);
            }

            uint32_t Clip(PoolString name) const {
                return Require(_data.FindClip(name));
            }

            /// What is drawn after @p clip has played for @p time
            Vector<GeometryVertex> DrawnAt(uint32_t clip, float time) {
                SkeletonAnimator animator(*_pose);
                animator.Play(0, {.clip = clip, .loop = false});
                animator.Advance(time);
                animator.Evaluate();
                _builder->Build(*_pose, Affine2D{});
                return Vector<GeometryVertex>(_builder->Vertices().begin(), _builder->Vertices().end());
            }

            RecordingRenderer _renderer;
            SkeletonData _data;
            TextureLibrary _library;
            ResourceHandle<ITexture> _atlas;
            UniquePtr<SkeletonSpriteSet> _sprites;
            UniquePtr<SkeletonBatchBuilder> _builder;
            UniquePtr<SkeletonPose> _pose;
        };

    }  // namespace

    TEST_F(SkeletonSampleTest, ThePuppetIsOneDrawCallWithEverySpriteOfTheExamplesLibrary) {
        EXPECT_EQ(_sprites->GetResolved(), _sprites->GetSpriteCount());

        _pose->ComputeWorld();
        _builder->Build(*_pose, Affine2D{});
        _builder->Draw(_renderer);

        ASSERT_EQ(_renderer.calls.size(), 1u);
        const DrawCall& call = _renderer.calls[0];
        EXPECT_EQ(call.kind, DrawKind::Geometry);
        for (const GeometryVertex& vertex : call.vertices) {
            EXPECT_GE(std::min(vertex.u, vertex.v), 0.0f);
            EXPECT_LE(std::max(vertex.u, vertex.v), 1.0f);
        }
    }

    TEST_F(SkeletonSampleTest, EveryClipPlaysToFiniteVerticesAndALoopEndsAsItStarts) {
        _pose->ComputeWorld();
        _builder->Build(*_pose, Affine2D{});
        const size_t drawn = _builder->Vertices().size();

        for (uint32_t clip = 0; clip < _data.clips.size(); ++clip) {
            const float duration = _data.clips[clip].duration;
            SCOPED_TRACE(_data.clips[clip].name.CStr());
            for (uint32_t step = 0; step <= kStepsPerClip; ++step) {
                const Vector<GeometryVertex> vertices = DrawnAt(clip, duration * static_cast<float>(step) / kStepsPerClip);
                // An attachment with a vertex that is not finite would be left out
                EXPECT_EQ(vertices.size(), drawn);
            }

            const Vector<GeometryVertex> start = DrawnAt(clip, 0.0f);
            const Vector<GeometryVertex> end = DrawnAt(clip, duration);
            ASSERT_EQ(start.size(), end.size());
            for (size_t i = 0; i < start.size(); ++i) {
                EXPECT_NEAR(start[i].x, end[i].x, kTolerance) << "vertex " << i;
                EXPECT_NEAR(start[i].y, end[i].y, kTolerance) << "vertex " << i;
                // A blink that stayed closed would differ here alone
                EXPECT_EQ(start[i].u, end[i].u) << "vertex " << i;
                EXPECT_EQ(start[i].v, end[i].v) << "vertex " << i;
            }
        }
    }

    TEST_F(SkeletonSampleTest, WalkingPassesAStepTwiceALoop) {
        const uint32_t walk = Clip("walk"_intern);
        const float stepSeconds = _data.clips[walk].duration / kStepsPerClip;
        SkeletonAnimator animator(*_pose);
        animator.Play(0, {.clip = walk});
        // Half a step in, so that no step of the loop ends on an event
        animator.Advance(stepSeconds / 2.0f);

        for (int loop = 0; loop < 2; ++loop) {
            size_t steps = 0;
            for (uint32_t step = 0; step < kStepsPerClip; ++step) {
                for (const SkeletonPassedEvent& passed : animator.Advance(stepSeconds)) {
                    steps += passed.name == "step"_intern ? 1 : 0;
                }
            }
            EXPECT_EQ(steps, 2u) << "loop " << loop;
        }
    }

    TEST_F(SkeletonSampleTest, TheKnightSkinChangesWhatTheHeadSlotDraws) {
        const uint32_t head = Require(_data.FindSlot("head"_intern));
        const uint32_t knight[] = {Require(_data.FindSkin("knight"_intern))};
        const PoolString shown = _data.slots[head].attachment;

        const SkeletonAttachment& plain = Require(ResolveAttachment(_data, {}, head, shown));
        const SkeletonAttachment& armoured = Require(ResolveAttachment(_data, knight, head, shown));

        EXPECT_NE(plain.sprite, armoured.sprite);
    }

}  // namespace BECore::Tests
