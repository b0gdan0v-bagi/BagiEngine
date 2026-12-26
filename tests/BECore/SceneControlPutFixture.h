#pragma once

// The fixture of the tests of `scene_put`: a scene of its own over a ConfigManager on a temporary folder, with the methods that read, put and save it.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SceneEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// Counts the two events a change of a scene is told by
    class PutEvents : public SubscriptionHolder {
    public:
        PutEvents() {
            Subscribe<SceneEvents::SceneStructureEditedEvent, &PutEvents::OnStructure>(this);
            Subscribe<SceneEvents::SceneNodeEditedEvent, &PutEvents::OnNode>(this);
        }

        size_t structure = 0;
        size_t node = 0;

    private:
        void OnStructure(const SceneEvents::SceneStructureEditedEvent& /*event*/) {
            ++structure;
        }
        void OnNode(const SceneEvents::SceneNodeEditedEvent& /*event*/) {
            ++node;
        }
    };

    /// @p text with the first @p from made @p to, which has to be there
    inline String With(StringView text, StringView from, StringView to) {
        String edited(text.data(), text.size());
        const size_t at = edited.find(String(from.data(), from.size()));
        EXPECT_NE(at, String::npos) << "no '" << String(from).c_str() << "' in " << edited.c_str();
        if (at != String::npos) {
            edited.replace(at, from.size(), to.data(), to.size());
        }
        return edited;
    }

    /// @p snapshot with every `id` member of a node entry taken out
    inline String WithoutIds(StringView snapshot) {
        constexpr StringView kIdMember = R"("id":)";
        String out;
        size_t at = 0;
        for (size_t found = snapshot.find(kIdMember); found != StringView::npos; found = snapshot.find(kIdMember, at)) {
            out.append(snapshot.data() + at, found - at);
            at = snapshot.find(',', found) + 1;
        }
        out.append(snapshot.data() + at, snapshot.size() - at);
        return out;
    }

    /// A list of a snapshot with these entries
    template <typename... TEntries>
    String ListOf(const TEntries&... entries) {
        String list = "[";
        const auto append = [&list](StringView entry) {
            if (list.size() > 1) {
                list.append(",");
            }
            list.append(entry.data(), entry.size());
        };
        (append(StringView(entries)), ...);
        list.append("]");
        return list;
    }

    /// The entries of the list @p key of the snapshot entry @p entry, as they are written there
    inline Vector<String> EntriesIn(StringView entry, StringView key) {
        const JsonDoc doc{entry};
        Vector<String> entries;
        for (const JsonView item : MemberOf(doc.Root(), key).Items()) {
            entries.emplace_back(item.Raw());
        }
        return entries;
    }

    class ScenePutFixture : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        /// Loads the scene `Main` of @p config and registers the methods over it
        void LoadScene(const char* config) {
            _folder = TestTempDirectory("BagiEngineScenePutTest");
            RemoveDirectory(_folder);
            WriteFile(_folder / "root" / "config" / "SceneConfig.xml", config);
            _fileSystem.AddContentRoot(_folder / "root");
            _fileSystem.Initialize();
            _configs.Initialize();
            _manager = Load();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
            _active = _scene;
            RegisterSceneControl(_service, [this] { return _active; }, {}, &_history);
            RegisterSceneSaveControl(_service, [this] { return _active; }, [this] { return &_configs; });
            RegisterSceneSnapshotControl(_service, [this] { return _active; });
            RegisterScenePutControl(_service, [this] { return _active; }, [this] { return _authoring; }, _history);
            _client = _service.OpenLocalClient("tool");
        }

        void TearDown() override {
            _history.Clear();
            _manager.Reset();
            RemoveDirectory(_folder);
        }

        IntrusivePtr<SceneManager> Load() {
            const NodeFileLoader loader = MakeFileSystemNodeLoader(_fileSystem);
            IntrusivePtr<SceneManager> manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), loader);
            manager->Initialize();
            return manager;
        }

        ControlReply Call(StringView method, StringView params = {}) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
            _service.Drain();
            return reply;
        }

        /// The `snapshot` of the node at @p path, of the scene when it is empty
        String Snapshot(StringView path = {}) {
            const ControlReply reply = Call("scene_snapshot", path.empty() ? String("{}") : Format(R"({{"node":"{}"}})", path));
            EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            return RawOf(reply.Result(), "snapshot");
        }

        ControlReply Put(StringView path, StringView snapshot) {
            const String node = path.empty() ? String("null") : Format(R"("{}")", path);
            return Call("scene_put", Format(R"({{"node":{},"snapshot":{}}})", node, snapshot));
        }

        SceneNode& Node(StringView name) {
            return Require(FindNodeBelow(_scene->GetRootNode(), name));
        }

        /// The put fails with @p code, its message names @p place, and nothing shows that it was tried
        void ExpectRefused(StringView path, StringView snapshot, StringView code, StringView place) {
            const String authored = AuthoredNodesText(_scene->GetRootNode());
            const size_t steps = _history.GetSteps().GetStepCount();
            const size_t touches = _service.Touches().Size();
            const PutEvents events;

            const ControlReply reply = Put(path, snapshot);

            EXPECT_EQ(reply.ErrorCode(), code) << reply.ErrorMessage().c_str() << "\n" << String(snapshot).c_str();
            EXPECT_NE(reply.ErrorMessage().find(String(place.data(), place.size())), String::npos) << reply.ErrorMessage().c_str();
            EXPECT_EQ(AuthoredNodesText(_scene->GetRootNode()), authored);
            EXPECT_EQ(_history.GetSteps().GetStepCount(), steps);
            EXPECT_EQ(_service.Touches().Size(), touches);
            EXPECT_EQ(events.structure + events.node, 0u);
        }

        /// The component entries of the node at @p path, as the snapshot writes them
        Vector<String> ComponentsOf(StringView path) {
            return EntriesIn(Snapshot(path), "components");
        }

        /// A put that changes what the scene is made of: one step and one event, whose undo gives the scene back and whose redo gives the result back,
        /// ids included. The answer
        ControlReply PutStructure(StringView path, StringView snapshot) {
            const String before = Snapshot();
            const size_t steps = _history.GetSteps().GetStepCount();
            const PutEvents events;

            ControlReply reply = Put(path, snapshot);

            EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str() << "\n" << String(snapshot.data(), snapshot.size()).c_str();
            EXPECT_EQ(BoolOf(reply.Result(), "changed"), true);
            EXPECT_EQ(_history.GetSteps().GetStepCount(), steps + 1);
            EXPECT_EQ(events.structure, 1u);
            EXPECT_EQ(events.node, 0u);
            const String after = Snapshot();
            EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
            EXPECT_EQ(Snapshot(), before);
            EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
            EXPECT_EQ(Snapshot(), after);
            return reply;
        }

        bool IsTouched(uint64_t node, StringView component = {}) const {
            const ControlTouches& touches = _service.Touches();
            for (size_t i = 0; i < touches.Size(); ++i) {
                if (touches.At(i).nodeId == node && StringView(touches.At(i).component) == component) {
                    return true;
                }
            }
            return false;
        }

        ControlService _service;
        Path _folder;
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
        Scene* _active = nullptr;  // what the providers give
        bool _authoring = true;
        SceneEditHistory _history;
        IntrusivePtr<ControlClient> _client;
    };

}  // namespace BECore::Tests
