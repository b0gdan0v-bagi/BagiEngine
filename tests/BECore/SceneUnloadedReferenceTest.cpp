#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <Common/ControlTestSupport.h>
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

        /// A node file that nests @p children below two components, whose order an instance can change
        String Nesting(StringView children) {
            return Format(R"(<node name="Outer"><components><component type="TransformComponent"/><component type="RectComponent" width="1" height="1"/></components><children>{}</children></node>)",
                          children);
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

            String CachedConfig() const {
                return XmlText(CoreManager::GetConfigManager().GetConfig(ConfigNames::scene).GetPugiNode());
            }

            /// Expects a save in either mode to be refused with a reason that holds every one of @p named, and nothing written
            void ExpectRefused(std::initializer_list<const char*> named) {
                const String file = ReadFile(File());
                const String cached = CachedConfig();
                for (const SceneSaveMode mode : kModes) {
                    const auto saved = SaveSceneToConfig(CoreManager::GetConfigManager(), Main(), mode);
                    ASSERT_FALSE(saved.has_value());
                    const String reason(saved.error());
                    for (const char* part : named) {
                        EXPECT_NE(reason.find(part), String::npos) << "no '" << part << "' in: " << reason.c_str();
                    }
                    EXPECT_EQ(ReadFile(File()), file);
                    EXPECT_EQ(CachedConfig(), cached);
                }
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

    TEST_F(SceneUnloadedReferenceTest, ARenamedInlineNodeThatHoldsOneStillSavesAndKeepsIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("<node name=\"Group\"><children>{}</children></node>", kBrokenReference)));
        Require(Find("Group")).SetName("Renamed"_intern);

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_TRUE(FileNodes().find_child_by_attribute("node", "name", "Renamed"));
        EXPECT_EQ(Kept(), (Vector<String>{kBrokenReference}));
    }

    TEST_F(SceneUnloadedReferenceTest, ASaveThatWouldRemoveTheNodeThatHoldsOneIsRefused) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("<node name=\"Group\"><children>{}</children></node>", kBrokenReference)));
        Main().GetRootNode().RemoveChild(Find("Group"));

        ExpectRefused({kGoneRef});
    }

    TEST_F(SceneUnloadedReferenceTest, ASaveThatWouldMoveTheNodeThatHoldsOneIsRefused) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("<node name=\"Group\"><children>{}</children></node><node name=\"Other\"/>", kBrokenReference)));
        ASSERT_TRUE(Main().MoveNode(Require(Find("Group")), Find("Other")));

        ExpectRefused({kGoneRef});
    }

    TEST_F(SceneUnloadedReferenceTest, ASaveThatWouldWriteTheNodeThatHoldsOneAnewIsRefused) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("<node name=\"Group\"><children>{}</children></node>", kBrokenReference)));
        SceneNode& group = Require(Find("Group"));
        group.SetName("Renamed"_intern);
        group.AddComponent(New<TransformComponent>());

        ExpectRefused({kGoneRef});
    }

    TEST_F(SceneUnloadedReferenceTest, ASaveThatWouldRemoveTheInstanceThatHoldsOneIsRefused) {
        WriteNode("nodes/Holder", R"(<node name="Holder"/>)");
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node ref="nodes/Holder"><patch-add at-path="children[Mine]">{}</patch-add></node>)", kBrokenReference)));
        Main().GetRootNode().RemoveChild(Find("Holder"));

        ExpectRefused({kGoneRef});
    }

    TEST_F(SceneUnloadedReferenceTest, ASaveThatWouldRewriteTheSceneWholeIsRefused) {
        // A sprite of the whole texture: once its id is cleared no edit of the element drops the stale rect, so only a whole rewrite would do
        SpriteEntry sprite;
        sprite.name = "UnloadedReferenceProbe"_intern;
        sprite.texturePath = "assets/unloaded_reference_probe.png"_intern;
        CoreManager::GetTextureLibrary().AddOrUpdate(eastl::move(sprite));
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="Icon"><components><component type="SpriteRendererComponent" spriteId="UnloadedReferenceProbe" texturePath="assets/old.png">)"
                                            R"(<srcRect x="1" y="2" w="3" h="4"/></component></components></node>{})",
                                            kBrokenReference)));
        Require(Require(Find("Icon")).GetComponent<SpriteRendererComponent>())._spriteId = {};

        ExpectRefused({kGoneRef});
        CoreManager::GetTextureLibrary().Remove("UnloadedReferenceProbe"_intern);
    }

    TEST_F(SceneUnloadedReferenceTest, AnInstanceThatWouldBeWrittenInlineWithoutWhatItsFileNestsIsRefused) {
        WriteNode("nodes/Outer", Nesting(Format(R"(<node ref="{}"/>)", kGoneRef)));
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Outer"/>)"));
        SceneNode& outer = Require(Find("Outer"));
        const IntrusivePtr<TransformComponent> transform = outer.GetComponent<TransformComponent>();
        outer.RemoveComponent("TransformComponent"_intern);
        outer.AddComponent(transform);

        ExpectRefused({"written inline", "nodes/Outer", kGoneRef});
    }

    TEST_F(SceneUnloadedReferenceTest, AReferenceOfANodeFileThatLoadsByNowRefusesTheSaveUntilTheSceneIsLoadedAgain) {
        const Array<Failure, 2> failures{kFailures[0], kFailures[2]};
        for (const Failure& failure : failures) {
            SCOPED_TRACE(failure.name);
            Break(failure);
            WriteNode("nodes/Outer", Nesting(Format(R"(<node ref="{}"><components><component type="RectComponent" width="7"/></components></node>)", kGoneRef)));
            ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Outer"/>)"));
            AddMine();
            ASSERT_NO_FATAL_FAILURE(Save());

            Repair();
            ExpectRefused({"load the scene again", "nodes/Outer", kGoneRef});

            ASSERT_NO_FATAL_FAILURE(Reload());
            AddMine();
            ASSERT_NO_FATAL_FAILURE(Save());
            EXPECT_EQ(ReadFile(File()).find("patch-"), String::npos);
        }
    }

    TEST_F(SceneUnloadedReferenceTest, AnInstanceMadeAtRunTimeWithoutANestedReferenceRefusesTheSaveOnceItLoads) {
        WriteNode("nodes/Outer", Nesting(Format(R"(<node ref="{}"/>)", kGoneRef)));
        ASSERT_NO_FATAL_FAILURE(Load(""));
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(R"(<node ref="nodes/Outer"/>)"));
        const IntrusivePtr<SceneNode> instance = Main().InstantiateNode(reference.document_element(), MakeFileSystemNodeLoader(CoreManager::GetConfigManager().GetFileSystem()));
        ASSERT_TRUE(instance);
        instance->SetGenerated(false);
        Repair();

        ExpectRefused({"load the scene again", kGoneRef});
    }

    TEST_F(SceneUnloadedReferenceTest, AReferencePastTheNestingDepthRefusesTheSave) {
        const size_t files = kMaxNodeNestingDepth + 1;
        for (size_t i = 0; i < files; ++i) {
            const String next = i + 1 < files ? Format(R"(<node ref="nodes/D{}"/>)", i + 1) : String();
            WriteNode(Format("nodes/D{}", i), Format(R"(<node name="D"><children>{}</children></node>)", next));
        }
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/D0"/>)"));
        AddMine();

        ExpectRefused({"past a size or nesting limit"});
    }

    TEST_F(SceneUnloadedReferenceTest, AReferencePastTheCountThatTheWholeLoadSharesRefusesTheSave) {
        const size_t half = kMaxNestedNodeReferences / 2 + 1;
        String references;
        for (size_t i = 0; i < half; ++i) {
            references.append(R"(<node ref="nodes/Empty"/>)");
        }
        WriteNode("nodes/Empty", R"(<node name="Empty"/>)");
        WriteNode("nodes/Half", Format(R"(<node name="Half"><children>{}</children></node>)", references));
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Half"/><node ref="nodes/Half"/>)"));
        AddMine();

        ExpectRefused({"past a size or nesting limit"});
    }

    TEST_F(SceneUnloadedReferenceTest, SceneSaveOfTheControlApiAnswersTheRefusal) {
        ASSERT_NO_FATAL_FAILURE(Load(Format("<node name=\"Group\"><children>{}</children></node>", kBrokenReference)));
        Main().GetRootNode().RemoveChild(Find("Group"));
        ControlService service;
        RegisterSceneSaveControl(service, [this] { return &Main(); }, [] { return &CoreManager::GetConfigManager(); });

        const ControlReply reply = CallControlText(service, 1, "scene_save", {});

        EXPECT_EQ(reply.ErrorCode(), "save_failed");
        EXPECT_NE(reply.ErrorMessage().find(kGoneRef), String::npos) << reply.ErrorMessage().c_str();
    }

}  // namespace BECore::Tests
