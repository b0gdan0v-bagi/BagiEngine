#pragma once

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/SceneReferencesTest.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <gtest/gtest.h>
#include <ostream>

namespace BECore::Tests {

    /// One reference that holds a text: who holds it and what it resolves to, by identity. A node is a runtime id while the scene lives and a place after a
    /// reload (SceneReferencesFixture::Places)
    struct ResolvedReference {
        String owner;
        String field;
        String target;  ///< "-" when it names nothing

        bool operator==(const ResolvedReference& other) const {
            return owner == other.owner && field == other.field && target == other.target;
        }
    };

    using ResolvedReferences = Vector<ResolvedReference>;

    inline void PrintTo(const ResolvedReference& reference, std::ostream* out) {
        *out << reference.owner.c_str() << "." << reference.field.c_str() << " -> " << reference.target.c_str();
    }

    inline String IdentityOf(const SceneNode* node) {
        return node != nullptr ? Format("{}", node->GetRuntimeId()) : String("-");
    }

    inline void SortReferences(ResolvedReferences& references) {
        eastl::sort(references.begin(), references.end(),
                    [](const ResolvedReference& left, const ResolvedReference& right) { return left.owner != right.owner ? left.owner < right.owner : left.field < right.field; });
    }

    /**
     * @brief A scene over a config folder of the test's own with references of every direction, and what the scene commands need
     *
     * References point at `Group`, into its subtree, out of it, and across the boundary of the two instances of `nodes/Card`, in and out, one of them
     * through the instance of `nodes/Chip` that the file nests.
     */
    class SceneReferencesFixture : public ::testing::Test {
    public:
        static constexpr const char* kCardFile = R"(<node name="Card" refId="card" contentVersion="{}"><components>
  <component type="SrLinkComponent" target="b"/>
</components><children>
  <node name="A" refId="a"><components><component type="SrLinkComponent" target="hud" link="b"/></components></node>
  <node name="B" refId="b"><components><component type="SrLinkComponent" target="a"/></components></node>
  <node name="C"><components><component type="SrLinkComponent"/></components></node>
  <node ref="nodes/Chip" name="Chip" instanceId="chip"/>
</children></node>)";

        static constexpr const char* kChipFile = R"(<node name="Chip" refId="chip" contentVersion="{}"><components>
  <component type="SrLinkComponent" target="hud" link="chip"/>
</components></node>)";

        static constexpr const char* kNodes = R"(<node name="Hud" refId="hud"><components><component type="SrLinkComponent" target="group" link="item"/></components></node>
<node name="Far" refId="far"><components><component type="SrLinkComponent" target="leaf" link="first"/></components></node>
<node name="Into" refId="into"><components><component type="SrLinkComponent" target="first/a" link="second/chip"/></components></node>
<node name="Group" refId="group"><components><component type="SrLinkComponent" target="hud" link="item"/></components><children>
  <node name="Item" refId="item"><components><component type="TransformComponent"/><component type="SrLinkComponent" target="hud" link="group"/></components><children>
    <node name="Leaf" refId="leaf"><components><component type="SrLinkComponent" target="item"/></components></node>
    <node name="Twig" refId="twig"/>
  </children></node>
