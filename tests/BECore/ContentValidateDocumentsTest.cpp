// What `content_validate` says about an open document, its unsaved edits included.

#include <BECore/ContentValidateFixture.h>
#include <BECore/ContentValidateTypes.h>
#include <BECore/Cook/ContentCooker.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/SceneDocumentSource.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/UI/UIFileDocumentSource.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ShippedConfig.h>
#include <Fuzz/MemoryDocuments.h>
#include <Widgets/ConfigEditor/ConfigDocumentAccess.h>
#include <Widgets/ConfigEditor/ConfigDocumentSession.h>
#include <Widgets/ConfigEditor/ConfigDocumentSource.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kOpenBox = R"({"path":"config/nodes/Box.xml"})";
        constexpr StringView kCheckBox = R"({"document":"nodeFile:nodes/Box"})";
        constexpr StringView kCookBox = R"({"document":"nodeFile:nodes/Box","cook":true})";
        constexpr StringView kBreakSprite = R"({"document":"nodeFile:nodes/Box","component":"SpriteRendererComponent","path":"spriteId","value":"gone"})";

        /// Its patch edits nothing, so a save has to rewrite the node
        class UnpatchedNodeDocument final : public NodeFileDocument {
        public:
            using NodeFileDocument::NodeFileDocument;

        private:
            void PatchRoot(pugi::xml_node /*root*/, StringView /*current*/, StringView /*base*/) override {}
        };

        class ContentValidateDocumentsTest : public ContentValidateFixture {
        protected:
            void SetUp() override {
                ContentValidateFixture::SetUp();
                _text.families.push_back(FontFamily{"Known"_intern, {FontFace{400, "assets/ok.ttf"_intern}}});
                RegisterContentValidateControl(_service, {[this] { return _active; },
                                                          [this] { return _provided; },
                                                          [this] { return &_library; },
                                                          [this] { return _fallbackOutput; },
                                                          &_documents,
                                                          &_panels,
                                                          [this] { return _isEditor; },
                                                          {},
                                                          [this] { return &_text; }});
                RegisterDocumentControl(_service, _documents, _panels, [this] { return _isEditor; });
            }

            void TearDown() override {
                _handles.clear();
                _sceneDocuments.reset();
                _nodeDocuments.reset();
                _screenDocuments.reset();
                ContentValidateFixture::TearDown();
            }

            /// Start() with the sources of the scene, the node files and the screens, as CoreManager adds them. Use through ASSERT_NO_FATAL_FAILURE
            void StartDocuments(StringView nodes) {
                ASSERT_NO_FATAL_FAILURE(Start(nodes));
                const auto activeScene = [this] { return _active; };
                _sceneDocuments = MakeUnique<SceneDocumentSource>(activeScene, [] { return true; }, _history, [this] { return _provided; }, _service);
                _nodeDocuments = MakeUnique<NodeFileDocumentSource>(_fileSystem, [this] { return _provided; }, activeScene);
                _screenDocuments = MakeUnique<UIFileDocumentSource>(_fileSystem, CoreManager::GetResourceManager(), activeScene);
                _handles.push_back(_documents.Add(*_sceneDocuments));
                _handles.push_back(_documents.Add(*_nodeDocuments));
                _handles.push_back(_documents.Add(*_screenDocuments));
            }

            void Done(StringView method, StringView params) {
                const ControlReply reply = CallControlText(_service, 1, method, params);
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }

            bool IsUnsaved(StringView id) {
                const ContentDocument* const document = _documents.Find(id);
                return document != nullptr && document->GetInfo().dirty;
            }

            SceneEditHistory _history;
            UniquePtr<SceneDocumentSource> _sceneDocuments;
            UniquePtr<NodeFileDocumentSource> _nodeDocuments;
            UniquePtr<UIFileDocumentSource> _screenDocuments;
            ContentDocuments _documents;
            Vector<ContentDocumentsHandle> _handles;
            EditorDocuments _panels;
            bool _isEditor = true;
        };

    }  // namespace

    TEST_F(ContentValidateDocumentsTest, AnUnsavedEditOfANodeFileIsCheckedBeforeAnySave) {
        Write("config/nodes/Box.xml", Format(R"(<node name="Box" contentVersion="{}">
  <components><component type="SpriteRendererComponent" spriteId="ok" contentValidateNoSuchKey="1"/></components>
  <children><node name="Lid"/><node name="Lid"><components><component type="AudioSourceComponent" clip="assets/gone.wav"/></components></node></children>
</node>)",
                                             kContentVersion));
        ASSERT_NO_FATAL_FAILURE(StartDocuments(""));
        const String file = ReadFile(Root() / "config/nodes/Box.xml");
        Done("doc_open", kOpenBox);
        Done("doc_set", kBreakSprite);

        const ContentValidateAnswer answer = Validate(kCheckBox);

        const Vector<String> expected{"Warning Read ||", "Error Reference |SpriteRendererComponent|spriteId", "Error Reference Lid[1]|AudioSourceComponent|clip"};
        EXPECT_EQ(answer.document, "nodeFile:nodes/Box");
        EXPECT_EQ(BriefsOf(answer), expected);
        const Vector<String> cooked = BriefsOf(Validate(kCookBox));
        ASSERT_EQ(cooked.size(), expected.size() + 1);
        EXPECT_EQ(cooked.back(), "Error Cook ||") << "the key the load only warns of fails the cook";
        EXPECT_EQ(ReadFile(Root() / "config/nodes/Box.xml"), file);
        EXPECT_TRUE(IsUnsaved("nodeFile:nodes/Box"));
    }

    TEST_F(ContentValidateDocumentsTest, WhatANodeFileNestsIsCheckedAndWhatALoadDropsOfItIsNamed) {
        WriteNodeFile("Part", R"(<component type="SpriteRendererComponent" spriteId="gone"/>)");
        const String text = Format(R"(<node name="Box" contentVersion="{}"><children>
  <node ref="nodes/Part"><patch-remove at-path="children[Nothing]"/></node>
  <node ref="nodes/Box"/>
</children></node>)",
                                   kContentVersion);
        Write("config/nodes/Box.xml", text);
        ASSERT_NO_FATAL_FAILURE(StartDocuments(""));
        Done("doc_open", kOpenBox);

        const ContentValidateAnswer answer = Validate(kCookBox);

        const String dropped = MessageOf(answer, "Error Dropped ||");
        EXPECT_NE(dropped.find("cycle: nodes/Box -> nodes/Box"), String::npos) << dropped.c_str();
        const String stale = MessageOf(answer, "Warning Read ||");
        EXPECT_NE(stale.find("children[Nothing]"), String::npos) << stale.c_str();
        const Vector<String> briefs = BriefsOf(answer);
        EXPECT_NE(eastl::find(briefs.begin(), briefs.end(), "Error Reference Part|SpriteRendererComponent|spriteId"), briefs.end()) << "the nested instance is checked as it loads";
        EXPECT_EQ(eastl::count(briefs.begin(), briefs.end(), "Error Cook ||"), 2) << "the cycle and the patch fail the cook";

        // With no file system the nested files cannot be read, which is no fault of theirs
        ContentFindings unread;
        ValidateNodeFileContent("nodes/Box"_intern, StringView(text), {.cook = true}, unread);
        ASSERT_EQ(unread.GetKept().size(), 1u);
        EXPECT_EQ(Brief(unread.GetKept().front()), "Warning Unchecked ||");
    }

    TEST_F(ContentValidateDocumentsTest, ACanvasOfANodeFileHasItsScreenCheckedAndNoLayout) {
        Write("assets/ui/broken.ui.xml", R"(<screen><elements>
  <element type="UIElement" name="Logo"><components><component type="UIImageComponent" sprite="gone"/></components></element>
</elements></screen>)");
        WriteNodeFile("Box", R"(<component type="UICanvasComponent" source="assets/ui/broken.ui.xml"/>)");
        ASSERT_NO_FATAL_FAILURE(StartDocuments(""));
        Done("doc_open", kOpenBox);

        EXPECT_EQ(BriefsOf(Validate(kCheckBox)), (Vector<String>{"Error Reference |UICanvasComponent|source", "Warning Unchecked ||"}));
    }

    TEST_F(ContentValidateDocumentsTest, AnUnsavedEditOfAScreenIsCheckedBeforeAnySave) {
        ASSERT_NO_FATAL_FAILURE(StartDocuments(""));
        const String file = ReadFile(Root() / "assets/ui/ok.ui.xml");
        Done("doc_open", R"({"path":"assets/ui/ok.ui.xml"})");
        Done("doc_set", R"({"document":"uiDocument:assets/ui/ok.ui.xml","path":"elements[0].components[0].sprite","value":"gone"})");

        const ContentValidateAnswer answer = Validate(R"({"document":"uiDocument:assets/ui/ok.ui.xml"})");

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Reference ||elements[0].components[0].sprite", "Warning Unchecked ||"}));
        EXPECT_EQ(ReadFile(Root() / "assets/ui/ok.ui.xml"), file);
        EXPECT_TRUE(IsUnsaved("uiDocument:assets/ui/ok.ui.xml"));
    }

    TEST_F(ContentValidateDocumentsTest, AnUnknownFontFamilyIsFoundInAScreenAndInANodeFile) {
        Write("assets/ui/text.ui.xml", R"(<screen><elements>
  <element type="UIElement" name="Title"><components><component type="UITextComponent" fontFamily="Nope"/></components></element>
  <element type="UIElement" name="Fine"><components><component type="UITextComponent" fontFamily="Known"/></components></element>
</elements></screen>)");
        WriteNodeFile("Box", R"(<component type="TextComponent" fontFamily="Nope"/>
<component type="UICanvasComponent"><elements>
  <element type="UIElement" name="Input"><components><component type="UITextFieldComponent" fontFamily="Nope"/></components></element>
</elements></component>)");
        ASSERT_NO_FATAL_FAILURE(StartDocuments(""));
        Done("doc_open", R"({"path":"assets/ui/text.ui.xml"})");
        Done("doc_open", kOpenBox);

        EXPECT_EQ(BriefsOf(Validate(R"({"document":"uiDocument:assets/ui/text.ui.xml"})")), (Vector<String>{"Error Reference ||elements[0].components[0].fontFamily", "Warning Unchecked ||"}));
        const ContentValidateAnswer node = Validate(kCheckBox);
        EXPECT_EQ(BriefsOf(node), (Vector<String>{"Error Reference |TextComponent|fontFamily", "Error Reference |UICanvasComponent|elements[0].components[0].fontFamily", "Warning Unchecked ||"}));
    }

    TEST_F(ContentValidateDocumentsTest, TheSceneDocumentIsCheckedAsTheActiveSceneIs) {
        ASSERT_NO_FATAL_FAILURE(StartDocuments(R"(<node name="Hero"><components><component type="SpriteRendererComponent" spriteId="gone"/></components></node>)"));

        const ContentValidateAnswer answer = Validate(R"({"document":"scene:Main"})");

        EXPECT_EQ(answer.document, "scene:Main");
        EXPECT_EQ(BriefsOf(answer), Vector<String>{"Error Reference Hero|SpriteRendererComponent|spriteId"});
        EXPECT_EQ(BriefsOf(Validate()), BriefsOf(answer));
    }

    TEST_F(ContentValidateDocumentsTest, TheReferencesOfAConfigAreCheckedAsItsObjectsHoldThem) {
        Write(
            "config/ContentProbeConfig.xml",
            R"(<ContentProbeConfig chime="assets/ok.wav"><items><item type="ContentProbeIcon" sprite="ok"/><item type="ContentProbeIcon" sprite="gone" enabled="false"/></items></ContentProbeConfig>)");
        ASSERT_NO_FATAL_FAILURE(Start(""));
        ContentCookRegistry registry;
        const CookableConfig<ContentProbeConfig> cookable{"ContentProbeConfig", false, registry};
        ConfigDocumentSession session(_configs, "ContentProbeConfig"_intern, registry);
        ASSERT_NE(session.GetDocument(), nullptr) << session.GetTextModeNote().c_str();
        ASSERT_TRUE(WriteConfigValue(session, "chime", PropertyValue(std::in_place_type<String>, "assets/gone.wav")).has_value());
        ContentFindings findings;

        ASSERT_TRUE(ValidateConfigSession(session, {&_fileSystem, &_library}, findings).has_value());

        Vector<String> briefs;
        for (const ContentFinding& finding : findings.GetKept()) {
            briefs.push_back(Brief(finding));
        }
        EXPECT_EQ(briefs, (Vector<String>{"Error Reference ||chime", "Error Reference ||items[1].sprite", "Warning Unchecked ||"}));
    }

    TEST_F(ContentValidateDocumentsTest, AnOpenConfigIsADocumentThatCanBeChecked) {
        Write("config/LoggerConfig.xml", ReadShippedConfig("LoggerConfig.xml"));
        ASSERT_NO_FATAL_FAILURE(Start(""));
        ConfigDocumentStore store;
        store.Initialize();
        store.UseConfigManager(&_configs);
        ConfigDocumentSource source(store, [] {});
        const ContentDocumentsHandle handle = _documents.Add(source);
        ASSERT_TRUE(CallControlText(_service, 1, "doc_open", R"({"path":"config/LoggerConfig.xml"})").IsOk());

        EXPECT_EQ(BriefsOf(Validate(R"({"document":"config:LoggerConfig"})")), Vector<String>{"Warning Unchecked ||"});
    }

    TEST_F(ContentValidateDocumentsTest, TheSpriteLibraryReportsTheSpritesWhoseFilesAreGone) {
        ASSERT_NO_FATAL_FAILURE(Start(""));
        SpriteEntry packed;
        packed.name = "packed"_intern;
        packed.texturePath = "assets/ok.png"_intern;
        packed.atlas.emplace();
        packed.atlas->source.emplace();
        packed.atlas->source->texturePath = "assets/unpacked.png"_intern;
        _library.AddOrUpdate(std::move(packed));
        Fuzz::MemoryDocumentSource libraries(EditorDocumentKind::Library);
        libraries.Add("sprites", TypedRef{}).opened = true;
        const ContentDocumentsHandle handle = _documents.Add(libraries);

        const ContentValidateAnswer answer = Validate(R"({"document":"library:sprites"})");

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Reference ||sprites[1].texturePath", "Error Reference ||sprites[2].atlas.source.texturePath"}));
    }

    TEST_F(ContentValidateDocumentsTest, ASpriteWhoseTextureIsAFileOfThisMachineIsReportedByTheLibraryCheck) {
        ASSERT_NO_FATAL_FAILURE(Start(""));
        SpriteEntry outside;
        outside.name = "outside"_intern;
        outside.texturePath = PoolString::Intern(String((Root() / "assets/ok.png").View()));
        _library.AddOrUpdate(std::move(outside));
        Fuzz::MemoryDocumentSource libraries(EditorDocumentKind::Library);
        libraries.Add("sprites", TypedRef{}).opened = true;
        const ContentDocumentsHandle handle = _documents.Add(libraries);

        const ContentValidateAnswer answer = Validate(R"({"document":"library:sprites"})");

        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Reference ||sprites[1].texturePath", "Error Reference ||sprites[2].texturePath"}));
        EXPECT_NE(MessageOf(answer, "Error Reference ||sprites[2].texturePath").find("is outside the content"), String::npos);
    }

    TEST_F(ContentValidateDocumentsTest, ADocumentIsRefusedAsTheDocMethodsRefuseIt) {
        ASSERT_NO_FATAL_FAILURE(StartDocuments(""));
        const EditorDocumentsHandle row = _panels.Add([](Vector<EditorDocumentState>& out) { out.push_back({.id = "library:Unopened", .kind = EditorDocumentKind::Library, .name = "Unopened"}); });
        Fuzz::MemoryDocumentSource unchecked(EditorDocumentKind::Config);
        unchecked.Add("Memory", TypedRef{}).opened = true;
        const ContentDocumentsHandle handle = _documents.Add(unchecked);

        EXPECT_EQ(Call(R"({"document":"nodeFile:nodes/Box"})").ErrorCode(), "unknown_document") << "not opened";
        EXPECT_EQ(Call(R"({"document":"library:Unopened"})").ErrorCode(), "unsupported_kind") << "a row of a kind with no source";
        EXPECT_EQ(Call(R"({"document":"config:Memory"})").ErrorCode(), "unsupported_kind") << "a kind that has no check";
        EXPECT_EQ(Call(R"({"document":7})").ErrorCode(), "invalid_params");

        _isEditor = false;
        EXPECT_EQ(Call(R"({"document":"scene:Main"})").ErrorCode(), "not_editor");
        EXPECT_TRUE(Validate().ok) << "the active scene is checked in the Game mode too";
    }

    TEST_F(ContentValidateDocumentsTest, ARewriteASaveWouldMakeIsAWarningAndNoSave) {
        WriteNodeFile("Box", R"(<component type="TransformComponent"/>)");
        ASSERT_NO_FATAL_FAILURE(Start(""));
        const String file = ReadFile(Root() / "config/nodes/Box.xml");
        UnpatchedNodeDocument document(_fileSystem, "nodes/Box"_intern);
        ContentAddress address;
        address.path = "x";
        address.component = String("TransformComponent");
        ASSERT_TRUE(document.Set(address, PropertyValue(std::in_place_type<double>, 5.0)).has_value());
        ContentFindings findings;

        ASSERT_TRUE(document.Validate({.references = {&_fileSystem, &_library}}, findings).has_value());

        ASSERT_EQ(findings.GetKept().size(), 1u);
        EXPECT_EQ(Brief(findings.GetKept().front()), "Warning SaveNote ||");
        EXPECT_EQ(ReadFile(Root() / "config/nodes/Box.xml"), file);
        EXPECT_TRUE(document.HasUnsavedEdits());
    }

}  // namespace BECore::Tests
