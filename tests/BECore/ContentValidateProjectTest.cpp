// `content_validate` with `project`: every loaded scene and, in the editor, every node file, screen and material, in one answer.

#include <BECore/ContentValidateFixture.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UIFileDocumentSource.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/ContentProjectCheck.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kProject = R"({"project":true})";
        constexpr StringView kOpenBox = R"({"path":"config/nodes/Box.xml"})";
        constexpr StringView kBreakBox = R"({"document":"nodeFile:nodes/Box","component":"SpriteRendererComponent","path":"spriteId","value":"gone"})";
        constexpr StringView kBrokenSprite = R"(<component type="SpriteRendererComponent" spriteId="gone"/>)";
        constexpr StringView kCleanSprite = R"(<component type="SpriteRendererComponent" spriteId="ok"/>)";

        /// A scene element whose nodes each hold a sprite that the library does not have
        String BrokenScene(StringView name, size_t nodes) {
            String body;
            for (size_t i = 0; i < nodes; ++i) {
                body += Format(R"(<node name="Hero{}"><components>{}</components></node>)", i, kBrokenSprite);
            }
            return Format(R"(<scene type="Scene" name="{}"><nodes>{}</nodes></scene>)", name, body);
        }

        ContentFinding MakeFinding(ContentSeverity severity, StringView message, ContentFindingKind kind = ContentFindingKind::Reference) {
            ContentFinding finding;
            finding.severity = severity;
            finding.kind = kind;
            finding.message = String(message);
            return finding;
        }

        class ContentValidateProjectTest : public ContentValidateFixture {
        protected:
            void TearDown() override {
                _handles.clear();
                ContentValidateFixture::TearDown();
            }

            /// The scenes Main (one error), Other (two) and Clean (none), a node file, two screens and two materials with one error each, as the editor lists them
            void StartProject(StringView boxComponents = kBrokenSprite, bool editor = true) {
                _isEditor = editor;
                WriteNodeFile("Box", boxComponents);
                Write("assets/ui/bad.ui.xml", R"(<screen><elements>
  <element type="UIElement" name="Logo"><components><component type="UIImageComponent" sprite="gone"/></components></element>
</elements></screen>)");
                Write("assets/materials/water.material.xml", R"(<Material shader="NoSuchShader"/>)");
                Write("assets/materials/stone.material.xml", R"(<Material blend="Alpha"/>)");
                ASSERT_NO_FATAL_FAILURE(StartScenes(Format("{}{}{}", BrokenScene("Main", 1), BrokenScene("Other", 2), R"(<scene type="Scene" name="Clean"><nodes/></scene>)")));
                const auto activeScene = [this] { return _active; };
                _nodes = MakeUnique<NodeFileDocumentSource>(_fileSystem, [this] { return _provided; }, activeScene);
                _screens = MakeUnique<UIFileDocumentSource>(_fileSystem, CoreManager::GetResourceManager(), activeScene);
                _materials = MakeUnique<MaterialDocumentSource>(_fileSystem, _shaders, CoreManager::GetResourceManager());
                _handles.push_back(_documents.Add(*_materials));
                _handles.push_back(_documents.Add(*_nodes));
                _handles.push_back(_documents.Add(*_screens));
                RegisterContentValidateControl(_service, {activeScene, [this] { return _provided; }, [this] { return &_library; }, &_documents, &_panels, [this] { return _isEditor; },
                                                          [this] { return _manager->GetScenes(); }, [this] { return &_text; }});
                RegisterDocumentControl(_service, _documents, _panels, [this] { return _isEditor; });
            }

            /// `<id> <open> <dirty>` of every row of `doc_list`
            Vector<String> Listed() {
                const ControlReply reply = CallControlText(_service, 1, "doc_list", {});
                Vector<String> rows;
                for (const JsonView item : MemberOf(reply.Result(), "documents").Items()) {
                    rows.push_back(Format("{} {} {}", StringOf(item, "id"), BoolOf(item, "open").value_or(false), BoolOf(item, "dirty").value_or(false)));
                }
                return rows;
            }

            /// `<severity> <kind> <document>` of each finding
            static Vector<String> PlacesOf(const ContentValidateAnswer& answer) {
                Vector<String> places;
                for (const ContentFinding& finding : answer.findings) {
                    places.push_back(Format("{} {} {}", EnumUtils<ContentSeverity>::ToString(finding.severity), EnumUtils<ContentFindingKind>::ToString(finding.kind), finding.document));
                }
                return places;
            }

            static size_t CountKind(const ContentValidateAnswer& answer, ContentFindingKind kind) {
                return static_cast<size_t>(eastl::count_if(answer.findings.begin(), answer.findings.end(), [kind](const ContentFinding& finding) { return finding.kind == kind; }));
            }

            ShaderLibrary _shaders;
            UniquePtr<NodeFileDocumentSource> _nodes;
            UniquePtr<UIFileDocumentSource> _screens;
            UniquePtr<MaterialDocumentSource> _materials;
            ContentDocuments _documents;
            Vector<ContentDocumentsHandle> _handles;
            EditorDocuments _panels;
            bool _isEditor = true;
        };

    }  // namespace

    TEST_F(ContentValidateProjectTest, EveryLoadedSceneAndEveryDocumentIsCheckedAndEachFindingNamesItsPlace) {
        ASSERT_NO_FATAL_FAILURE(StartProject());

        const ContentValidateAnswer answer = Validate(kProject);

        EXPECT_EQ(answer.document, "project");
        EXPECT_EQ(answer.checked, 8u);
        EXPECT_EQ(answer.errors, 6u);
        EXPECT_FALSE(answer.ok);
        EXPECT_FALSE(answer.truncated);
        Vector<String> errors;
        for (const ContentFinding& finding : answer.findings) {
            if (finding.severity == ContentSeverity::Error) {
                errors.push_back(Format("{} {}", finding.document, Brief(finding)));
            }
        }
        const Vector<String> expected{"scene:Main Error Reference Hero0|SpriteRendererComponent|spriteId",
                                      "scene:Other Error Reference Hero0|SpriteRendererComponent|spriteId",
                                      "scene:Other Error Reference Hero1|SpriteRendererComponent|spriteId",
                                      "nodeFile:nodes/Box Error Reference |SpriteRendererComponent|spriteId",
                                      "uiDocument:assets/ui/bad.ui.xml Error Reference ||elements[0].components[0].sprite",
                                      "material:assets/materials/water.material.xml Error Reference ||shader"};
        EXPECT_EQ(errors, expected);
        // The errors come before every warning
        ASSERT_GT(answer.findings.size(), 6u);
        for (size_t i = 0; i < answer.findings.size(); ++i) {
            EXPECT_EQ(answer.findings[i].severity == ContentSeverity::Error, i < 6u) << i;
        }
        // Said by both screens, kept once
        ASSERT_EQ(CountKind(answer, ContentFindingKind::Unchecked), 1u);
        EXPECT_NE(MessageOf(answer, "Warning Unchecked ||").find("canvas"), String::npos);
    }

    TEST_F(ContentValidateProjectTest, TheOpenFlagsAndTheUnsavedRowsAreTheSameAfterTheCall) {
        ASSERT_NO_FATAL_FAILURE(StartProject());
        const Vector<String> before = Listed();
        ASSERT_NE(before.size(), 0u);
        for (const String& row : before) {
            ASSERT_TRUE(StringView(row).ends_with(" false false")) << row.c_str();
        }

        ASSERT_EQ(Validate(kProject).checked, 8u);

        EXPECT_EQ(Listed(), before);
        EXPECT_EQ(_documents.Find("nodeFile:nodes/Box"), nullptr);
        EXPECT_EQ(_documents.Find("uiDocument:assets/ui/bad.ui.xml"), nullptr);
        EXPECT_EQ(_documents.Find("material:assets/materials/water.material.xml"), nullptr);
        EXPECT_TRUE(_panels.Collect().empty());
        // Twice gives the same answer: nothing was kept from the first
        EXPECT_EQ(Validate(kProject).errors, 6u);
    }

    TEST_F(ContentValidateProjectTest, ADocumentOpenedAndEditedBeforeTheCallIsCheckedWithItsEditAndStaysOpenAndUnsaved) {
        ASSERT_NO_FATAL_FAILURE(StartProject(kCleanSprite));
        const String file = ReadFile(Root() / "config/nodes/Box.xml");
        ASSERT_TRUE(CallControlText(_service, 1, "doc_open", kOpenBox).IsOk());
        ASSERT_TRUE(CallControlText(_service, 1, "doc_set", kBreakBox).IsOk());
        const Vector<String> before = Listed();

        const ContentValidateAnswer answer = Validate(kProject);

        EXPECT_EQ(answer.errors, 6u) << "the edit is the error of the node file";
        EXPECT_EQ(Listed(), before);
        const ContentDocument* const box = _documents.Find("nodeFile:nodes/Box");
        ASSERT_NE(box, nullptr);
        EXPECT_TRUE(box->GetInfo().dirty);
        EXPECT_EQ(ReadFile(Root() / "config/nodes/Box.xml"), file);
    }

    TEST_F(ContentValidateProjectTest, InThePlayModeOnlyTheScenesAreCheckedAndTheAnswerSaysSo) {
        ASSERT_NO_FATAL_FAILURE(StartProject(kBrokenSprite, /*editor=*/false));

        const ContentValidateAnswer answer = Validate(kProject);

        EXPECT_EQ(answer.checked, 3u);
        EXPECT_EQ(answer.errors, 3u);
        EXPECT_EQ(CountKind(answer, ContentFindingKind::Unchecked), 1u);
        const String note = MessageOf(answer, "Warning Unchecked ||");
        EXPECT_NE(note.find("editor"), String::npos) << note.c_str();
        for (const ContentFinding& finding : answer.findings) {
            if (finding.kind == ContentFindingKind::Unchecked) {
                EXPECT_TRUE(finding.document.empty());
            }
        }
        EXPECT_TRUE(Listed().empty()) << "doc_list is the editor's";
    }

    TEST_F(ContentValidateProjectTest, ADocumentThatCannotBeReadIsOneFindingAndTheCallGoesOn) {
        ASSERT_NO_FATAL_FAILURE(StartProject());
        Write("assets/ui/torn.ui.xml", "<screen><elements>");

        const ContentValidateAnswer answer = Validate(kProject);

        EXPECT_EQ(answer.checked, 9u);
        EXPECT_EQ(answer.errors, 7u);
        const Vector<String> places = PlacesOf(answer);
        EXPECT_NE(eastl::find(places.begin(), places.end(), "Error Read uiDocument:assets/ui/torn.ui.xml"), places.end());
        EXPECT_EQ(_documents.Find("uiDocument:assets/ui/torn.ui.xml"), nullptr);
    }

    TEST_F(ContentValidateProjectTest, TheSingleChecksKeepTheirAnswerAndTheProjectIsRefusedWhereItDoesNotFit) {
        ASSERT_NO_FATAL_FAILURE(StartProject());

        const ContentValidateAnswer single = Validate();
        EXPECT_EQ(single.document, "scene:Main");
        EXPECT_EQ(single.checked, 1u);
        for (const ContentFinding& finding : single.findings) {
            EXPECT_TRUE(finding.document.empty());
        }
        const ContentValidateAnswer off = Validate(R"({"project":false})");
        EXPECT_EQ(off.document, "scene:Main");
        // A null member is one left out
        const ContentValidateAnswer nulls = Validate(R"({"project":null,"document":null})");
        EXPECT_EQ(nulls.document, "scene:Main");
        EXPECT_EQ(nulls.checked, 1u);

        EXPECT_EQ(CallControlText(_service, 1, "content_validate", R"({"project":true,"document":"scene:Main"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(CallControlText(_service, 1, "content_validate", R"({"project":"yes"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(CallControlText(_service, 1, "content_validate", R"({"project":true,"scope":1})").ErrorCode(), "invalid_params");
    }

    TEST_F(ContentValidateProjectTest, CookGoesWithTheProjectAndCooksTheNodeFile) {
        ASSERT_NO_FATAL_FAILURE(StartProject(R"(<component type="SpriteRendererComponent" spriteId="ok" contentValidateNoSuchKey="1"/>)"));

        EXPECT_EQ(CountKind(Validate(kProject), ContentFindingKind::Cook), 0u);
        const ContentValidateAnswer cooked = Validate(R"({"project":true,"cook":true})");

        EXPECT_GT(CountKind(cooked, ContentFindingKind::Cook), 0u);
    }

    TEST(ContentProjectCheckTest, TheErrorsOfLaterDocumentsAreNotHiddenByTheWarningsOfEarlierOnes) {
        ContentFindings warnings;
        for (size_t i = 0; i < ContentFindingLimits::kMaxFindings + 50; ++i) {
            warnings.Add(MakeFinding(ContentSeverity::Warning, Format("warn {}", i), ContentFindingKind::Layout));
        }
        ContentFindings failing;
        failing.Add(MakeFinding(ContentSeverity::Error, "broken"));
        ContentProjectCheck project;

        project.Add("scene:A", warnings);
        project.Add("scene:B", failing);

        EXPECT_EQ(project.GetChecked(), 2u);
        EXPECT_EQ(project.GetErrorCount(), 1u);
        EXPECT_EQ(project.GetWarningCount(), ContentFindingLimits::kMaxFindings + 50);
        EXPECT_TRUE(project.IsTruncated());
        const Vector<ContentFinding> kept = project.TakeKept();
        ASSERT_EQ(kept.size(), ContentFindingLimits::kMaxFindings);
        EXPECT_EQ(kept.front().message, "broken");
        EXPECT_EQ(kept.front().document, "scene:B");
        EXPECT_EQ(kept[1].document, "scene:A");
    }

    TEST(ContentProjectCheckTest, AnUncheckedFindingThatSeveralDocumentsRepeatIsKeptAndCountedOnce) {
        ContentProjectCheck project;
        for (const char* document : {"uiDocument:a", "uiDocument:b", "uiDocument:c"}) {
            ContentFindings findings;
            findings.AddUnchecked("a canvas is laid out for a scene");
            findings.AddUnchecked(Format("only {} has this", document));
            project.Add(document, findings);
        }

        EXPECT_EQ(project.GetWarningCount(), 4u);
        EXPECT_FALSE(project.IsTruncated());
        EXPECT_EQ(project.TakeKept().size(), 4u);
    }

    TEST(ContentProjectCheckTest, AnErrorTakesThePlaceOfTheLastWarningOnceTheLimitIsReached) {
        ContentFindings findings;
        for (size_t i = 0; i < ContentFindingLimits::kMaxFindings; ++i) {
            findings.Add(MakeFinding(ContentSeverity::Warning, Format("warn {}", i), ContentFindingKind::Layout));
        }

        findings.Add(MakeFinding(ContentSeverity::Error, "broken"));

        EXPECT_EQ(findings.GetErrorCount(), 1u);
        EXPECT_TRUE(findings.IsTruncated());
        ASSERT_EQ(findings.GetKept().size(), ContentFindingLimits::kMaxFindings);
        EXPECT_EQ(findings.GetKept().back().message, "broken");
        EXPECT_EQ(findings.GetKept()[ContentFindingLimits::kMaxFindings - 2].message, Format("warn {}", ContentFindingLimits::kMaxFindings - 2));
    }

}  // namespace BECore::Tests
