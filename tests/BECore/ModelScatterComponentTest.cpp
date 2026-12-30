#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfLodWriter.h>
#include <BECore/Model/ModelImpostor.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/WindComponent.h>
#include <BECore/SyntheticTree.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/AsksForAFrame.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/LogRecorder.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Events/ApplicationEvents.h>
#include <Events/ModelEvents.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        // The camera, the sun and a field of two hand-written copies, one on each side of the node; the {} is the model
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" y="1" z="6"/><component type="Camera3DComponent"/>
    </components></node>
    <node name="Sun"><components>
      <component type="TransformComponent"/><component type="DirectionalLightComponent" castShadow="true"/>
    </components></node>
    <node name="Field"><components>
      <component type="TransformComponent" x="10"/>
      <component type="ModelScatterComponent" shadowDistance="50" flatSize="0">
        <models><item model="{}"/></models>
        <places><item turn="90" scale="2"><position x="1"/></item><item><position x="-1"/></item></places>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    /// The model is a square about its origin, on a node one unit up
    class ModelScatterComponentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            const Vector<uint8_t> file =
                builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0,"translation":[0,1,0]}}])", square, indices));
            _model = _folder.Write("square.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
            UseNewRenderer();
            Load();
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetRenderQuality().Initialize();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
        }

        void UseNewRenderer() {
            _renderer = New<RecordingRenderer>();
            _device = New<RecordingGpuDevice>();
            _renderer->SetGpuDevice(_device);
            _renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void Load() {
            XmlDeserializer deserializer;
            const String xml = Format(kScenesXml, _model);
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Space"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        ModelScatterComponent& Field() const {
            return Require(Node("Field").GetComponent<ModelScatterComponent>());
        }

        SceneSpatialSystem& System() const {
            return *GetScene().FindSystem<SceneSpatialSystem>();
        }

        /// The instance sets of the next frame
        const Vector<InstanceSet>& Fill() {
            System().Fill(*_renderer);
            return System().GetFilledScene().instanceSets;
        }

        /// Replaces the model with a plant of three squares of side 1 above its origin: a solid trunk from 0 to 1, cut-out leaves from 1 to 2 and a
        /// two-sided crown from 2 to 3
        void UsePlant() {
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            const Vector<uint8_t> file = builder.Build(Format(R"("materials":[{{}},{{"alphaMode":"MASK"}},{{"doubleSided":true}}],"meshes":[)"
                                                              R"({{"primitives":[{{"attributes":{{"POSITION":{0}}},"indices":{1},"material":0}}]}},)"
                                                              R"({{"primitives":[{{"attributes":{{"POSITION":{0}}},"indices":{1},"material":1}}]}},)"
                                                              R"({{"primitives":[{{"attributes":{{"POSITION":{0}}},"indices":{1},"material":2}}]}}],)"
                                                              R"("nodes":[{{"mesh":0,"translation":[0,0.5,0]}},{{"mesh":1,"translation":[0,1.5,0]}},{{"mesh":2,"translation":[0,2.5,0]}}])",
                                                              square, indices));
            Field()._models[0].model = PoolString::Intern(StringView(_folder.Write("plant.glb", String(reinterpret_cast<const char*>(file.data()), file.size()))));
            Field().OnPropertyWritten("models");
        }

        /// Replaces the model with two levels of one node, one unit up: a square of side 1 and a triangle that reaches higher and wider, with the
        /// screen sizes @p coverage
        void UseLevels(StringView coverage) {
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            const uint32_t triangle = builder.Accessor<float>("VEC3", {-1.0f, -0.5f, 0.0f, 1.0f, -0.5f, 0.0f, 0.0f, 1.0f, 0.0f});
            const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}},{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],)"
                                                              R"("nodes":[{{"mesh":0,"translation":[0,1,0],"extensions":{{"MSFT_lod":{{"ids":[1]}}}},"extras":{{"MSFT_screencoverage":{}}}}},)"
                                                              R"({{"mesh":1,"translation":[0,1,0]}}])",
                                                              square, indices, triangle, coverage));
            Field()._models[0].model = PoolString::Intern(StringView(_folder.Write("levels.glb", String(reinterpret_cast<const char*>(file.data()), file.size()))));
            Field().OnPropertyWritten("models");
        }

        /// Replaces the model with the file of @p bytes, written as @p name
        void UseModel(const char* name, const Vector<uint8_t>& bytes) {
            Field()._models[0].model = PoolString::Intern(StringView(_folder.Write(name, String(reinterpret_cast<const char*>(bytes.data()), bytes.size()))));
            Field().OnPropertyWritten("models");
        }

        /// Writes `flatSize` as the inspector does
        void UseFlat(float flatSize) {
            Field()._flatSize = flatSize;
            Field().OnPropertyWritten("flatSize");
        }

        /// The texture of the flat picture, the set of it being the last of the next frame
        IntrusivePtr<ITexture> Picture() {
            const Vector<InstanceSet>& sets = Fill();
            return Back(sets).material.texture;
        }

        /// The set of the part of UsePlant() whose middle is @p height above the origin of the model
        const InstanceSet& Part(float height) {
            const Vector<InstanceSet>& sets = Fill();
            // The first copy stands on the ground at scale 1
            const auto found = std::find_if(sets.begin(), sets.end(), [height](const InstanceSet& set) { return std::abs(Instances(set)[0].model.TransformPoint({}).y - height) < 1.0e-5f; });
            return found != sets.end() ? *found : At(sets, sets.size());
        }

        /// Replaces the hand-written copies with an area of 8 x 8 at a spacing of 1
        void UseArea() {
            Field()._places.clear();
            Field()._area = {8.0f, 8.0f};
            Field().OnPropertyWritten("places");
        }

        /// What the buffer of @p set holds
        static Vector<InstanceData> Instances(const InstanceSet& set) {
            const Vector<std::byte>& bytes = static_cast<const RecordedGpuBuffer*>(set.instances)->GetBytes();
            Vector<InstanceData> instances(bytes.size() / sizeof(InstanceData));
            std::memcpy(static_cast<void*>(instances.data()), bytes.data(), instances.size() * sizeof(InstanceData));
            return instances;
        }

        static uint32_t CountOf(const InstanceSet& set) {
            uint32_t count = 0;
            for (const InstanceGroup& group : set.groups) {
                count += group.count;
            }
            return count;
        }

        /// The buffer of the first set of the next frame, held, so that another one cannot take its address
        IntrusivePtr<IGpuBuffer> Buffer() {
            const Vector<InstanceSet>& sets = Fill();
            EXPECT_FALSE(sets.empty());
            return IntrusivePtr<IGpuBuffer>(sets.empty() ? nullptr : sets[0].instances);
        }

        /// The problems content_validate would list, one "field: message" each
        Vector<String> Problems() const {
            ComponentProblems problems;
            Field().ReportProblems(Node("Field"), problems);
            Vector<String> lines;
            for (const ComponentProblem& problem : problems.GetAll()) {
                lines.push_back(Format("{}: {}", problem.field, problem.message));
            }
            return lines;
        }

        TestTempFolder _folder{"model_scatter"};
        ScopedContentMount _content{_folder.Root()};
        String _model;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<RecordingGpuDevice> _device;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(ModelScatterComponentTest, AFieldOfTheFileIsWrittenIntoABufferOnceAndDrawnFromIt) {
        const Vector<InstanceSet>& sets = Fill();

        ASSERT_EQ(sets.size(), 1u);
        EXPECT_EQ(At(sets, 0).density, 1.0f);
        EXPECT_EQ(At(sets, 0).shadowDistance, 50.0f);
        // A group on each side of the node, in the order of their cells: the node, then the place, then the node of the model
        ASSERT_EQ(At(sets, 0).groups.size(), 2u);
        const Vector<InstanceData> instances = Instances(sets[0]);
        ASSERT_EQ(instances.size(), 2u);
        ExpectVecNear(instances[0].model.TransformPoint({1.0f, 0.0f, 0.0f}), {10.0f, 1.0f, 0.0f});
        ExpectVecNear(instances[1].model.TransformPoint({1.0f, 0.0f, 0.0f}), {11.0f, 2.0f, -2.0f});
        ExpectVecNear(At(sets, 0).groups[0].bounds.min, {8.5f, 0.0f, 0.0f});
        ExpectVecNear(At(sets, 0).groups[0].bounds.max, {9.5f, 1.5f, 0.0f});
        EXPECT_FALSE(At(sets, 0).fade.has_value()) << "one level and no draw distance";

        GetScene().Draw();
        EXPECT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
        EXPECT_TRUE(std::any_of(_device->draws.begin(), _device->draws.end(), [&sets](const RecordedDraw& draw) { return draw.instanceBuffer == At(sets, 0).instances; }));
    }

    TEST_F(ModelScatterComponentTest, TheDensityAndTheShadowDistanceChangeWithoutPlacingAgain) {
        const IntrusivePtr<IGpuBuffer> buffer = Buffer();
        const uint32_t made = _device->buffersCreated;

        Field()._density = 0.5f;
        Field().OnPropertyWritten("density");
        EXPECT_EQ(At(Fill(), 0).density, 0.5f);
        // The inspector names no field
        Field()._shadowDistance = 0.0f;
        Field().OnPropertyWritten("");
        EXPECT_EQ(At(Fill(), 0).shadowDistance, 0.0f);

        EXPECT_EQ(At(Fill(), 0).instances, buffer.Get());
        EXPECT_EQ(_device->buffersCreated, made);
    }

    TEST_F(ModelScatterComponentTest, AWrittenInputAMovedNodeAndACallOfRebuildPlaceAgain) {
        UseArea();
        const IntrusivePtr<IGpuBuffer> first = Buffer();
        const Vector<InstanceData> placed = Instances(At(Fill(), 0));
        ASSERT_EQ(placed.size(), 64u);

        Field()._seed = 2;
        Field().OnPropertyWritten("");
        const IntrusivePtr<IGpuBuffer> reseeded = Buffer();
        EXPECT_NE(reseeded.Get(), first.Get());
        EXPECT_NE(Instances(At(Fill(), 0))[0].model, placed[0].model);

        Require(Node("Field").FindTransform()).SetPosition({10.0f, 5.0f, 0.0f});
        const IntrusivePtr<IGpuBuffer> moved = Buffer();
        EXPECT_NE(moved.Get(), reseeded.Get());
        EXPECT_NEAR(Instances(At(Fill(), 0))[0].model.TransformPoint({}).y, 6.0f, 1.0e-5f);

        Field().Rebuild();
        EXPECT_NE(Buffer(), moved.Get());
    }

    TEST_F(ModelScatterComponentTest, AHiddenFieldKeepsItsBufferAndARemovedOneTakesItsSetsAlong) {
        const IntrusivePtr<IGpuBuffer> buffer = Buffer();

        Node("Field").SetVisible(false);
        EXPECT_TRUE(Fill().empty());
        Node("Field").SetVisible(true);
        EXPECT_EQ(Buffer(), buffer);
        Field().SetEnabled(false);
        EXPECT_TRUE(Fill().empty());
        Field().SetEnabled(true);
        EXPECT_EQ(Buffer(), buffer);

        Node("Field").RemoveComponent("ModelScatterComponent"_intern);
        EXPECT_TRUE(System().GetFilledScene().instanceSets.empty()) << "they span the groups of the field";
        EXPECT_TRUE(Fill().empty());

        const IntrusivePtr<ModelScatterComponent> made = New<ModelScatterComponent>();
        Node("Field").AddComponent(made);
        ModelScatterComponent& added = *made;
        EXPECT_TRUE(Fill().empty()) << "no model yet";
        added._models.emplace_back().model = PoolString::Intern(StringView(_model));
        added.Rebuild();
        ASSERT_EQ(Fill().size(), 2u) << "the mesh and, by default, the flat picture";
        EXPECT_EQ(CountOf(At(Fill(), 0)), 100u) << "the default area and spacing";
    }

    TEST_F(ModelScatterComponentTest, ADensityMapThinsTheAreaByItsRedAndAMissingOneIsOneErrorAndNothing) {
        // Black on the -X half, white on the other
        const std::expected<PngImage, String> png = EncodePng(PixelBuffer{2, 1, {0, 0, 0, 255, 255, 255, 255, 255}}, 0);
        ASSERT_TRUE(png);
        const String map = _folder.Write("map.png", String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
        UseArea();
        Field()._densityMap = PoolString::Intern(StringView(map));
        Field().OnPropertyWritten("densityMap");

        ASSERT_EQ(Fill().size(), 1u);
        EXPECT_EQ(CountOf(At(Fill(), 0)), 32u);
        for (const InstanceData& instance : Instances(At(Fill(), 0))) {
            EXPECT_GE(instance.model.TransformPoint({}).x, 10.0f);
        }

        const LogRecorder log;
        Field()._densityMap = "no/such/map.png"_intern;
        Field().OnPropertyWritten("densityMap");
        EXPECT_TRUE(Fill().empty());
        EXPECT_TRUE(Fill().empty());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"density map", "no/such/map.png", "is not a file"}), 1u);
    }

    TEST_F(ModelScatterComponentTest, AModelWithLevelsGivesASetForEachWithTheSizesItIsDrawnBetween) {
        UseLevels("[0.2,0.05]");

        const Vector<InstanceSet>& sets = Fill();

        ASSERT_EQ(sets.size(), 2u);
        EXPECT_EQ(At(sets, 0).mesh->IndexCount(), 6u);
        EXPECT_EQ(At(sets, 1).mesh->IndexCount(), 3u);
        const LodFade full = Require(At(sets, 0).fade);
        const LodFade coarse = Require(At(sets, 1).fade);
        // The sphere of level 0 for both, so that a copy changes from one to the other at one distance
        EXPECT_NEAR(full.radius, std::sqrt(0.5f), 1.0e-5f);
        EXPECT_EQ(coarse.radius, full.radius);
        EXPECT_EQ(full.nearScreenSize, 0.0f);
        EXPECT_EQ(full.farScreenSize, 0.2f);
        EXPECT_EQ(coarse.nearScreenSize, 0.2f);
        EXPECT_EQ(coarse.farScreenSize, 0.05f);
        EXPECT_EQ(coarse.drawDistance, 0.0f);
        GetScene().Draw();
        EXPECT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
    }

    TEST_F(ModelScatterComponentTest, ATreeGivenLevelsByTheEngineIsScatteredAsThreeThatChangeByDistance) {
        constexpr TreeShape kShape{.segments = 64, .rings = 33, .cardsPerSide = 20};
        constexpr uint32_t kTriangles = kShape.TrunkTriangles() + kShape.CrownTriangles();
        static_assert(kTriangles > 4 * kHeavyScatterTriangles);
        const Vector<uint8_t> source = MakeTreeGlb(kShape);
        const ModelLodFile made = Require(MakeModelLods({source.data(), source.size()}, {}));
        UseModel("tree.glb", made.bytes);

        // A trunk and a crown at each of the three levels
        const Vector<InstanceSet>& sets = Fill();
        ASSERT_EQ(sets.size(), 6u);
        constexpr float kSizes[] = {0.0f, 0.25f, 0.125f, 0.0f};
        uint32_t triangles[3] = {};
        uint32_t parts[3] = {};
        for (const InstanceSet& set : sets) {
            const LodFade fade = Require(set.fade);
            const auto level = static_cast<size_t>(std::find(kSizes + 1, kSizes + 4, fade.farScreenSize) - (kSizes + 1));
            ASSERT_LT(level, 3u) << fade.farScreenSize;
            EXPECT_EQ(fade.nearScreenSize, kSizes[level]);
            triangles[level] += set.mesh->IndexCount() / 3;
            ++parts[level];
        }
        EXPECT_EQ(parts[0], 2u);
        EXPECT_EQ(parts[1], 2u);
        EXPECT_EQ(triangles[0], kTriangles);
        EXPECT_NEAR(static_cast<float>(triangles[1]) / kTriangles, 0.4f, 0.02f);
        EXPECT_NEAR(static_cast<float>(triangles[2]) / kTriangles, 0.16f, 0.02f);
    }

    TEST_F(ModelScatterComponentTest, AHeavyModelWithNoLevelsIsAProblemAndOneLineOfTheLog) {
        constexpr TreeShape kHeavy{.segments = 16, .rings = 6, .cardsPerSide = 14};
        static_assert(kHeavy.TrunkTriangles() + kHeavy.CrownTriangles() > kHeavyScatterTriangles);
        const LogRecorder log;
        const Vector<uint8_t> light = MakeTreeGlb();
        UseModel("light.glb", light);
        Fill();
        EXPECT_TRUE(Problems().empty());

        const Vector<uint8_t> heavy = MakeTreeGlb(kHeavy);
        UseModel("heavy.glb", heavy);
        const Vector<String> problems = Problems();
        ASSERT_EQ(problems.size(), 1u);
        EXPECT_TRUE(StringView{problems[0]}.starts_with("models:")) << problems[0].c_str();
        EXPECT_NE(problems[0].find("model_make_lods"), String::npos) << problems[0].c_str();
        Fill();
        Field().Rebuild();
        Fill();

        UseModel("levelled.glb", Require(MakeModelLods({heavy.data(), heavy.size()}, {})).bytes);
        Fill();
        EXPECT_TRUE(Problems().empty());

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"model_make_lods"}), 1u);
    }

    TEST_F(ModelScatterComponentTest, TheCopiesOfEveryLevelNameTheirRootAndSizeAndBendAlike) {
        UseLevels("[0.2,0]");
        Field()._bend = 0.3f;
        Field().OnPropertyWritten("bend");

        ASSERT_EQ(Fill().size(), 2u);
        // The copy at -1 and the one at +1 of scale 2
        const Array<Vec3, 2> roots{Vec3{9.0f, 0.0f, 0.0f}, Vec3{11.0f, 0.0f, 0.0f}};
        const Array<float, 2> sizes{1.0f, 2.0f};
        for (const InstanceSet& set : Fill()) {
            const Vector<InstanceData> instances = Instances(set);
            ASSERT_EQ(instances.size(), 2u);
            ASSERT_EQ(set.groups.size(), 2u);
            for (size_t i = 0; i < roots.size(); ++i) {
                ExpectVecNear({instances[i].lights.x, instances[i].lights.y, instances[i].lights.z}, roots[i]);
                EXPECT_NEAR(instances[i].params.x, sizes[i], 1.0e-5f);
                EXPECT_NEAR(set.groups[i].minSize, sizes[i], 1.0e-5f);
                EXPECT_NEAR(set.groups[i].maxSize, sizes[i], 1.0e-5f);
                EXPECT_LE(set.groups[i].bounds.min.y, roots[i].y);
                // By the height of level 0, 1.5 of the model, though the other level is higher
                EXPECT_NEAR(instances[i].pbr.w, 0.3f / (1.5f * sizes[i]), 1.0e-6f);
            }
        }
    }

    TEST_F(ModelScatterComponentTest, TheLevelsOfAFieldAreTheSameCopiesInTheSameOrderAtEveryDensity) {
        UseLevels("[0.2,0]");
        UseArea();
        Field()._maxScale = 2.0f;
        Field()._density = 0.5f;
        Field().OnPropertyWritten("maxScale");

        const Vector<InstanceSet>& sets = Fill();

        ASSERT_EQ(sets.size(), 2u);
        const Vector<InstanceData> full = Instances(sets[0]);
        const Vector<InstanceData> coarse = Instances(sets[1]);
        ASSERT_EQ(full.size(), 64u);
        ASSERT_EQ(coarse.size(), full.size());
        for (size_t i = 0; i < full.size(); ++i) {
            EXPECT_EQ(coarse[i].lights, full[i].lights) << i;
            EXPECT_EQ(coarse[i].params.x, full[i].params.x) << i;
        }
        ASSERT_EQ(sets[1].groups.size(), sets[0].groups.size());
        for (size_t i = 0; i < sets[0].groups.size(); ++i) {
            EXPECT_EQ(sets[1].groups[i].first, sets[0].groups[i].first);
            EXPECT_EQ(sets[1].groups[i].count, sets[0].groups[i].count);
            EXPECT_EQ(sets[1].groups[i].phase, sets[0].groups[i].phase);
            EXPECT_LE(sets[0].groups[i].minSize, sets[0].groups[i].maxSize);
        }
        EXPECT_EQ(sets[0].density, 0.5f);
        EXPECT_EQ(sets[1].density, 0.5f);
    }

    /// The level `low` of the running quality skips @p levels, and the others none
    void UseLevelSkip(uint32_t levels) {
        RenderQualitySettings settings;
        settings._low._modelLodSkip = levels;
        CoreManager::GetRenderQuality().Initialize(std::move(settings));
    }

    TEST_F(ModelScatterComponentTest, ALevelSkippedByTheShownQualityIsNotDrawnWithoutPlacingAgain) {
        UseLevels("[0.2,0.05]");
        UseLevelSkip(1);
        const IntrusivePtr<IGpuBuffer> buffer = Buffer();
        const float radius = Require(At(Fill(), 0).fade).radius;
        const uint32_t made = _device->buffersCreated;

        // Past the last level of the model too
        for (const uint32_t skip : {1u, 5u}) {
            UseLevelSkip(skip);
            CoreManager::GetRenderQuality().SetPreview(QualityLevel::Low);
            const Vector<InstanceSet>& sets = Fill();
            ASSERT_EQ(sets.size(), 1u) << skip;
            EXPECT_EQ(At(sets, 0).mesh->IndexCount(), 3u) << skip;
            const LodFade fade = Require(At(sets, 0).fade);
            EXPECT_EQ(fade.nearScreenSize, 0.0f) << skip;
            EXPECT_EQ(fade.farScreenSize, 0.05f) << skip;
            EXPECT_EQ(fade.radius, radius) << "the sphere stays that of level 0";
        }
        CoreManager::GetRenderQuality().SetPreview(std::nullopt);

        ASSERT_EQ(Fill().size(), 2u);
        EXPECT_EQ(At(Fill(), 0).instances, buffer.Get());
        EXPECT_EQ(_device->buffersCreated, made);
    }

    TEST_F(ModelScatterComponentTest, TheLevelKeptAboveAFlatPictureFadesToItFromEverySize) {
        UseLevels("[0.2,0.05]");
        UseFlat(0.1f);
        UseLevelSkip(1);
        CoreManager::GetRenderQuality().SetPreview(QualityLevel::Low);

        const Vector<InstanceSet>& sets = Fill();

        ASSERT_EQ(sets.size(), 2u);
        const LodFade mesh = Require(At(sets, 0).fade);
        EXPECT_EQ(mesh.nearScreenSize, 0.0f);
        EXPECT_EQ(mesh.farScreenSize, 0.1f);
        EXPECT_EQ(Require(At(sets, 1).fade).nearScreenSize, 0.1f);
    }

    TEST_F(ModelScatterComponentTest, AModelRendererSkipsTheLevelsOfTheShownQualityToo) {
        UseLevels("[0.2,0.0]");
        const IntrusivePtr<ModelRendererComponent> renderer = New<ModelRendererComponent>();
        renderer->_model = Field()._models[0].model;
        Node("Eye").AddComponent(renderer);
        UseLevelSkip(1);
        const auto indices = [this] {
            Fill();
            const Vector<MeshInstance>& instances = System().GetFilledScene().instances;
            return instances.size() == 1 ? instances[0].mesh->IndexCount() : 0u;
        };

        EXPECT_EQ(indices(), 6u);
        CoreManager::GetRenderQuality().SetPreview(QualityLevel::Low);
        EXPECT_EQ(indices(), 3u);
    }

    TEST_F(ModelScatterComponentTest, AWrittenDrawDistanceBoundsTheSetsWithoutPlacingAgain) {
        const IntrusivePtr<IGpuBuffer> buffer = Buffer();
        const uint32_t made = _device->buffersCreated;

        // As the inspector writes, with no name
        Field()._drawDistance = 20.0f;
        Field().OnPropertyWritten("");
        ASSERT_EQ(Fill().size(), 1u);
        const LodFade fade = Require(At(Fill(), 0).fade);
        EXPECT_EQ(fade.drawDistance, 20.0f);
        EXPECT_EQ(fade.nearScreenSize, 0.0f);
        EXPECT_EQ(fade.farScreenSize, 0.0f);

        ControlService service;
        SceneEditHistory history;
        RegisterSceneControl(service, [this] { return &GetScene(); }, {}, &history);
        RegisterSceneComponentsControl(service, [this] { return &GetScene(); }, history);
        const auto set = [&service](StringView value) {
            const ControlReply reply = CallControlText(service, 1, "scene_set", Format(R"({{"node":"Field","component":"ModelScatterComponent","path":"drawDistance","value":{}}})", value));
            EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        };
        set("30");
        EXPECT_EQ(Require(At(Fill(), 0).fade).drawDistance, 30.0f);
        set("0");
        EXPECT_FALSE(At(Fill(), 0).fade.has_value());

        EXPECT_EQ(At(Fill(), 0).instances, buffer.Get());
        EXPECT_EQ(_device->buffersCreated, made);
    }

    TEST_F(ModelScatterComponentTest, TheFlatPictureStandsForACopyBelowTheFlatSize) {
        const IntrusivePtr<IGpuBuffer> mesh = Buffer();
        UseFlat(0.1f);

        const Vector<InstanceSet>& sets = Fill();

        ASSERT_EQ(sets.size(), 2u);
        const LodFade near = Require(At(sets, 0).fade);
        const LodFade far = Require(At(sets, 1).fade);
        EXPECT_EQ(near.farScreenSize, 0.1f);
        EXPECT_EQ(far.nearScreenSize, 0.1f);
        EXPECT_EQ(far.farScreenSize, 0.0f);
        EXPECT_EQ(far.radius, near.radius);
        const Material& card = At(sets, 1).material;
        EXPECT_NE(card.texture.Get(), nullptr);
        EXPECT_EQ(card.alphaCutoff, kImpostorCutoff);
        EXPECT_EQ(At(sets, 1).shadowDistance, 50.0f);
        // The card is in the space of the model: the copy places it, and the node of the square does not
        const Vector<InstanceData> copies = Instances(At(sets, 1));
        ASSERT_EQ(copies.size(), 2u);
        ExpectVecNear(copies[0].model.TransformPoint({}), {9.0f, 0.0f, 0.0f});
        ExpectVecNear(At(sets, 1).groups[0].bounds.min, {8.5f, 0.0f, 0.0f});
        ExpectVecNear(At(sets, 1).groups[0].bounds.max, {9.5f, 1.5f, 0.0f});
        EXPECT_EQ(copies[0].params.x, Instances(At(sets, 0))[0].params.x);
        EXPECT_NE(At(sets, 0).instances, mesh.Get());

        GetScene().Draw();
        EXPECT_TRUE(_device->errors.empty()) << _device->errors.front().c_str();
    }

    TEST_F(ModelScatterComponentTest, WithAFlatPictureTheLevelsEndAtTheFlatSizeAsItIsWritten) {
        UseLevels("[0.2,0.05]");
        UseFlat(0.1f);
        ASSERT_EQ(Fill().size(), 3u);
        const IntrusivePtr<IGpuBuffer> buffer = Buffer();
        const uint32_t made = _device->buffersCreated;
        const auto farSizes = [this](float flatSize) {
            Field()._flatSize = flatSize;
            // As the inspector writes, with no name
            Field().OnPropertyWritten("");
            Vector<Array<float, 2>> ranges;
            for (const InstanceSet& set : Fill()) {
                const LodFade fade = Require(set.fade);
                ranges.push_back({fade.nearScreenSize, fade.farScreenSize});
            }
            return ranges;
        };

        // The own last size of the node, 0.05, is not read: its last level lasts down to the picture
        EXPECT_EQ(farSizes(0.01f), (Vector<Array<float, 2>>{{0.0f, 0.2f}, {0.2f, 0.01f}, {0.01f, 0.0f}}));
        // A flat size above a threshold leaves no size to the level below it
        EXPECT_EQ(farSizes(0.3f), (Vector<Array<float, 2>>{{0.0f, 0.3f}, {0.3f, 0.0f}}));
        EXPECT_EQ(farSizes(0.2f), (Vector<Array<float, 2>>{{0.0f, 0.2f}, {0.2f, 0.0f}}));
        EXPECT_EQ(At(Fill(), 0).instances, buffer.Get());
        EXPECT_EQ(_device->buffersCreated, made);
    }

    TEST_F(ModelScatterComponentTest, AFlatSizeOfZeroPlacesAgainWithNoPictureAndTheSizesOfTheFile) {
        UseLevels("[0.2,0.05]");
        UseFlat(0.05f);
        ASSERT_EQ(Fill().size(), 3u);
        const uint32_t textures = _renderer->texturesCreated;

        UseFlat(0.0f);
        ASSERT_EQ(Fill().size(), 2u);
        EXPECT_EQ(Require(At(Fill(), 1).fade).farScreenSize, 0.05f);

        UseFlat(0.05f);
        EXPECT_EQ(Fill().size(), 3u);
        EXPECT_EQ(_renderer->texturesCreated, textures) << "the picture is kept while the field draws the model";
    }

    TEST_F(ModelScatterComponentTest, AFlatPictureIsBakedOnceForTheFieldsOfAModelAndAgainAfterAReload) {
        UseFlat(0.05f);
        const IntrusivePtr<ITexture> picture = Picture();
        const IntrusivePtr<ModelScatterComponent> second = New<ModelScatterComponent>();
        Node("Sun").AddComponent(second);
        second->_models.emplace_back().model = PoolString::Intern(StringView(_model));
        second->Rebuild();
        Require(Node("Field").FindTransform()).SetPosition({10.0f, 5.0f, 0.0f});
        ASSERT_EQ(Fill().size(), 4u);
        EXPECT_EQ(Picture(), picture);
        EXPECT_EQ(At(Fill(), 3).material.texture, picture);
        EXPECT_EQ(_renderer->texturesCreated, 1u);

        // As a changed file is taken in: the next load is a new resource
        CoreManager::GetResourceManager().ClearCache();
        ModelEvents::ModelReloadedEvent::Emit(PoolString::Intern(StringView(_model)));
        const uint32_t waits = _renderer->waitIdleCalls;
        EXPECT_NE(Picture(), picture);
        EXPECT_GT(_renderer->waitIdleCalls, waits);
        EXPECT_EQ(picture->GetRefCount(), 1u);
        EXPECT_EQ(_renderer->texturesCreated, 2u);
    }

    TEST_F(ModelScatterComponentTest, AFlatPictureGoesWithItsFieldAndWithItsRendererAfterAWait) {
        UseFlat(0.05f);
        const IntrusivePtr<ITexture> first = Picture();

        UseNewRenderer();
        const IntrusivePtr<ITexture> second = Picture();
        EXPECT_NE(second, first);
        EXPECT_EQ(first->GetRefCount(), 1u);

        Node("Field").RemoveComponent("ModelScatterComponent"_intern);
        const uint32_t waits = _renderer->waitIdleCalls;
        EXPECT_TRUE(Fill().empty());
        EXPECT_GT(_renderer->waitIdleCalls, waits);
        EXPECT_EQ(second->GetRefCount(), 1u);
    }

    TEST_F(ModelScatterComponentTest, AModelWithNoFlatPictureKeepsItsLevelsWithOneWarning) {
        // A square that lies flat has a box of no height
        GlbBuilder builder;
        const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, 0.0f, -0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f});
        const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
        const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", square, indices));
        const LogRecorder log;
        Field()._models[0].model = PoolString::Intern(StringView(_folder.Write("ground.glb", String(reinterpret_cast<const char*>(file.data()), file.size()))));
        Field().OnPropertyWritten("models");
        UseFlat(0.05f);

        ASSERT_EQ(Fill().size(), 1u);
        EXPECT_FALSE(At(Fill(), 0).fade.has_value());
        Field().Rebuild();
        Fill();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"no flat picture", "ground.glb"}), 1u);
    }

    TEST_F(ModelScatterComponentTest, TheFlatPictureLetsLightThroughOnlyForAModelWithLeaves) {
        Field()._translucency = 0.5f;
        UseFlat(0.05f);
        ASSERT_EQ(Fill().size(), 2u);
        EXPECT_EQ(At(Fill(), 1).material.translucency, 0.0f) << "an opaque square";

        UsePlant();
        ASSERT_EQ(Fill().size(), 4u);
        EXPECT_EQ(At(Fill(), 3).material.translucency, 0.5f);
        EXPECT_EQ(Instances(At(Fill(), 3))[0].emissive.w, 0.5f);
    }

    TEST_F(ModelScatterComponentTest, TheFlatPictureShowsTheColourImagesOfTheModel) {
        const std::expected<PngImage, String> png = EncodePng(PixelBuffer{1, 1, {200, 0, 0, 255}}, 0);
        ASSERT_TRUE(png);
        GlbBuilder builder;
        const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.5f, 1.0f, 0.0f, -0.5f, 1.0f, 0.0f});
        const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
        const uint32_t image = builder.View(png->bytes.data(), png->bytes.size());
        const Vector<uint8_t> file = builder.Build(Format(R"("images":[{{"bufferView":{},"mimeType":"image/png"}}],"textures":[{{"source":0}}],)"
                                                          R"("materials":[{{"pbrMetallicRoughness":{{"baseColorTexture":{{"index":0}}}}}}],)"
                                                          R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{},"material":0}}]}}],"nodes":[{{"mesh":0}}])",
                                                          image, square, indices));
        Field()._models[0].model = PoolString::Intern(StringView(_folder.Write("red.glb", String(reinterpret_cast<const char*>(file.data()), file.size()))));
        Field().OnPropertyWritten("models");
        UseFlat(0.05f);

        const IntrusivePtr<ITexture> picture = Picture();

        ASSERT_NE(picture.Get(), nullptr);
        const Vector<uint8_t>& pixels = static_cast<const RecordedTexture*>(picture.Get())->GetPixels();
        const size_t middle = (static_cast<size_t>(picture->GetHeight() / 2) * static_cast<size_t>(picture->GetWidth()) + 100) * 4;
        ASSERT_LT(middle + 3, pixels.size());
        EXPECT_EQ(pixels[middle], 200);
        EXPECT_EQ(pixels[middle + 1], 0);
        EXPECT_EQ(pixels[middle + 3], 255);
    }

    TEST_F(ModelScatterComponentTest, ASteadyFrameAllocatesNothingAndMakesNoBuffer) {
        UseLevels("[0.2,0.05]");
        Field()._drawDistance = 20.0f;
        UseFlat(0.1f);
        UseArea();
        Fill();
        const uint32_t made = _device->buffersCreated;

        ExpectNoAllocations([&] { System().Fill(*_renderer); });
        EXPECT_EQ(_device->buffersCreated, made);
    }

    TEST_F(ModelScatterComponentTest, TheModelIsTheOneOfTheModelRenderersAndIsKeptWhileAFieldDrawsIt) {
        const IntrusivePtr<ModelRendererComponent> renderer = New<ModelRendererComponent>();
        Node("Eye").AddComponent(renderer);
        renderer->_model = PoolString::Intern(StringView(_model));
        renderer->ReloadModel();

        Fill();
        const Mesh* const mesh = Require(System().GetFilledScene().instances.data()).mesh;
        EXPECT_EQ(Require(Fill().data()).mesh, mesh);

        Node("Eye").RemoveComponent("ModelRendererComponent"_intern);
        const uint32_t waits = _renderer->waitIdleCalls;
        EXPECT_EQ(Require(Fill().data()).mesh, mesh);
        EXPECT_EQ(_renderer->waitIdleCalls, waits);
    }

    TEST_F(ModelScatterComponentTest, TheSkinnedPartsOfAModelAreLeftOutWithOneWarning) {
        const LogRecorder log;
        Field()._models[0].model = PoolString::Intern(AbsoluteNormalPath(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb").View());
        Field().OnPropertyWritten("models");

        ASSERT_EQ(Fill().size(), 1u) << "the rigid plate";
        EXPECT_EQ(At(Fill(), 0).mesh->JointCount(), 0u);
        Field().Rebuild();
        Fill();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"skinned"}), 1u);
    }

    TEST_F(ModelScatterComponentTest, AWhollySkinnedLevel0LeavesItsSizesAndTheSphereToTheFirstRigidLevel) {
        GlbBuilder builder;
        const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
        const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
        const uint32_t joints = builder.Accessor<uint8_t>("VEC4", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
        const uint32_t weights = builder.Accessor<float>("VEC4", {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f});
        const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{0},"JOINTS_0":{2},"WEIGHTS_0":{3}}},"indices":{1}}}]}},)"
                                                          R"({{"primitives":[{{"attributes":{{"POSITION":{0}}},"indices":{1}}}]}}],"skins":[{{"joints":[3]}}],)"
                                                          R"("nodes":[{{"mesh":0,"skin":0,"extensions":{{"MSFT_lod":{{"ids":[1,2]}}}},"extras":{{"MSFT_screencoverage":[0.5,0.25,0.1]}}}},)"
                                                          R"({{"mesh":1,"translation":[0,1,0]}},{{"mesh":1,"translation":[0,1,0]}},{{}}],"scenes":[{{"nodes":[0,3]}}],"scene":0)",
                                                          square, indices, joints, weights));
        UseModel("skinned_levels.glb", file);

        const Vector<InstanceSet>& sets = Fill();
        ASSERT_EQ(sets.size(), 2u);
        const LodFade finer = Require(At(sets, 0).fade);
        const LodFade coarser = Require(At(sets, 1).fade);
        EXPECT_GT(finer.radius, 0.0f);
        EXPECT_EQ(coarser.radius, finer.radius);
        EXPECT_EQ(finer.nearScreenSize, 0.0f) << "no copy that comes near is left undrawn";
        EXPECT_EQ(finer.farScreenSize, 0.25f);
        EXPECT_EQ(coarser.nearScreenSize, 0.25f);
        EXPECT_EQ(coarser.farScreenSize, 0.1f);
    }

    TEST_F(ModelScatterComponentTest, AReloadedModelAndAnotherRendererPlaceAgain) {
        const IntrusivePtr<IGpuBuffer> first = Buffer();

        ModelEvents::ModelReloadedEvent::Emit(PoolString::Intern(StringView(_model)));
        const IntrusivePtr<IGpuBuffer> reloaded = Buffer();
        EXPECT_NE(reloaded.Get(), first.Get());

        UseNewRenderer();
        const IntrusivePtr<IGpuBuffer> other = Buffer();
        EXPECT_NE(other.Get(), reloaded.Get());
        EXPECT_EQ(reloaded->GetRefCount(), 1u);

        ApplicationEvents::ApplicationCleanUpEvent::Emit();
        EXPECT_EQ(other->GetRefCount(), 1u);
    }

    TEST_F(ModelScatterComponentTest, AFieldWrittenThroughTheControlApiChangesThePicture) {
        ControlService service;
        SceneEditHistory history;
        RegisterSceneControl(service, [this] { return &GetScene(); }, {}, &history);
        RegisterSceneListsControl(service, [this] { return &GetScene(); }, history, {});
        RegisterSceneComponentsControl(service, [this] { return &GetScene(); }, history);
        const auto call = [&service](StringView method, const String& params) {
            const ControlReply reply = CallControlText(service, 1, method, params);
            EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        };

        call("scene_list_remove", R"({"node":"Field","component":"ModelScatterComponent","path":"places","at":1})");
        call("scene_set", R"({"node":"Field","component":"ModelScatterComponent","path":"places[0].position.x","value":3})");
        ASSERT_EQ(Fill().size(), 1u);
        ASSERT_EQ(CountOf(At(Fill(), 0)), 1u);
        ExpectVecNear(Instances(At(Fill(), 0))[0].model.TransformPoint({}), {13.0f, 2.0f, 0.0f});

        call("scene_add_component", R"({"node":"Sun","type":"ModelScatterComponent"})");
        call("scene_list_insert", R"({"node":"Sun","component":"ModelScatterComponent","path":"models"})");
        call("scene_set", Format(R"({{"node":"Sun","component":"ModelScatterComponent","path":"models[0].model","value":"{}"}})", _model));
        // The second field has a flat picture too
        ASSERT_EQ(Fill().size(), 3u);
        EXPECT_EQ(CountOf(At(Fill(), 1)), 100u);
    }

    TEST_F(ModelScatterComponentTest, WhatDrawsNothingOrIsNotReadIsAProblem) {
        EXPECT_TRUE(Problems().empty());

        for (const float distance : {-1.0f, std::numeric_limits<float>::infinity()}) {
            Field()._drawDistance = distance;
            const Vector<String> limit = Problems();
            ASSERT_EQ(limit.size(), 1u) << distance;
            EXPECT_TRUE(StringView{limit[0]}.starts_with("drawDistance:"));
        }
        Field()._drawDistance = 0.0f;

        Field()._densityMap = "maps/grass.png"_intern;
        Field()._minScale = 2.0f;
        EXPECT_EQ(Problems().size(), 2u);

        Field()._places.clear();
        Field()._spacing = 0.0f;
        const Vector<String> spacing = Problems();
        EXPECT_TRUE(std::any_of(spacing.begin(), spacing.end(), [](const String& line) { return StringView{line}.find("spacing") != StringView::npos; }));

        Field()._models.clear();
        const Vector<String> none = Problems();
        ASSERT_EQ(none.size(), 1u);
        EXPECT_TRUE(StringView{none[0]}.starts_with("models:"));
    }

    TEST_F(ModelScatterComponentTest, AnEntryThatNamesNoModelAndHasAWeightIsAProblem) {
        Field()._models.push_back(Field()._models[0]);
        Field()._models.push_back(Field()._models[0]);
        Field()._models[1].model = {};
        Field()._models[2].model = {};
        Field()._models[2].weight = 0.0f;

        const Vector<String> problems = Problems();

        ASSERT_EQ(problems.size(), 1u);
        EXPECT_NE(problems[0].find("models[1]"), String::npos) << problems[0].c_str();
    }

    TEST_F(ModelScatterComponentTest, APlantBendsAsOneFromItsRootByTheHeightOfTheWholeModel) {
        UsePlant();
        const IntrusivePtr<IGpuBuffer> still = Buffer();

        Field()._bend = 0.3f;
        Field().OnPropertyWritten("bend");
        EXPECT_NE(Buffer(), still);
        ASSERT_EQ(Fill().size(), 3u);

        const Vector<InstanceData> trunk = Instances(Part(0.5f));
        const Vector<InstanceData> crown = Instances(Part(2.5f));
        ASSERT_EQ(trunk.size(), 2u);
        ASSERT_EQ(crown.size(), 2u);
        // The copy at -1 is 3 high; the one at +1, of scale 2, is 6 high and bends as far for its height
        const Array<Vec3, 2> roots{Vec3{9.0f, 0.0f, 0.0f}, Vec3{11.0f, 0.0f, 0.0f}};
        const Array<float, 2> perMetre{0.1f, 0.05f};
        for (size_t i = 0; i < roots.size(); ++i) {
            ExpectVecNear({trunk[i].lights.x, trunk[i].lights.y, trunk[i].lights.z}, roots[i]);
            EXPECT_NEAR(trunk[i].pbr.w, perMetre[i], 1.0e-6f);
            EXPECT_EQ(trunk[i].lights, crown[i].lights) << "one root and one phase for the parts of a plant";
            EXPECT_EQ(trunk[i].pbr.w, crown[i].pbr.w);
        }
        EXPECT_NE(trunk[0].lights.w, trunk[1].lights.w) << "each plant swings on its own";
        // bend * h * h of the top of each part
        EXPECT_NEAR(At(Part(0.5f).groups, 0).sway, 0.1f, 1.0e-5f);
        EXPECT_NEAR(At(Part(2.5f).groups, 0).sway, 0.9f, 1.0e-5f);
        EXPECT_NEAR(At(Part(2.5f).groups, 1).sway, 1.8f, 1.0e-5f);
    }

    TEST_F(ModelScatterComponentTest, TranslucencyGoesToTheCutOutAndTwoSidedPartsAlone) {
        UsePlant();
        const IntrusivePtr<IGpuBuffer> opaque = Buffer();

        Field()._translucency = 0.5f;
        Field().OnPropertyWritten("translucency");

        EXPECT_NE(Buffer(), opaque);
        const Array<float, 3> middles{0.5f, 1.5f, 2.5f};
        const Array<float, 3> expected{0.0f, 0.5f, 0.5f};
        for (size_t i = 0; i < middles.size(); ++i) {
            const InstanceSet& set = Part(middles[i]);
            EXPECT_EQ(set.material.translucency, expected[i]) << i;
            EXPECT_EQ(Instances(set)[0].emissive.w, expected[i]) << i;
        }
    }

    TEST_F(ModelScatterComponentTest, WithNoBendAndNoTranslucencyNothingOfTheCopiesAsksForTheWindOrLetsLightThrough) {
        UsePlant();

        ASSERT_EQ(Fill().size(), 3u);
        for (const InstanceSet& set : Fill()) {
            for (const InstanceData& instance : Instances(set)) {
                EXPECT_EQ(instance.pbr.w, 0.0f);
                EXPECT_EQ(instance.lights.w, 0.0f) << "no turn of a sway";
                EXPECT_EQ(instance.emissive.w, 0.0f);
            }
            for (const InstanceGroup& group : set.groups) {
                EXPECT_EQ(group.sway, 0.0f);
            }
        }
    }

    TEST_F(ModelScatterComponentTest, AFieldThatBendsInAWindAsksForTheNextFrameWhileTheTimeMoves) {
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        Node("Sun").AddComponent(New<WindComponent>());
        const auto nextFrame = [&] {
            CoreManager::GetTime().Advance(1.0 / 32.0);
            Fill();
        };

        Fill();
        EXPECT_FALSE(AsksForAFrame(demand, nextFrame)) << "the copies stand still";

        Field()._bend = 0.3f;
        Field().OnPropertyWritten("bend");
        Fill();
        EXPECT_TRUE(AsksForAFrame(demand, nextFrame));
    }

    TEST_F(ModelScatterComponentTest, ARendererWithoutADeviceSaysTheScatteredModelsAreInNoPicture) {
        _renderer->SetGpuDevice({});
        EXPECT_TRUE(MakeUndrawn3DNote(*_renderer, GetScene()).has_value());
    }

}  // namespace BECore::Tests
