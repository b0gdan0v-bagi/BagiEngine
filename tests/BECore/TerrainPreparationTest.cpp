// A tile made ready before it goes into the scene: PrepareSubtree() over a node of its own, TerrainComponent::PrepareAttach() and what the attach takes

#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/NodePreparation.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <BECore/TerrainDrawFixture.h>
#include <Common/AllocCheck.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Events/RenderEvents.h>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace TerrainLand;

    namespace {

        // Of the prepared tile, north of the two of the scene
        constexpr float kNorth = -64.0f;

        constexpr float kMinHeight = -3.0f;

        /// The sample @p i of a height map: the heights go up with the column and change from sample to sample
        uint16_t RoughSample(uint32_t i, uint32_t seed) {
            return static_cast<uint16_t>((i % kSide) * 2000 + (i * 37 + seed) % 4001);
        }

        /// The height of the corner at +X and -Z, which the strip of the tile does not reach
        float CornerOf(uint32_t seed, float maxHeight) {
            return kMinHeight + (maxHeight - kMinHeight) * static_cast<float>(RoughSample(kSide - 1, seed)) / kMaxRawHeightSample;
        }

        String MakeRoughHeightMap(uint32_t seed = 0) {
            String bytes;
            for (uint32_t i = 0; i < kSide * kSide; ++i) {
                const uint16_t raw = RoughSample(i, seed);
                bytes.push_back(static_cast<char>(raw & 0xFF));
                bytes.push_back(static_cast<char>(raw >> 8));
            }
            return bytes;
        }

        Span<const std::byte> BytesOf(const IGpuBuffer& buffer) {
            const Vector<std::byte>& bytes = static_cast<const RecordedGpuBuffer&>(buffer).GetBytes();
            return {bytes.data(), bytes.size()};
        }

        bool HasSameBytes(const IGpuBuffer& left, const IGpuBuffer& right) {
            const Span<const std::byte> a = BytesOf(left);
            const Span<const std::byte> b = BytesOf(right);
            return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size()) == 0;
        }

        bool HasSameHeights(const HeightField& left, const HeightField& right) {
            return left.Side() == right.Side() && left.Size() == right.Size() && left.CutDepth() == right.CutDepth() && left.HasBed() == right.HasBed() &&
                   std::memcmp(left.Samples().data(), right.Samples().data(), left.Samples().size_bytes()) == 0;
        }

    }  // namespace

    class TerrainPreparationTest : public TerrainPlayFixture {
    protected:
        void SetUp() override {
            TerrainPlayFixture::SetUp();
            _path = PoolString::Intern(_mount.VirtualPath("rough.r16"));
            Rewrite(0);
            LoadHeightMap();
            ASSERT_TRUE(SettleGround());
        }

        void TearDown() override {
            TerrainPlayFixture::TearDown();
            CoreManager::GetResourceManager().Evict(_path.ToStringView());
        }

        void Rewrite(uint32_t seed) const {
            _folder.Write("rough.r16", MakeRoughHeightMap(seed));
        }

        /// A streamed piece has its height map in the cache before it is asked
        void LoadHeightMap() {
            const ResourceHandle<HeightMapResource> map = CoreManager::GetResourceManager().Load<HeightMapResource>(_path.ToStringView());
            ASSERT_TRUE(map && map->GetState() == ResourceState::Loaded);
        }

        /// A tile north of the others in no scene, on a child of a node that has the place
        IntrusivePtr<SceneNode> MakeTile(StringView heightMap) const {
            XmlDeserializer reader;
            EXPECT_TRUE(reader.LoadFromString(Format(R"(<node name="North"><components><component type="TransformComponent" z="{}"/></components><children><node name="Ground"><components>
  <component type="TerrainComponent" heightMap="{}" minHeight="-3" maxHeight="9" chunkCells="4" lodDistance="20"><size x="64" y="64"/>
    <strips><item width="6" depth="1" shoulder="4"><points><item x="-32" y="2" z="3"/><item x="32" y="4" z="-5"/></points></item></strips>
  </component>
</components></node></children></node>)",
                                                     kNorth, heightMap)));
            IntrusivePtr<SceneNode> node = DeserializeNode(reader, "the prepared tile");
            EXPECT_TRUE(node);
            return node;
        }

        IntrusivePtr<SceneNode> MakeTile() const {
            return MakeTile(_path.ToStringView());
        }

        static TerrainComponent& TileOf(const IntrusivePtr<SceneNode>& node) {
            return Require(Require(FindNodeBelow(Require(node), "Ground")).GetComponent<TerrainComponent>());
        }

        /// One update that asks for the tile
        bool Ask(const IntrusivePtr<SceneNode>& node) {
            CoreManager::GetTime().Advance(1.0 / 60);
            return PrepareSubtree(GetScene(), Require(node));
        }

        bool Prepare(const IntrusivePtr<SceneNode>& node) {
            return WaitUntil([&] {
                RunSlices();
                return Ask(node);
            });
        }

        uint64_t LiveBuffers() const {
            return _device->GetLive().Of(LiveKind::Buffer).count;
        }

        PoolString _path;

    private:
        TestTempFolder _folder{"terrain_preparation"};
        ScopedContentMount _mount{_folder.Root()};
    };

    TEST_F(TerrainPreparationTest, APreparedTileGoesInWithItsGroundAndItsFirstDrawMakesNoMesh) {
        const IntrusivePtr<SceneNode> node = MakeTile();
        const uint32_t before = _device->buffersCreated;
        HoldTasks();
        EXPECT_FALSE(Ask(node));
        EXPECT_FALSE(Ask(node));
        EXPECT_FALSE(TileOf(node).FindHeightsAhead());
        EXPECT_EQ(NextFill().size(), 2 * kChunks) << "the frames go on";
        LetGo();

        ASSERT_TRUE(Prepare(node));
        EXPECT_TRUE(Ask(node)) << "it stays ready";
        const IntrusivePtr<const TerrainHeights> ahead = TileOf(node).FindHeightsAhead();
        ASSERT_TRUE(ahead);
        EXPECT_EQ(_device->buffersCreated, before + 2 * kChunks) << "a vertex and an index buffer a chunk";

        ASSERT_TRUE(GetScene().InsertNode(node));
        EXPECT_EQ(TileOf(node).GetHeights(), ahead) << "the attach made no ground of its own";
        EXPECT_FALSE(AsksForFrame()) << "the levels are those the camera asks";
        ASSERT_EQ(System().GetFilledScene().instances.size(), 3 * kChunks);
        EXPECT_EQ(_device->buffersCreated, before + 2 * kChunks);

        // The same tile, made by its attach and its first draw
        CoreManager::GetControlService().SetManualClock(true);
        const IntrusivePtr<SceneNode> twin = MakeTile();
        ASSERT_TRUE(GetScene().InsertNode(twin));
        EXPECT_TRUE(HasSameHeights(TileOf(twin).GetHeightField(), ahead->GetField()));
        const Vector<MeshInstance>& instances = NextFill();
        ASSERT_EQ(instances.size(), 4 * kChunks);
        for (size_t i = 0; i < kChunks; ++i) {
            const Mesh& prepared = *instances[2 * kChunks + i].mesh;
            const Mesh& made = *instances[3 * kChunks + i].mesh;
            EXPECT_NE(&prepared, &made);
            EXPECT_TRUE(HasSameBytes(prepared.GetVertexBuffer(), made.GetVertexBuffer()) && HasSameBytes(prepared.GetIndexBuffer(), made.GetIndexBuffer())) << "chunk " << i;
        }
    }

    TEST_F(TerrainPreparationTest, AnAttachDoesNotTakeGroundThatIsNoLongerWhatTheTileAsks) {
        const auto attached = [this](auto&& change) {
            const IntrusivePtr<SceneNode> node = MakeTile();
            EXPECT_TRUE(Prepare(node));
            const IntrusivePtr<const TerrainHeights> ahead = TileOf(node).FindHeightsAhead();
            EXPECT_TRUE(ahead);
            change(TileOf(node));
            EXPECT_FALSE(TileOf(node).FindHeightsAhead());
            EXPECT_TRUE(GetScene().InsertNode(node));
            EXPECT_NE(TileOf(node).GetHeights(), ahead);
            EXPECT_EQ(NextFill().size(), 3 * kChunks);
            const float height = TileOf(node).GetHeightField().Sample(kSide - 1, 0);
            GetScene().RemoveNodeLater(Require(node));
            _manager->UpdateAll();
            return height;
        };

        EXPECT_FLOAT_EQ(attached([](TerrainComponent& tile) { tile._maxHeight = 21.0f; }), CornerOf(0, 21.0f));
        EXPECT_FLOAT_EQ(attached([](TerrainComponent& tile) { tile._strips.clear(); }), CornerOf(0, 9.0f));
        EXPECT_FLOAT_EQ(attached([](TerrainComponent& tile) {
                            EXPECT_TRUE(tile.SetHeights(Vector<float>(size_t{kSide} * kSide, 7.0f), kSide).has_value());
                            tile._strips.clear();
                        }),
                        7.0f);
        EXPECT_FLOAT_EQ(attached([this](TerrainComponent& /*tile*/) {
                            Rewrite(1000);
                            ReloadTerrainHeightMaps(_manager->GetScenes(), _path);
                        }),
                        CornerOf(1000, 9.0f));
    }

    TEST_F(TerrainPreparationTest, GeneratedGroundIsPreparedToo) {
        const IntrusivePtr<SceneNode> node = MakeTile({});
        EXPECT_TRUE(Ask(node)) << "no ground, and nothing to wait for";
        ASSERT_TRUE(TileOf(node).SetHeights(Vector<float>(size_t{kSide} * kSide, 2.0f), kSide).has_value());
        const uint32_t before = _device->buffersCreated;

        ASSERT_TRUE(Prepare(node));
        EXPECT_EQ(TileOf(node).FindHeightsAhead(), TileOf(node).GetHeights());
        ASSERT_TRUE(GetScene().InsertNode(node));

        EXPECT_EQ(NextFill().size(), 3 * kChunks);
        EXPECT_EQ(_device->buffersCreated, before + 2 * kChunks);
    }

    TEST_F(TerrainPreparationTest, ATileThatGoesInBeforeItIsReadyDoesTheRestItself) {
        const IntrusivePtr<SceneNode> node = MakeTile();
        HoldTasks();
        EXPECT_FALSE(Ask(node));

        ASSERT_TRUE(GetScene().InsertNode(node));
        EXPECT_FALSE(TileOf(node).GetHeightField().IsEmpty());
        EXPECT_EQ(NextFill().size(), 3 * kChunks);

        const uint32_t buffers = _device->buffersCreated;
        LetGo();
        ASSERT_TRUE(SettleGround());
        EXPECT_EQ(_device->buffersCreated, buffers) << "nothing of the build that was given up";
    }

    TEST_F(TerrainPreparationTest, ATileThatIsGivenUpLetsGoOfWhatWasMadeAtOnceAlsoAfterItsScene) {
        const uint64_t before = LiveBuffers();
        IntrusivePtr<SceneNode> ready = MakeTile();
        ASSERT_TRUE(Prepare(ready));
        ASSERT_GT(LiveBuffers(), before);
        ready.Reset();
        EXPECT_EQ(LiveBuffers(), before) << "no draw and no other preparation had to come";

        HoldTasks();
        IntrusivePtr<SceneNode> onTheWay = MakeTile();
        EXPECT_FALSE(Ask(onTheWay));
        onTheWay.Reset();
        LetGo();

        IntrusivePtr<SceneNode> orphan = MakeTile();
        ASSERT_TRUE(Prepare(orphan));
        _manager.Reset();
        EXPECT_EQ(LiveBuffers(), 0u);
        orphan.Reset();
    }

    TEST_F(TerrainPreparationTest, MoreTilesThanAreMadeAtOnceAllBecomeReady) {
        Vector<IntrusivePtr<SceneNode>> nodes;
        for (size_t i = 0; i < 2 * TerrainSets::kMaxBuilds + 1; ++i) {
            nodes.push_back(MakeTile());
        }
        nodes[1].Reset();
        EXPECT_TRUE(WaitUntil([&] {
            RunSlices();
            CoreManager::GetTime().Advance(1.0 / 60);
            bool prepared = true;
            for (IntrusivePtr<SceneNode>& node : nodes) {
                prepared = (!node || PrepareSubtree(GetScene(), *node)) && prepared;
            }
            nodes[0].Reset();  // given up while it holds a place
            return prepared;
        }));
    }

    TEST_F(TerrainPreparationTest, AResetDeviceAndAnotherRendererTakeTheMeshesAndTheFirstDrawMakesThem) {
        for (const bool isReset : {true, false}) {
            SCOPED_TRACE(isReset);
            const IntrusivePtr<SceneNode> node = MakeTile();
            ASSERT_TRUE(Prepare(node));
            const IntrusivePtr<const TerrainHeights> ahead = TileOf(node).FindHeightsAhead();
            const IntrusivePtr<RecordingGpuDevice> first = _device;
            if (isReset) {
                RenderEvents::DeviceResetEvent::Emit(false);
            } else {
                _renderer = New<RecordingRenderer>();
                _device = New<RecordingGpuDevice>();
                _renderer->SetGpuDevice(_device);
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                NextFill();
            }
            EXPECT_EQ(first->GetLive().Of(LiveKind::Buffer).count, 0u);

            const uint32_t before = _device->buffersCreated;
            ASSERT_TRUE(GetScene().InsertNode(node));
            EXPECT_EQ(TileOf(node).GetHeights(), ahead) << "the heights are of no device";
            EXPECT_EQ(NextFill().size(), 3 * kChunks);
            EXPECT_GE(_device->buffersCreated, before + 2 * kChunks);
            GetScene().RemoveNodeLater(Require(node));
            _manager->UpdateAll();
        }
    }

    TEST_F(TerrainPreparationTest, WithNothingToDrawOnOrThroughTheHeightsAloneArePrepared) {
        const uint32_t before = _device->buffersCreated;
        Node("Eye").SetVisible(false);
        const IntrusivePtr<SceneNode> unseen = MakeTile();
        ASSERT_TRUE(Prepare(unseen));
        EXPECT_TRUE(TileOf(unseen).FindHeightsAhead());

        _renderer->SetGpuDevice({});
        const IntrusivePtr<SceneNode> undrawn = MakeTile();
        ASSERT_TRUE(Prepare(undrawn));
        EXPECT_TRUE(TileOf(undrawn).FindHeightsAhead());

        CoreManager::GetRendererManager().SetRenderer({});
        const IntrusivePtr<SceneNode> headless = MakeTile();
        ASSERT_TRUE(Prepare(headless));
        EXPECT_TRUE(TileOf(headless).FindHeightsAhead());
        EXPECT_EQ(_device->buffersCreated, before);
    }

    TEST_F(TerrainPreparationTest, OnTheManualClockNothingIsMadeAhead) {
        CoreManager::GetControlService().SetManualClock(true);
        const IntrusivePtr<SceneNode> node = MakeTile();

        EXPECT_TRUE(Ask(node));

        CoreManager::GetControlService().SetManualClock(false);
        RunSlices();
        EXPECT_FALSE(TileOf(node).FindHeightsAhead());
    }

    TEST_F(TerrainPreparationTest, AskingForATileOnItsWayAndForAReadyOneAllocatesNothing) {
        const IntrusivePtr<SceneNode> node = MakeTile();
        HoldTasks();
        EXPECT_FALSE(Ask(node));
        ExpectNoAllocations([&] { EXPECT_FALSE(PrepareSubtree(GetScene(), *node)); });
        LetGo();
        ASSERT_TRUE(Prepare(node));
        ExpectNoAllocations([&] { EXPECT_TRUE(PrepareSubtree(GetScene(), *node)); });
    }

}  // namespace BECore::Tests
