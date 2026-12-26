// The `.material.xml` files as documents of the `doc_*` methods, over a content root and an overlay of the test's own.

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWater = R"(<!-- the pond -->
<Material blend="Alpha">
  <parameters>
    <item name="tint" x="0.5" y="0.5" z="0.5" w="1"/>
  </parameters>
</Material>
)";

        constexpr StringView kWaterPath = "assets/materials/water.material.xml";
        constexpr StringView kId = "material:assets/materials/water.material.xml";
        constexpr StringView kOpen = R"({"path":"assets/materials/water.material.xml"})";
        constexpr StringView kDocument = R"({"document":"material:assets/materials/water.material.xml"})";
        constexpr StringView kGetRed = R"({"document":"material:assets/materials/water.material.xml","path":"parameters.tint.r"})";
        constexpr StringView kSetRed = R"({"document":"material:assets/materials/water.material.xml","path":"parameters.tint.r","value":0.25})";

    }  // namespace

    /// A material source with a ControlService and document registries of the test's own, wired as CoreManager wires it
    class DocumentControlMaterialTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = AbsoluteNormalPath(TestTempDirectory("BagiEngineDocumentControlMaterialTest"));
            MakeEmptyDirectory(_base);
            WriteFile(WaterFile(), kWater);
        }

        void TearDown() override {
            _watcher.Stop();
            _rowsHandle.Reset();
            _materialsHandle.Reset();
            _materials.reset();
            CoreManager::GetResourceManager().ClearCache();
            if (!_engineLayers.empty()) {
                FileSystem& engine = CoreManager::GetFileSystem();
                engine.Unmount(MountPoints::assets);
                for (const Path& layer : _engineLayers) {
                    engine.Mount(MountPoints::assets, layer);
                }
            }
            RemoveDirectory(_base);
        }

        Path WaterFile() const {
            return _base / "root" / "assets" / "materials" / "water.material.xml";
        }

        /// Lets the resource loaders find the material too, as a game whose content holds it would. Use through ASSERT_NO_FATAL_FAILURE
        void MountForLoaders() {
            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _base / "root" / "assets"));
        }

        /// The material resource of the file, as a component that loads its path gets it
        static ResourceHandle<MaterialResource> Loaded() {
            return CoreManager::GetResourceManager().Load<MaterialResource>(kWaterPath);
        }

        /// Writes @p text as the file of the material and delivers what the watcher of the case finds changed
        Vector<AppliedFileChange> ChangeFile(StringView text) {
            WriteFile(WaterFile(), text);
            return _watcher.Apply();
        }

        /// With the content overlay when @p overlay. Use through ASSERT_NO_FATAL_FAILURE
        void Start(bool overlay = false) {
            _fileSystem.AddContentRoot(_base / "root");
            if (overlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_base / "overlay"));
            }
            _fileSystem.Initialize();
            _materials = MakeUnique<MaterialDocumentSource>(_fileSystem, _shaders, CoreManager::GetResourceManager());
            _materialsHandle = _documents.Add(*_materials);
            _watcher.Start(New<FakeFileWatchBackend>());
            _materials->StartWatching(_watcher);
            _rowsHandle = _panels.Add([this](Vector<EditorDocumentState>& out) { _materials->AppendUnsaved(out); });
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            RegisterSceneUndoControl(_service, [] { return nullptr; }, _history, {&_documents, &_panels, [] { return true; }});
            RegisterContentValidateControl(_service, {[] { return nullptr; }, [] { return nullptr; }, [] { return nullptr; }, &_documents, &_panels, [] { return true; }});
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params);
        }

        /// The raw `value` of the answer, or the code of the refusal
        String Value(StringView method, StringView params) {
            const ControlReply reply = Call(method, params);
            return reply.IsOk() ? RawOf(reply.Result(), "value") : String(reply.ErrorCode());
        }

        /// `<id> <open> <dirty>` of every material row of `doc_list`
        Vector<String> Listed() {
            const ControlReply reply = Call("doc_list", R"({"kind":"material"})");
            Vector<String> rows;
            for (const JsonView item : MemberOf(reply.Result(), "documents").Items()) {
                rows.push_back(Format("{} {} {}", StringOf(item, "id"), BoolOf(item, "open").value_or(false), BoolOf(item, "dirty").value_or(false)));
            }
            return rows;
        }

        Path _base;
        FileSystem _fileSystem;
        FileWatcher _watcher{_fileSystem};
        Vector<Path> _engineLayers;  // of the engine's `assets` mount, while the test's folder is one of them
        ShaderLibrary _shaders;      // empty: the materials of the cases name no shader
        ContentDocuments _documents;
        UniquePtr<MaterialDocumentSource> _materials;
        ContentDocumentsHandle _materialsHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _rowsHandle;
        SceneEditHistory _history;
        ControlService _service;
    };

    TEST_F(DocumentControlMaterialTest, TheMaterialFilesOfBothMountsAreListedAndOpenedAsTheDiskSpellsThem) {
        WriteFile(_base / "root" / "config" / "stone.material.xml", "<Material>\n  <parameters>\n");
        WriteFile(_base / "root" / "assets" / "materials" / "data.xml", "<Material/>");
        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_EQ(Listed(), (Vector<String>{Format("{} false false", kId), "material:config/stone.material.xml false false"}));

        const ControlReply opened = Call("doc_open", kOpen);

        ASSERT_TRUE(opened.IsOk()) << opened.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(opened.Result(), "kind"), "material");
        EXPECT_EQ(StringOf(opened.Result(), "id"), kId);
        EXPECT_EQ(StringOf(opened.Result(), "path"), kWaterPath);
        EXPECT_EQ(Path(StringOf(opened.Result(), "file")), WaterFile());
        const String stranger = Format("{}.material.xml", FreshText("assets/materials/no_such_material"));
        EXPECT_EQ(Call("doc_open", Format(R"({{"path":"{}"}})", stranger)).ErrorCode(), "unknown_document");
        EXPECT_FALSE(PoolString::Find(StringView(stranger)).has_value());
        EXPECT_EQ(Call("doc_open", R"({"path":"assets/materials/WATER.material.xml"})").ErrorCode(), "unknown_document");
        EXPECT_EQ(Call("doc_open", R"({"path":"assets/materials/data.xml"})").ErrorCode(), "unknown_document");
        const ControlReply broken = Call("doc_open", R"({"path":"config/stone.material.xml"})");
        EXPECT_EQ(broken.ErrorCode(), "not_editable");
        EXPECT_NE(broken.ErrorMessage().find("line "), String::npos) << broken.ErrorMessage().c_str();
        // A read opens the listed file and is refused as doc_open is; neither keeps a document
        EXPECT_EQ(Call("doc_get", R"({"document":"material:config/stone.material.xml","path":"cull"})").ErrorCode(), "not_editable");
        EXPECT_EQ(Call("doc_save", R"({"document":"material:config/stone.material.xml"})").ErrorCode(), "unknown_document");
    }

    TEST_F(DocumentControlMaterialTest, AClientReadsWritesAndSavesAMaterialIntoTheOverlay) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        EXPECT_EQ(Call("doc_set", kSetRed).ErrorCode(), "unknown_document");
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(Value("doc_get", kGetRed), "0.5");
        EXPECT_TRUE(_panels.Collect().empty());

        const ControlReply set = Call("doc_set", kSetRed);

        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(set.Result(), "dirty"), Optional<bool>(true));
        EXPECT_EQ(RawOf(set.Result(), "value"), "0.25");
        const Vector<EditorDocumentState> rows = _panels.Collect();
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(rows.front().id, kId);
        EXPECT_EQ(EditorDocumentKindName(rows.front().kind).ToStringView(), "material");
        EXPECT_EQ(Listed(), (Vector<String>{Format("{} true true", kId)}));
        const ControlReply whole = Call("doc_snapshot", kDocument);
        EXPECT_EQ(RawOf(MemberOf(MemberOf(MemberOf(whole.Result(), "value"), "parameters"), "tint"), "x"), "0.25");
        EXPECT_EQ(Value("doc_get", R"({"document":"material:assets/materials/water.material.xml","node":"Hud","path":"cull"})"), "invalid_params");
        EXPECT_EQ(Value("doc_set", R"({"document":"material:assets/materials/water.material.xml","path":"shader","value":3})"), "type_mismatch");

        const ControlReply saved = Call("doc_save", kDocument);

        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const Path copy = _base / "overlay" / "assets" / "materials" / "water.material.xml";
        EXPECT_EQ(Path(StringOf(saved.Result(), "file")), copy);
        EXPECT_EQ(ReadFile(WaterFile()), kWater);
        EXPECT_EQ(ChangedLines(kWater, ReadFile(copy)), (Vector<String>{R"(    <item name="tint" x="0.25" y="0.5" z="0.5" w="1" />)"}));
        EXPECT_TRUE(_panels.Collect().empty());
    }

    TEST_F(DocumentControlMaterialTest, DocPutTakesTheItemsOfAMaterialAndTheListMethodsSayItHasNoList) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());

        const ControlReply put = Call("doc_put", R"({"document":"material:assets/materials/water.material.xml","path":"parameters.tint","value":{"x":1}})");

        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(put.Result(), "changed"), Optional<bool>(true));
        EXPECT_EQ(BoolOf(put.Result(), "dirty"), Optional<bool>(true));
        EXPECT_EQ(Value("doc_get", R"({"document":"material:assets/materials/water.material.xml","path":"parameters.tint.y"})"), "1.0");
        const ControlReply same = Call("doc_put", R"({"document":"material:assets/materials/water.material.xml","path":"parameters.tint","value":{"x":1,"y":1,"z":1,"w":1}})");
        EXPECT_EQ(BoolOf(same.Result(), "changed"), Optional<bool>(false));
        EXPECT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(1));
        EXPECT_EQ(Value("doc_put", R"({"document":"material:assets/materials/water.material.xml","path":"parameters.tint","value":{"q":1}})"), "not_found");

        const ControlReply insert = Call("doc_list_insert", R"({"document":"material:assets/materials/water.material.xml","path":"parameters","value":{"x":1}})");
        const ControlReply remove = Call("doc_list_remove", R"({"document":"material:assets/materials/water.material.xml","path":"parameters","at":0})");
        EXPECT_EQ(String(insert.ErrorCode()), "not_editable");
        EXPECT_EQ(String(remove.ErrorCode()), "not_editable");
        EXPECT_NE(String(insert.ErrorMessage()).find("no list"), String::npos) << insert.ErrorMessage().c_str();
    }

    TEST_F(DocumentControlMaterialTest, AClientSetsPutsAndReadsTheWrapsOfATexture) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        constexpr StringView kWrapU = R"({"document":"material:assets/materials/water.material.xml","path":"textures.baseColor.wrapU"})";

        const ControlReply put =
            Call("doc_put", R"({"document":"material:assets/materials/water.material.xml","path":"textures.baseColor","value":{"texturePath":"assets/road.png","wrapV":"Repeat"}})");
        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
        EXPECT_EQ(Value("doc_get", kWrapU), R"("Clamp")");

        const ControlReply set = Call("doc_set", R"({"document":"material:assets/materials/water.material.xml","path":"textures.baseColor.wrapU","value":"Mirror"})");

        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        EXPECT_EQ(Value("doc_get", kWrapU), R"("Mirror")");
        const ControlReply whole = Call("doc_snapshot", kDocument);
        EXPECT_EQ(StringOf(MemberOf(MemberOf(MemberOf(whole.Result(), "value"), "textures"), "baseColor"), "wrapV"), "Repeat");
        const ControlReply refused = Call("doc_set", R"({"document":"material:assets/materials/water.material.xml","path":"textures.baseColor.wrapU","value":"Tile"})");
        EXPECT_EQ(refused.ErrorCode(), "out_of_range");
        EXPECT_NE(refused.ErrorMessage().find("Clamp, Repeat, Mirror"), String::npos) << refused.ErrorMessage().c_str();
    }

    TEST_F(DocumentControlMaterialTest, UndoRedoAndHistoryFollowTheWritesOfAClient) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        const String first = Call("doc_snapshot", kDocument).Text().data();
        ASSERT_EQ(Value("doc_set", kSetRed), "0.25");
        const String second = Call("doc_snapshot", kDocument).Text().data();
        EXPECT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(1));

        const ControlReply undone = Call("undo", kDocument);

        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(undone.Result(), "dirty"), Optional<bool>(false));
        EXPECT_EQ(Call("doc_snapshot", kDocument).Text(), StringView(first));
        EXPECT_EQ(IntOf(Call("redo", kDocument).Result(), "applied"), Optional<int64_t>(1));
        EXPECT_EQ(Call("doc_snapshot", kDocument).Text(), StringView(second));
    }

    TEST_F(DocumentControlMaterialTest, ContentValidateChecksTheMaterialWithItsUnsavedEdits) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(IntOf(Call("content_validate", kDocument).Result(), "errors"), Optional<int64_t>(0));
        WriteFile(WaterFile(), R"(<Material shader="NoSuchShader"/>)");

        const ControlReply checked = Call("content_validate", kDocument);

        ASSERT_TRUE(checked.IsOk()) << checked.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(checked.Result(), "errors"), Optional<int64_t>(1)) << checked.Text().data();
    }

    TEST_F(DocumentControlMaterialTest, ALoadedMaterialShowsTheUnsavedEditsAtOnce) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_NO_FATAL_FAILURE(MountForLoaders());
        const ResourceHandle<MaterialResource> before = Loaded();
        ASSERT_TRUE(before);
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());

        ASSERT_EQ(Value("doc_set", kSetRed), "0.25");

        EXPECT_EQ(Loaded().GetPtr(), before.GetPtr());
        ASSERT_EQ(before->GetAsset().parameters.size(), 1u);
        EXPECT_EQ(before->GetAsset().parameters.front().x, 0.25f);
        ASSERT_TRUE(Call("undo", kDocument).IsOk());
        EXPECT_EQ(before->GetAsset().parameters.front().x, 0.5f);
        ASSERT_TRUE(Call("redo", kDocument).IsOk());
        EXPECT_EQ(before->GetAsset().parameters.front().x, 0.25f);
    }

    TEST_F(DocumentControlMaterialTest, AChangeOnDiskReachesTheLoadedMaterialAndAnOpenDocumentKeepsItsEdits) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_NO_FATAL_FAILURE(MountForLoaders());
        const ResourceHandle<MaterialResource> material = Loaded();
        ASSERT_TRUE(material);
        // No document yet: the file is read for the resource alone
        const Vector<AppliedFileChange> first = ChangeFile(R"(<Material cull="None"/>)");
        ASSERT_EQ(first.size(), 1u);
        EXPECT_TRUE(first.front().ok) << first.front().error.c_str();
        EXPECT_EQ(material->GetAsset().cull, CullMode::None);

        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_EQ(Value("doc_set", R"({"document":"material:assets/materials/water.material.xml","path":"depthWrite","value":false})"), "false");
        ChangeFile(R"(<Material blend="Add"/>)");
        EXPECT_EQ(material->GetAsset().blend, BlendMode::Add);
        EXPECT_FALSE(material->GetAsset().depthWrite);

        const Vector<AppliedFileChange> broken = ChangeFile("<Material blend=");
        ASSERT_EQ(broken.size(), 1u);
        EXPECT_FALSE(broken.front().ok);
        EXPECT_EQ(material->GetAsset().blend, BlendMode::Add);
    }

    TEST_F(DocumentControlMaterialTest, ACleanOpenMaterialIsClosedAndOneWithUnsavedEditsIsNot) {
        ASSERT_NO_FATAL_FAILURE(Start(/*overlay=*/true));
        EXPECT_FALSE(_documents.Close(kId));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        ASSERT_EQ(Value("doc_set", kSetRed), "0.25");
        EXPECT_FALSE(_documents.Close(kId));
        EXPECT_EQ(Listed(), (Vector<String>{Format("{} true true", kId)}));
        EXPECT_EQ(Value("doc_get", kGetRed), "0.25");
        ASSERT_TRUE(Call("doc_save", kDocument).IsOk());
        ASSERT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(1));

        EXPECT_TRUE(_documents.Close(kId));

        EXPECT_EQ(Listed(), (Vector<String>{Format("{} false false", kId)}));
        EXPECT_EQ(Call("doc_set", kSetRed).ErrorCode(), "unknown_document");
        EXPECT_FALSE(_documents.Close(kId));
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        EXPECT_EQ(Value("doc_get", kGetRed), "0.25");
        EXPECT_EQ(IntOf(Call("history", kDocument).Result(), "count"), Optional<int64_t>(0));
    }

    TEST_F(DocumentControlMaterialTest, TheResourceOfAClosedMaterialStaysValidAndFollowsTheFile) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_NO_FATAL_FAILURE(MountForLoaders());
        ASSERT_TRUE(Call("doc_open", kOpen).IsOk());
        // Loaded by the open, as the check of a project does it: a component that asks later gets this object
        const ResourceHandle<MaterialResource> material = Loaded();
        ASSERT_TRUE(material);
        ASSERT_EQ(material->GetAsset().parameters.size(), 1u);

        ASSERT_TRUE(_documents.Close(kId));

        EXPECT_EQ(Loaded().GetPtr(), material.GetPtr());
        EXPECT_EQ(material->GetAsset().parameters.front().x, 0.5f);
        const Vector<AppliedFileChange> changed = ChangeFile(R"(<Material cull="None"/>)");
        ASSERT_EQ(changed.size(), 1u);
        EXPECT_TRUE(changed.front().ok) << changed.front().error.c_str();
        EXPECT_EQ(material->GetAsset().cull, CullMode::None);
    }

    TEST_F(DocumentControlMaterialTest, ANewMaterialIsMadeWithItsShaderAndAResourceThatFailedToLoadBecomesLoaded) {
        CompiledShader shader;
        shader.name = "Toon";
        shader.reflection.drawConstantsSize = 16;
        shader.reflection.parameters = {{.name = "rim", .offset = 0, .components = 1}};
        shader.reflection.textureNames = {"ramp"};
        shader.reflection.textureSlots = 1;
        _shaders.Add(std::move(shader));
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_NO_FATAL_FAILURE(MountForLoaders());
        constexpr StringView kNewPath = "assets/materials/fresh.material.xml";
        // A component that named the file before it was made
        const ResourceHandle<MaterialResource> early = CoreManager::GetResourceManager().Load<MaterialResource>(kNewPath);
        ASSERT_TRUE(early);
        ASSERT_EQ(early->GetState(), ResourceState::Failed);

        const ControlReply made = Call("doc_open", Format(R"({{"path":"{}","create":"material","of":"Toon"}})", kNewPath));

        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(made.Result(), "id"), Format("material:{}", kNewPath));
        EXPECT_NE(ReadFile(_base / "root" / "assets" / "materials" / "fresh.material.xml").find(R"(<Material shader="Toon")"), String::npos);
        EXPECT_EQ(early->GetState(), ResourceState::Loaded);
        const ControlReply whole = Call("doc_snapshot", Format(R"({{"document":"material:{}"}})", kNewPath));
        const JsonView value = MemberOf(whole.Result(), "value");
        EXPECT_TRUE(FindParam(MemberOf(value, "parameters"), "rim").has_value()) << whole.Text().data();
        EXPECT_TRUE(FindParam(MemberOf(value, "textures"), "ramp").has_value()) << whole.Text().data();

        const ControlReply plain = Call("doc_open", R"({"path":"assets/plain.material.xml","create":"material"})");
        ASSERT_TRUE(plain.IsOk()) << plain.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(_base / "root" / "assets" / "plain.material.xml").find("shader"), String::npos);
    }

    TEST_F(DocumentControlMaterialTest, ARefusedNewMaterialWritesNothing) {
        CompiledShader shader;
        shader.name = "Toon";
        _shaders.Add(std::move(shader));
        ASSERT_NO_FATAL_FAILURE(Start());

        for (const StringView params : {
                 StringView(R"({"path":"assets/materials/odd.material.xml","create":"material","of":"NoSuchShader"})"),
                 StringView(R"({"path":"assets/materials/water.material.xml","create":"material"})"),  // a layer holds it
                 StringView(R"({"path":"config/odd.material.xml","create":"material"})"),
                 StringView(R"({"path":"assets/materials/odd.xml","create":"material"})"),
                 StringView(R"({"path":"assets/materials/../odd.material.xml","create":"material"})"),
             }) {
            EXPECT_EQ(Call("doc_open", params).ErrorCode(), "invalid_params") << String(params).c_str();
        }

        EXPECT_EQ(ReadFile(WaterFile()), kWater);
        EXPECT_FALSE(IsFile(_base / "root" / "assets" / "materials" / "odd.material.xml"));
        EXPECT_FALSE(IsFile(_base / "root" / "config" / "odd.material.xml"));
    }

}  // namespace BECore::Tests
