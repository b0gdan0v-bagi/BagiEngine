#pragma once

// What the suites of AnimationPlayerComponent share: the free helpers over a node and its player, and the fixture of a suite whose clip configs live in a temp folder

#include <BECore/Animation/TweenManager.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // Frame times and key times are powers of two, so the sums and the interpolated numbers are exact
    inline constexpr float kFrame = 0.25f;

    inline void Frames(int count) {
        for (int frame = 0; frame < count; ++frame) {
            CoreManager::GetTweens().Advance(kFrame);
        }
    }

    inline IntrusivePtr<SceneNode> ChildNamed(const SceneNode& parent, StringView name) {
        for (const IntrusivePtr<SceneNode>& node : parent.GetChildren()) {
            if (node->GetName().ToStringView() == name) {
                return node;
            }
        }
        ADD_FAILURE() << "no node " << String(name).c_str();
        return {};
    }

    inline AnimationPlayerComponent& Player(const IntrusivePtr<SceneNode>& node) {
        return Require(node->GetComponent<AnimationPlayerComponent>());
    }

    /// A write of a field by name, as `scene_set` does it: the checked write, then the component is told
    inline bool WriteField(AnimationPlayerComponent& player, StringView field, const PropertyValue& value) {
        const auto written = SetProperty(TypedRef::Of(player), field, value, {.allowInterning = true});
        if (written.has_value()) {
            player.OnPropertyWritten(field.substr(0, field.find_first_of(".[")));
        }
        return written.has_value();
    }

    inline PropertyValue Num(double value) {
        return PropertyValue(std::in_place_type<double>, value);
    }

    /// What a method wrote, as the text of one JSON object
    class ResultText {
    public:
        ISerializer& Serializer() {
            return _serializer;
        }

        String Take() {
            _serializer.Finish();
            return _text;
        }

    private:
        String _text;
        JsonWriter _writer{_text};
        JsonStreamSerializer _serializer{_writer};
    };

    /// A scene `Main` of its own, over clip configs written into a temp folder of the case
    class AnimationPlayerFixture : public ::testing::Test {
    protected:
        explicit AnimationPlayerFixture(const String& folderPrefix) : _folderPrefix(folderPrefix) {}

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory(_folderPrefix);
            MakeEmptyDirectory(_folder);
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetTweens().Clear();
            if (_original) {
                _mine = EngineEnvironment::UseConfigManager(std::move(_original));
                _mine.reset();
            }
            RemoveDirectory(_folder);
        }

        /// The clip configs of the case, by stem; the game's config manager reads them until the case ends
        void ProvideClips(const Vector<Pair<String, String>>& clips) {
            for (const auto& [name, text] : clips) {
                WriteFile(_folder / Format("{}.xml", name), text);
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _folder));
            _mine = MakeUnique<ConfigManager>(_fileSystem);
            _mine->Initialize();
            _original = EngineEnvironment::UseConfigManager(std::move(_mine));
        }

        void Load(StringView nodes) {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes)));
            _manager = LoadTestScenes(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
        }

        Scene& Main() {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<ConfigManager> _mine;
        UniquePtr<ConfigManager> _original;
        IntrusivePtr<SceneManager> _manager;

    private:
        String _folderPrefix;
    };

}  // namespace BECore::Tests
