#include <BECore/Skeleton2D/SkeletonAnimator.h>
#include <BECore/Skeleton2D/SkeletonBatch.h>
#include <BECore/Skeleton2D/SkeletonValidate.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/RecordingRenderer.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kFrameStep = 1.0f / 60.0f;
        constexpr double kMicrosPerSecond = 1e6;
        constexpr size_t kBenchWarmupFrames = 30;
        constexpr size_t kBenchFrames = 300;
        constexpr size_t kSmokeFrames = 3;

        constexpr uint32_t kAtlasSize = 512;
        constexpr float kSpriteSize = 32.0f;
        constexpr uint32_t kSpritesPerRow = 16;

        /// The hero: a root, a spine of five, two arms and two legs of three bones and a tail and a weapon, which is 20 bones and 14 slots
        constexpr int32_t kHeroBones = 20;
        constexpr uint32_t kHeroRegionSlots = 12;
        constexpr uint32_t kHeroMeshSlots = 2;
        constexpr uint32_t kMeshColumns = 8;
        constexpr uint32_t kMeshRows = 5;
        constexpr uint32_t kEffectSlots = 3;
        constexpr float kBoneLength = 12.0f;
        constexpr float kClipSeconds = 1.0f;
        constexpr float kSwing = 25.0f;
        constexpr float kSpacing = 90.0f;
        constexpr uint32_t kInstancesPerRow = 10;

        /// What the smoke case counts by hand: 12 quads and two meshes of 40 vertices, an effect of 3 quads
        constexpr uint32_t kHeroVertices = 128;
        constexpr uint32_t kHeroIndices = 408;
        constexpr uint32_t kEffectVertices = 12;
        constexpr uint32_t kEffectIndices = 18;

        PoolString SpriteName(uint32_t index) {
            return PoolString::Intern(Format("Part{}", index));
        }

        Rect SpriteRect(uint32_t index) {
            return Rect{static_cast<float>(index % kSpritesPerRow) * kSpriteSize, static_cast<float>(index / kSpritesPerRow) * kSpriteSize, kSpriteSize, kSpriteSize};
        }

        SkeletonAttachment MakeRegion(PoolString name, PoolString sprite) {
            SkeletonAttachment region;
            region.name = name;
            region.sprite = sprite;
            region.width = kSpriteSize;
            region.height = kSpriteSize;
            return region;
        }

        /// A grid of `kMeshColumns` by `kMeshRows` vertices on the bone @p middle, each moved by it and its neighbours @p before and @p after
        SkeletonAttachment MakeWeightedMesh(PoolString name, PoolString sprite, int32_t before, int32_t middle, int32_t after) {
            constexpr Array<float, 3> kWeights = {0.5f, 0.3f, 0.2f};
            SkeletonAttachment mesh;
            mesh.name = name;
            mesh.kind = SkeletonAttachmentKind::Mesh;
            mesh.sprite = sprite;
            const Array<int32_t, 3> bones = {middle, before, after};
            for (uint32_t row = 0; row < kMeshRows; ++row) {
                for (uint32_t column = 0; column < kMeshColumns; ++column) {
                    const float u = static_cast<float>(column) / static_cast<float>(kMeshColumns - 1);
                    const float v = static_cast<float>(row) / static_cast<float>(kMeshRows - 1);
                    mesh.uvs.push_back(u);
                    mesh.uvs.push_back(v);
                    mesh.influenceCounts.push_back(static_cast<int32_t>(bones.size()));
                    for (size_t k = 0; k < bones.size(); ++k) {
                        mesh.influences.push_back(MakeInfluence(bones[k], u * kSpriteSize, v * kSpriteSize, kWeights[k]));
                    }
                }
            }
            for (uint32_t row = 0; row + 1 < kMeshRows; ++row) {
                for (uint32_t column = 0; column + 1 < kMeshColumns; ++column) {
                    const int32_t topLeft = static_cast<int32_t>(row * kMeshColumns + column);
                    const int32_t below = topLeft + static_cast<int32_t>(kMeshColumns);
                    mesh.triangles.insert(mesh.triangles.end(), {topLeft, topLeft + 1, below, topLeft + 1, below + 1, below});
                }
            }
            return mesh;
        }

        /// A looping clip that swings every bone but the root, each by its own amount, and moves the root: the poses change every frame
        SkeletonClip MakeLoopClip(int32_t bones) {
            SkeletonClip clip;
            clip.name = "loop"_intern;
            clip.duration = kClipSeconds;
            for (int32_t bone = 0; bone < bones; ++bone) {
                SkeletonBoneTimeline timeline;
                timeline.bone = bone;
                const float swing = kSwing * static_cast<float>(1 + bone % 3);
                timeline.rotate = {MakeKey(0.0f, 0.0f), MakeKey(kClipSeconds * 0.5f, swing), MakeKey(kClipSeconds, 0.0f)};
                if (bone == 0) {
                    timeline.translate = {MakeKey(0.0f, 0.0f, 0.0f), MakeKey(kClipSeconds * 0.5f, 0.0f, -4.0f), MakeKey(kClipSeconds, 0.0f, 0.0f)};
                }
                clip.boneTimelines.push_back(timeline);
            }
            return clip;
        }

        void AddBone(SkeletonData& data, const char* name, int32_t parent) {
            SkeletonBone bone;
            bone.name = PoolString::Intern(name);
            bone.parent = parent;
            bone.length = kBoneLength;
            bone.x = parent < 0 ? 0.0f : kBoneLength;
            data.bones.push_back(bone);
        }

        void AddSlot(SkeletonData& data, const char* name, int32_t bone, PoolString attachment, BlendMode blend, SkeletonAttachment content) {
            SkeletonSlot slot;
            slot.name = PoolString::Intern(name);
            slot.bone = bone;
            slot.attachment = attachment;
            slot.blend = blend;
            data.slots.push_back(slot);
            SkeletonSkinEntry entry;
            entry.slot = static_cast<int32_t>(data.slots.size() - 1);
            entry.attachment = eastl::move(content);
            data.skins[0].entries.push_back(entry);
        }

        /// 20 bones (a root, a spine of five, two arms and two legs of three, a tail and a weapon) and 14 slots of one blend mode, a sprite each
        SkeletonData MakeHero() {
            SkeletonData data;
            data.name = "hero"_intern;
            data.skins.resize(1);
            data.skins[0].name = "default"_intern;
            AddBone(data, "root", -1);
            AddBone(data, "hip", 0);
            AddBone(data, "spine1", 1);
            AddBone(data, "spine2", 2);
            AddBone(data, "neck", 3);
            AddBone(data, "head", 4);
            // Bones 6 to 11 are the arms on the upper spine, 12 to 17 the legs on the hip
            for (const char* const name : {"armL1", "armL2", "armL3", "armR1", "armR2", "armR3"}) {
                const int32_t index = static_cast<int32_t>(data.bones.size());
                AddBone(data, name, index % 3 == 0 ? 3 : index - 1);
            }
            for (const char* const name : {"legL1", "legL2", "legL3", "legR1", "legR2", "legR3"}) {
                const int32_t index = static_cast<int32_t>(data.bones.size());
                AddBone(data, name, index % 3 == 0 ? 1 : index - 1);
            }
            AddBone(data, "tail", 1);
            AddBone(data, "weapon", 11);
            uint32_t sprite = 0;
            for (uint32_t slot = 0; slot < kHeroRegionSlots; ++slot) {
                const PoolString attachment = PoolString::Intern(Format("region{}", slot));
                AddSlot(data, Format("slot{}", slot).c_str(), static_cast<int32_t>(slot + 1), attachment, BlendMode::Alpha, MakeRegion(attachment, SpriteName(sprite++)));
            }
            AddSlot(data, "torso", 2, "torsoMesh"_intern, BlendMode::Alpha, MakeWeightedMesh("torsoMesh"_intern, SpriteName(sprite++), 1, 2, 3));
            AddSlot(data, "cape", 4, "capeMesh"_intern, BlendMode::Alpha, MakeWeightedMesh("capeMesh"_intern, SpriteName(sprite++), 3, 4, 5));
            data.clips.push_back(MakeLoopClip(kHeroBones));
            return data;
        }

        /// Three additive quads on the root, each with a sprite of its own
        SkeletonData MakeEffect() {
            SkeletonData data;
            data.name = "effect"_intern;
            data.skins.resize(1);
            data.skins[0].name = "default"_intern;
            AddBone(data, "root", -1);
            for (uint32_t slot = 0; slot < kEffectSlots; ++slot) {
                const PoolString attachment = PoolString::Intern(Format("glow{}", slot));
                AddSlot(data, Format("glow{}", slot).c_str(), 0, attachment, BlendMode::Add, MakeRegion(attachment, SpriteName(kHeroRegionSlots + kHeroMeshSlots + slot)));
            }
            data.clips.push_back(MakeLoopClip(1));
            return data;
        }

        /// One skeleton as data, with the sprites of it on the one atlas: what every instance of it shares
        struct Kind {
            Kind(SkeletonData skeleton, const ResourceHandle<ITexture>& atlas) : data(eastl::move(skeleton)), sprites(data) {
                sprites.Bind([&](PoolString name) {
                    for (uint32_t index = 0; index < kSpritesPerRow * kSpritesPerRow; ++index) {
                        if (name == SpriteName(index)) {
                            return SkeletonSource{atlas, SpriteRect(index)};
                        }
                    }
                    return SkeletonSource{};
                });
            }

            SkeletonData data;
            SkeletonSpriteSet sprites;
        };

        /// One skeleton on screen: its pose, the animator that plays the loop on it and the builder of its buffers
        struct Instance {
            Instance(const Kind& kind, uint32_t index) : pose(kind.data), animator(pose), builder(kind.data, kind.sprites) {
                SkeletonPlayback playback;
                playback.clip = 0;
                animator.Play(0, playback);
                // Poses of the instances are apart in time, so no two are the same
                animator.SetTime(0, kClipSeconds * 0.1f * static_cast<float>(index % 10));
                placement = Affine2D{{1.0f, 0.0f}, {0.0f, 1.0f}, {static_cast<float>(index % kInstancesPerRow) * kSpacing, static_cast<float>(index / kInstancesPerRow) * kSpacing}};
            }

            SkeletonPose pose;
            SkeletonAnimator animator;
            SkeletonBatchBuilder builder;
            Affine2D placement;
        };

        /// A battle of @p heroes and @p effects on one atlas, drawn heroes first
        struct Battle {
            Battle(uint32_t heroes, uint32_t effects) : atlas(MakeTexture(_renderer, kAtlasSize, kAtlasSize)), hero(MakeHero(), atlas), effect(MakeEffect(), atlas) {
                EXPECT_TRUE(ValidateSkeleton(hero.data).has_value());
                EXPECT_TRUE(ValidateSkeleton(effect.data).has_value());
                for (uint32_t i = 0; i < heroes; ++i) {
                    instances.push_back(MakeUnique<Instance>(hero, i));
                }
                for (uint32_t i = 0; i < effects; ++i) {
                    instances.push_back(MakeUnique<Instance>(effect, heroes + i));
                }
            }

            void Evaluate() {
                for (const UniquePtr<Instance>& instance : instances) {
                    instance->animator.Advance(kFrameStep);
                    instance->animator.Evaluate();
                }
            }

            void Build() {
                for (const UniquePtr<Instance>& instance : instances) {
                    instance->builder.Build(instance->pose, instance->placement);
                }
            }

            void Draw() {
                for (const UniquePtr<Instance>& instance : instances) {
                    instance->builder.Draw(_renderer);
                }
            }

            RecordingRenderer _renderer;
            ResourceHandle<ITexture> atlas;
            Kind hero;
            Kind effect;
            Vector<UniquePtr<Instance>> instances;
        };

        struct Counts {
            size_t vertices = 0;
            size_t indices = 0;
            size_t runs = 0;
            size_t geometryCalls = 0;
            size_t batches = 0;
        };

        /// What a frame of @p battle asks of the renderer: the buffers and runs of every builder, the calls without batching and the submissions with it
        Counts CountFrame(Battle& battle) {
            Counts counts;
            for (const UniquePtr<Instance>& instance : battle.instances) {
                counts.vertices += instance->builder.Vertices().size();
                counts.indices += instance->builder.Indices().size();
                counts.runs += instance->builder.Runs().size();
            }
            RecordingRenderer& renderer = battle._renderer;
            renderer.SetBatchingEnabled(false);
            renderer.ClearCalls();
            battle.Draw();
            counts.geometryCalls = static_cast<size_t>(std::count_if(renderer.calls.begin(), renderer.calls.end(), [](const DrawCall& call) { return call.kind == DrawKind::Geometry; }));
            renderer.ClearCalls();
            renderer.TakeRenderCounters();
            renderer.SetBatchingEnabled(true);
            battle.Draw();
            renderer.Flush();
            counts.batches = renderer.TakeRenderCounters().drawCalls;
            renderer.SetBatchingEnabled(false);
            renderer.ClearCalls();
            return counts;
        }

        double MedianMicros(Vector<double>& micros) {
            std::nth_element(micros.begin(), micros.begin() + static_cast<std::ptrdiff_t>(micros.size() / 2), micros.end());
            return micros[micros.size() / 2];
        }

        void PrintCell(uint32_t heroes, uint32_t effects) {
            Battle battle(heroes, effects);
            Vector<double> evaluateMicros;
            Vector<double> buildMicros;
            for (size_t frame = 0; frame < kBenchWarmupFrames + kBenchFrames; ++frame) {
                const auto start = std::chrono::steady_clock::now();
                battle.Evaluate();
                const auto evaluated = std::chrono::steady_clock::now();
                battle.Build();
                const auto built = std::chrono::steady_clock::now();
                if (frame >= kBenchWarmupFrames) {
                    evaluateMicros.push_back(std::chrono::duration<double>(evaluated - start).count() * kMicrosPerSecond);
                    buildMicros.push_back(std::chrono::duration<double>(built - evaluated).count() * kMicrosPerSecond);
                }
            }
            const Counts counts = CountFrame(battle);
            std::printf("SkeletonBatch heroes=%u effects=%u evaluate_us=%.2f build_us=%.2f vertices=%zu indices=%zu runs=%zu batches=%zu\n", heroes, effects, MedianMicros(evaluateMicros),
                        MedianMicros(buildMicros), counts.vertices, counts.indices, counts.runs, counts.batches);
        }

    }  // namespace

    /// The counts of a small battle: they are exact, so a change of the run rule or of the buffers shows here, in `ctest`
    TEST(SkeletonBatchBenchTest, SmokeCountsOfAFewSkeletonsOnOneAtlas) {
        constexpr uint32_t kHeroes = 3;
        constexpr uint32_t kEffects = 2;
        Battle battle(kHeroes, kEffects);
        for (size_t frame = 0; frame < kSmokeFrames; ++frame) {
            battle.Evaluate();
            battle.Build();
        }

        const Counts counts = CountFrame(battle);

        EXPECT_EQ(counts.vertices, kHeroes * kHeroVertices + kEffects * kEffectVertices);
        EXPECT_EQ(counts.indices, kHeroes * kHeroIndices + kEffects * kEffectIndices);
        // One atlas gives one run to a hero and one to an effect, and the renderer joins the heroes and the effects: Alpha, then Add
        EXPECT_EQ(counts.runs, kHeroes + kEffects);
        EXPECT_EQ(counts.geometryCalls, kHeroes + kEffects);
        EXPECT_EQ(counts.batches, 2u);
    }

    /**
     * Run in Release (`macos-release`): `BagiEngineTests --gtest_also_run_disabled_tests --gtest_filter='SkeletonBatchBenchTest.DISABLED_*'`.
     * Prints, per battle, the median over `kBenchFrames` of the animator's cost (`evaluate_us`: `Advance` and `Evaluate` of every skeleton)
     * and of the batch builder's (`build_us`: every `Build`), and the exact counts of a frame. Not measured here: the renderer's submission.
     */
    TEST(SkeletonBatchBenchTest, DISABLED_PrintsTheFrameCost) {
        for (const auto& [heroes, effects] : {Pair<uint32_t, uint32_t>{1, 0}, {10, 0}, {10, 10}, {40, 0}}) {
            PrintCell(heroes, effects);
        }
    }

}  // namespace BECore::Tests
