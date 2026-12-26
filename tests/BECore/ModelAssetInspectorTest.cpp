#include <BECore/AssetViewTargets.h>
#include <BECore/AssetViewTestSupport.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelAnimator.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/SyntheticTree.h>
#include <Common/AllocCheck.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <Common/RecordingGpuDevice.h>
#include <CoreSDL/ImageFile.h>
#include <Widgets/AssetInspector/ModelAssetInspector.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kListed = "assets/inspected.glb";
        constexpr const char* kWarning = "morph targets are not shown";

    }  // namespace

    /// The model window over the sample, put into the resource cache with a warning of its own, on a renderer with a GPU device
    class ModelAssetInspectorTest : public AssetViewTest {
    protected:
        void SetUp() override {
            AssetViewTest::SetUp();
            WriteFile(_dir / kListed, "x");
            const Path sample = AbsoluteNormalPath(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb");
            const Vector<uint8_t> bytes = ReadFileBytes(sample);
            _data = Require(ImportGlb({bytes.data(), bytes.size()}));
            _data.AddWarning(kWarning);
            Cache(kListed, MakeModel(_data));
            UseRenderer(New<RecordingGpuDevice>());
        }

        void TearDown() override {
            AssetViewTest::TearDown();
            CoreManager::GetRendererManager().SetRenderer({});
        }

        static IntrusivePtr<ModelResource> MakeModel(ModelData data) {
            return ModelResource::Create(PoolString::Intern(kListed), std::move(data));
        }

        void UseRenderer(IntrusivePtr<IGpuDevice> device) {
            _renderer = New<TargetRenderer>(_targets);
            _renderer->SetGpuDevice(std::move(device));
            _renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        ModelPreview& Preview() {
            const AssetInspectorWindow& window = Require(_widget->GetHost().Find(kListed));
            return static_cast<ModelAssetInspector&>(*window.inspector).GetPreview();
        }

        /// The middle of the first visible item whose label holds @p part, in the window or in a list of it
        Optional<ImVec2> FindItem(StringView part) const {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    return ImVec2(item.CenterX(), item.CenterY());
                }
            }
            return std::nullopt;
        }

        /// `Click` for an item of a scrolling list too, which is a window of its own to ImGui
        void ClickItem(StringView part) {
            const Optional<ImVec2> item = FindItem(part);
            ASSERT_TRUE(item.has_value()) << "no item '" << String(part).c_str() << "'";
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->x, item->y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        /// Puts @p file on disk under the listed path, where the cache then reads it from on every reload of the host
        void UseModelFile(const Vector<uint8_t>& file) {
            WriteFile(_dir / kListed, StringView(reinterpret_cast<const char*>(file.data()), file.size()));
            CacheFile();
            _widget->GetHost().SetModelReload([this](PoolString) { CacheFile(); });
        }

        void CacheFile() {
            const Vector<uint8_t> bytes = ReadFileBytes(_dir / kListed);
            Cache(kListed, MakeModel(Require(ImportGlb({bytes.data(), bytes.size()}))));
        }

        TargetTally _targets;
        IntrusivePtr<TargetRenderer> _renderer;
        ModelData _data;
    };

    TEST_F(ModelAssetInspectorTest, TheWindowShowsWhatTheFileHoldsAndPlaysItInTheEditorsTime) {
        const AssetInspectorWindow& window = Open(kListed);
        EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(ModelAssetInspector::kId).ToStringView());
        const String shown = Shown();
        for (const char* part : {"Meshes: 2", "Joints: 2", "Clips: 2", kWarning, "Rest pose", "bend (1.00 s)", "sway ("}) {
            EXPECT_NE(shown.find(part), String::npos) << part << " in\n" << shown.c_str();
        }
        EXPECT_EQ(_targets.alive, 1);

        const float before = Preview().GetTime();
        Frame();
        EXPECT_NEAR(Preview().GetTime(), before + kFrameSeconds, 1.0e-4f);
    }

    TEST_F(ModelAssetInspectorTest, AClipIsChosenAndPausedByAClick) {
        Open(kListed);
        const uint32_t sway = Require(FindClip(_data, "sway"_intern));

        ClickItem("sway (");
        EXPECT_EQ(Preview().GetClip(), Optional<uint32_t>(sway));

        Click(kListed, "Pause");
        EXPECT_FALSE(Preview().IsPlaying());
        const float held = Preview().GetTime();
        Settle();
        EXPECT_EQ(Preview().GetTime(), held);

        // The middle of the slider
        Click(kListed, "##time");
        EXPECT_NEAR(Preview().GetTime(), _data.clips[sway].duration * 0.5f, _data.clips[sway].duration * 0.05f);

        Click(kListed, "Play");
        EXPECT_TRUE(Preview().IsPlaying());

        ClickItem("Rest pose");
        EXPECT_FALSE(Preview().GetClip().has_value());
    }

    TEST_F(ModelAssetInspectorTest, ADragOnThePictureTurnsTheViewAndLeavesTheWindowWhereItIs) {
        const AssetInspectorWindow& window = Open(kListed);
        const Vec3 before = Preview().FillScene().camera.position;
        const ImGuiWindow* const frame = ImGui::FindWindowByName(window.title.c_str());
        ASSERT_NE(frame, nullptr);
        const ImVec2 place = frame->Pos;
        const Optional<ImVec2> picture = FindItem("##view");
        ASSERT_TRUE(picture.has_value());

        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(picture->x, picture->y);
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frame();
        io.AddMousePosEvent(picture->x + 60.0f, picture->y);
        Frame();
        io.AddMouseButtonEvent(0, false);
        Settle();

        // Dragged to the right, the front of the model goes right: the camera went to the left
        EXPECT_LT(Preview().FillScene().camera.position.x, before.x - 0.1f);
        EXPECT_EQ(frame->Pos.x, place.x);
        EXPECT_EQ(frame->Pos.y, place.y);
    }

    TEST_F(ModelAssetInspectorTest, AModelThatDidNotLoadSaysSo) {
        Cache(kListed, ModelResource::CreateFailed(PoolString::Intern(kListed)));
        Open(kListed);
        EXPECT_TRUE(Shows("could not be loaded"));
        EXPECT_EQ(_targets.asked, 0);
    }

    TEST_F(ModelAssetInspectorTest, WithoutAGpuDeviceTheReasonShowsAndTheRestWorks) {
        UseRenderer({});
        Open(kListed);
        EXPECT_TRUE(Shows("cannot draw in 3D"));
        ClickItem("sway (");
        EXPECT_EQ(Preview().GetClip(), Optional<uint32_t>(Require(FindClip(_data, "sway"_intern))));

        // The reason is asked for once, not in every frame
        Settle();
        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(ModelAssetInspectorTest, AChangeOfTheFileReadsItAgain) {
        Open(kListed);
        ModelData changed = _data;
        changed.clips.resize(1);
        changed.warnings.clear();
        _replacement = MakeModel(std::move(changed));

        ChangeFiles();

        EXPECT_TRUE(Shows("Clips: 1"));
        EXPECT_FALSE(Shows(kWarning));
        EXPECT_EQ(_targets.alive, 1);
        EXPECT_EQ(_targets.releasedInTheFrameThatShowedIt, 0);
    }

    TEST_F(ModelAssetInspectorTest, ClosingReleasesTheTargetInNoFrameThatShowedIt) {
        Open(kListed);
        ASSERT_EQ(_targets.alive, 1);
        Close(kListed);
        EXPECT_EQ(_targets.alive, 0);
        EXPECT_EQ(_targets.releasedInTheFrameThatShowedIt, 0);
    }

    TEST_F(ModelAssetInspectorTest, TheButtonsWriteLevelsIntoTheFileAndTakeThemOut) {
        UseModelFile(MakeGridGlb());
        Open(kListed);
        EXPECT_TRUE(Shows("Level 0: 128 triangles"));
        EXPECT_FALSE(Shows("Level 1"));

        Click(kListed, "Make levels of detail");

        EXPECT_TRUE(Shows("Level 1:")) << Shown().c_str();
        EXPECT_TRUE(Shows("Level 2:"));
        EXPECT_FALSE(Shows("Level 3"));
        EXPECT_EQ(Require(Preview().GetData()).lods.size(), 1u);

        Click(kListed, "Remove levels");

        EXPECT_TRUE(Shows("Level 0: 128 triangles"));
        EXPECT_FALSE(Shows("Level 1"));
        EXPECT_TRUE(Require(Preview().GetData()).lods.empty());
    }

    TEST_F(ModelAssetInspectorTest, LevelsMadeElsewhereAreOfferedToBeReplaced) {
        UseModelFile(MakeForeignLodGlb());
        Open(kListed);
        ASSERT_TRUE(FindItem("Replace levels").has_value()) << Shown().c_str();

        Click(kListed, "Replace levels made elsewhere");

        EXPECT_TRUE(Shows("Level 2:")) << Shown().c_str();
        EXPECT_TRUE(Shows("were not made here"));
        // They are the engine's own now
        EXPECT_FALSE(FindItem("Replace levels").has_value());
    }

    TEST_F(ModelAssetInspectorTest, ARefusedModelSaysWhyInTheWindow) {
        GlbBuilder glb;
        const uint32_t triangle = glb.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        const Vector<uint8_t> file = glb.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}}}}]}}],"nodes":[{{"mesh":0}}])", triangle));
        UseModelFile(file);
        Open(kListed);

        Click(kListed, "Make levels of detail");

        EXPECT_TRUE(Shows("'assets/inspected.glb': ")) << Shown().c_str();
        EXPECT_EQ(ReadFileBytes(_dir / kListed), file);
    }

    TEST_F(ModelAssetInspectorTest, AFileThatIsNotTheAppsOwnGetsNoLevels) {
        // A root above the case's own, so the model is a lower layer's, as the engine's is in a game
        MakeDirectory(_dir / "game");
        _fileSystem.AddContentRoot(_dir / "game");
        _fileSystem.Initialize();
        const Vector<uint8_t> file = MakeGridGlb();
        UseModelFile(file);
        Open(kListed);

        Click(kListed, "Make levels of detail");

        EXPECT_FALSE(Shows("Level 1"));
        // A disabled button is not pressed, so no refusal of a press appears
        EXPECT_FALSE(Shows("content root")) << Shown().c_str();
        EXPECT_EQ(ReadFileBytes(_dir / kListed), file);
    }

}  // namespace BECore::Tests
