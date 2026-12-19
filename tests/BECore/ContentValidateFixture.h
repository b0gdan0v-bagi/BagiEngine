#pragma once

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/TextSettings.h>
#include <BECore/Widgets/ContentValidateAnswers.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// `content_validate` over a content root, a ConfigManager and a TextureLibrary of the test's own: the sprite `ok` with its texture and `lost`
    /// whose texture file is gone, and the sound, the font and the screen a clean scene names
    class ContentValidateFixture : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineContentValidate");
            RemoveDirectory(_folder);
            Write("config/TextureLibrary.xml", R"(<TextureLibrary><sprites>
  <sprite name="ok" texturePath="assets/ok.png"><srcRect x="0" y="0" w="8" h="8"/></sprite>
  <sprite name="lost" texturePath="assets/lost.png"><srcRect x="0" y="0" w="8" h="8"/></sprite>
</sprites></TextureLibrary>)");
            Write("assets/ok.png", "texture");
            Write("assets/ok.wav", "sound");
            Write("assets/ok.ttf", "font");
            Write("assets/ui/ok.ui.xml", R"(<screen><elements>
  <element type="UIElement" name="Logo"><components><component type="UIImageComponent" sprite="ok"/></components></element>
</elements></screen>)");
            RegisterContentValidateControl(
                _service,
                {[this] { return _active; }, [this] { return _provided; }, [this] { return &_library; }, [this] { return _fallbackOutput; }, nullptr, nullptr, {}, {}, [this] { return &_text; }});
        }

        void TearDown() override {
            _manager.Reset();
            for (const PoolString name : SpriteNames()) {
                CoreManager::GetTextureLibrary().Remove(name);
            }
            RemoveDirectory(_folder);
        }

        static Array<PoolString, 2> SpriteNames() {
            return {"ok"_intern, "lost"_intern};
        }

        Path Root() const {
            return _folder / "root";
        }

        void Write(const char* file, StringView text) const {
            WriteFile(Root() / file, text);
        }

        /// The text of the node file `nodes/<name>` with @p components
        void WriteNodeFile(const char* name, StringView components) const {
            Write(Format("config/nodes/{}.xml", name).c_str(), Format(R"(<node name="{}" contentVersion="{}"><components>{}</components></node>)", name, kContentVersion, components));
        }

        /// Writes SceneConfig with the scene Main of the node elements @p nodes, whose element has @p sceneAttributes besides, mounts the root and loads
        /// it. Use through ASSERT_NO_FATAL_FAILURE
        void Start(StringView nodes, StringView sceneAttributes = {}) {
            StartScenes(Format(R"(<scene type="Scene" name="Main" {}><nodes>{}</nodes></scene>)", sceneAttributes, nodes));
        }

        /// Start() with the `<scene>` elements @p scenes, of which `Main` is the active scene. Use through ASSERT_NO_FATAL_FAILURE
        void StartScenes(StringView scenes) {
            Write("config/SceneConfig.xml", Format(R"(<SceneManager contentVersion="{}"><scenes>{}</scenes></SceneManager>)", kContentVersion, scenes));
            _fileSystem.AddContentRoot(Root());
            _fileSystem.Initialize();
            OnFileSystemReady();
            _configs.Initialize();
            const UniquePtr<IDeserializer> library = _configs.CreateDeserializer("TextureLibrary");
            ASSERT_NE(library, nullptr);
            _library.Load(*library);
            // The components ask the program's library which of their fields a file holds, so it has to know the same sprites
            for (const PoolString name : SpriteNames()) {
                const SpriteEntry* const entry = _library.GetSprite(name);
                ASSERT_NE(entry, nullptr);
                CoreManager::GetTextureLibrary().AddOrUpdate(*entry);
            }
            _manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(_fileSystem));
            _manager->Initialize();
            _active = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_active, nullptr);
            _provided = &_configs;
        }

        /// Called by Start once the root is mounted and before the scene is built: a case whose components read the program's config manager gives it one here
        virtual void OnFileSystemReady() {}

        ControlReply Call(StringView params = {}) {
            return CallControlText(_service, 1, "content_validate", params);
        }

        /// The answer of a call that has to succeed
        ContentValidateAnswer Validate(StringView params = {}) {
            const ControlReply reply = Call(params);
            ContentValidateAnswer answer;
            EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            JsonDeserializer deserializer;
            if (reply.IsOk() && deserializer.Load(reply.Result())) {
                answer.Deserialize(deserializer);
                EXPECT_FALSE(deserializer.HasErrors()) << String(reply.Text()).c_str();
            }
            return answer;
        }

        /// A finding as one line, `severity kind node|component|field`, without the message and the runtime id
        static String Brief(const ContentFinding& finding) {
            return Format("{} {} {}|{}|{}", EnumUtils<ContentSeverity>::ToString(finding.severity), EnumUtils<ContentFindingKind>::ToString(finding.kind), finding.node, finding.component,
                          finding.field);
        }

        static Vector<String> BriefsOf(const ContentValidateAnswer& answer) {
            Vector<String> briefs;
            for (const ContentFinding& finding : answer.findings) {
                briefs.push_back(Brief(finding));
            }
            return briefs;
        }

        /// The message of the first finding of @p answer whose brief is @p brief; empty and a test failure when there is none
        static String MessageOf(const ContentValidateAnswer& answer, StringView brief) {
            for (const ContentFinding& finding : answer.findings) {
                if (StringView(Brief(finding)) == brief) {
                    return finding.message;
                }
            }
            ADD_FAILURE() << "no finding " << String(brief).c_str();
            return {};
        }

        ControlService _service;
        Path _folder;
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
        TextureLibrary _library;
        TextSettings _text = TextSettings::Default();  // a test that needs families fills them
        IntrusivePtr<SceneManager> _manager;
        Scene* _active = nullptr;            // what the providers give
        ConfigManager* _provided = nullptr;  // the same
        Optional<Vec2> _fallbackOutput = Vec2{1280.0f, 720.0f};
    };

}  // namespace BECore::Tests
