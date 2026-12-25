// The models of a streamed piece are on the renderer before the piece shows: images decoded on the pool, one model uploaded a frame

#include <BECore/Model/ModelResource.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <atomic>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        /// The pool's decoder is a plain function, so what it saw and what holds it back are of the program
        struct PoolDecoder {
            static inline std::atomic<uint32_t> calls{0};
            static inline std::atomic<bool> held{false};
            static inline std::atomic<bool> ranOnMainThread{false};
            static inline std::thread::id mainThread;

            static std::expected<PixelBuffer, String> Decode(Span<const uint8_t> /*encoded*/, uint32_t /*maxSide*/) {
                ++calls;
                if (std::this_thread::get_id() == mainThread) {
                    ranOnMainThread = true;
                } else {
                    while (held.load()) {
                        std::this_thread::yield();
                    }
                }
                return PixelBuffer{1, 1, Vector<uint8_t>(4, 255)};
            }
        };

        /// A triangle whose material has a base colour image
        Vector<uint8_t> MakeTexturedGlb() {
            GlbBuilder builder;
            const uint32_t corners = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
            const uint32_t uvs = builder.Accessor<float>("VEC2", {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f});
            constexpr Array<uint8_t, 8> kPngSignature = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
            const uint32_t image = builder.View(kPngSignature.data(), kPngSignature.size());
            return builder.Build(Format(R"("images":[{{"bufferView":{},"mimeType":"image/png"}}],"textures":[{{"source":0}}],)"
                                        R"("materials":[{{"pbrMetallicRoughness":{{"baseColorTexture":{{"index":0}}}}}}],)"
                                        R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{},"TEXCOORD_0":{}}},"material":0}}]}}],"nodes":[{{"mesh":0}}])",
                                        image, corners, uvs));
        }

        class WorldStreamingModelTest : public WorldStreamingFixture {
        protected:
            void SetUp() override {
#if BE_SINGLE_THREAD
                GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
                WorldStreamingFixture::SetUp();
                CoreManager::GetResourceManager().ClearCache();
                PoolDecoder::calls = 0;
                PoolDecoder::held = false;
                PoolDecoder::ranOnMainThread = false;
                PoolDecoder::mainThread = std::this_thread::get_id();

                _previous = CoreManager::GetRenderer();
                _renderer = New<RecordingRenderer>();
                _renderer->SetImageDecoder([this](Span<const uint8_t> /*encoded*/, uint32_t /*maxSide*/) -> std::expected<PixelBuffer, String> {
                    ++_mainDecodes;
                    return PixelBuffer{1, 1, Vector<uint8_t>(4, 255)};
                });
                _renderer->SetPoolImageDecoder(&PoolDecoder::Decode);
                CoreManager::GetRendererManager().SetRenderer(_renderer);

                const Vector<uint8_t> glb = MakeTexturedGlb();
                for (const StringView name : {StringView("a"), StringView("b")}) {
                    WriteBytes(_dir / Format("{}.glb", name), glb);
                }
                constexpr StringView kRenderer = R"(<component type="ModelRendererComponent" model="world_streaming/{}.glb"/>)";
                WritePiece("world_a", Format(R"(<component type="TransformComponent"/>{})", Format(kRenderer, "a")));
                // Two models: the second is on a child, which goes into the scene after the piece's node
                WriteFile(_dir / "nodes/world_two.xml", Format(R"(<node contentVersion="{}" name="Cell"><components><component type="TransformComponent"/>{}</components>)"
                                                               R"(<children><node name="Part"><components>{}</components></node></children></node>)",
                                                               kContentVersion, Format(kRenderer, "a"), Format(kRenderer, "b")));
            }

            void TearDown() override {
                if (IsSkipped()) {
                    return;
                }
                PoolDecoder::held = false;
                WorldStreamingFixture::TearDown();
                CoreManager::GetRendererManager().SetRenderer(_previous);
                CoreManager::GetResourceManager().ClearCache();
            }

            void GiveADevice() {
                _renderer->SetGpuDevice(New<RecordingGpuDevice>());
            }

            /// The world with a camera beside it, so that a draw makes what it shows
            void LoadSeenWorld() {
                LoadWorld(0.0f, R"(<node name="Eye"><components><component type="TransformComponent" z="10"/><component type="Camera3DComponent"/></components></node>)");
            }

            void Fill() {
                const Scene* const scene = Node("World").TryGetScene();
                SceneSpatialSystem* const spatial = scene != nullptr ? scene->FindSystem<SceneSpatialSystem>() : nullptr;
                ASSERT_NE(spatial, nullptr);
                spatial->Fill(*_renderer);
            }

            static IntrusivePtr<IResource> Cached(StringView path) {
                return CoreManager::GetResourceManager().GetCache().Get(PoolString::Intern(path));
            }

            IntrusivePtr<RecordingRenderer> _renderer;
            IntrusivePtr<IRenderer> _previous;
            uint32_t _mainDecodes = 0;
        };

    }  // namespace

    TEST_F(WorldStreamingModelTest, APieceWaitsForItsImagesWhichThePoolDecodesAndItsFirstDrawDecodesNone) {
        GiveADevice();
        LoadSeenWorld();
        PoolDecoder::held = true;
        Add(0.0, "nodes/world_a");

        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return PoolDecoder::calls > 0;
        }));
        Frame();
        EXPECT_EQ(Pieces(), "") << "the decode is held, and the frame did not wait for it";
        EXPECT_EQ(World().GetPendingCount(), 1);

        PoolDecoder::held = false;
        Settle();
        ASSERT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(_renderer->texturesCreated, 1u) << "uploaded before the first draw";

        Fill();
        Frame();
        Fill();

        EXPECT_EQ(_renderer->texturesCreated, 1u) << "the draw took the prepared model";
        EXPECT_EQ(PoolDecoder::calls, 1u);
        EXPECT_FALSE(PoolDecoder::ranOnMainThread);
        EXPECT_EQ(_mainDecodes, 0u);
        EXPECT_EQ(_loadsInScene, 0u);
    }

    TEST_F(WorldStreamingModelTest, OneModelIsUploadedAFrameAndAPieceShowsWithAllOfThem) {
        GiveADevice();
        LoadSeenWorld();
        Add(0.0, "nodes/world_two");

        uint32_t uploaded = 0;
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            EXPECT_LE(_renderer->texturesCreated - uploaded, 1u);
            uploaded = _renderer->texturesCreated;
            // A draw between them must keep a model that no component shows yet
            Fill();
            return World().IsSettled();
        }));

        ASSERT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(_renderer->texturesCreated, 2u);
        EXPECT_EQ(_mainDecodes, 0u);
    }

    // No draw between the drop and the check: what was prepared goes at once, as a minimized window draws nothing
    TEST_F(WorldStreamingModelTest, APieceDroppedWhileItsImagesDecodeReleasesItsModelsBeforeTheDecodeEnds) {
        GiveADevice();
        LoadSeenWorld();
        PoolDecoder::held = true;
        Add(0.0, "nodes/world_two");
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return PoolDecoder::calls > 0;
        }));
        ASSERT_TRUE(Cached("world_streaming/a.glb") && Cached("world_streaming/b.glb"));

        MoveFocus(-50.0f);
        Frame();
        Frame();

        EXPECT_FALSE(Cached("world_streaming/a.glb"));
        EXPECT_FALSE(Cached("world_streaming/b.glb"));
        PoolDecoder::held = false;
        Settle();
        Fill();
        EXPECT_EQ(Pieces(), "");
        EXPECT_EQ(_renderer->texturesCreated, 0u);
    }

    TEST_F(WorldStreamingModelTest, APieceDroppedAfterAModelWasUploadedReleasesIt) {
        GiveADevice();
        LoadSeenWorld();
        Add(0.0, "nodes/world_two");
        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return _renderer->texturesCreated == 1;
        })) << "one model is up and the other is not";

        MoveFocus(-50.0f);
        Frame();
        Frame();

        EXPECT_FALSE(Cached("world_streaming/a.glb"));
        EXPECT_FALSE(Cached("world_streaming/b.glb"));
    }

    TEST_F(WorldStreamingModelTest, LoadNowAndARendererWithout3DShowAPieceWithoutADecodeAhead) {
        LoadSeenWorld();
        Add(0.0, "nodes/world_a");
        Settle();
        EXPECT_EQ(Pieces(), "Cell 0") << "a renderer with no GPU device";

        GiveADevice();
        Add(8.0, "nodes/world_two");
        World().LoadNow();

        EXPECT_EQ(Pieces(), "Cell 0, Cell 1");
        EXPECT_EQ(PoolDecoder::calls, 0u);
    }

}  // namespace BECore::Tests
