// The window of a material file over a document of the `doc_*` methods: its view (no ImGui), then the window itself in an ImGui context with no
// backend.

#include <BECore/AssetViewTestSupport.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/AllocCheck.h>
#include <Widgets/AssetInspector/MaterialAssetInspector.h>
#include <Widgets/AssetInspector/MaterialInspectorView.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kWaterPath = "assets/materials/water.material.xml";
        constexpr const char* kWaterFile = "assets/materials/water.material.xml";
        constexpr const char* kShader = "InspectorWater";

        constexpr const char* kPlain = R"(<!-- the pond -->
<Material>
  <parameters>
    <item name="tint" x="0.5" y="0.5" z="0.5" w="1"/>
  </parameters>
</Material>
)";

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
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item.CenterX(), item.CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        /// Opens the combo @p combo of the window and clicks its entry @p entry
        void Pick(const char* combo, StringView entry) {
            SCOPED_TRACE(String(entry).c_str());
            // A combo reports no label to the item index: it is found by its id
            const ImGuiWindow* const window = ImGui::FindWindowByName(Require(_widget->GetHost().Find(kWaterPath)).title.c_str());
            ASSERT_NE(window, nullptr);
            const ImGuiItemRecord* const box = _index.FindById(ImHashStr(combo, 0, ImHashStr("materialAsset", 0, window->ID)));
            ASSERT_NE(box, nullptr) << combo;
            ClickItem(*box);
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.window).starts_with("##Combo") && item.MatchesLabel(entry)) {
                    ClickItem(item);
                    return;
                }
            }
            ADD_FAILURE() << "no entry '" << String(entry).c_str() << "' in the combo";
        }

        void Run(PoolString command) {
            EditorCommandEvent::Emit(command);
            Settle();
        }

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
        EXPECT_EQ(Parameters(view), (Vector<String>{"+tint", "normalScale", "alphaCutoff", "metallicFactor", "roughnessFactor", "emissiveFactor"}));
        EXPECT_EQ(Textures(view), (Vector<String>{"baseColor", "normalMap"}));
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
        EXPECT_EQ(Textures(view), (Vector<String>{"baseColor", "normalMap", "+?foam"}));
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
        Click(kWaterPath, "Depth write");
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

}  // namespace BECore::Tests
