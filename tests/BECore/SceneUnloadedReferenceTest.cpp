#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kGoneRef = "nodes/Gone";

        /// The node file of kGoneRef as it is when it is good
        constexpr const char* kGoodNode = R"(<node name="Gone"><components><component type="TransformComponent"/><component type="RectComponent" width="1" height="1"/></components>)"
                                          R"(<children><node name="Slot"><components><component type="TransformComponent"/></components></node></children></node>)";

        /// kGoodNode without the RectComponent that kBrokenReference overrides
        constexpr const char* kNodeWithoutRect = R"(<node name="Gone"><components><component type="TransformComponent"/></components></node>)";

        /// A reference with all a reference can carry: attributes, a component override, a patch and a comment
        constexpr const char* kBrokenReference = R"(<node ref="nodes/Gone" name="Mine"><!-- inside --><components><component type="RectComponent" width="7"/></components>)"
                                                 R"(<patch-set at-path="children[Slot].components[type=TransformComponent]" x="3"/></node>)";

        constexpr const char* kAbove = "<!-- above -->";

        /// Why the reference of a case does not load
        struct Failure {
            const char* name;
            const char* file;  // the node file at the load, none for a missing one
        };

        constexpr Array<Failure, 3> kFailures{Failure{"a missing file", nullptr}, Failure{"a file that does not parse", "<node name=\"Gone\""}, Failure{"a refused override", kNodeWithoutRect}};

        constexpr Array<SceneSaveMode, 2> kModes{SceneSaveMode::Compare, SceneSaveMode::Overwrite};

        /// A node file's text with the content version a file of the product needs
        String Versioned(StringView node) {
            String text{node};
            const size_t at = text.find_first_of(" />");
            text.insert(at, Format(" contentVersion=\"{}\"", kContentVersion));
            return text;
        }

        /// A scene `Main` loaded from a SceneConfig of a folder, with the node files beside it, and saved back
        class SceneUnloadedReferenceTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeDirectory(_folder.Root() / "nodes");
            }

            void TearDown() override {
                Unload();
            }

            Path File() const {
                return _folder.Root() / "SceneConfig.xml";
            }

            void WriteNode(StringView ref, StringView text) const {
                WriteFile(_folder.Root() / Format("{}.xml", ref), Versioned(text));
            }

            /// Leaves the file of kGoneRef as @p failure has it
            void Break(const Failure& failure) const {
                const Path file = _folder.Root() / Format("{}.xml", kGoneRef);
                RemoveFileIfPresent(file);
                if (failure.file != nullptr) {
                    // What does not parse cannot take a version
                    WriteFile(file, StringView{failure.file}.ends_with(">") ? Versioned(failure.file) : String(failure.file));
                }
            }

            void Repair() const {
                WriteNode(kGoneRef, kGoodNode);
            }

            /// The scene holds a node `Box` and @p nodes. Use through ASSERT_NO_FATAL_FAILURE
            void Load(StringView nodes) {
                Unload();
                WriteFile(File(), Format("<SceneManager contentVersion=\"{}\"><scenes><scene type=\"Scene\" name=\"Main\"><nodes><node name=\"Box\"/>{}</nodes></scene></scenes></SceneManager>\n",
                                         kContentVersion, nodes));
                _config = MakeUnique<ScopedShippedConfig>(_folder.Root());
                const ConfigManager& configs = CoreManager::GetConfigManager();
                _scenes = LoadSceneManagerFromConfig(configs, configs.GetFileSystem());
                _scenes->Initialize();
            }

            void Unload() {
                _scenes.Reset();
                _config.reset();
                CoreManager::GetSceneEditHistory().Clear();
            }

            Scene& Main() const {
                return Require(_scenes->GetSceneByName("Main"_intern));
            }

            SceneNode* Find(StringView name) const {
                return FindNodeBelow(Main().GetRootNode(), name);
            }

            void AddMine(SceneNode* parent = nullptr) const {
                SceneNode& under = parent != nullptr ? *parent : Main().GetRootNode();
                under.AddChild("Added"_intern)->SetGenerated(false);
            }

            /// The swap of ReloadSceneFromConfig. Use through ASSERT_NO_FATAL_FAILURE
            void Reload() const {
                SceneStateSnapshot snapshot;
                {
                    const ConfigManager& configs = CoreManager::GetConfigManager();
                    const IntrusivePtr<SceneManager> fresh = LoadSceneManagerFromConfig(configs, configs.GetFileSystem());
                    snapshot = SceneStateSnapshot::CaptureScene(*fresh, "Main"_intern);
                }
                ASSERT_TRUE(ReplaceSceneNodes(*_scenes, "Main"_intern, snapshot));
            }

            /// Saves and expects it to write. Use through ASSERT_NO_FATAL_FAILURE
            void Save(SceneSaveMode mode = SceneSaveMode::Compare) {
                const auto saved = SaveSceneToConfig(CoreManager::GetConfigManager(), Main(), mode);
                ASSERT_TRUE(saved.has_value()) << String(saved.error()).c_str();
                _notes = *saved;
            }

            /// The `<nodes>` of the file as it is now, comments included
            pugi::xml_node FileNodes() {
                EXPECT_TRUE(_read.load_string(ReadFile(File()).c_str(), pugi::parse_default | pugi::parse_comments));
                return _read.document_element().child("scenes").child("scene").child("nodes");
            }

            /// The elements of the file named @p name that hold a `<node ref>` of kGoneRef or are one, each with the comment directly above it
            Vector<String> Kept(const char* name = "node") {
                Vector<String> kept;
                const pugi::xml_node nodes = FileNodes();
                const auto collect = [&kept, name](const auto& self, pugi::xml_node element) -> void {
                    for (const pugi::xml_node child : element.children()) {
                        const bool wanted =
                            StringView{child.name()} == name && (StringView{child.attribute("ref").value()} == kGoneRef || StringView{child.child("node").attribute("ref").value()} == kGoneRef);
                        if (wanted) {
                            const pugi::xml_node above = child.previous_sibling();
                            String text = above.type() == pugi::node_comment ? XmlText(above) : String();
                            text += XmlText(child);
                            kept.push_back(eastl::move(text));
                        } else {
                            self(self, child);
                        }
                    }
                };
                collect(collect, nodes);
                return kept;
            }

            bool Notes(StringView part) const {
                for (const String& note : _notes) {
                    if (StringView(note).find(part) != StringView::npos) {
                        return true;
                    }
                }
                return false;
            }

            TestTempFolder _folder{"SceneUnloadedReferenceTest"};
            UniquePtr<ScopedShippedConfig> _config;
            IntrusivePtr<SceneManager> _scenes;
            Vector<String> _notes;
            pugi::xml_document _read;
        };

    }  // namespace

    TEST_F(SceneUnloadedReferenceTest, AReferenceOfTheNodesThatDidNotLoadStaysAsWritten) {
        for (const Failure& failure : kFailures) {
            for (const SceneSaveMode mode : kModes) {
                for (const bool repaired : {false, true}) {
                    SCOPED_TRACE(Format("{}, {}, repaired {}", failure.name, EnumUtils<SceneSaveMode>::ToString(mode), repaired).c_str());
                    Break(failure);
                    ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}<node name=\"Last\"/>", kAbove, kBrokenReference)));
                    ASSERT_FALSE(Find("Mine"));
                    if (repaired) {
                        Repair();
                    }
                    AddMine();

                    ASSERT_NO_FATAL_FAILURE(Save(mode));

                    EXPECT_EQ(Kept(), (Vector<String>{Format("{}{}", kAbove, kBrokenReference)}));
                    EXPECT_TRUE(FileNodes().find_child_by_attribute("node", "name", "Added"));
                    EXPECT_TRUE(Notes(kGoneRef));

                    const String once = ReadFile(File());
                    ASSERT_NO_FATAL_FAILURE(Save(mode));
                    EXPECT_EQ(ReadFile(File()), once);

                    Repair();
                    ASSERT_NO_FATAL_FAILURE(Reload());
                    EXPECT_TRUE(Find("Mine"));
                }
            }
        }
    }

    TEST_F(SceneUnloadedReferenceTest, AReferenceInTheChildrenOfAnInlineNodeStaysWhenTheListChanges) {
        for (const Failure& failure : kFailures) {
            for (const SceneSaveMode mode : kModes) {
                for (const bool repaired : {false, true}) {
                    SCOPED_TRACE(Format("{}, {}, repaired {}", failure.name, EnumUtils<SceneSaveMode>::ToString(mode), repaired).c_str());
                    Break(failure);
                    ASSERT_NO_FATAL_FAILURE(Load(Format("<node name=\"Group\"><children>{}{}</children></node>", kAbove, kBrokenReference)));
                    if (repaired) {
                        Repair();
                    }
                    AddMine(Find("Group"));

                    ASSERT_NO_FATAL_FAILURE(Save(mode));

                    EXPECT_EQ(Kept(), (Vector<String>{Format("{}{}", kAbove, kBrokenReference)}));
                    EXPECT_TRUE(FileNodes().find_child_by_attribute("node", "name", "Group").child("children").find_child_by_attribute("node", "name", "Added"));
                    EXPECT_TRUE(Notes(kGoneRef));

                    const String once = ReadFile(File());
                    ASSERT_NO_FATAL_FAILURE(Save(mode));
                    EXPECT_EQ(ReadFile(File()), once);

                    Repair();
                    ASSERT_NO_FATAL_FAILURE(Reload());
                    EXPECT_TRUE(Find("Mine"));
                }
            }
        }
    }

    TEST_F(SceneUnloadedReferenceTest, AReferenceThatAPatchAddOfAnInstanceBringsStaysWithItsPatch) {
        WriteNode("nodes/Holder", R"(<node name="Holder"/>)");
        const String add = Format(R"(<patch-add at-path="children[Mine]">{}</patch-add>)", kBrokenReference);
        for (const Failure& failure : kFailures) {
            for (const SceneSaveMode mode : kModes) {
                for (const bool repaired : {false, true}) {
                    SCOPED_TRACE(Format("{}, {}, repaired {}", failure.name, EnumUtils<SceneSaveMode>::ToString(mode), repaired).c_str());
                    Break(failure);
                    ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node ref="nodes/Holder">{}{}</node>)", kAbove, add)));
                    ASSERT_TRUE(Find("Holder"));
                    if (repaired) {
                        Repair();
                    }
                    AddMine(Find("Holder"));

                    ASSERT_NO_FATAL_FAILURE(Save(mode));

                    EXPECT_EQ(Kept("patch-add"), (Vector<String>{Format("{}{}", kAbove, add)}));
                    EXPECT_TRUE(Notes(kGoneRef));

                    const String once = ReadFile(File());
                    ASSERT_NO_FATAL_FAILURE(Save(mode));
                    EXPECT_EQ(ReadFile(File()), once);

                    Repair();
                    ASSERT_NO_FATAL_FAILURE(Reload());
                    EXPECT_TRUE(Find("Mine"));
                    EXPECT_TRUE(Find("Added"));
                }
            }
        }
    }

    TEST_F(SceneUnloadedReferenceTest, AReferenceInsideAnInlineNodeThatAPatchAddsStays) {
        WriteNode("nodes/Holder", R"(<node name="Holder"/>)");
        const String group = Format(R"(<patch-add at-path="children[Group]"><node name="Group"><children>{}{}</children></node></patch-add>)", kAbove, kBrokenReference);
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node ref="nodes/Holder">{}</node>)", group)));
        Repair();
        AddMine(Find("Group"));

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_EQ(Kept(), (Vector<String>{Format("{}{}", kAbove, kBrokenReference)}));
        ASSERT_NO_FATAL_FAILURE(Reload());
        EXPECT_TRUE(Find("Mine"));
        EXPECT_TRUE(Find("Added"));
    }

    TEST_F(SceneUnloadedReferenceTest, TwoIdenticalBrokenReferencesBothStay) {
        const String two = Format("{}<node name=\"Between\"/>{}", kBrokenReference, kBrokenReference);
        ASSERT_NO_FATAL_FAILURE(Load(two));
        Repair();
        AddMine();

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_EQ(Kept(), (Vector<String>{kBrokenReference, kBrokenReference}));
    }

    /// A cycle closes only inside node files, so the text of the scene keeps the reference around it
    TEST_F(SceneUnloadedReferenceTest, AReferenceWhoseNodeFileClosesACycleStays) {
        WriteNode("nodes/Gone", R"(<node name="Gone"><children><node ref="nodes/Gone"/></children></node>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format("<node ref=\"{}\"/>", kGoneRef)));
        AddMine();

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_EQ(Kept(), (Vector<String>{Format("<node ref=\"{}\"/>", kGoneRef)}));
    }

    TEST_F(SceneUnloadedReferenceTest, APatchOfAGoodInstanceForANestedNodeThatDidNotLoadStays) {
        WriteNode("nodes/Outer", Format(R"(<node name="Outer"><children><node ref="{}" name="Inner"/></children></node>)", kGoneRef));
        const String reference = R"(<node ref="nodes/Outer"><patch-set at-path="children[Inner].components[type=TransformComponent]" x="4"/></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(reference));
        AddMine(Find("Outer"));

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_TRUE(FileNodes().find_child_by_attribute("node", "ref", "nodes/Outer").find_child_by_attribute("patch-set", "x", "4"));
    }

    TEST_F(SceneUnloadedReferenceTest, AStopKeepsWhatTheSceneWasBuiltWithout) {
        ASSERT_NO_FATAL_FAILURE(Load(kBrokenReference));
        const SceneStateSnapshot atPlay = SceneStateSnapshot::Capture(*_scenes);
        Repair();
        ASSERT_NO_FATAL_FAILURE(Reload());
        EXPECT_TRUE(atPlay.Restore(*_scenes));
        AddMine();

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_EQ(Kept(), (Vector<String>{kBrokenReference}));
    }

}  // namespace BECore::Tests
