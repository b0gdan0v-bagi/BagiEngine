// An instance of a node file that holds several scripts: each change of one is an item of its own, which a revert takes back and an apply to the prefab
// writes into the node file without touching the others

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <LuauHost/ScriptComponent.h>
#include <gtest/gtest.h>
#include <initializer_list>

namespace BECore::Tests {

    namespace {

        // Lacking holds no script b from the start, which no person did in the session. Host carries two instances that one apply covers together.
        // Outsider is a target a script of an instance can name and the node file cannot
        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node ref="nodes/Actor" name="One"/>
  <node ref="nodes/Actor" name="Two"/>
  <node name="Outsider" refId="outsider"/>
  <node ref="nodes/Actor" name="Lacking"><patch-remove at-path="components[script=scripts/b.luau]"/></node>
  <node ref="nodes/Actor" name="Host"><patch-add at-path="children[Group]"><node name="Group"><children><node ref="nodes/Actor" name="X"/><node ref="nodes/Actor" name="Y"/></children></node></patch-add></node>
</nodes></scene></scenes></SceneManager>)";

        class ScriptSeveralApplyTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEngineScriptSeveralApplyTest");
                RemoveDirectory(_folder);
                WriteActor({"a", "b", "c"});
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                ASSERT_TRUE(_config.LoadFromString(kSceneConfig));
                ASSERT_NO_FATAL_FAILURE(LoadScene());
                _nodes = MakeUnique<NodeFileDocumentSource>(_fileSystem, []() -> ConfigManager* { return nullptr; }, [this]() -> Scene* { return _scene; });
                _handle = _documents.Add(*_nodes);
            }

            void LoadScene() {
                const NodeFileLoader loader = _images.MakeLoader();
                _manager = LoadSceneManager(_config.GetRoot(), loader);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                EngineEnvironment::UseSceneManager(_manager);
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();
            }

            /// The node file with these scripts, in this order; the speed of each is its place, from 1
            void WriteActor(std::initializer_list<const char*> scripts) const {
                String components = R"(<component type="TransformComponent"/>)";
                size_t place = 0;
                for (const char* script : scripts) {
                    components += Format(R"(<component type="ScriptComponent" script="scripts/{}.luau"><values><item name="speed" type="number" value="{}"/></values></component>)", script, ++place);
                }
                WriteFile(NodeFile(), Format(R"(<node name="Actor" contentVersion="{}"><components>{}</components></node>)", kContentVersion, components));
            }

            /// Starts the scene again over a node file of @p scripts
            void ReloadWith(std::initializer_list<const char*> scripts) {
                WriteActor(scripts);
                Vector<NodeFileImages::Change> changes;
                _images.CollectChanges(changes);
                _images.Take(eastl::move(changes));
                LoadScene();
            }

            void TearDown() override {
                CoreManager::GetFileSystem().Unmount("scripts"_intern);
                _handle.Reset();
                _nodes.reset();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                RemoveDirectory(_folder);
            }

            Path NodeFile() const {
                return _folder / "root" / "config" / "nodes" / "Actor.xml";
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            /// The script @p name of @p node: scripts/<name>.luau
            ScriptComponent& Script(StringView node, StringView name) const {
                const String file = Format("scripts/{}.luau", name);
                for (const IntrusivePtr<IComponent>& component : Node(node).GetComponents()) {
                    if (component->GetInstanceLabel() == StringView(file.data(), file.size())) {
                        return static_cast<ScriptComponent&>(*component);
                    }
                }
                ADD_FAILURE() << "no script " << file.c_str();
                static const IntrusivePtr<ScriptComponent> none = New<ScriptComponent>();
                return *none;
            }

            static String Described(StringView file, StringView speed, bool enabled) {
                const StringView name = file.substr(file.find('/') + 1);
                return Format("{}={}{}", name.substr(0, name.find('.')), speed, enabled ? "" : " off");
            }

            /// The scripts of @p node in their order, as `name=speed`, with ` off` for a disabled one
            Vector<String> Live(StringView node) const {
                Vector<String> scripts;
                for (const IntrusivePtr<IComponent>& component : Node(node).GetComponents()) {
                    if (component->AllowsSeveral()) {
                        const ScriptComponent& script = static_cast<const ScriptComponent&>(*component);
                        const auto& values = script._values.GetEntries();
                        const StringView speed = values.empty() ? StringView() : StringView(values.front().value.data(), values.front().value.size());
                        scripts.push_back(Described(component->GetInstanceLabel(), speed, script.IsEnabled()));
                    }
                }
                return scripts;
            }

            /// The same of the node file
            Vector<String> InFile() const {
                const String text = ReadFile(NodeFile());
                pugi::xml_document document;
                EXPECT_TRUE(document.load_buffer(text.data(), text.size()));
                Vector<String> scripts;
                for (const pugi::xml_node component : document.document_element().child("components").children("component")) {
                    if (component.attribute("script")) {
                        scripts.push_back(
                            Described(component.attribute("script").value(), component.child("values").child("item").attribute("value").value(), component.attribute("enabled").as_bool(true)));
                    }
                }
                return scripts;
            }

            void SetSpeed(StringView node, StringView script, const char* speed) {
                ScriptComponent& component = Script(node, script);
                SceneEditCapture capture;
                IComponent* const components[] = {&component};
                History().BeginEdit(*_scene, capture, components);
                component._values.SetEntries({{.name = "speed", .type = "number", .value = speed}});
                EXPECT_TRUE(History().CommitEdit(*_scene, capture, "Edit"));
            }

            void Disable(StringView node, StringView script) {
                Disable(Script(node, script));
            }

            void Disable(IComponent& component) {
                SceneEditCapture capture;
                IComponent* const components[] = {&component};
                History().BeginEdit(*_scene, capture, components);
                component.SetEnabled(false);
                EXPECT_TRUE(History().CommitEdit(*_scene, capture, "Edit"));
            }

            void SetFile(StringView node, StringView script, StringView file) {
                ScriptComponent& component = Script(node, script);
                SceneEditCapture capture;
                IComponent* const components[] = {&component};
                History().BeginEdit(*_scene, capture, components);
                component._script = Format("scripts/{}.luau", file);
                EXPECT_TRUE(History().CommitEdit(*_scene, capture, "Edit"));
            }

            void Add(StringView node, StringView script) {
                IntrusivePtr<ScriptComponent> component = New<ScriptComponent>();
                component->_script = Format("scripts/{}.luau", script);
                ASSERT_TRUE(History().AddComponent(*_scene, Node(node), eastl::move(component)));
            }

            void Remove(StringView node, StringView script) {
                ASSERT_TRUE(History().RemoveComponent(*_scene, Node(node), Script(node, script)));
            }

            void MoveToEnd(StringView node, StringView script) {
                ASSERT_TRUE(History().MoveComponent(*_scene, Node(node), Script(node, script), Node(node).GetComponents().size() - 1));
            }

            /// Gives the script a value that names Outsider, so that the node file cannot take the script as it is. Its file is written and mounted for it: a
            /// value is a reference only where the script declares the field
            void PointOutside(StringView node, StringView script) {
                WriteFile(_folder / "scripts" / Format("{}.luau", script).c_str(), R"lua(return { fields = { speed = { type = "number" }, target = { type = "node" } } })lua");
                ASSERT_TRUE(CoreManager::GetFileSystem().Mount("scripts"_intern, _folder / "scripts"));
                ScriptComponent& component = Script(node, script);
                SceneEditCapture capture;
                IComponent* const components[] = {&component};
                History().BeginEdit(*_scene, capture, components);
                component._values.SetEntries({{.name = "speed", .type = "number", .value = "1"}, {.name = "target", .type = "node", .value = "outsider"}});
                EXPECT_TRUE(History().CommitEdit(*_scene, capture, "Edit"));
            }

            Vector<String> Labels(StringView node) {
                Vector<String> labels;
                for (const InstanceOverride& item : _overrides.Of(Node(node))) {
                    if (item.label != "name") {
                        labels.push_back(item.label);
                    }
                }
                eastl::sort(labels.begin(), labels.end());
                return labels;
            }

            InstanceOverride ItemOf(StringView node, StringView label) {
                for (const InstanceOverride& item : _overrides.Of(Node(node))) {
                    if (StringView(item.label.data(), item.label.size()) == label) {
                        return item;
                    }
                }
                ADD_FAILURE() << "no item " << String(label).c_str();
                return {};
            }

            PrefabApplyResult Apply(const PrefabApplyRequest& request) {
                return _overrides.ApplyToPrefab(*_scene, request, History().GetJournal(), _documents, _sync);
            }

            PrefabUndoResult Undo(PrefabApplyResult& applied) {
                return InstanceOverrides::UndoApplyToPrefab(*_scene, applied.undo, History().GetJournal(), _documents, _sync);
            }

            static String Describe(const PrefabApplyResult& result) {
                String text = result.error;
                for (const String& line : result.skipped) {
                    text += "; " + line;
                }
                return text;
            }

            Path _folder;
            FileSystem _fileSystem;
            NodeFileImages _images{_fileSystem};
            NodeFileSync _sync{_images};
            XmlDocument _config;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            InstanceOverrides _overrides{_images};
            ContentDocuments _documents;
            UniquePtr<NodeFileDocumentSource> _nodes;
            ContentDocumentsHandle _handle;
        };

        using Scripts = Vector<String>;

        /// The lines of `skipped` about a script: an apply of Group also says what it leaves of Group and of the names of its instances
        Vector<String> SkippedScripts(const PrefabApplyResult& result) {
            Vector<String> lines;
            for (const String& line : result.skipped) {
                if (line.find("ScriptComponent[") != String::npos) {
                    lines.push_back(line);
                }
            }
            return lines;
        }

    }  // namespace

    TEST_F(ScriptSeveralApplyTest, ARevertTakesBackOneScriptAsOneStepAndLeavesTheOthers) {
        SetSpeed("One", "b", "7");
        ASSERT_NO_FATAL_FAILURE(Add("One", "d"));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "c"));
        ASSERT_EQ(Labels("One"), (Scripts{"ScriptComponent[scripts/b.luau].values", "ScriptComponent[scripts/c.luau] removed", "ScriptComponent[scripts/d.luau] added"}));

        ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf("One", "ScriptComponent[scripts/b.luau].values")));
        EXPECT_EQ(Live("One"), (Scripts{"a=1", "b=2", "d="}));
        ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf("One", "ScriptComponent[scripts/c.luau] removed")));
        EXPECT_EQ(Live("One"), (Scripts{"a=1", "b=2", "c=3", "d="}));
        ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf("One", "ScriptComponent[scripts/d.luau] added")));
        EXPECT_EQ(Live("One"), (Scripts{"a=1", "b=2", "c=3"}));
        EXPECT_TRUE(Labels("One").empty());

        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Live("One"), (Scripts{"a=1", "b=2", "c=3", "d="}));
    }

    TEST_F(ScriptSeveralApplyTest, RevertingAnAddedScriptLeavesTheOneAddedBehindItAsAPersonsEdit) {
        ASSERT_NO_FATAL_FAILURE(Add("One", "d"));
        ASSERT_NO_FATAL_FAILURE(Add("One", "e"));
        ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf("One", "ScriptComponent[scripts/d.luau] added")));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(result.applied, 1u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2", "c=3", "e="}));
    }

    TEST_F(ScriptSeveralApplyTest, ApplyingTheCardOfOneScriptWritesThatOneAndItsUndoGivesTheFileBack) {
        Disable("One", "a");
        Disable("One", "c");
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        const String before = ReadFile(NodeFile());

        PrefabApplyResult result = Apply(PrefabApplyRequest::OfComponent(Node("One"), Script("One", "c")));

        EXPECT_EQ(result.applied, 1u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2", "c=3 off"}));
        EXPECT_EQ(Live("Two"), (Scripts{"a=1", "b=2", "c=3 off"}));
        EXPECT_EQ(Live("One"), (Scripts{"a=1 off", "c=3 off"}));
        EXPECT_EQ(Labels("One"), (Scripts{"ScriptComponent[scripts/a.luau].enabled", "ScriptComponent[scripts/b.luau] removed"}));

        const PrefabUndoResult undone = Undo(result);
        EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
        EXPECT_EQ(ReadFile(NodeFile()), before);
        EXPECT_EQ(Live("Two"), (Scripts{"a=1", "b=2", "c=3"}));
    }

    TEST_F(ScriptSeveralApplyTest, ARemovedAndAnAddedScriptGoIntoTheFileAndEveryInstanceFollows) {
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        ASSERT_NO_FATAL_FAILURE(Add("One", "d"));

        PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(result.applied, 2u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "c=3", "d="}));
        EXPECT_EQ(Live("Two"), (Scripts{"a=1", "c=3", "d="}));
        EXPECT_TRUE(Labels("One").empty());

        EXPECT_TRUE(Undo(result).error.empty());
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2", "c=3"}));
        EXPECT_EQ(Live("One"), (Scripts{"a=1", "c=3", "d="}));
    }

    TEST_F(ScriptSeveralApplyTest, ARemovalInTheSessionDoesNotStandForOneTheSceneFileAlreadyHad) {
        ASSERT_NO_FATAL_FAILURE(Remove("Lacking", "c"));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Lacking")));

        EXPECT_EQ(result.applied, 1u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2"}));
    }

    TEST_F(ScriptSeveralApplyTest, AMovedScriptIsAppliedAsItsCardSays) {
        ASSERT_TRUE(History().MoveComponent(*_scene, Node("One"), Script("One", "c"), 1));
        ASSERT_EQ(Live("One"), (Scripts{"c=3", "a=1", "b=2"}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_TRUE(result.skipped.empty()) << Describe(result).c_str();
        EXPECT_EQ(InFile(), Live("One"));
        EXPECT_EQ(Live("Two"), Live("One"));
        EXPECT_TRUE(Labels("One").empty());
    }

    TEST_F(ScriptSeveralApplyTest, AMoveAcrossTwoScriptsOfOneFileIsAppliedWhole) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_TRUE(History().MoveComponent(*_scene, Node("One"), Script("One", "c"), 1));
        ASSERT_EQ(Live("One"), (Scripts{"c=4", "a=1", "b=2", "b=3"}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_TRUE(result.skipped.empty()) << Describe(result).c_str();
        EXPECT_EQ(InFile(), Live("One"));
        EXPECT_EQ(Live("Two"), Live("One"));
        EXPECT_TRUE(Labels("One").empty());
    }

    TEST_F(ScriptSeveralApplyTest, TwoScriptsOfOneFileGivenAnotherInOneEditAreAppliedWhole) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ScriptComponent& first = static_cast<ScriptComponent&>(*Node("One").GetComponents()[2]);
        ScriptComponent& second = static_cast<ScriptComponent&>(*Node("One").GetComponents()[3]);
        SceneEditCapture capture;
        IComponent* const components[] = {&first, &second};
        History().BeginEdit(*_scene, capture, components);
        first._script = "scripts/d.luau";
        second._script = "scripts/d.luau";
        ASSERT_TRUE(History().CommitEdit(*_scene, capture, "Edit"));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_TRUE(result.skipped.empty()) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "d=2", "d=3", "c=4"}));
        EXPECT_EQ(Live("Two"), InFile());
        EXPECT_TRUE(Labels("One").empty());
    }

    TEST_F(ScriptSeveralApplyTest, AnotherFileOfAScriptIsAppliedAsTheOldOneGoneAndTheNewOneIn) {
        SetFile("One", "b", "d");
        ASSERT_EQ(Labels("One"), (Scripts{"ScriptComponent[scripts/b.luau] removed", "ScriptComponent[scripts/d.luau] added"}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(result.applied, 2u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "d=2", "c=3"}));
        EXPECT_EQ(Live("Two"), InFile());
    }

    TEST_F(ScriptSeveralApplyTest, RevertingOneOfTwoRemovedScriptsOfOneFileLeavesTheOtherToBeApplied) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        ASSERT_TRUE(_overrides.Revert(*_scene, ItemOf("One", "ScriptComponent[scripts/b.luau] removed")));
        ASSERT_EQ(Live("One"), (Scripts{"a=1", "b=2", "c=4"}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(result.applied, 1u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2", "c=4"}));
    }

    TEST_F(ScriptSeveralApplyTest, ApplyingOneOfTwoRemovedScriptsOfOneFileLeavesTheOtherToBeApplied) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));

        const PrefabApplyResult first = Apply(PrefabApplyRequest::OfItem(ItemOf("One", "ScriptComponent[scripts/b.luau] removed")));
        ASSERT_EQ(first.applied, 1u) << Describe(first).c_str();
        ASSERT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4"}));
        const PrefabApplyResult second = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(second.applied, 1u) << Describe(second).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "c=4"}));
    }

    TEST_F(ScriptSeveralApplyTest, UndoneAppliesGiveBothRemovalsBackAndOneApplyLeavesNoRecord) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        PrefabApplyResult first = Apply(PrefabApplyRequest::OfItem(ItemOf("One", "ScriptComponent[scripts/b.luau] removed")));
        PrefabApplyResult second = Apply(PrefabApplyRequest::OfNode(Node("One")));
        ASSERT_TRUE(Undo(second).error.empty());
        ASSERT_TRUE(Undo(first).error.empty());
        ASSERT_EQ(InFile(), (Scripts{"a=1", "b=2", "b=3", "c=4"}));

        const PrefabApplyResult both = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(both.applied, 2u) << Describe(both).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "c=4"}));
        EXPECT_EQ(History().GetJournal().Count(), 0u);
    }

    TEST_F(ScriptSeveralApplyTest, RemovingTheFirstOfTwoScriptsOfOneFileRemovesThatOneFromTheFile) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        ASSERT_EQ(Labels("One"), (Scripts{"ScriptComponent[scripts/b.luau] removed"}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_TRUE(result.skipped.empty()) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4"}));
        EXPECT_EQ(Live("Two"), InFile());
        EXPECT_TRUE(Labels("One").empty());
    }

    TEST_F(ScriptSeveralApplyTest, MovingOneOfTwoScriptsOfOneFileMovesThatOneInTheFile) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_TRUE(History().MoveComponent(*_scene, Node("One"), Script("One", "b"), Node("One").GetComponents().size() - 1));
        ASSERT_EQ(Live("One"), (Scripts{"a=1", "b=3", "c=4", "b=2"}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_TRUE(result.skipped.empty()) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4", "b=2"}));
        EXPECT_EQ(Live("Two"), InFile());
        EXPECT_TRUE(Labels("One").empty());
    }

    TEST_F(ScriptSeveralApplyTest, AScriptWhoseTwinInTheFileCannotBeToldIsNotWritten) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("One", "b"));
        Disable("One", "b");
        Disable("One", "a");

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(result.applied, 1u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1 off", "b=2", "b=3", "c=4"}));
        // The values, the enabled flag and the removal
        ASSERT_EQ(result.skipped.size(), 3u) << Describe(result).c_str();
        for (const String& line : result.skipped) {
            EXPECT_NE(line.find("which of the file's is which cannot be told"), String::npos) << line.c_str();
        }
    }

    TEST_F(ScriptSeveralApplyTest, AnEditOfATwinIsWrittenBehindAScriptAddedAheadOfIt) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b"}));
        Disable(*Node("One").GetComponents()[3]);
        ASSERT_NO_FATAL_FAILURE(Add("One", "b"));
        ASSERT_TRUE(History().MoveComponent(*_scene, Node("One"), *Node("One").GetComponents().back(), 2));
        ASSERT_EQ(Live("One"), (Scripts{"a=1", "b=", "b=2", "b=3 off"}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_TRUE(result.skipped.empty()) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=", "b=2", "b=3 off"}));
        EXPECT_EQ(Live("Two"), InFile());
    }

    TEST_F(ScriptSeveralApplyTest, AnEditOfATwinTheSceneFileLacksOneOfIsNotWrittenAndAnAddedScriptIs) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "b"}));
        Disable(*Node("Lacking").GetComponents()[3]);
        ASSERT_NO_FATAL_FAILURE(Add("Lacking", "b"));
        ASSERT_NO_FATAL_FAILURE(Add("Lacking", "b"));
        ASSERT_EQ(Live("Lacking"), (Scripts{"a=1", "b=3", "b=4 off", "b=", "b="}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Lacking")));

        // One of the two added: with it the file holds as many of the file name as the node does
        EXPECT_EQ(result.applied, 1u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2", "b=3", "b=", "b=4"}));
        EXPECT_NE(Describe(result).find("already lacks one of these"), String::npos) << Describe(result).c_str();
    }

    TEST_F(ScriptSeveralApplyTest, ARemovalBesideOneTheSceneFileAlreadyHadOfTheSameFileRemovesNeither) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("Lacking", "b"));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Lacking")));

        EXPECT_EQ(result.applied, 0u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2", "b=3", "c=4"}));
        EXPECT_NE(Describe(result).find("lacks more of these than were removed here"), String::npos) << Describe(result).c_str();
    }

    TEST_F(ScriptSeveralApplyTest, AnEditOfATwinBesideOneTheSceneFileAlreadyLacksIsNotWrittenIntoAnotherOfTheFile) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "b"}));
        // The first live b is the second of the file, which its changed flag pairs with the first
        Disable(*Node("Lacking").GetComponents()[2]);

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Lacking")));

        EXPECT_EQ(result.applied, 0u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2", "b=3", "b=4"}));
        EXPECT_NE(Describe(result).find("already lacks one of these"), String::npos) << Describe(result).c_str();
    }

    TEST_F(ScriptSeveralApplyTest, TwoTwinsEditedWithNoneLackingAreBothWritten) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        Disable(*Node("One").GetComponents()[2]);
        Disable(*Node("One").GetComponents()[3]);

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(result.applied, 2u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2 off", "b=3 off", "c=4"}));
    }

    TEST_F(ScriptSeveralApplyTest, TwoInstancesThatRemoveTheSameScriptRemoveItOnce) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("X", "b"));
        ASSERT_NO_FATAL_FAILURE(Remove("Y", "b"));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        EXPECT_EQ(result.applied, 2u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4"}));
    }

    TEST_F(ScriptSeveralApplyTest, AnEditOfOneInstanceIsWrittenIntoItsScriptWhenAnotherRemovesOneAheadOfIt) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "b"}));
        ASSERT_NO_FATAL_FAILURE(Remove("X", "b"));
        Disable(*Node("Y").GetComponents()[3]);

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        EXPECT_EQ(result.applied, 2u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=3 off", "b=4"}));
    }

    TEST_F(ScriptSeveralApplyTest, AnEditOfOneInstanceIsWrittenIntoItsScriptWhenAnotherAddsOneAheadOfIt) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b"}));
        ASSERT_NO_FATAL_FAILURE(Add("X", "b"));
        ASSERT_TRUE(History().MoveComponent(*_scene, Node("X"), *Node("X").GetComponents().back(), 2));
        Disable(*Node("Y").GetComponents()[3]);

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        EXPECT_EQ(result.applied, 2u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=", "b=2", "b=3 off"}));
    }

    TEST_F(ScriptSeveralApplyTest, AnEditOfAScriptThatAnotherInstanceRemovesIsNotWritten) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("X", "b"));
        Disable("Y", "b");

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        EXPECT_EQ(result.applied, 1u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4"}));
        EXPECT_NE(Describe(result).find("another instance of the node file removes"), String::npos) << Describe(result).c_str();
    }

    TEST_F(ScriptSeveralApplyTest, AMoveIsWrittenWholeWhenAnotherInstanceAddsAScriptOfTheSameFile) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Add("X", "b"));
        ASSERT_NO_FATAL_FAILURE(MoveToEnd("Y", "b"));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        EXPECT_TRUE(SkippedScripts(result).empty()) << Describe(result).c_str();
        EXPECT_EQ(result.applied, 3u);
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4", "b=2", "b="}));
    }

    TEST_F(ScriptSeveralApplyTest, AMoveOfTheOnlyScriptOfItsFileIsWrittenWholeWhenAnotherInstanceAddsOne) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "c"}));
        ASSERT_NO_FATAL_FAILURE(Add("X", "a"));
        ASSERT_NO_FATAL_FAILURE(MoveToEnd("Y", "a"));
        ASSERT_EQ(Labels("Y"), (Scripts{"ScriptComponent[scripts/a.luau] added", "ScriptComponent[scripts/a.luau] removed"}));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        EXPECT_TRUE(SkippedScripts(result).empty()) << Describe(result).c_str();
        EXPECT_EQ(result.applied, 3u);
        EXPECT_EQ(InFile(), (Scripts{"c=2", "a=1", "a="}));
    }

    TEST_F(ScriptSeveralApplyTest, AMoveIsWrittenAndAnotherInstancesRemovalOfThatScriptWaitsForTheNextApply) {
        // The instance that moves comes before the one that removes, and after it
        for (const auto& [mover, remover] : {Pair<StringView, StringView>{"X", "Y"}, {"Y", "X"}}) {
            SCOPED_TRACE(String(mover).c_str());
            ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
            ASSERT_NO_FATAL_FAILURE(MoveToEnd(mover, "b"));
            ASSERT_NO_FATAL_FAILURE(Remove(remover, "b"));

            const PrefabApplyResult first = Apply(PrefabApplyRequest::OfNode(Node("Group")));

            EXPECT_EQ(first.applied, 2u) << Describe(first).c_str();
            ASSERT_EQ(SkippedScripts(first).size(), 1u) << Describe(first).c_str();
            EXPECT_NE(SkippedScripts(first).front().find("another instance of the node file removes or moves"), String::npos) << Describe(first).c_str();
            ASSERT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4", "b=2"}));

            const PrefabApplyResult second = Apply(PrefabApplyRequest::OfNode(Node(remover)));

            EXPECT_EQ(second.applied, 1u) << Describe(second).c_str();
            EXPECT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4"}));
        }
    }

    TEST_F(ScriptSeveralApplyTest, TwoInstancesThatMoveTheSameScriptMoveItOnce) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(MoveToEnd("X", "b"));
        ASSERT_NO_FATAL_FAILURE(MoveToEnd("Y", "b"));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        EXPECT_EQ(result.applied, 2u) << Describe(result).c_str();
        EXPECT_EQ(SkippedScripts(result).size(), 2u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=3", "c=4", "b=2"}));
    }

    TEST_F(ScriptSeveralApplyTest, AMoveWhoseScriptCannotBeAddedLeavesItInItsPlace) {
        ASSERT_NO_FATAL_FAILURE(PointOutside("One", "a"));
        ASSERT_NO_FATAL_FAILURE(MoveToEnd("One", "a"));
        ASSERT_EQ(Labels("One"), (Scripts{"ScriptComponent[scripts/a.luau] added", "ScriptComponent[scripts/a.luau] removed"}));
        const String before = ReadFile(NodeFile());
        const size_t records = History().GetJournal().Count();

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(result.applied, 0u) << Describe(result).c_str();
        EXPECT_TRUE(result.files.empty());
        EXPECT_EQ(ReadFile(NodeFile()), before);
        EXPECT_EQ(History().GetJournal().Count(), records);
        ASSERT_EQ(result.skipped.size(), 2u) << Describe(result).c_str();
        for (const String& line : result.skipped) {
            EXPECT_NE(line.find("cannot be added at its new place: the reference 'outsider' names nothing"), String::npos) << line.c_str();
        }
    }

    TEST_F(ScriptSeveralApplyTest, AMoveThatCannotBeWrittenLeavesADocumentWithAFullHistoryAsItWas) {
        const auto opened = _documents.Open("config/nodes/Actor.xml");
        ASSERT_TRUE(opened.has_value() && *opened != nullptr);
        NodeFileDocument& document = static_cast<NodeFileDocument&>(**opened);
        // A full history drops its oldest step for each new one
        for (size_t i = 0; i <= CommandHistory::kMaxSteps; ++i) {
            const auto setLayer = [i](NodeFormEdit& edit) -> StructureEdit {
                edit.node.remove_attribute("layer");
                edit.node.append_attribute("layer").set_value(i % 2 == 0 ? 1 : 2);
                return {};
            };
            ASSERT_TRUE(document.ChangeForm({}, setLayer, "Fill").has_value());
        }
        ASSERT_NO_FATAL_FAILURE(PointOutside("One", "a"));
        ASSERT_NO_FATAL_FAILURE(MoveToEnd("One", "a"));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("One")));

        EXPECT_EQ(result.applied, 0u) << Describe(result).c_str();
        ASSERT_TRUE(document.Save().has_value());
        EXPECT_EQ(InFile(), (Scripts{"a=1", "b=2", "c=3"}));
    }

    TEST_F(ScriptSeveralApplyTest, AMoveThatCannotBeWrittenShutsOutNoRemovalOfAnotherInstance) {
        ASSERT_NO_FATAL_FAILURE(PointOutside("X", "a"));
        ASSERT_NO_FATAL_FAILURE(MoveToEnd("X", "a"));
        ASSERT_NO_FATAL_FAILURE(Remove("Y", "a"));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        EXPECT_EQ(result.applied, 1u) << Describe(result).c_str();
        EXPECT_EQ(SkippedScripts(result).size(), 2u) << Describe(result).c_str();
        EXPECT_EQ(InFile(), (Scripts{"b=2", "c=3"}));
    }

    TEST_F(ScriptSeveralApplyTest, AnInstanceThatKeepsItsValuesAfterAnApplyIsSaidInTheNotes) {
        ASSERT_NO_FATAL_FAILURE(ReloadWith({"a", "b", "b", "c"}));
        ASSERT_NO_FATAL_FAILURE(Remove("X", "b"));
        // Y removes the second of the two
        const auto& components = Node("Y").GetComponents();
        const auto second = eastl::find_if(components.rbegin(), components.rend(), [](const IntrusivePtr<IComponent>& component) { return component->GetInstanceLabel() == "scripts/b.luau"; });
        ASSERT_NE(second, components.rend());
        ASSERT_TRUE(History().RemoveComponent(*_scene, Node("Y"), **second));

        const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Group")));

        ASSERT_EQ(result.applied, 2u) << Describe(result).c_str();
        ASSERT_EQ(InFile(), (Scripts{"a=1", "c=4"}));
        const auto saysKept = [](const String& line) { return line.find("keeps its values: ") != String::npos && line.find("more than once with one 'script'") != String::npos; };
        EXPECT_TRUE(eastl::any_of(result.notes.begin(), result.notes.end(), saysKept)) << Describe(result).c_str();
    }

}  // namespace BECore::Tests