</children></node>
<node name="Other" refId="other"><components><component type="SrLinkComponent" target="twig"/></components></node>
<node ref="nodes/Card" name="First" instanceId="first"/>
<node ref="nodes/Card" name="Second" instanceId="second"/>)";

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiSceneStructureReferencesTest");
            RemoveDirectory(_folder);
            WriteFile(_folder / "root" / "config" / "nodes" / "Card.xml", Format(kCardFile, kContentVersion));
            WriteFile(_folder / "root" / "config" / "nodes" / "Chip.xml", Format(kChipFile, kContentVersion));
            WriteFile(ConfigFile(), SceneConfigText(kNodes));
            _fileSystem.AddContentRoot(_folder / "root");
            _fileSystem.Initialize();
            _configs.Initialize();
            _manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), _images.MakeLoader());
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            EngineEnvironment::UseSceneManager(_manager);
            History().Clear();
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetPlaySession().BeginEditing();
            _handle = _documents.Add(_nodes);
            RegisterSceneControl(_service, [this] { return _scene; }, {}, &History());
            RegisterScenePutControl(_service, [this] { return _scene; }, [] { return true; }, History());
            _client = _service.OpenLocalClient("tool");
        }

        void TearDown() override {
            _handle.Reset();
            CoreManager::GetPlaySession().Reset();
            History().Clear();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            RemoveDirectory(_folder);
        }

        static SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        Path ConfigFile() const {
            return _folder / "root" / "config" / "SceneConfig.xml";
        }

        ControlReply Call(StringView method, StringView params) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
            _service.Drain();
            return reply;
        }

        /// The node at @p path of names from the root
        SceneNode& Node(StringView path) const {
            SceneNode* node = &_scene->GetRootNode();
            while (!path.empty()) {
                const size_t slash = path.find('/');
                const StringView name = path.substr(0, slash);
                path.remove_prefix(slash == StringView::npos ? path.size() : slash + 1);
                SceneNode* found = nullptr;
                for (const auto& child : Require(node).GetChildren()) {
                    if (child->GetName().ToStringView() == name) {
                        found = child.Get();
                    }
                }
                node = found;
            }
            return Require(node);
        }

        static void Collect(const SceneNode& node, ResolvedReferences& references) {
            if (const auto component = node.GetComponent<SrLinkComponent>()) {
                if (!component->target.IsEmpty()) {
                    references.push_back({IdentityOf(&node), "target", IdentityOf(component->target.Get(node))});
                }
                if (!component->link.IsEmpty()) {
                    const SrLinkComponent* const linked = component->link.Get(node);
                    references.push_back({IdentityOf(&node), "link", IdentityOf(linked != nullptr ? linked->TryGetNode() : nullptr)});
                }
            }
            for (const auto& child : node.GetChildren()) {
                Collect(*child, references);
            }
        }

        ResolvedReferences References() const {
            ResolvedReferences references;
            Collect(_scene->GetRootNode(), references);
            SortReferences(references);
            return references;
        }

        /// The place of every node, by the indices from the root: what tells the same node after a reload, which gives new runtime ids
        HashMap<String, String> Places() const {
            HashMap<String, String> places;
            places["-"] = "-";
            const auto walk = [&places](const auto& self, const SceneNode& node, const String& place) -> void {
                places[IdentityOf(&node)] = place;
                for (size_t i = 0; i < node.GetChildren().size(); ++i) {
                    self(self, *node.GetChildren()[i], Format("{}/{}", place.c_str(), i));
                }
            };
            walk(walk, _scene->GetRootNode(), "");
            return places;
        }

        ResolvedReferences ReferencesByPlace() const {
            HashMap<String, String> places = Places();
            ResolvedReferences references = References();
            for (ResolvedReference& reference : references) {
                reference.owner = places[reference.owner];
                reference.target = places[reference.target];
            }
            SortReferences(references);
            return references;
        }

        /// Saves the scene and loads what was saved in its place
        void SaveAndReload() {
            ASSERT_TRUE(SaveSceneToConfig(_configs, *_scene).has_value());
            pugi::xml_document document;
            ASSERT_TRUE(document.load_string(ReadFile(ConfigFile()).c_str()));
            History().Clear();
            _manager = LoadSceneManager(XmlNode{document.document_element()}, MakeFileSystemNodeLoader(_fileSystem));
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
        }

        Path _folder;
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
        NodeFileImages _images{_fileSystem};
        NodeFileSync _sync{_images};
        InstanceOverrides _overrides{_images};
        ContentDocuments _documents;
        NodeFileDocumentSource _nodes{_fileSystem, []() -> ConfigManager* { return nullptr; }, [this]() -> Scene* { return _scene; }};
        ContentDocumentsHandle _handle;
        ControlService _service;
        IntrusivePtr<ControlClient> _client;
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
    };

}  // namespace BECore::Tests
