// Every kind of content file is made by `doc_open {create}` or says why not (`doc_list {creatable: true}`): the walk over the sources of the program
// and the registries of its types, over a content root of the test's own.

#include <BECore/Config/ConfigManager.h>
#include <BECore/ContentRootEditorTest.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/SceneDocumentSource.h>
#include <BECore/UI/UIFileDocumentSource.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/XmlShape.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/algorithm.h>
#include <Widgets/ConfigEditor/ConfigDocumentSource.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>
#include <Widgets/TextureEditor/SpriteLibraryPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        bool HasPath(const Vector<NewContentKind>& kinds, StringView path) {
            return eastl::any_of(kinds.begin(), kinds.end(), [path](const NewContentKind& kind) { return StringView(kind.path) == path; });
        }

        /// A path of the row's pattern with a name of its own, so that no two rows make one file
        String SamplePathOf(const NewContentKind& kind, size_t index) {
            String path = kind.path;
            if (const size_t folder = path.find("[<folder>/]"); folder != String::npos) {
                path.erase(folder, StringView("[<folder>/]").size());
            }
            if (const size_t name = path.find("<name>"); name != String::npos) {
                path.replace(name, StringView("<name>").size(), Format("walk{}", index).c_str());
            }
            return path;
        }

    }  // namespace

    /// The sources CoreManager and the editor's panels register, over a content root in a temporary folder
    class ContentKindsTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = AbsoluteNormalPath(TestTempDirectory("content_kinds"));
            MakeEmptyDirectory(_base);
            MakeDirectory(_base / "config");
            MakeDirectory(_base / "assets");
            _fileSystem.AddContentRoot(_base);
            _fileSystem.Initialize();
            _manager.Initialize();

            // The roots of the program and one of the test, so that a content root is walked in a program that registers none
            for (const ContentRoot& root : ContentRootRegistry::GetInstance().All()) {
                _roots.Register(root);
            }
            ContentRoot probe;
            probe.name = "walk";
            probe.mount = "assets";
            probe.folder = "content";
            probe.types.push_back(ContentRootFolderOf<RootEditorTestData::EdGemDoc>("gems"));
            _roots.Register(probe);

            CompiledShader shader;
            shader.name = "KindsProbe";
            _shaders.Add(std::move(shader));

            // Where the resources of a made file are loaded from
            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _base / "assets"));

            const auto configs = [this] { return &_manager; };
            const auto noScene = [] { return static_cast<Scene*>(nullptr); };
            _sceneSource = MakeUnique<SceneDocumentSource>(noScene, [] { return true; }, _history, configs, _service);
            _materialSource = MakeUnique<MaterialDocumentSource>(_fileSystem, _shaders, CoreManager::GetResourceManager());
            _nodeSource = MakeUnique<NodeFileDocumentSource>(_fileSystem, configs, noScene);
            _screenSource = MakeUnique<UIFileDocumentSource>(_fileSystem, CoreManager::GetResourceManager(), noScene);
            _shapeSource = MakeUnique<XmlShapeDocumentSource>(_fileSystem, XmlShapeRegistry::GetInstance(), configs);
            _store.UseConfigManager(&_manager);
            _store.Initialize();
            _configSource = MakeUnique<ConfigDocumentSource>(_store, [] {});
            _library = New<SpriteLibraryPanelModel>();
            _library->UseConfigManager(&_manager);

            for (ContentDocumentSource* const source :
                 {static_cast<ContentDocumentSource*>(_sceneSource.get()), static_cast<ContentDocumentSource*>(_materialSource.get()), static_cast<ContentDocumentSource*>(_nodeSource.get()),
                  static_cast<ContentDocumentSource*>(_screenSource.get()), static_cast<ContentDocumentSource*>(_shapeSource.get()), static_cast<ContentDocumentSource*>(_configSource.get()),
                  &_library->GetDocumentSource()}) {
                _handles.push_back(_documents.Add(*source));
            }
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            RegisterContentValidateControl(_service, {[] { return static_cast<Scene*>(nullptr); }, configs, [] { return nullptr; }, &_documents, &_panels, [] { return true; }});
        }

        void TearDown() override {
            _handles.clear();
            _library.Reset();
            _configSource.reset();
            _shapeSource.reset();
            _screenSource.reset();
            _nodeSource.reset();
            _materialSource.reset();
            _sceneSource.reset();
            CoreManager::GetResourceManager().ClearCache();
            FileSystem& engine = CoreManager::GetFileSystem();
            engine.Unmount(MountPoints::assets);
            for (const Path& layer : _engineLayers) {
                engine.Mount(MountPoints::assets, layer);
            }
            RemoveDirectory(_base);
        }

        Vector<NewContentKind> Kinds() {
            Vector<NewContentKind> kinds;
            _documents.AppendNewKinds(kinds);
            return kinds;
        }

        /// Makes the file, saves it and checks it; a failure says which row
        void Walk(const NewContentKind& kind, StringView path, StringView of) {
            const String at = Format("create '{}' at '{}' of '{}'", kind.create, path, of);
            const String ofMember = of.empty() ? String() : Format(R"(,"of":"{}")", of);
            const ControlReply made = CallControlText(_service, 1, "doc_open", Format(R"({{"path":"{}","create":"{}"{}}})", path, kind.create, ofMember));
            ASSERT_TRUE(made.IsOk()) << at.c_str() << ": " << made.ErrorMessage().c_str();
            const String document = Format(R"({{"document":"{}"}})", StringOf(made.Result(), "id"));
            const ControlReply saved = CallControlText(_service, 1, "doc_save", document);
            EXPECT_TRUE(saved.IsOk()) << at.c_str() << ": " << saved.ErrorMessage().c_str();
            const ControlReply checked = CallControlText(_service, 1, "content_validate", document);
            ASSERT_TRUE(checked.IsOk()) << at.c_str() << ": " << checked.ErrorMessage().c_str();
            const String findings = RawOf(checked.Result(), "findings");
            EXPECT_EQ(findings.find(R"("severity":"Error")"), String::npos) << at.c_str() << ": " << findings.c_str();
        }

        Path _base;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        Vector<Path> _engineLayers;
        ContentRootRegistry _roots;
        ShaderLibrary _shaders;
        ConfigDocumentStore _store{ConfigTypeRegistries{.roots = _roots}};
        SceneEditHistory _history;
        ControlService _service;
        UniquePtr<SceneDocumentSource> _sceneSource;
        UniquePtr<MaterialDocumentSource> _materialSource;
        UniquePtr<NodeFileDocumentSource> _nodeSource;
        UniquePtr<UIFileDocumentSource> _screenSource;
        UniquePtr<XmlShapeDocumentSource> _shapeSource;
        UniquePtr<ConfigDocumentSource> _configSource;
        IntrusivePtr<SpriteLibraryPanelModel> _library;
        ContentDocuments _documents;
        Vector<ContentDocumentsHandle> _handles;
        EditorDocuments _panels;
    };

    TEST_F(ContentKindsTest, EveryKindAndEveryRegisteredTypeHasARow) {
        const Vector<NewContentKind> kinds = Kinds();

        for (const AssetKind asset : EnumUtils<AssetKind>::Values()) {
            EXPECT_TRUE(asset == AssetKind::None || eastl::any_of(kinds.begin(), kinds.end(), [asset](const NewContentKind& kind) { return kind.asset == asset; }))
                << "no row is a file of the asset kind " << static_cast<int>(asset);
        }
        for (const EditorDocumentKind document : EnumUtils<EditorDocumentKind>::Values()) {
            EXPECT_TRUE(eastl::any_of(kinds.begin(), kinds.end(), [document](const NewContentKind& kind) { return kind.document == document; }))
                << "no row is a document of the kind " << String(EditorDocumentKindName(document).ToStringView()).c_str();
        }

        const auto pathOfStem = [](StringView stem) { return Format("config/{}.xml", stem); };
        for (const ContentCooker& cooker : ContentCookRegistry::GetInstance().All()) {
            // The sprite library's file is the library's own row
            EXPECT_TRUE(HasPath(kinds, pathOfStem(cooker.stem)) ||
                        (cooker.stem == "TextureLibrary" && eastl::any_of(kinds.begin(), kinds.end(), [](const NewContentKind& kind) { return kind.document == EditorDocumentKind::Library; })))
                << String(cooker.stem).c_str();
        }
        for (const EditableConfigEntry& entry : EditableConfigRegistry::GetInstance().All()) {
            const bool listed = !entry.stem.empty() ? HasPath(kinds, pathOfStem(entry.stem))
                                                    : eastl::any_of(kinds.begin(), kinds.end(), [&entry](const NewContentKind& kind) { return kind.create == entry.createWord; });
            EXPECT_TRUE(listed) << String(entry.stem.empty() ? entry.rootElement : entry.stem).c_str();
        }
        for (const ContentRoot& root : _roots.All()) {
            for (const ContentRootFolder& folder : root.types) {
                const String path = Format("{}/{}/{}/[<folder>/]<name>{}", root.mount, root.folder, folder.folder, root.suffix);
                EXPECT_TRUE(HasPath(kinds, path)) << path.c_str();
            }
        }
        for (const UniquePtr<XmlShapedConfigEntry>& shape : XmlShapeRegistry::GetInstance().GetEntries()) {
            EXPECT_TRUE(HasPath(kinds, shape->stem.empty() ? String(shape->projectFile) : pathOfStem(shape->stem))) << String(shape->stem).c_str();
        }
    }

    TEST_F(ContentKindsTest, EveryRowIsMadeOrSaysWhyNot) {
        for (const NewContentKind& kind : Kinds()) {
            EXPECT_NE(kind.create.empty(), kind.reason.empty()) << "'" << kind.path.c_str() << "' needs a `create` or a `reason`, not both";
        }
        // The source answers a general reason for a registration that says neither, so the rows do not show it
        for (const UniquePtr<XmlShapedConfigEntry>& shape : XmlShapeRegistry::GetInstance().GetEntries()) {
            EXPECT_TRUE(!shape->newText.empty() || !shape->noNewReason.empty())
                << "the shape of '" << String(shape->stem.empty() ? shape->projectFile : shape->stem).c_str() << "' gives no `newText` and no `noNewReason`";
        }
    }

    TEST_F(ContentKindsTest, WhatIsMadeOpensSavesAndChecksClean) {
        const Vector<NewContentKind> kinds = Kinds();
        size_t made = 0;
        for (const NewContentKind& kind : kinds) {
            if (kind.create.empty()) {
                continue;
            }
            // The folder of the test holds no content, so no file of a kind is there yet
            EXPECT_FALSE(kind.taken) << kind.path.c_str();
            ASSERT_NO_FATAL_FAILURE(Walk(kind, SamplePathOf(kind, made++), {}));
            for (const PoolString of : kind.of) {
                ASSERT_NO_FATAL_FAILURE(Walk(kind, SamplePathOf(kind, made++), of.ToStringView()));
            }
        }
        const auto choices = [](const NewContentKind& kind) { return !kind.of.empty(); };
        EXPECT_TRUE(eastl::any_of(kinds.begin(), kinds.end(), choices)) << "a material is walked with a shader of the library too";
    }

}  // namespace BECore::Tests
