// The window of a material file over a document of the `doc_*` methods: its view (no ImGui), then the window itself in an ImGui context with no
// backend.

#include <BECore/AssetViewTargets.h>
#include <BECore/AssetViewTestSupport.h>
#include <BECore/DockTabsTestSupport.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/ShaderTestSupport.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/AssetInspector/MaterialAssetInspector.h>
#include <Widgets/AssetInspector/MaterialInspectorView.h>
#include <Widgets/AssetInspector/MaterialPreview.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/FieldDrawers/AssetPicker.h>
#include <cstring>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kWaterPath = "assets/materials/water.material.xml";
        constexpr const char* kWaterFile = "assets/materials/water.material.xml";
        constexpr const char* kProbeModel = "assets/probe.glb";
        constexpr const char* kShader = "InspectorWater";
        constexpr int kDragFrames = 4;
        constexpr int kDragPixels = 20;
        constexpr uint32_t kCubeIndices = 36;
        constexpr uint32_t kQuadIndices = 6;
        constexpr const char* kSpriteShader = "InspectorSprite";
        constexpr uint32_t kSpriteBlockBytes = 16;

        constexpr const char* kPlain = R"(<!-- the pond -->
<Material>
  <parameters>
    <item name="tint" x="0.5" y="0.5" z="0.5" w="1"/>
  </parameters>
</Material>
)";

        constexpr const char* kSunScene = R"(
<SceneManager><scenes><scene type="Scene" name="Lit"><nodes>
  <node name="Sun"><components>
    <component type="TransformComponent"/>
    <component type="DirectionalLightComponent" intensity="2"><color r="255" g="0" b="0" a="255"/></component>
  </components></node>
</nodes></scene></scenes></SceneManager>)";

        constexpr const char* kOwnShader = R"(<Material shader="InspectorWater">
  <parameters>
    <item name="speed" x="2"/>
    <item name="old" x="7"/>
  </parameters>
  <textures>
    <item name="foam" spriteId="Foam"/>
  </textures>
</Material>
)";

        constexpr const char* kSprite = R"(<Material shader="InspectorSprite">
  <parameters>
    <item name="color" x="1" y="0" z="0" w="1"/>
  </parameters>
