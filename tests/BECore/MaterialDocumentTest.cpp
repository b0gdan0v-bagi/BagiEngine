// A `.material.xml` edited as data, over a content root and a shader library of the test's own, so no shader tool runs.

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Renderer/Material/MaterialDocument.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentFindings.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kShader = "MaterialDocumentWater";

        constexpr const char* kFile = R"(<!-- the water of the pond -->
<Material shader="MaterialDocumentWater" cull="None">
  <parameters>
    <!-- half see-through -->
    <item name="tint" x="0.25" y="0.5" z="0.75" w="0.5" />
    <item name="ghost" x="7" />
  </parameters>
  <textures>
    <item name="foam" spriteId="Foam" />
  </textures>
</Material>
)";

        constexpr StringView kPath = "assets/water.material.xml";

        ContentAddress At(StringView path) {
            ContentAddress address;
            address.path = String(path);
            return address;
        }

    }  // namespace

    class MaterialDocumentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = AbsoluteNormalPath(TestTempDirectory("BagiEngineMaterialDocumentTest"));
            MakeEmptyDirectory(_base);
            MakeDirectory(_base / "assets");
            WriteFile(File(), kFile);
            _fileSystem.AddContentRoot(_base);
            _fileSystem.Initialize();

            CompiledShader shader;
            shader.name = kShader;
            shader.reflection.drawConstantsSize = 32;
            shader.reflection.parameters = {{.name = "tint", .offset = 0, .components = 4, .color = true}, {.name = "speed", .offset = 16, .components = 1, .defaultValue = {3.0f}}};
            shader.reflection.textureNames = {"baseColor", "foam", "shadowMap", "ambientOcclusionMap"};
            shader.reflection.textureSlots = 4;
            _shaders.Add(std::move(shader));

            _document = MakeUnique<MaterialDocument>(_fileSystem, _shaders, "assets/water.material.xml"_intern);
        }

        void TearDown() override {
            RemoveDirectory(_base);
        }

        Path File() const {
            return _base / "assets" / "water.material.xml";
        }

        /// The value at @p path as text, or the code of the refusal
        String Get(StringView path) {
            const std::expected<PropertyValue, ControlError> value = _document->Get(At(path));
            if (!value) {
                return value.error().code;
            }
            String json;
            JsonWriter writer(json);
            WritePropertyValue(writer, *value);
            return json;
        }

        /// Empty, or the code of the refusal
        String Write(StringView path, const PropertyValue& value) {
            const std::expected<void, ControlError> written = _document->Set(At(path), value);
            return written ? String() : written.error().code;
        }

        String Set(StringView path, const char* text) {
            return Write(path, PropertyValue(String(text)));
        }

        String Set(StringView path, double number) {
            return Write(path, PropertyValue(number));
        }

        String Snapshot(StringView path = {}) {
            String json;
            JsonWriter writer(json);
            const std::expected<void, ControlError> written = _document->WriteSnapshot(At(path), writer);
            return written ? json : written.error().code;
        }

        /// `changed` or `same` for a put that was taken, or the code of the refusal
        String Put(StringView path, StringView json) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(json).has_value()) << String(json).c_str();
            const std::expected<bool, ControlError> changed = _document->Put(At(path), JsonView(tape, 0));
            return changed ? String(*changed ? "changed" : "same") : String(changed.error().code);
        }

        String Saved() {
            const auto notes = _document->Save();
            EXPECT_TRUE(notes.has_value()) << (notes ? "" : notes.error().message.c_str());
            return ReadFile(File());
        }

        Path _base;
        FileSystem _fileSystem;
        ShaderLibrary _shaders;
        UniquePtr<MaterialDocument> _document;
    };

    TEST_F(MaterialDocumentTest, AnAddressNamesAFieldAComponentOrATexture) {
        EXPECT_EQ(Get("shader"), R"("MaterialDocumentWater")");
        EXPECT_EQ(Get("cull"), R"("None")");
        EXPECT_EQ(Get("blend"), R"("Alpha")");
        EXPECT_EQ(Get("depthTest"), "true");
        EXPECT_EQ(Get("parameters.tint.y"), "0.5");
        EXPECT_EQ(Get("parameters.tint.a"), "0.5");
        // Not listed: the shader's default
        EXPECT_EQ(Get("parameters.speed"), "3.0");
        EXPECT_EQ(Get("parameters.ghost.x"), "7.0");
        EXPECT_EQ(Get("textures.foam.spriteId"), R"("Foam")");
        EXPECT_EQ(Get("textures.baseColor.texturePath"), R"("")");

        EXPECT_EQ(Get("parameters.tint"), "not_a_value");
        EXPECT_EQ(Get("parameters"), "not_a_value");
        EXPECT_EQ(Get("textures.foam"), "not_a_value");
        EXPECT_EQ(Get("parameters.speed.y"), "not_found");
        EXPECT_EQ(Get("parameters.unheardOf"), "not_found");
        EXPECT_EQ(Get("textures.shadowMap.texturePath"), "not_found");
        EXPECT_EQ(Get("textures.ambientOcclusionMap.texturePath"), "not_found");
        EXPECT_EQ(Get("textures.foam.name"), "not_found");
        EXPECT_EQ(Get("name"), "not_found");
        EXPECT_EQ(Get("parameters[0]"), "not_found");
        ContentAddress withNode = At("cull");
        withNode.node = SceneNodeRef{};
        EXPECT_EQ(_document->Get(withNode).error().code, "invalid_params");
    }

    TEST_F(MaterialDocumentTest, ARefusedWriteChangesNothing) {
        const String stranger = FreshText("NoSuchShader");
        EXPECT_EQ(Set("shader", stranger.c_str()), "out_of_range");
        EXPECT_EQ(Set("shader", 1.0), "type_mismatch");
        EXPECT_EQ(Set("cull", "Sideways"), "out_of_range");
        EXPECT_EQ(Set("parameters.speed", "fast"), "type_mismatch");
        EXPECT_EQ(Set("parameters.speed", 1e300), "out_of_range");
        EXPECT_EQ(Set("parameters.tint", 1.0), "not_a_value");
        EXPECT_EQ(Set("parameters.unheardOf", 1.0), "not_found");
        EXPECT_EQ(Set("textures.shadowMap.texturePath", "assets/a.png"), "not_found");
        EXPECT_EQ(Set("textures.unheardOf.spriteId", "Foam"), "not_found");
        EXPECT_FALSE(PoolString::Find(StringView(stranger)).has_value());

        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
    }

    TEST_F(MaterialDocumentTest, APreviewShowsInTheResourceAndIsNoStep) {
        const ResourceHandle<MaterialResource> resource(MaterialResource::Create("assets/water.material.xml"_intern, {}));
        ASSERT_TRUE(_document->Refresh().has_value());
        _document->Follow(resource);
        const MaterialAsset current = resource->GetAsset();
        MaterialAsset dragged = current;
        dragged.cull = CullMode::Back;

        _document->Preview(dragged);

        EXPECT_EQ(resource->GetAsset().cull, CullMode::Back);
        EXPECT_EQ(Get("cull"), R"("None")");
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
        _document->Preview(current);
        EXPECT_EQ(resource->GetAsset(), current);
    }

    TEST_F(MaterialDocumentTest, AWriteAddsAnItemAndAnEmptyTextTakesItOut) {
        ASSERT_EQ(Set("parameters.speed", 5.0), "");
        ASSERT_EQ(Set("textures.baseColor.texturePath", "assets/water.png"), "");
        const String added = Saved();
        EXPECT_NE(added.find(R"(<item name="speed" x="5" />)"), String::npos) << added.c_str();
        EXPECT_NE(added.find(R"(<item name="baseColor" texturePath="assets/water.png" />)"), String::npos) << added.c_str();

        ASSERT_EQ(Set("parameters.speed", ""), "");
        ASSERT_EQ(Set("parameters.ghost", ""), "");
        ASSERT_EQ(Set("textures.foam.spriteId", ""), "");
        const String removed = Saved();
        EXPECT_EQ(removed.find("speed"), String::npos) << removed.c_str();
        EXPECT_EQ(removed.find("ghost"), String::npos) << removed.c_str();
        EXPECT_EQ(removed.find("foam"), String::npos) << removed.c_str();
        EXPECT_EQ(Get("parameters.speed"), "3.0");
        EXPECT_EQ(Get("parameters.ghost"), "not_found");
    }

    TEST_F(MaterialDocumentTest, APutReplacesAnItemAndWhatItDoesNotNameGoesBackToTheDefault) {
        ASSERT_EQ(Put("parameters.tint", R"({"x":1,"w":0.25})"), "changed");
        EXPECT_EQ(Snapshot("parameters.tint"), R"({"color":true,"components":4,"set":true,"x":1.0,"y":0.0,"z":0.0,"w":0.25})");

        ASSERT_EQ(Put("parameters.speed", "7"), "changed");
        EXPECT_EQ(Get("parameters.speed"), "7.0");
        ASSERT_EQ(Put("parameters.tint", R"({"r":0.5,"g":0.5,"b":0.5,"a":1})"), "changed");
        EXPECT_EQ(Get("parameters.tint.b"), "0.5");

        ASSERT_EQ(Put("textures.baseColor", R"({"texturePath":"assets/water.png"})"), "changed");
        EXPECT_EQ(Get("textures.baseColor.texturePath"), R"("assets/water.png")");
        ASSERT_EQ(Put("textures.foam", R"({"texturePath":"assets/foam.png"})"), "changed");
        EXPECT_EQ(Get("textures.foam.spriteId"), R"("")");
        EXPECT_EQ(Get("textures.foam.texturePath"), R"("assets/foam.png")");
    }

    TEST_F(MaterialDocumentTest, APutOfNullTakesAnItemOut) {
        ASSERT_EQ(Put("parameters.ghost", "null"), "changed");
        ASSERT_EQ(Put("parameters.tint", "null"), "changed");
        ASSERT_EQ(Put("textures.foam", "null"), "changed");
        EXPECT_EQ(Get("parameters.ghost"), "not_found");
        EXPECT_EQ(Get("parameters.tint.x"), "0.0");
        EXPECT_EQ(Get("textures.foam.spriteId"), R"("")");
        const String saved = Saved();
        EXPECT_EQ(saved.find("ghost"), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find("foam"), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find("tint"), String::npos) << saved.c_str();
        EXPECT_EQ(Put("parameters.nothing", "null"), "not_found");
    }

    TEST_F(MaterialDocumentTest, APutOfTheWholeListReplacesItAndTakesOutWhatItDoesNotName) {
        ASSERT_EQ(Put("parameters", R"({"speed":2,"tint":{"x":1}})"), "changed");
        EXPECT_EQ(Get("parameters.speed"), "2.0");
        EXPECT_EQ(Get("parameters.tint.x"), "1.0");
        EXPECT_EQ(Get("parameters.ghost"), "not_found");
        ASSERT_EQ(Put("textures", R"({"baseColor":{"spriteId":"Base"}})"), "changed");
        EXPECT_EQ(Get("textures.baseColor.spriteId"), R"("Base")");
        EXPECT_EQ(Get("textures.foam.spriteId"), R"("")");
        EXPECT_EQ(Put("parameters", "{}"), "changed");
        EXPECT_EQ(Get("parameters.speed"), "3.0");
    }

    TEST_F(MaterialDocumentTest, ARefusedPutChangesNothing) {
        const String before = Snapshot();
        EXPECT_EQ(Put("parameters", R"({"speed":2,"tint":{"q":1}})"), "not_found");
        EXPECT_EQ(Put("parameters", R"({"speed":2,"nothing":1})"), "not_found");
        EXPECT_EQ(Put("parameters.tint", "5"), "not_a_value");
        EXPECT_EQ(Put("parameters.tint", R"({"x":"high"})"), "type_mismatch");
        EXPECT_EQ(Put("parameters.tint", R"({"x":1,"r":2})"), "invalid_params");
        EXPECT_EQ(Put("parameters.speed", R"({"y":1})"), "not_found");
        EXPECT_EQ(Put("parameters.speed", R"("")"), "type_mismatch");
        EXPECT_EQ(Put("parameters", "[1]"), "type_mismatch");
        EXPECT_EQ(Put("textures.foam", R"({"colour":"x"})"), "not_found");
        EXPECT_EQ(Put("textures.shadowMap", R"({"spriteId":"x"})"), "not_found");
        EXPECT_EQ(Put("textures.foam", "3"), "type_mismatch");
        EXPECT_EQ(Put("shader", R"({"a":1})"), "type_mismatch");
        EXPECT_EQ(Put("shader", R"("NoSuchShader")"), "out_of_range");
        EXPECT_EQ(Put("nothing", "1"), "not_found");
        EXPECT_EQ(Snapshot(), before);
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
    }

    TEST_F(MaterialDocumentTest, AnEqualPutIsNoStepAndALeafPutIsASet) {
        EXPECT_EQ(Put("parameters.tint", R"({"x":0.25,"y":0.5,"z":0.75,"w":0.5})"), "same");
        EXPECT_EQ(Put("textures.foam", R"({"spriteId":"Foam"})"), "same");
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);

        ASSERT_EQ(Put("cull", R"("Front")"), "changed");
        ASSERT_EQ(Put("parameters.tint.y", "0.125"), "changed");
        EXPECT_EQ(Get("parameters.tint.y"), "0.125");
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 2u);
    }

    TEST_F(MaterialDocumentTest, APutIsOneStepThatUndoTakesBack) {
        const String first = Snapshot();
        ASSERT_EQ(Put("parameters", R"({"speed":2})"), "changed");
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 1u);

        ASSERT_TRUE(_document->Undo().has_value());
        EXPECT_EQ(Snapshot(), first);
        ASSERT_TRUE(_document->Redo().has_value());
        EXPECT_EQ(Get("parameters.speed"), "2.0");
    }

    TEST_F(MaterialDocumentTest, AMaterialHasNoListToInsertIntoOrRemoveFrom) {
        const std::expected<ListEditResult, ControlError> inserted = _document->ListInsert(At("parameters"), std::nullopt, {}, std::nullopt);
        const std::expected<ListEditResult, ControlError> removed = _document->ListRemove(At("parameters"), 0);
        ASSERT_FALSE(inserted.has_value());
        ASSERT_FALSE(removed.has_value());
        EXPECT_EQ(inserted.error().code, "not_editable");
        EXPECT_EQ(removed.error().code, "not_editable");
        EXPECT_NE(inserted.error().message.find("no list"), String::npos) << inserted.error().message.c_str();
    }

    TEST_F(MaterialDocumentTest, ASaveKeepsTheCommentsAndTheOrderOfTheFile) {
        ASSERT_EQ(Set("parameters.tint.x", 0.125), "");
        ASSERT_EQ(Set("blend", "Add"), "");

        const String saved = Saved();

        String expected = kFile;
        expected.replace(expected.find(R"(x="0.25")"), 8, R"(x="0.125")");
        expected.replace(expected.find(R"(cull="None")"), 11, R"(cull="None" blend="Add")");
        EXPECT_EQ(saved, expected);
    }

    TEST_F(MaterialDocumentTest, AWrapIsSavedAsItsOwnAttributeAndLeftOutAtClamp) {
        ASSERT_EQ(Set("textures.foam.wrapU", "Repeat"), "");
        String expected = kFile;
        expected.replace(expected.find(R"(spriteId="Foam")"), 15, R"(spriteId="Foam" wrapU="Repeat")");
        EXPECT_EQ(Saved(), expected);

        ASSERT_EQ(Set("textures.foam.wrapU", "Clamp"), "");
        EXPECT_EQ(Saved(), kFile);
    }

    TEST_F(MaterialDocumentTest, AWrapStaysOverAChangeOfThePictureAndGoesWithTheItem) {
        EXPECT_EQ(Get("textures.baseColor.wrapV"), R"("Clamp")");
        EXPECT_EQ(Set("textures.foam.wrapV", "Tile"), "out_of_range");
        // No picture, so there is no item to keep it
        ASSERT_EQ(Set("textures.baseColor.wrapV", "Mirror"), "");
        EXPECT_EQ(Get("textures.baseColor.wrapV"), R"("Clamp")");
        EXPECT_FALSE(_document->HasUnsavedEdits());

        ASSERT_EQ(Set("textures.foam.wrapV", "Mirror"), "");
        ASSERT_EQ(Set("textures.foam.texturePath", "assets/foam.png"), "");
        ASSERT_EQ(Set("textures.foam.spriteId", ""), "");
        EXPECT_EQ(Get("textures.foam.wrapV"), R"("Mirror")");

        // A put replaces the item whole
        ASSERT_EQ(Put("textures.foam", R"({"texturePath":"assets/foam.png","wrapU":"Repeat"})"), "changed");
        EXPECT_EQ(Snapshot("textures.foam"), R"({"set":true,"spriteId":"","texturePath":"assets/foam.png","wrapU":"Repeat","wrapV":"Clamp"})");
        EXPECT_EQ(Put("textures.foam", R"({"texturePath":"assets/foam.png","wrapU":"Tile"})"), "out_of_range");
        EXPECT_EQ(Get("textures.foam.wrapU"), R"("Repeat")");

        ASSERT_EQ(Set("textures.foam.texturePath", ""), "");
        EXPECT_EQ(Get("textures.foam.wrapU"), R"("Clamp")");
    }

    TEST_F(MaterialDocumentTest, TheSnapshotIsTheInterfaceOfTheShaderAndWhatTheFileAddsToIt) {
        const JsonDoc whole(Snapshot());
        const JsonView root = whole.Root();
        EXPECT_EQ(StringOf(root, "shader"), kShader);
        EXPECT_EQ(StringOf(root, "cull"), "None");
        const JsonView parameters = MemberOf(root, "parameters");
        EXPECT_EQ(RawOf(MemberOf(parameters, "tint"), "color"), "true");
        EXPECT_EQ(RawOf(MemberOf(parameters, "speed"), "set"), "false");
        EXPECT_EQ(RawOf(MemberOf(parameters, "speed"), "x"), "3.0");
        EXPECT_EQ(RawOf(MemberOf(parameters, "ghost"), "unknown"), "true");
        const JsonView textures = MemberOf(root, "textures");
        EXPECT_EQ(StringOf(MemberOf(textures, "foam"), "spriteId"), "Foam");
        EXPECT_EQ(RawOf(MemberOf(textures, "baseColor"), "set"), "false");
        EXPECT_EQ(Snapshot().find("shadowMap"), String::npos);
        EXPECT_EQ(Snapshot().find("shaderError"), String::npos);

        const JsonDoc speed(Snapshot("parameters.speed"));
        EXPECT_EQ(Snapshot("parameters.speed"), "3.0");
        EXPECT_EQ(Snapshot("parameters.tint"), R"({"color":true,"components":4,"set":true,"x":0.25,"y":0.5,"z":0.75,"w":0.5})");
        EXPECT_EQ(Snapshot("textures.foam"), R"({"set":true,"spriteId":"Foam","texturePath":"","wrapU":"Clamp","wrapV":"Clamp"})");
        EXPECT_EQ(Snapshot("textures.shadowMap"), "not_found");
    }

    TEST_F(MaterialDocumentTest, AShaderWithNoInterfaceSaysWhyAndLeavesTheNamesOfTheFileEditable) {
        WriteFile(File(), R"(<Material shader="MaterialDocumentGone">
  <parameters><item name="speed" x="1" /></parameters>
</Material>)");

        const JsonDoc whole(Snapshot());
        EXPECT_NE(StringOf(whole.Root(), "shaderError").find("MaterialDocumentGone"), StringView::npos);
        EXPECT_EQ(Get("parameters.speed.x"), "1.0");
        EXPECT_EQ(Set("parameters.speed.x", 2.0), "");
        EXPECT_EQ(Set("parameters.tint.x", 1.0), "not_found");
        EXPECT_EQ(Set("shader", kShader), "");
        EXPECT_EQ(Get("parameters.speed"), "2.0");
    }

    TEST_F(MaterialDocumentTest, UndoAndRedoTakeTheWritesBack) {
        const String first = Snapshot();
        ASSERT_EQ(Set("parameters.speed", 5.0), "");
        const String second = Snapshot();

        ASSERT_TRUE(_document->Undo().has_value());
        EXPECT_EQ(Snapshot(), first);
        EXPECT_FALSE(_document->HasUnsavedEdits());

        ASSERT_TRUE(_document->Redo().has_value());
        EXPECT_EQ(Snapshot(), second);
    }

    TEST_F(MaterialDocumentTest, AChangeOfTheFileUnderUnsavedEditsMergesByName) {
        ASSERT_EQ(Set("parameters.speed", 5.0), "");
        ASSERT_EQ(Set("parameters.ghost", ""), "");
        ASSERT_EQ(Set("textures.foam.spriteId", "Spray"), "");
        // Another writer: another order, another tint, the parameter removed here, and a state
        WriteFile(File(), R"(<Material shader="MaterialDocumentWater" cull="Front">
  <parameters>
    <item name="ghost" x="7" />
    <item name="tint" x="1" y="1" z="1" />
  </parameters>
  <textures>
    <item name="baseColor" texturePath="assets/sand.png" />
    <item name="foam" spriteId="Foam" />
  </textures>
</Material>)");

        ASSERT_TRUE(_document->Refresh().has_value());

        EXPECT_EQ(Get("cull"), R"("Front")");
        EXPECT_EQ(Get("parameters.tint.x"), "1.0");
        EXPECT_EQ(Get("parameters.speed"), "5.0");
        EXPECT_EQ(Get("parameters.ghost"), "not_found");
        EXPECT_EQ(Get("textures.foam.spriteId"), R"("Spray")");
        EXPECT_EQ(Get("textures.baseColor.texturePath"), R"("assets/sand.png")");
        const String saved = Saved();
        EXPECT_EQ(saved.find("ghost"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(cull="Front")"), String::npos) << saved.c_str();
        EXPECT_LT(saved.find(R"(name="tint")"), saved.find(R"(name="speed")")) << saved.c_str();
    }

    TEST_F(MaterialDocumentTest, AFileThatDoesNotReadIsRefusedWithItsLine) {
        WriteFile(File(), "<Material>\n  <parameters>\n    <item x=\"1\" />\n  </parameters>\n</Material>\n");

        const std::expected<void, ControlError> read = _document->Refresh();

        ASSERT_FALSE(read.has_value());
        EXPECT_EQ(read.error().code, "not_editable");
        EXPECT_NE(read.error().message.find("line 3"), String::npos) << read.error().message.c_str();
    }

    TEST_F(MaterialDocumentTest, ValidateFindsWhatTheShaderLacksAndTheBrokenReferences) {
        TextureLibrary library;
        ContentCheckSources sources;
        sources.references.files = &_fileSystem;
        sources.references.library = &library;
        ASSERT_EQ(Set("textures.baseColor.texturePath", "assets/missing.png"), "");

        ContentFindings findings;
        ASSERT_TRUE(_document->Validate(sources, findings).has_value());

        Vector<String> messages;
        for (const ContentFinding& finding : findings.GetKept()) {
            messages.push_back(finding.message);
        }
        const auto said = [&messages](StringView part) {
            return eastl::any_of(messages.begin(), messages.end(), [part](const String& message) { return StringView(message).find(part) != StringView::npos; });
        };
        EXPECT_TRUE(said("ghost"));
        EXPECT_TRUE(said("assets/missing.png"));
        EXPECT_TRUE(said("Foam"));
        EXPECT_EQ(findings.GetWarningCount(), 1u);
        EXPECT_EQ(findings.GetErrorCount(), 2u);

        ASSERT_EQ(Set("shader", ""), "");
        WriteFile(File(), R"(<Material shader="MaterialDocumentGone" />)");
        ContentFindings gone;
        ASSERT_TRUE(MakeUnique<MaterialDocument>(_fileSystem, _shaders, "assets/water.material.xml"_intern)->Validate(sources, gone).has_value());
        ASSERT_EQ(gone.GetErrorCount(), 1u);
        EXPECT_EQ(gone.GetKept().front().field, "shader");
    }

}  // namespace BECore::Tests
