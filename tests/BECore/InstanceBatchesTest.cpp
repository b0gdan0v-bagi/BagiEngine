#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <Common/AllocCheck.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cstring>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr Color kOpaque{255, 255, 255, 255};
        constexpr Color kTranslucent{255, 255, 255, 254};

        /// Two meshes, two textures and a list of instances whose model says its place in the list
        class InstanceBatchesTest : public ::testing::Test {
        protected:
            InstanceBatchesTest() : _device(New<RecordingGpuDevice>()), _cube(Mesh::Create(*_device, MakeUnitCube())), _other(Mesh::Create(*_device, MakeUnitCube())) {
                const Array<uint8_t, 4> pixel = {1, 2, 3, 4};
                _wood = _renderer.CreateTexture(pixel.data(), 1, 1);
                _stone = _renderer.CreateTexture(pixel.data(), 1, 1);
            }

            void Add(const IntrusivePtr<Mesh>& mesh, const IntrusivePtr<ITexture>& texture = {}, Color tint = kOpaque) {
                const float place = static_cast<float>(_list.size());
                _list.push_back(MeshInstance{mesh.Get(), Material{texture, tint}, Mat4::Translation(Vec3{place, 0.0f, 0.0f})});
            }

            bool Build() {
                return _batches.Build({_list.data(), _list.size()});
            }

            /// The places in the list of the instances, in draw order
            Vector<int> Order() const {
                Vector<int> places;
                for (const InstanceData& data : _batches.Instances()) {
                    places.push_back(static_cast<int>((data.model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).x));
                }
                return places;
            }

            /// A one-joint mesh, so that its instances carry a pose
            IntrusivePtr<Mesh> MakeSkinnedMesh() {
                const Array<SkinnedVertex3D, 3> vertices{SkinnedVertex3D{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}},
                                                         SkinnedVertex3D{{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}},
                                                         SkinnedVertex3D{{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {0, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}}};
                const Array<uint32_t, 3> indices{0, 1, 2};
                return Mesh::CreateSkinned(*_device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
            }

            /// What the build wrote, equal to that of @p other, bit by bit for the data
            static void ExpectSameBuild(const InstanceBatches& actual, const InstanceBatches& other) {
                ASSERT_EQ(actual.Instances().size(), other.Instances().size());
                EXPECT_EQ(std::memcmp(actual.Instances().data(), other.Instances().data(), actual.Instances().size() * sizeof(InstanceData)), 0);
                ExpectDraws(actual.LitDraws(), Vector<InstanceBatch>(other.LitDraws().begin(), other.LitDraws().end()));
                ExpectDraws(actual.ShadowDraws(), Vector<InstanceBatch>(other.ShadowDraws().begin(), other.ShadowDraws().end()));
                ASSERT_EQ(actual.Joints().size(), other.Joints().size());
                for (size_t i = 0; i < actual.Joints().size(); ++i) {
                    EXPECT_EQ(actual.Joints()[i], other.Joints()[i]);
                }
            }

            static void ExpectDraws(Span<const InstanceBatch> actual, const Vector<InstanceBatch>& expected) {
                ASSERT_EQ(actual.size(), expected.size());
                for (size_t i = 0; i < expected.size(); ++i) {
                    SCOPED_TRACE(i);
                    EXPECT_EQ(actual[i].mesh, expected[i].mesh);
                    EXPECT_EQ(actual[i].texture, expected[i].texture);
                    EXPECT_EQ(actual[i].firstInstance, expected[i].firstInstance);
                    EXPECT_EQ(actual[i].instanceCount, expected[i].instanceCount);
                    EXPECT_EQ(actual[i].normalMap, expected[i].normalMap);
                    EXPECT_EQ(actual[i].surface, expected[i].surface);
                    EXPECT_EQ(actual[i].cull, expected[i].cull);
                    EXPECT_EQ(actual[i].cutout, expected[i].cutout);
                    EXPECT_TRUE(actual[i].wraps == expected[i].wraps);
                }
            }

            RecordingRenderer _renderer;
            IntrusivePtr<RecordingGpuDevice> _device;
            IntrusivePtr<Mesh> _cube;
            IntrusivePtr<Mesh> _other;
            IntrusivePtr<ITexture> _wood;
            IntrusivePtr<ITexture> _stone;
            Vector<MeshInstance> _list;
            InstanceBatches _batches;
        };

    }  // namespace

    TEST_F(InstanceBatchesTest, OpaqueInstancesAreGatheredByMeshAndTextureInTheOrderTheyAppear) {
        Add(_other, _stone);
        Add(_cube, _wood);
        Add(_other, _wood);
        Add(_cube, _wood);
        Add({}, _wood);  // no mesh
        Add(_other, _stone);
        Build();

        EXPECT_EQ(Order(), (Vector<int>{0, 5, 2, 1, 3}));
        ExpectDraws(_batches.LitDraws(), {{_other.Get(), _stone.Get(), 0, 2}, {_other.Get(), _wood.Get(), 2, 1}, {_cube.Get(), _wood.Get(), 3, 2}});
        ExpectDraws(_batches.ShadowDraws(), {{_other.Get(), nullptr, 0, 3}, {_cube.Get(), nullptr, 3, 2}});
    }

    TEST_F(InstanceBatchesTest, TheAddressesOfTheMeshesDoNotDecideTheOrder) {
        // One of the two lists starts with the mesh at the higher address
        for (const bool cubeFirst : {true, false}) {
            SCOPED_TRACE(cubeFirst);
            const IntrusivePtr<Mesh>& first = cubeFirst ? _cube : _other;
            const IntrusivePtr<Mesh>& second = cubeFirst ? _other : _cube;
            _list.clear();
            Add(first);
            Add(second);
            Add(first);
            Build();
            EXPECT_EQ(Order(), (Vector<int>{0, 2, 1}));
        }
    }

    TEST_F(InstanceBatchesTest, TranslucentInstancesComeLastInListOrderAndShareADrawOnlyAsNeighbours) {
        Add(_cube, {}, kTranslucent);
        Add(_other);
        Add(_cube);
        Add(_cube, {}, kTranslucent);
        Add(_other, {}, kTranslucent);
        Add(_cube, {}, kTranslucent);
        Build();

        EXPECT_EQ(Order(), (Vector<int>{1, 2, 0, 3, 4, 5}));
        ExpectDraws(_batches.LitDraws(), {{_other.Get(), nullptr, 0, 1}, {_cube.Get(), nullptr, 1, 3}, {_other.Get(), nullptr, 4, 1}, {_cube.Get(), nullptr, 5, 1}});
    }

    TEST_F(InstanceBatchesTest, TintAndRectBelongToTheInstanceAndSplitNothing) {
        Add(_cube, _wood, Color{255, 0, 0, 255});
        Add(_cube, _wood, Color{0, 255, 0, 255});
        _list[1].material.uvRect = Rect{0.5f, 0.25f, 0.125f, 0.0625f};
        Build();

        ASSERT_EQ(_batches.LitDraws().size(), 1u);
        const InstanceData& first = _batches.Instances()[0];
        const InstanceData& second = _batches.Instances()[1];
        EXPECT_EQ(first.tint, Vec4(1.0f, 0.0f, 0.0f, 1.0f));
        EXPECT_EQ(first.uvRect, Vec4(0.0f, 0.0f, 1.0f, 1.0f));
        EXPECT_EQ(second.tint, Vec4(0.0f, 1.0f, 0.0f, 1.0f));
        EXPECT_EQ(second.uvRect, Vec4(0.5f, 0.25f, 0.125f, 0.0625f));
    }

    TEST_F(InstanceBatchesTest, AMovedOrRetintedInstanceKeepsTheOrderAndShowsItsNewData) {
        Add(_cube, _wood);
        Add(_other, _wood);
        Add(_cube, _wood);
        EXPECT_TRUE(Build());
        EXPECT_FALSE(Build());

        _list[2].model = Mat4::Translation(Vec3{2.0f, 7.0f, 0.0f});
        _list[1].material.tint = Color{0, 0, 255, 255};
        _list[0].material.uvRect = Rect{0.5f, 0.0f, 0.5f, 1.0f};
        EXPECT_FALSE(Build());

        EXPECT_EQ(Order(), (Vector<int>{0, 2, 1}));
        EXPECT_EQ((_batches.Instances()[1].model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).y, 7.0f);
        EXPECT_EQ(_batches.Instances()[2].tint, Vec4(0.0f, 0.0f, 1.0f, 1.0f));
        EXPECT_EQ(_batches.Instances()[0].uvRect, Vec4(0.5f, 0.0f, 0.5f, 1.0f));
    }

    TEST_F(InstanceBatchesTest, AChangeOfMeshTextureOpacityOrLengthRegroups) {
        Add(_cube);
        Add(_cube);
        Add(_cube);
        Build();

        _list[1].mesh = _other.Get();
        EXPECT_TRUE(Build());
        EXPECT_EQ(Order(), (Vector<int>{0, 2, 1}));

        _list[1].mesh = _cube.Get();
        _list[0].material.texture = _wood;
        EXPECT_TRUE(Build());
        ExpectDraws(_batches.LitDraws(), {{_cube.Get(), _wood.Get(), 0, 1}, {_cube.Get(), nullptr, 1, 2}});

        _list[0].material.tint = kTranslucent;
        EXPECT_TRUE(Build());
        EXPECT_EQ(Order(), (Vector<int>{1, 2, 0}));

        _list[1].mesh = nullptr;
        EXPECT_TRUE(Build());
        EXPECT_EQ(Order(), (Vector<int>{2, 0}));

        _list.pop_back();
        EXPECT_TRUE(Build());
        EXPECT_EQ(Order(), (Vector<int>{0}));

        _list.clear();
        EXPECT_TRUE(Build());
        EXPECT_TRUE(_batches.Instances().empty());
        EXPECT_TRUE(_batches.LitDraws().empty());
        EXPECT_TRUE(_batches.ShadowDraws().empty());
    }

    TEST_F(InstanceBatchesTest, SurfaceMaterialsSplitTheLitDrawsAndOnlyTheCullModeSplitsTheShadowDraws) {
        Add(_cube, _wood);
        Add(_cube, _wood);
        _list[1].material.doubleSided = true;
        Add(_cube, _wood);
        _list[2].material.normalMap = _stone;
        Add(_cube, _wood);
        Add(_cube, _wood);
        _list[4].material.doubleSided = true;
        Add(_cube, _wood, kTranslucent);  // a cutout is opaque whatever its tint
        _list[5].material.alphaCutoff = 0.5f;
        Add(_cube, _wood, kTranslucent);
        _list[6].material.normalMap = _stone;
        Build();

        EXPECT_EQ(Order(), (Vector<int>{0, 3, 2, 5, 1, 4, 6}));
        Mesh* cube = _cube.Get();
        ITexture* wood = _wood.Get();
        ITexture* stone = _stone.Get();
        InstanceBatch leaf{cube, wood, 3, 1, nullptr, true};
        leaf.cutout = true;
        ExpectDraws(_batches.LitDraws(), {{cube, wood, 0, 2}, {cube, wood, 2, 1, stone, true}, leaf, {cube, wood, 4, 2, nullptr, true, CullMode::None}, {cube, wood, 6, 1, stone, true}});
        leaf.surface = false;  // a shadow draw says only what its pass binds
        ExpectDraws(_batches.ShadowDraws(), {{cube, nullptr, 0, 3}, leaf, {cube, nullptr, 4, 2, nullptr, false, CullMode::None}, {cube, nullptr, 6, 1}});
    }

    TEST_F(InstanceBatchesTest, OneMeshCulledBackAndFrontIsTwoShadowDraws) {
        MaterialAsset asset;
        asset.cull = CullMode::Front;
        const IntrusivePtr<MaterialResource> inside = MaterialResource::Create("inside.material.xml"_intern, asset);
        Add(_cube);
        Add(_cube);
        inside->Apply(_list[1].material);
        Add(_cube);
        Build();

        const Span<const InstanceBatch> shadows = _batches.ShadowDraws();
        ASSERT_EQ(shadows.size(), 2u);
        EXPECT_EQ(shadows[0].cull, CullMode::Back);
        EXPECT_EQ(shadows[0].instanceCount, 2u);
        EXPECT_EQ(shadows[1].cull, CullMode::Front);
        EXPECT_EQ(shadows[1].instanceCount, 1u);
    }

    TEST_F(InstanceBatchesTest, CutOutInstancesCastInADrawPerTextureBehindTheSolidOnes) {
        for (const IntrusivePtr<ITexture>& texture : {_wood, _wood, _stone, _stone, _wood}) {
            Add(_cube, texture);
        }
        _list[1].material.alphaCutoff = 0.5f;
        _list[3].material.alphaCutoff = 0.5f;
        _list[4].material.alphaCutoff = 0.5f;
        Build();

        EXPECT_EQ(Order(), (Vector<int>{0, 2, 1, 4, 3}));
        ASSERT_EQ(_batches.ShadowDraws().size(), 3u);
        EXPECT_EQ(_batches.ShadowDraws()[0].instanceCount, 2u);
        EXPECT_EQ(_batches.ShadowDraws()[0].texture, nullptr);
        EXPECT_EQ(_batches.ShadowDraws()[1].texture, _wood.Get());
        EXPECT_EQ(_batches.ShadowDraws()[1].instanceCount, 2u);
        EXPECT_EQ(_batches.ShadowDraws()[2].texture, _stone.Get());

        // The cutoff decides the order, so taking it away makes it again
        _list[1].material.alphaCutoff = 0.0f;
        EXPECT_TRUE(Build());
    }

    TEST_F(InstanceBatchesTest, WrapsSplitTheDrawsAndOnlyThatOfTheBaseColourOfACutoutGoesIntoTheShadow) {
        for (int i = 0; i < 4; ++i) {
            Add(_cube, _wood);
        }
        const TextureWrapping repeat{TextureWrap::Repeat, TextureWrap::Clamp};
        _list[1].material.wraps.baseColor = repeat;
        _list[3].material.wraps.baseColor = repeat;
        Build();

        EXPECT_EQ(Order(), (Vector<int>{0, 2, 1, 3}));
        ASSERT_EQ(_batches.LitDraws().size(), 2u);
        EXPECT_EQ(_batches.LitDraws()[1].wraps.baseColor, repeat);
        // A solid caster samples nothing, so they stay one draw
        ASSERT_EQ(_batches.ShadowDraws().size(), 1u);
        EXPECT_TRUE(_batches.ShadowDraws()[0].wraps == SurfaceWraps{});

        for (MeshInstance& instance : _list) {
            instance.material.alphaCutoff = 0.5f;
            instance.material.wraps = {};
        }
        _list[1].material.wraps.normal = repeat;
        _list[2].material.wraps.baseColor = repeat;
        _list[3].material.wraps.baseColor = repeat;
        EXPECT_TRUE(Build());

        ASSERT_EQ(_batches.LitDraws().size(), 3u);
        ASSERT_EQ(_batches.ShadowDraws().size(), 2u);
        EXPECT_EQ(_batches.ShadowDraws()[0].instanceCount, 2u);
        EXPECT_TRUE(_batches.ShadowDraws()[0].wraps == SurfaceWraps{});
        EXPECT_EQ(_batches.ShadowDraws()[1].wraps.baseColor, repeat);
    }

    TEST_F(InstanceBatchesTest, ATranslucencyMakesASurfaceInstanceAndTravelsCutToItsRange) {
        for (const float translucency : {0.0f, 0.25f, 3.0f, -1.0f, std::numeric_limits<float>::quiet_NaN()}) {
            Add(_cube, _wood);
            _list.back().material.translucency = translucency;
        }
        Build();

        Vector<float> travelled;
        Vector<bool> surfaces;
        for (const InstanceBatch& draw : _batches.LitDraws()) {
            for (uint32_t i = 0; i < draw.instanceCount; ++i) {
                travelled.push_back(_batches.Instances()[draw.firstInstance + i].emissive.w);
                surfaces.push_back(draw.surface);
            }
        }
        // The plain ones first, as the first of them is, then the surfaces
        EXPECT_EQ(Order(), (Vector<int>{0, 3, 4, 1, 2}));
        EXPECT_EQ(travelled, (Vector<float>{0.0f, 0.0f, 0.0f, 0.25f, 1.0f}));
        EXPECT_EQ(surfaces, (Vector<bool>{false, false, false, true, true}));
    }

    TEST_F(InstanceBatchesTest, ASkinnedCutoutCastsSolid) {
        const IntrusivePtr<Mesh> skinned = MakeSkinnedMesh();
        const Mat4 pose = Mat4::Identity();
        _list.push_back(MeshInstance{skinned.Get(), Material{.texture = _wood, .alphaCutoff = 0.5f}, Mat4::Identity(), {&pose, 1}});
        Build();

        ASSERT_EQ(_batches.ShadowDraws().size(), 1u);
        EXPECT_FALSE(_batches.ShadowDraws()[0].cutout);
        EXPECT_EQ(_batches.ShadowDraws()[0].texture, nullptr);
    }

    TEST_F(InstanceBatchesTest, ParamsSayTheNormalScaleAndTheCutoffAndTheirValuesRegroupNothing) {
        Add(_cube);
        Add(_cube);
        Add(_cube);
        _list[0].material.normalScale = 0.5f;  // without a normal map
        _list[1].material.normalMap = _stone;
        _list[1].material.normalScale = 0.5f;
        _list[2].material.alphaCutoff = 0.25f;
        Build();
        ASSERT_EQ(Order(), (Vector<int>{0, 1, 2}));
        EXPECT_EQ(_batches.Instances()[0].params, Vec4{});
        EXPECT_EQ(_batches.Instances()[1].params, Vec4(0.0f, 0.5f, 0.0f, 0.0f));
        EXPECT_EQ(_batches.Instances()[2].params, Vec4(0.0f, 0.0f, 0.25f, 0.0f));

        _list[1].material.normalScale = 2.0f;
        _list[2].material.alphaCutoff = 0.75f;
        EXPECT_FALSE(Build());
        EXPECT_EQ(_batches.Instances()[1].params.y, 2.0f);
        EXPECT_EQ(_batches.Instances()[2].params.z, 0.75f);

        _list[2].material.alphaCutoff = 0.0f;
        EXPECT_TRUE(Build());
        _list[1].material.normalMap = {};
        EXPECT_TRUE(Build());
        _list[0].material.doubleSided = true;
        EXPECT_TRUE(Build());
    }

    TEST_F(InstanceBatchesTest, TheSurfaceFactorsOfTheMaterialGoIntoTheInstanceAndRegroupNothing) {
        Add(_cube);
        Add(_cube);
        _list[1].material.metallic = 0.75f;
        _list[1].material.roughness = 0.25f;
        _list[1].material.emissive = Vec3{2.0f, 0.5f, 0.0f};
        Build();
        ASSERT_EQ(Order(), (Vector<int>{0, 1}));
        ASSERT_EQ(_batches.LitDraws().size(), 1u);
        // A plain material is a matte surface that emits nothing
        EXPECT_EQ(_batches.Instances()[0].pbr, Vec4(0.0f, 1.0f, 1.0f, 0.0f));
        EXPECT_EQ(_batches.Instances()[0].emissive, Vec4{});
        EXPECT_EQ(_batches.Instances()[1].pbr, Vec4(0.75f, 0.25f, 1.0f, 0.0f));
        EXPECT_EQ(_batches.Instances()[1].emissive, Vec4(2.0f, 0.5f, 0.0f, 0.0f));

        _list[0].material.roughness = 0.5f;
        EXPECT_FALSE(Build());
        EXPECT_EQ(_batches.Instances()[0].pbr.y, 0.5f);
    }

    TEST_F(InstanceBatchesTest, AMapMakesASurfaceInstanceAndEachDifferentSetOfMapsIsADraw) {
        Add(_cube, _wood);
        Add(_cube, _wood);
        Add(_cube, _wood);
        Add(_cube, _wood);
        Add(_cube, _wood);
        _list[1].material.metallicRoughnessMap = _stone;
        _list[2].material.occlusionMap = _stone;
        _list[3].material.emissiveMap = _stone;
        _list[4].material.metallicRoughnessMap = _stone;
        Build();

        // Plain first, then by map: equal maps are one draw, wherever the instances stood
        ASSERT_EQ(_batches.LitDraws().size(), 4u);
        EXPECT_FALSE(_batches.LitDraws()[0].surface);
        size_t withRoughness = 0;
        for (const InstanceBatch& draw : _batches.LitDraws().subspan(1)) {
            EXPECT_TRUE(draw.surface);
            if (draw.metallicRoughnessMap != nullptr) {
                ++withRoughness;
                EXPECT_EQ(draw.instanceCount, 2u);
            }
        }
        EXPECT_EQ(withRoughness, 1u);
        // The shadow pass binds none of them
        ASSERT_EQ(_batches.ShadowDraws().size(), 1u);
        EXPECT_EQ(_batches.ShadowDraws()[0].instanceCount, 5u);
        EXPECT_EQ(_batches.ShadowDraws()[0].metallicRoughnessMap, nullptr);
        EXPECT_EQ(_batches.ShadowDraws()[0].occlusionMap, nullptr);
        EXPECT_EQ(_batches.ShadowDraws()[0].emissiveMap, nullptr);
    }

    TEST_F(InstanceBatchesTest, TheOcclusionStrengthGoesIntoTheInstanceAndRegroupsNothing) {
        Add(_cube);
        Add(_cube);
        _list[0].material.occlusionMap = _stone;
        _list[1].material.occlusionMap = _stone;
        _list[1].material.occlusionStrength = 0.25f;
        Build();
        ASSERT_EQ(Order(), (Vector<int>{0, 1}));
        ASSERT_EQ(_batches.LitDraws().size(), 1u);
        EXPECT_EQ(_batches.Instances()[0].pbr.z, 1.0f);
        EXPECT_EQ(_batches.Instances()[1].pbr.z, 0.25f);

        _list[0].material.occlusionStrength = 0.5f;
        EXPECT_FALSE(Build());
        EXPECT_EQ(_batches.Instances()[0].pbr.z, 0.5f);
    }

    TEST_F(InstanceBatchesTest, TheLightsOfAnInstanceFollowItIntoBothPasses) {
        Add(_cube, _wood);
        Add(_other, _wood);
        Add(_cube, _wood);
        // The shadow pass draws another set, so its instances are written apart
        const Array<uint8_t, 3> visibility{kDrawnInPicture, kDrawnInPicture | kDrawnInShadowMap, kDrawnInPicture | kDrawnInShadowMap};
        Vector<ObjectLights> lights;
        for (uint32_t i = 0; i < _list.size(); ++i) {
            const uint8_t index = static_cast<uint8_t>(i + 1);
            lights.push_back(PackObjectLights({&index, 1}));
        }
        _batches.Build({_list.data(), _list.size()}, {visibility.data(), visibility.size()}, {lights.data(), lights.size()});

        const Span<const InstanceData> data = _batches.Instances();
        ASSERT_EQ(data.size(), 5u);
        for (size_t i = 0; i < data.size(); ++i) {
            SCOPED_TRACE(i);
            const uint32_t place = static_cast<uint32_t>((data[i].model * Vec4{0.0f, 0.0f, 0.0f, 1.0f}).x);
            EXPECT_EQ(data[i].params.w, 1.0f);
            EXPECT_EQ(UnpackLightIndex(data[i].lights, 0), place + 1);
        }

        Build();
        for (const InstanceData& instance : _batches.Instances()) {
            EXPECT_EQ(instance.params.w, 0.0f);
            EXPECT_EQ(instance.lights, Vec4{});
        }
    }

    TEST_F(InstanceBatchesTest, SaysWhereTheInstancesThatKeepTheListOrderAreAndWhichTheyAre) {
        Add(_cube, _wood);
        Add(_cube, _wood, kTranslucent);
        Add(_cube, _wood);
        Add(_cube, _wood, kTranslucent);
        Build();
        // One draw of all four: the translucent ones are no batch of their own
        ASSERT_EQ(_batches.LitDraws().size(), 1u);
        EXPECT_EQ(_batches.TranslucentBegin(), 2u);
        ASSERT_EQ(_batches.TranslucentInstances().size(), 2u);
        EXPECT_EQ(_batches.TranslucentInstances()[0], 1u);
        EXPECT_EQ(_batches.TranslucentInstances()[1], 3u);

        // One culled from the picture, and drawn in the shadow map alone, whose data follows the picture's
        const Array<uint8_t, 4> visibility{kDrawnInPicture | kDrawnInShadowMap, kDrawnInShadowMap, kDrawnInPicture, kDrawnInPicture};
        _batches.Build({_list.data(), _list.size()}, {visibility.data(), visibility.size()});
        EXPECT_EQ(_batches.TranslucentBegin(), 2u);
        ASSERT_EQ(_batches.TranslucentInstances().size(), 1u);
        EXPECT_EQ(_batches.TranslucentInstances()[0], 3u);
    }

    TEST_F(InstanceBatchesTest, ASteadyBuildAllocatesNothing) {
        for (int i = 0; i < 32; ++i) {
            Add(i % 2 == 0 ? _cube : _other, i % 3 == 0 ? _wood : _stone, i % 5 == 0 ? kTranslucent : kOpaque);
            _list.back().material.doubleSided = i % 7 == 0;
        }
        Build();

        ExpectNoAllocations([this] {
            _list[3].model = Mat4::Identity();
            Build();
            Build();
        });
    }

    TEST_F(InstanceBatchesTest, AViewThatMovesKeepsTheOrderAndAllocatesNothing) {
        for (int i = 0; i < 32; ++i) {
            Add(i % 2 == 0 ? _cube : _other, i % 3 == 0 ? _wood : _stone, i % 5 == 0 ? kTranslucent : kOpaque);
        }
        Vector<uint8_t> visibility(_list.size(), 0);
        const auto build = [this, &visibility] { return _batches.Build({_list.data(), _list.size()}, {visibility.data(), visibility.size()}); };
        build();

        ExpectNoAllocations([&] {
            // Every instance in both passes, each pass a set of its own, which is the most there is to write, then a narrower one
            for (size_t i = 0; i < visibility.size(); ++i) {
                visibility[i] = kDrawnInPicture | kDrawnInShadowMap;
            }
            visibility[0] = kDrawnInPicture;
            EXPECT_FALSE(build());
            for (size_t i = 0; i < visibility.size(); ++i) {
                visibility[i] = i % 2 == 0 ? kDrawnInPicture : kDrawnInShadowMap;
            }
            EXPECT_FALSE(build());
        });
        EXPECT_EQ(_batches.Instances().size(), _list.size());
    }

    TEST_F(InstanceBatchesTest, AnEmptyVisibilityBuildsWhatEveryInstanceInBothPassesDoes) {
        const IntrusivePtr<Mesh> skinned = MakeSkinnedMesh();
        ASSERT_TRUE(skinned);
        const Array<Mat4, 1> poseA{Mat4::Translation(Vec3{0.0f, 5.0f, 0.0f})};
        const Array<Mat4, 1> poseB{Mat4::Translation(Vec3{0.0f, 7.0f, 0.0f})};
        for (int i = 0; i < 24; ++i) {
            Add(i % 2 == 0 ? _cube : _other, i % 3 == 0 ? _wood : _stone, i % 5 == 0 ? kTranslucent : kOpaque);
            _list.back().material.doubleSided = i % 7 == 0;
        }
        Add({});
        Add(skinned, _wood);
        _list.back().joints = {poseA.data(), poseA.size()};
        Add(skinned, _wood);
        _list.back().joints = {poseB.data(), poseB.size()};
        Add(skinned, _wood, kTranslucent);
        _list.back().joints = {poseA.data(), poseA.size()};

        const Vector<uint8_t> everywhere(_list.size(), kDrawnInPicture | kDrawnInShadowMap);
        InstanceBatches filtered;
        filtered.Build({_list.data(), _list.size()}, {everywhere.data(), everywhere.size()});
        Build();
        ExpectSameBuild(_batches, filtered);
        EXPECT_EQ(_batches.Joints().size(), 3u);

        // The second build of each, which reuses the order
        _list[2].model = Mat4::Identity();
        filtered.Build({_list.data(), _list.size()}, {everywhere.data(), everywhere.size()});
        Build();
        ExpectSameBuild(_batches, filtered);
    }

    TEST_F(InstanceBatchesTest, AListThatGainsAndLosesASkinnedInstanceFindsItsJointsEveryTime) {
        const IntrusivePtr<Mesh> skinned = MakeSkinnedMesh();
        ASSERT_TRUE(skinned);
        const Array<Mat4, 1> pose{Mat4::Translation(Vec3{0.0f, 3.0f, 0.0f})};
        Add(_cube, _wood);
        Add(_other, _wood);
        Build();
        EXPECT_TRUE(_batches.Joints().empty());

        Add(skinned, _wood);
        _list.back().joints = {pose.data(), pose.size()};
        EXPECT_TRUE(Build());
        ASSERT_EQ(_batches.Joints().size(), 1u);
        EXPECT_EQ(_batches.Joints()[0], pose[0]);
        EXPECT_EQ(At(_batches.Instances(), 2).params.x, 0.0f);

        // Only the pose changes: no regrouping, and it is read again
        const Array<Mat4, 1> moved{Mat4::Translation(Vec3{0.0f, 9.0f, 0.0f})};
        _list.back().joints = {moved.data(), moved.size()};
        EXPECT_FALSE(Build());
        ASSERT_EQ(_batches.Joints().size(), 1u);
        EXPECT_EQ(_batches.Joints()[0], moved[0]);

        _list.pop_back();
        EXPECT_TRUE(Build());
        EXPECT_TRUE(_batches.Joints().empty());
        EXPECT_EQ(_batches.Instances().size(), 2u);
    }

    TEST_F(InstanceBatchesTest, ABuildWithoutVisibilityAllocatesNothingWithOrWithoutASkinnedInstance) {
        const IntrusivePtr<Mesh> skinned = MakeSkinnedMesh();
        ASSERT_TRUE(skinned);
        const Array<Mat4, 1> pose{Mat4::Identity()};
        for (int i = 0; i < 32; ++i) {
            Add(i % 2 == 0 ? _cube : _other, i % 3 == 0 ? _wood : _stone, i % 5 == 0 ? kTranslucent : kOpaque);
        }
        Build();
        ExpectNoAllocations([this] {
            _list[3].model = Mat4::Identity();
            Build();
        });

        Add(skinned, _wood);
        _list.back().joints = {pose.data(), pose.size()};
        Build();
        ExpectNoAllocations([this] {
            _list[3].model = Mat4::Identity();
            EXPECT_FALSE(Build());
        });
        EXPECT_EQ(_batches.Joints().size(), 1u);
    }

    TEST_F(InstanceBatchesTest, ABuildThatTellsDecalReceiversDrawsTheOpaqueOnesThatRefuseThemApart) {
        for (int i = 0; i < 4; ++i) {
            Add(_cube);
        }
        Add(_cube, {}, kTranslucent);
        Add(_cube, {}, kTranslucent);
        _list[1].receiveDecals = false;
        _list[3].receiveDecals = false;
        _list[5].receiveDecals = false;  // see-through: it takes none either way

        _batches.Build({_list.data(), _list.size()}, {}, {}, true);

        EXPECT_EQ(Order(), (Vector<int>{0, 2, 1, 3, 4, 5}));
        ASSERT_EQ(_batches.LitDraws().size(), 3u);
        EXPECT_FALSE(_batches.LitDraws()[0].refusesDecals);
        EXPECT_EQ(_batches.LitDraws()[0].instanceCount, 2u);
        EXPECT_TRUE(_batches.LitDraws()[1].refusesDecals);
        EXPECT_EQ(_batches.LitDraws()[1].instanceCount, 2u);
        EXPECT_FALSE(_batches.LitDraws()[2].refusesDecals);
        EXPECT_EQ(_batches.LitDraws()[2].firstInstance, _batches.TranslucentBegin());
        ASSERT_EQ(_batches.ShadowDraws().size(), 1u) << "what takes no decal casts the same shadow";
        EXPECT_EQ(_batches.ShadowDraws()[0].instanceCount, 6u);

        EXPECT_TRUE(Build()) << "without telling them apart they are one draw again";
        ASSERT_EQ(_batches.LitDraws().size(), 1u);
        EXPECT_EQ(Order(), (Vector<int>{0, 1, 2, 3, 4, 5}));
    }

    TEST_F(InstanceBatchesTest, TellingDecalReceiversKeepsTheOrderWhereEveryInstanceReceives) {
        Add(_cube, _wood);
        Add(_other, _stone);
        Add(_cube, {}, kTranslucent);
        Build();

        EXPECT_FALSE(_batches.Build({_list.data(), _list.size()}, {}, {}, true));
    }

}  // namespace BECore::Tests