</Material>
)";

        /// The names of the rows, a `+` before one the file sets and a `?` before one the shader does not have
        template <typename TRow, typename TName>
        Vector<String> NamesOf(const Vector<TRow>& rows, TName name) {
            Vector<String> names;
            for (const TRow& row : rows) {
                names.push_back(Format("{}{}{}", row.set ? "+" : "", row.unknown ? "?" : "", name(row)));
            }
            return names;
        }

        Vector<String> Parameters(const MaterialInspectorView& view) {
            return NamesOf(view.GetParameters(), [](const MaterialEdits::ParameterRow& row) { return row.values.name.ToStringView(); });
        }

        Vector<String> Textures(const MaterialInspectorView& view) {
            return NamesOf(view.GetTextures(), [](const MaterialEdits::TextureRow& row) { return row.item.name.ToStringView(); });
        }

    }  // namespace

    class MaterialAssetInspectorTest : public AssetViewTest {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(AssetViewTest::SetUp());
            MakeDirectory(_dir / "assets" / "materials");

            CompiledShader shader;
            shader.name = kShader;
            shader.reflection.drawConstantsSize = 32;
            shader.reflection.parameters = {{.name = "tint", .offset = 0, .components = 4, .color = true}, {.name = "speed", .offset = 16, .components = 1, .defaultValue = {3.0f}}};
            shader.reflection.textureNames = {"baseColor", "foam", "shadowMap"};
            shader.reflection.textureSlots = 3;
            CompiledShader shadowed = shader;
            shadowed.name = "InspectorWaterShadowed";
            _shaders.Add(std::move(shader));
            _shaders.Add(std::move(shadowed));

            _materials = MakeUnique<MaterialDocumentSource>(_fileSystem, _shaders, CoreManager::GetResourceManager());
            _materialsHandle = _documents.Add(*_materials);
            _widget->GetHost().SetDocuments(_documents);
        }

        void TearDown() override {
            // The windows refer to the documents
            AssetViewTest::TearDown();
            CoreManager::GetRendererManager().SetRenderer({});
            EngineEnvironment::UseSceneManager({});
            _materialsHandle.Reset();
            _materials.reset();
            CoreManager::GetResourceManager().ClearCache();
        }

        void Write(StringView text) {
            WriteFile(_dir / kWaterFile, text);
        }

        /// The document of the file, as the source holds it. Use through ASSERT_NO_FATAL_FAILURE
        void OpenDocument(MaterialDocument*& document) {
            const std::expected<ContentDocument*, ControlError> opened = _documents.Open(kWaterPath);
            ASSERT_TRUE(opened.has_value()) << opened.error().message.c_str();
            document = static_cast<MaterialDocument*>(*opened);
            ASSERT_NE(document, nullptr);
        }

        MaterialAssetInspector& Inspector() {
            AssetInspectorWindow& window = Require(_widget->GetHost().Find(kWaterPath));
            EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(MaterialAssetInspector::kId).ToStringView());
            return *static_cast<MaterialAssetInspector*>(window.inspector.get());
        }

        const MaterialAsset& Asset() {
            return Inspector().GetView().GetAsset();
        }

        void ClickItem(const ImGuiItemRecord& item) {
            ClickAt(ImVec2(item.CenterX(), item.CenterY()));
        }

        void ClickAt(ImVec2 point) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        /// The window of the file's inspector
        const ImGuiWindow* Window() {
            return ImGui::FindWindowByName(Require(_widget->GetHost().Find(kWaterPath)).title.c_str());
        }

        /// The id of the child the values scroll in
        ImGuiID ValuesId() {
            const StringView title = Require(_widget->GetHost().Find(kWaterPath)).title;
            for (const ImGuiWindow* const window : ImGui::GetCurrentContext()->Windows) {
                if (StringView(window->Name).starts_with(title) && StringView(window->Name).find("/##values") != StringView::npos) {
                    return window->ID;
                }
            }
            ADD_FAILURE() << "no window of the values";
            return 0;
        }

        /// Opens the combo @p combo of the values and clicks its entry @p entry
        void Pick(const char* combo, StringView entry) {
            PickAt(ImHashStr(combo, 0, ValuesId()), entry);
        }

        /// Pick() for the combo of the preview's shape, which is above the values
        void PickShape(StringView entry) {
            const ImGuiWindow* const window = Window();
            ASSERT_NE(window, nullptr);
            PickAt(ImHashStr("Shape", 0, ImHashStr("materialAsset", 0, window->ID)), entry);
        }

        void PickAt(ImGuiID combo, StringView entry) {
            SCOPED_TRACE(String(entry).c_str());
            // A combo reports no label to the item index: it is found by its id
            const ImGuiItemRecord* const box = _index.FindById(combo);
            ASSERT_NE(box, nullptr);
            ClickItem(*box);
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.window).starts_with("##Combo") && item.MatchesLabel(entry)) {
                    ClickItem(item);
                    return;
                }
            }
            ADD_FAILURE() << "no entry '" << String(entry).c_str() << "' in the combo";
        }

        /// The id the window gives to the row @p row
        ImGuiID RowId(const char* row) {
            return ImHashStr(row, 0, ValuesId());
        }

        /// Presses on the red channel of the colour `tint`, moves to the right and leaves the button down. Use through ASSERT_NO_FATAL_FAILURE
        void DragRed() {
            const ImGuiItemRecord* const red = _index.FindById(ImHashStr("##X", 0, ImHashStr("##value", 0, RowId("tint_value"))));
            ASSERT_NE(red, nullptr);
            const ImVec2 start(red->CenterX(), red->CenterY());
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(start.x, start.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            for (int step = 1; step <= kDragFrames; ++step) {
                io.AddMousePosEvent(start.x + static_cast<float>(step * kDragPixels), start.y);
                Frame();
            }
        }

        void Release() {
            ImGui::GetIO().AddMouseButtonEvent(0, false);
            Settle();
        }

        /// Clicks the first visible item whose label holds @p part, in the window or in a popup of it
        void ClickAnywhere(StringView part) {
            SCOPED_TRACE(String(part).c_str());
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    ClickItem(item);
                    return;
                }
            }
            ADD_FAILURE() << "no item '" << String(part).c_str() << "'";
        }

        /// The red of `tint` as the resource of the file has it, which every user of the path draws
        float DrawnRed() {
            const ResourceHandle<MaterialResource> material = CoreManager::GetResourceManager().Load<MaterialResource>(kWaterPath);
            material->Prepare();
            const Span<const uint8_t> constants = material->GetConstants();
            float red = 0.0f;
            EXPECT_GE(constants.size(), sizeof(red));
            std::memcpy(&red, constants.data(), sizeof(red));
            return red;
        }

        /// From now on a renderer is the current one, with render targets and @p device; the preview draws on it
        void UseRenderer(IntrusivePtr<IGpuDevice> device) {
            _renderer = New<TargetRenderer>(_targets);
            _renderer->SetGpuDevice(std::move(device));
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void UseRecordingRenderer() {
            _device = New<RecordingGpuDevice>();
            UseRenderer(_device);
        }

        /// Puts a model of two surfaces into the resource cache under a file the picker lists
        void OfferModel() {
            WriteFile(_dir / kProbeModel, "not read by the test");
            ModelData data;
            for (int surface = 0; surface < 2; ++surface) {
                data.meshes.emplace_back().primitives.emplace_back().mesh = MakeUnitCube();
                data.nodes.emplace_back().mesh = static_cast<uint32_t>(surface);
            }
            Cache(kProbeModel, ModelResource::Create(PoolString::Intern(StringView(kProbeModel)), std::move(data)));
            SetAssetPickerFileSystem(&_fileSystem);
        }

        /// Picks what OfferModel() put there, with the shape `Model` chosen
        void PickOfferedModel() {
            Click(kWaterPath, "previewModel");
            ClickAnywhere("##assets/probe.glb");
        }

        /// The 3D draws of one more frame
        const Vector<RecordedDraw>& Drawn() {
            _device->NewFrame();
            _device->commands.clear();
            _device->draws.clear();
            Frame();
            EXPECT_TRUE(_device->errors.empty()) << (_device->errors.empty() ? "" : _device->errors.front().c_str());
            return _device->draws;
        }

        /// The one draw of a frame; empty when the frame drew none or several
        RecordedDraw DrawnShape() {
            const Vector<RecordedDraw>& draws = Drawn();
            EXPECT_EQ(draws.size(), 1u);
            return draws.size() == 1 ? draws.front() : RecordedDraw{};
        }

        /// Adds the sprite shader to the documents' library and to the engine's, which the resource of a file asks
        void AddSpriteShader() {
            _shaders.Add(MakeCookedSprite(kSpriteShader, kSpriteBlockBytes));
            CoreManager::GetShaderLibrary().Add(MakeCookedSprite(kSpriteShader, kSpriteBlockBytes));
        }

        /// The draw of a sprite material in one more frame; empty when the frame held none
        Optional<DrawCall> PictureDraw() {
            _renderer->ClearCalls();
            Frame();
            for (const DrawCall& call : _renderer->calls) {
                if (call.material != nullptr) {
                    return call;
                }
            }
            return std::nullopt;
        }

        /// Whether an item of the window has @p part in its label
        bool HasItem(StringView part) const {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.label.find(part.data(), 0, part.size()) != String::npos) {
                    return true;
                }
            }
            return false;
        }

        /// The combo of the preview's shape; null without one. Use in a frame of an open window
        const ImGuiItemRecord* ShapeCombo() {
            return _index.FindById(ImHashStr("Shape", 0, ImHashStr("materialAsset", 0, Window()->ID)));
        }

        /// The slider of the first per-sprite value of a sprite material's preview; null without one
        const ImGuiItemRecord* FirstValueSlider() {
            const ImGuiWindow* const window = Window();
            if (window == nullptr) {
                return nullptr;
            }
            const int first = 0;
            const ImGuiID values = ImHashStr("Values", 0, ImHashStr("materialAsset", 0, window->ID));
            return _index.FindById(ImHashStr("", 0, ImHashData(&first, sizeof(first), values)));
        }

        /// The item of the picture of the preview; null without one
        const ImGuiItemRecord* PictureItem() const {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find("##view") != String::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// Its middle
        Optional<ImVec2> Picture() const {
            const ImGuiItemRecord* const item = PictureItem();
            return item != nullptr ? Optional<ImVec2>(ImVec2(item->CenterX(), item->CenterY())) : std::nullopt;
        }

        void Run(PoolString command) {
            EditorCommandEvent::Emit(command);
            Settle();
        }

        TargetTally _targets;
        IntrusivePtr<TargetRenderer> _renderer;
        IntrusivePtr<RecordingGpuDevice> _device;
        ShaderLibrary _shaders;
        ContentDocuments _documents;
        UniquePtr<MaterialDocumentSource> _materials;
        ContentDocumentsHandle _materialsHandle;
    };

    TEST_F(MaterialAssetInspectorTest, TheViewOfTheLitSurfaceListsItsValuesAndNoFamilyMember) {
        Write(kPlain);
        MaterialDocument* document = nullptr;
        ASSERT_NO_FATAL_FAILURE(OpenDocument(document));

        MaterialInspectorView view;
        EXPECT_TRUE(view.Sync(*document));
        EXPECT_FALSE(view.Sync(*document)) << "nothing moved";
        EXPECT_EQ(Parameters(view), (Vector<String>{"+tint", "normalScale", "alphaCutoff", "metallicFactor", "roughnessFactor", "emissiveFactor", "occlusionStrength", "translucency"}));
        EXPECT_EQ(Textures(view), (Vector<String>{"baseColor", "normalMap", "metallicRoughnessMap", "occlusionMap", "emissiveMap"}));
        EXPECT_EQ(view.GetShaderNames(), (Vector<ShaderId>{PoolString::Intern(StringView(kShader))}));
        EXPECT_TRUE(view.GetShaderError().empty());
    }

    TEST_F(MaterialAssetInspectorTest, TheViewOfAShaderListsItsNamesAndThenTheFilesOwn) {
        Write(kOwnShader);
        MaterialDocument* document = nullptr;
        ASSERT_NO_FATAL_FAILURE(OpenDocument(document));

        MaterialInspectorView view;
        view.Sync(*document);
        EXPECT_EQ(Parameters(view), (Vector<String>{"tint", "+speed", "+?old"}));
        EXPECT_EQ(Textures(view), (Vector<String>{"baseColor", "+foam"})) << "the shadow map is the renderer's";

        ContentAddress shader;
        shader.path = "shader";
        ASSERT_TRUE(document->Set(shader, PropertyValue(String())).has_value());
        EXPECT_TRUE(view.Sync(*document));
        EXPECT_EQ(Textures(view), (Vector<String>{"baseColor", "normalMap", "metallicRoughnessMap", "occlusionMap", "emissiveMap", "+?foam"}));
    }

    TEST_F(MaterialAssetInspectorTest, TheViewOfAShaderNoLayerHasSaysSoAndKeepsTheFilesNames) {
        Write(R"(<Material shader="NoLayerHasThis"><parameters><item name="speed" x="2"/></parameters></Material>)");
        MaterialDocument* document = nullptr;
        ASSERT_NO_FATAL_FAILURE(OpenDocument(document));

        MaterialInspectorView view;
        view.Sync(*document);
        EXPECT_NE(view.GetShaderError().find("NoLayerHasThis"), StringView::npos);
        EXPECT_EQ(Parameters(view), (Vector<String>{"+speed"}));
    }

    TEST_F(MaterialAssetInspectorTest, TheListOfAnOpenWindowFollowsAReplacedShader) {
        Write(kOwnShader);
        Open(kWaterPath);
        ASSERT_EQ(Parameters(Inspector().GetView()), (Vector<String>{"tint", "+speed", "+?old"}));

        CompiledShader next;
        next.name = kShader;
        next.reflection.drawConstantsSize = 32;
        next.reflection.parameters = {{.name = "old", .offset = 0, .components = 1}, {.name = "added", .offset = 4, .components = 1}};
        _shaders.Replace(std::move(next));
        Settle();

        EXPECT_EQ(Parameters(Inspector().GetView()), (Vector<String>{"+old", "added", "+?speed"}));
        EXPECT_EQ(Textures(Inspector().GetView()), (Vector<String>{"+?foam"}));
        EXPECT_FALSE(Inspector().HasUnsavedEdits());
    }

    TEST_F(MaterialAssetInspectorTest, APickIsAStepThatSavesAndIsUndone) {
        Write(kPlain);
        Open(kWaterPath);
        ASSERT_NE(Inspector().GetDocument(), nullptr) << String(Inspector().GetRefusal()).c_str();
        EXPECT_FALSE(Inspector().HasUnsavedEdits());

        ASSERT_NO_FATAL_FAILURE(Pick("Shader", kShader));
        EXPECT_EQ(Asset().shader.ToStringView(), kShader);
        EXPECT_TRUE(Inspector().HasUnsavedEdits());
        EXPECT_TRUE(Shows("unsaved changes"));
        Pick("Cull", "None");
        Pick("Blend", "Add");
        ClickAnywhere("Depth write");
        EXPECT_EQ(Asset().cull, CullMode::None);
        EXPECT_EQ(Asset().blend, BlendMode::Add);
        EXPECT_FALSE(Asset().depthWrite);
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 4u) << "a pick is one step";

        Run(EditorCommandIds::kEditUndo);
        EXPECT_TRUE(Asset().depthWrite);
        EXPECT_EQ(Asset().blend, BlendMode::Add);

        Click(kWaterPath, "Save");
        EXPECT_FALSE(Inspector().HasUnsavedEdits());
        const String saved = ReadFile(_dir / kWaterFile);
        EXPECT_NE(saved.find(R"(shader="InspectorWater")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("the pond"), String::npos) << "comments stay";
    }

    TEST_F(MaterialAssetInspectorTest, AFileThatDoesNotReadShowsWhyUntilItDoes) {
        Write("<Material cull=\"Sideways\"/>");
        Open(kWaterPath);
        EXPECT_EQ(Inspector().GetDocument(), nullptr);
        EXPECT_TRUE(Shows("Sideways"));

        Write(kPlain);
        ChangeFiles();
        EXPECT_NE(Inspector().GetDocument(), nullptr) << String(Inspector().GetRefusal()).c_str();
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsTarget(Inspector())) << "the focused window takes the target without a new focus";
    }

    TEST_F(MaterialAssetInspectorTest, ADragShowsInTheResourceAtOnceAndIsOneStep) {
        Write(kPlain);
        Open(kWaterPath);
        const float before = DrawnRed();

        ASSERT_NO_FATAL_FAILURE(DragRed());
        const float during = DrawnRed();
        EXPECT_GT(during, before) << "the resource follows while the item is held";
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 0u) << "no step until it is let go";
        EXPECT_FALSE(Inspector().HasUnsavedEdits());

        Release();
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 1u);
        EXPECT_TRUE(Inspector().HasUnsavedEdits());
        EXPECT_EQ(DrawnRed(), during);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(DrawnRed(), before);
    }

    TEST_F(MaterialAssetInspectorTest, AWindowClosedMidGestureGivesTheDocumentBack) {
        Write(kPlain);
        Open(kWaterPath);
        const float before = DrawnRed();
        ASSERT_NO_FATAL_FAILURE(DragRed());
        ASSERT_NE(DrawnRed(), before);

        Close(kWaterPath);
        EXPECT_EQ(DrawnRed(), before);
        Release();
    }

    TEST_F(MaterialAssetInspectorTest, AWindowCollapsedMidGestureGivesTheDocumentBack) {
        Write(kPlain);
        Open(kWaterPath);
        const float before = DrawnRed();
        ASSERT_NO_FATAL_FAILURE(DragRed());
        ASSERT_NE(DrawnRed(), before);

        ImGui::SetWindowCollapsed(Require(_widget->GetHost().Find(kWaterPath)).title.c_str(), true);
        Settle();
        EXPECT_EQ(DrawnRed(), before);
        Release();

        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(Inspector().HasUnsavedEdits());
    }

    TEST_F(MaterialAssetInspectorTest, AWriteByAnotherWriterDuringAGestureWins) {
        Write(kPlain);
        Open(kWaterPath);
        ASSERT_NO_FATAL_FAILURE(DragRed());

        ContentAddress red;
        red.path = "parameters.tint.r";
        ASSERT_TRUE(Inspector().GetDocument()->Set(red, PropertyValue(0.125)).has_value());
        Settle();
        Release();

        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 1u) << "the other writer's alone";
        EXPECT_EQ(Asset().parameters.front().x, 0.125f);
        const ResourceHandle<MaterialResource> material = CoreManager::GetResourceManager().Load<MaterialResource>(kWaterPath);
        EXPECT_EQ(material->GetAsset().parameters.front().x, 0.125f);
    }

    TEST_F(MaterialAssetInspectorTest, AShaderReplacedDuringAGestureGivesTheDocumentBack) {
        Write(kPlain);
        Open(kWaterPath);
        const float before = DrawnRed();
        ASSERT_NO_FATAL_FAILURE(DragRed());
        ASSERT_NE(DrawnRed(), before);

        CompiledShader next;
        next.name = kShader;
        _shaders.Replace(std::move(next));
        Settle();
        Release();

        EXPECT_EQ(DrawnRed(), before);
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 0u);
    }

    TEST_F(MaterialAssetInspectorTest, AValueTypedIntoAFieldOutlivesThePickThatLeavesIt) {
        Write(kPlain);
        Open(kWaterPath);
        const float before = DrawnRed();

        const ImGuiItemRecord* const red = _index.FindById(ImHashStr("##X", 0, ImHashStr("##value", 0, RowId("tint_value"))));
        ASSERT_NE(red, nullptr);
        // A double click turns the drag into a text field with its number selected
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(red->CenterX(), red->CenterY());
        Frame();
        for (int click = 0; click < 2; ++click) {
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
        }
        io.AddInputCharactersUTF8("0.25");
        Settle();
        ASSERT_EQ(Inspector().GetHistory().GetStepCount(), 0u) << "the field still has the keyboard";
        ASSERT_LT(DrawnRed(), before) << "the typed number is held";

        // One click both leaves the field and ticks the box
        ClickAnywhere("Depth test");

        EXPECT_FALSE(Asset().depthTest);
        ASSERT_FALSE(Asset().parameters.empty());
        EXPECT_EQ(Asset().parameters.front().x, 0.25f);
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 2u);
    }

    TEST_F(MaterialAssetInspectorTest, AValueTypedIntoOneFieldAndADragOfAnotherAreAStepEach) {
        Write(kPlain);
        Open(kWaterPath);
        const ImGuiItemRecord* const red = _index.FindById(ImHashStr("##X", 0, ImHashStr("##value", 0, RowId("tint_value"))));
        ASSERT_NE(red, nullptr);
        // A number of one component has no label: it is the nearest such field below the colour
        const ImGuiItemRecord* below = nullptr;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.visible && item.label.empty() && item.window == red->window && item.CenterY() > red->CenterY() + 1.0f && (below == nullptr || item.CenterY() < below->CenterY())) {
                below = &item;
            }
        }
        ASSERT_NE(below, nullptr);
        const ImVec2 belowStart(below->CenterX(), below->CenterY());
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(red->CenterX(), red->CenterY());
        Frame();
        for (int click = 0; click < 2; ++click) {
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
        }
        io.AddInputCharactersUTF8("0.25");
        Settle();

        // The press that leaves the text field takes up the other one, so no frame passes with nothing held
        io.AddMousePosEvent(belowStart.x, belowStart.y);
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frame();
        for (int step = 1; step <= kDragFrames; ++step) {
            io.AddMousePosEvent(belowStart.x + static_cast<float>(step * kDragPixels), belowStart.y);
            Frame();
        }
        Release();

        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 2u);
        ASSERT_EQ(Asset().parameters.size(), 2u);
        EXPECT_EQ(Asset().parameters.front().name, "normalScale"_intern);
        EXPECT_GT(Asset().parameters.front().x, 1.0f);
        Run(EditorCommandIds::kEditUndo);
        ASSERT_EQ(Asset().parameters.size(), 1u);
        EXPECT_EQ(Asset().parameters.front().name, "tint"_intern);
        EXPECT_EQ(Asset().parameters.front().x, 0.25f);
    }

    TEST_F(MaterialAssetInspectorTest, ANumberTypedAndLeftByAnotherTabOfTheDockNodeIsOneStep) {
        constexpr const char* kOtherPath = "assets/materials/other.material.xml";
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        Write(kPlain);
        WriteFile(_dir / kOtherPath, kPlain);
        const String other = Open(kOtherPath).title;
        const String water = Open(kWaterPath).title;
        DockAsTabs(water.c_str(), other.c_str(), ImVec2(kViewWidth, kViewHeight));
        Settle();
        ClickAt(DockTabCenter(water.c_str()));

        const ImGuiItemRecord* const red = _index.FindById(ImHashStr("##X", 0, ImHashStr("##value", 0, RowId("tint_value"))));
        ASSERT_NE(red, nullptr);
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(red->CenterX(), red->CenterY());
        Frame();
        for (int click = 0; click < 2; ++click) {
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
        }
        io.AddInputCharactersUTF8("0.25");
        Settle();
        ASSERT_EQ(Inspector().GetHistory().GetStepCount(), 0u) << "the field still has the keyboard";

        ClickAt(DockTabCenter(other.c_str()));

        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 1u);
        EXPECT_TRUE(Inspector().HasUnsavedEdits());
        MaterialDocument* document = nullptr;
        ASSERT_NO_FATAL_FAILURE(OpenDocument(document));
        ASSERT_FALSE(document->GetAsset().parameters.empty());
        EXPECT_EQ(document->GetAsset().parameters.front().x, 0.25f);
    }

    TEST_F(MaterialAssetInspectorTest, AResetTakesTheItemOutByOneStep) {
        Write(kOwnShader);
        Open(kWaterPath);

        ClickAnywhere("speed_reset");
        ClickAnywhere("foam_reset");

        EXPECT_EQ(Parameters(Inspector().GetView()), (Vector<String>{"tint", "speed", "+?old"}));
        EXPECT_EQ(Textures(Inspector().GetView()), (Vector<String>{"baseColor", "foam"}));
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 2u);
    }

    TEST_F(MaterialAssetInspectorTest, ANameTheShaderLacksIsTakenOutByItsButton) {
        Write(kOwnShader);
        Open(kWaterPath);
        ASSERT_TRUE(Shows("Not in the shader"));

        ClickAnywhere("old_remove");

        EXPECT_EQ(Parameters(Inspector().GetView()), (Vector<String>{"tint", "+speed"}));
        EXPECT_FALSE(Shows("Not in the shader"));
    }

    TEST_F(MaterialAssetInspectorTest, APickedTextureTakesThePlaceOfTheSprite) {
        Write(R"(<Material><textures><item name="baseColor" spriteId="Foam"/></textures></Material>)");
        WriteFile(_dir / "assets" / "probe.png", "not read by the test");
        SetAssetPickerFileSystem(&_fileSystem);
        Open(kWaterPath);

        ClickAnywhere("baseColor_texture");
        ClickAnywhere("##assets/probe.png");

        ASSERT_EQ(Asset().textures.size(), 1u);
        EXPECT_EQ(Asset().textures.front().texturePath.ToStringView(), "assets/probe.png");
        EXPECT_TRUE(Asset().textures.front().spriteId.Empty()) << "a sprite wins over a path";
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 1u);
    }

    TEST_F(MaterialAssetInspectorTest, AWrapIsPickedOnATextureOfAPathAndOutlivesAPickOfAnother) {
        Write(R"(<Material shader="InspectorWater"><textures>
          <item name="baseColor" texturePath="assets/old.png"/>
          <item name="foam" spriteId="Foam"/>
        </textures></Material>)");
        WriteFile(_dir / "assets" / "probe.png", "not read by the test");
        SetAssetPickerFileSystem(&_fileSystem);
        Open(kWaterPath);
        EXPECT_EQ(_index.FindById(ImHashStr("Wrap U", 0, RowId("foam_wrap"))), nullptr) << "a sprite reads no wrap";

        PickAt(ImHashStr("Wrap V", 0, RowId("baseColor_wrap")), "Repeat");
        ClickAnywhere("baseColor_texture");
        ClickAnywhere("##assets/probe.png");

        ASSERT_EQ(Asset().textures.size(), 2u);
        const MaterialTexture& base = Asset().textures.front();
        EXPECT_EQ(base.texturePath.ToStringView(), "assets/probe.png");
        EXPECT_EQ(base.wrapU, TextureWrap::Clamp);
        EXPECT_EQ(base.wrapV, TextureWrap::Repeat);
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 2u);
    }

    TEST_F(MaterialAssetInspectorTest, ASteadyFrameAllocatesNothing) {
        Write(kOwnShader);
        Open(kWaterPath);
        Settle();

        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(MaterialAssetInspectorTest, TheShapeThatIsPickedIsDrawnWithNoStepOfTheDocument) {
        Write(kPlain);
        UseRecordingRenderer();
        Open(kWaterPath);
        ASSERT_TRUE(Picture().has_value());
        EXPECT_GT(DrawnShape().indexCount, kCubeIndices) << "a sphere first";

        ASSERT_NO_FATAL_FAILURE(PickShape("Cube"));
        EXPECT_EQ(DrawnShape().indexCount, kCubeIndices);
        PickShape("Quad");
        EXPECT_EQ(DrawnShape().indexCount, kQuadIndices);

        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(Inspector().HasUnsavedEdits());
    }

    TEST_F(MaterialAssetInspectorTest, APickedModelShowsTheMaterialInPlaceOfAShape) {
        Write(kPlain);
        OfferModel();
        UseRecordingRenderer();
        Open(kWaterPath);

        ASSERT_NO_FATAL_FAILURE(PickShape("Model"));
        EXPECT_TRUE(Shows(MaterialPreview::kNoModel));
        EXPECT_FALSE(Picture().has_value());

        PickOfferedModel();

        EXPECT_TRUE(Picture().has_value());
        EXPECT_EQ(Drawn().size(), 2u);
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(Inspector().HasUnsavedEdits());
    }

    TEST_F(MaterialAssetInspectorTest, AShortWindowShrinksThePictureAndDoesNotScroll) {
        Write(kPlain);
        UseRecordingRenderer();
        const AssetInspectorWindow& window = Open(kWaterPath);
        const ImGuiItemRecord& before = Require(PictureItem());
        const float tall = before.maxY - before.minY;

        constexpr float kShortHeight = 520.0f;
        ImGui::SetWindowSize(window.title.c_str(), ImVec2(kViewWidth, kShortHeight));
        Settle();

        const ImGuiItemRecord& after = Require(PictureItem());
        EXPECT_LT(after.maxY - after.minY, tall);
        const ImGuiWindow* const frame = Window();
        ASSERT_NE(frame, nullptr);
        EXPECT_EQ(frame->ScrollMax.y, 0.0f) << "the values have their room without it";
    }

    TEST_F(MaterialAssetInspectorTest, ADragOnThePictureTurnsTheViewAndWritesNothing) {
        Write(kPlain);
        UseRecordingRenderer();
        Open(kWaterPath);
        const Mat4 before = DrawnShape().ConstantsAs<FrameConstants>(ConstantsSlot::Frame).viewProjection;
        const ImGuiWindow* const window = Window();
        ASSERT_NE(window, nullptr);
        const ImVec2 place = window->Pos;
        const Optional<ImVec2> picture = Picture();
        ASSERT_TRUE(picture.has_value());

        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(picture->x, picture->y);
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frame();
        io.AddMousePosEvent(picture->x + static_cast<float>(kDragPixels), picture->y);
        Frame();
        Release();

        const Mat4 after = DrawnShape().ConstantsAs<FrameConstants>(ConstantsSlot::Frame).viewProjection;
        EXPECT_NE(std::memcmp(&after, &before, sizeof(Mat4)), 0);
        EXPECT_EQ(window->Pos.x, place.x);
        EXPECT_EQ(window->Pos.y, place.y);
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(Inspector().HasUnsavedEdits());
    }

    TEST_F(MaterialAssetInspectorTest, ADragOnAValueChangesThePictureWhileItIsHeld) {
        Write(kPlain);
        UseRecordingRenderer();
        Open(kWaterPath);
        const float before = DrawnShape().InstanceAs<InstanceData>(0).tint.x;

        ASSERT_NO_FATAL_FAILURE(DragRed());

        EXPECT_GT(DrawnShape().InstanceAs<InstanceData>(0).tint.x, before);
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), 0u);
        Release();
    }

    TEST_F(MaterialAssetInspectorTest, TheLightOfTheActiveSceneLightsThePicture) {
        Write(kPlain);
        UseRecordingRenderer();
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kSunScene));
        const IntrusivePtr<SceneManager> scenes = LoadTestScenes(deserializer);
        scenes->Initialize();
        EngineEnvironment::UseSceneManager(scenes);
        Open(kWaterPath);

        const Vec4 lit = DrawnShape().ConstantsAs<FrameConstants>(ConstantsSlot::Frame).lightColor;
        EXPECT_EQ(lit.x, 2.0f);
        EXPECT_EQ(lit.y, 0.0f);

        SceneNode& sun = Require(FindNodeBelow(Require(scenes->GetActiveScene()).GetRootNode(), "Sun"));
        Require(sun.GetComponent<DirectionalLightComponent>())._intensity = 3.0f;
        EXPECT_EQ(DrawnShape().ConstantsAs<FrameConstants>(ConstantsSlot::Frame).lightColor.x, 3.0f);
    }

    TEST_F(MaterialAssetInspectorTest, WithoutA3DRendererTheReasonStandsAndTheValuesStayEditable) {
        Write(kPlain);
        UseRenderer({});
        Open(kWaterPath);
        EXPECT_TRUE(Shows("cannot draw in 3D"));
        EXPECT_FALSE(Picture().has_value());

        ASSERT_NO_FATAL_FAILURE(Pick("Cull", "None"));
        EXPECT_EQ(Asset().cull, CullMode::None);
    }

    TEST_F(MaterialAssetInspectorTest, AFileNeverReadHasNoPictureAndOneThatStopsReadingKeepsIt) {
        constexpr const char* kBroken = "<Material cull=\"Sideways\"/>";
        Write(kBroken);
        UseRecordingRenderer();
        Open(kWaterPath);
        EXPECT_FALSE(Picture().has_value());
        EXPECT_EQ(_targets.asked, 0);

        Write(kPlain);
        ChangeFiles();
        ASSERT_TRUE(Picture().has_value());

        Write(kBroken);
        ChangeFiles();
        EXPECT_TRUE(Picture().has_value());
        EXPECT_EQ(Drawn().size(), 1u);
    }

    TEST_F(MaterialAssetInspectorTest, ClosingReleasesTheTargetInNoFrameThatShowedIt) {
        Write(kPlain);
        UseRecordingRenderer();
        Open(kWaterPath);
        ASSERT_EQ(_targets.alive, 1);

        Close(kWaterPath);

        EXPECT_EQ(_targets.alive, 0);
        EXPECT_EQ(_targets.releasedInTheFrameThatShowedIt, 0);
    }

    TEST_F(MaterialAssetInspectorTest, ASpriteShaderTurnsTheShapeIntoAPictureWhoseValuesAreTriedWithNoStep) {
        AddSpriteShader();
        Write(kPlain);
        UseRecordingRenderer();
        _renderer->canDrawMaterials = true;
        SetAssetPickerFileSystem(&_fileSystem);
        Open(kWaterPath);
        EXPECT_EQ(Drawn().size(), 1u) << "a surface material is on its shape";
        EXPECT_FALSE(PictureDraw().has_value());
        EXPECT_NE(ShapeCombo(), nullptr);
        EXPECT_EQ(FirstValueSlider(), nullptr);

        ASSERT_NO_FATAL_FAILURE(Pick("Shader", kSpriteShader));
        const size_t steps = Inspector().GetHistory().GetStepCount();
        EXPECT_EQ(ShapeCombo(), nullptr);
        EXPECT_TRUE(HasItem("pattern_texture"));
        EXPECT_FALSE(HasItem("sprite_texture")) << "the engine binds what is drawn";
        EXPECT_TRUE(Picture().has_value());
        EXPECT_TRUE(Drawn().empty());
        const Optional<DrawCall> before = PictureDraw();
        ASSERT_TRUE(before.has_value());
        EXPECT_EQ(before->data.front().values.x, 0.0f);

        const ImGuiItemRecord* const slider = FirstValueSlider();
        ASSERT_NE(slider, nullptr);
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(slider->maxX - 1.0f, slider->CenterY());
        Frame();
        io.AddMouseButtonEvent(0, true);
        Frame();
        Release();

        const Optional<DrawCall> after = PictureDraw();
        ASSERT_TRUE(after.has_value());
        EXPECT_GT(after->data.front().values.x, 0.0f);
        EXPECT_EQ(Inspector().GetHistory().GetStepCount(), steps);
    }

    TEST_F(MaterialAssetInspectorTest, ARendererWithoutMaterialsSaysThatThePictureIsPlain) {
        AddSpriteShader();
        Write(kSprite);
        UseRecordingRenderer();
        Open(kWaterPath);

        EXPECT_TRUE(Shows(MaterialPreview::kNoMaterials));
        EXPECT_TRUE(Picture().has_value());
        EXPECT_FALSE(PictureDraw().has_value());
    }

    TEST_F(MaterialAssetInspectorTest, ASteadyFrameOfASpriteMaterialAllocatesNothing) {
        AddSpriteShader();
        Write(kSprite);
        UseRenderer(New<QuietFrameDevice>());
        _renderer->canDrawMaterials = true;
        Open(kWaterPath);
        Settle();
        ASSERT_TRUE(PictureDraw().has_value());
        ASSERT_TRUE(PictureDraw().has_value());

        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                _renderer->ClearCalls();
                Frame();
            }
        });
    }

    TEST_F(MaterialAssetInspectorTest, ASteadyFrameWithAPictureAllocatesNothing) {
        Write(kOwnShader);
        UseRenderer(New<QuietFrameDevice>());
        Open(kWaterPath);
        Settle();
        ASSERT_TRUE(Picture().has_value());

        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(MaterialAssetInspectorTest, ASteadyFrameWithAPickedModelAllocatesNothing) {
        Write(kPlain);
        OfferModel();
        UseRenderer(New<QuietFrameDevice>());
        Open(kWaterPath);
        ASSERT_NO_FATAL_FAILURE(PickShape("Model"));
        PickOfferedModel();
        Settle();
        ASSERT_TRUE(Picture().has_value());

        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
