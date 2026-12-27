// What holds a rewritten asset takes it in. Restores through the same function are ProjectHistoryControlTest's.

#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioDecode.h>
#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/MountedFolderTest.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/AssetBrowser/AssetReload.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "asset_reload_test";

        // "Late" names a file that is not there when the scenes load; the source of "Aside" is in a scene that is not active
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Late"><components><component type="AudioSourceComponent" clip="asset_reload_test/late.wav"/></components></node>
  </nodes></scene>
  <scene type="Scene" name="Aside"><nodes>
    <node name="Radio"><components><component type="AudioSourceComponent" clip="asset_reload_test/radio.wav"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        class AssetReloadTest : public MountedFolderTest {
        protected:
            AssetReloadTest() : MountedFolderTest(kMount) {}

            void SetUp() override {
                MountedFolderTest::SetUp();
                WriteSound("radio.wav", 8);
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenesXml));
                _scenes = New<SceneManager>();
                _scenes->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _scenes->Initialize();
                EngineEnvironment::UseSceneManager(_scenes);
            }

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                CoreManager::GetResourceManager().ClearCache();
                MountedFolderTest::TearDown();
            }

            /// Silence of @p frames samples, so that two clips are told apart by their length
            void WriteSound(const char* name, size_t frames) const {
                const Vector<float> samples(frames, 0.0f);
                const AudioEncodeResult wav = EncodeWav({samples.data(), samples.size()}, AudioFormat{8000, 1}, WavSampleFormat::Pcm16);
                ASSERT_TRUE(wav.has_value());
                WriteFile(_dir / name, StringView(reinterpret_cast<const char*>(wav->data()), wav->size()));
            }

            [[nodiscard]] size_t Frames(const char* scene, const char* node) const {
                SceneNode& found = Require(FindNodeBelow(Require(_scenes->GetSceneByName(PoolString::Intern(scene))).GetRootNode(), node));
                const auto source = found.GetComponent<AudioSourceComponent>();
                return source && source->GetLoadedClip() != nullptr ? source->GetLoadedClip()->GetFrameCount() : 0;
            }

            IntrusivePtr<SceneManager> _scenes;
        };

        TEST_F(AssetReloadTest, ASoundReachesTheSourcesOfEveryLoadedScene) {
            WriteSound("radio.wav", 16);
            ReloadAsset(PoolString::Intern(VirtualPath("radio.wav")));
            EXPECT_EQ(Frames("Aside", "Radio"), 16u);
        }

        TEST_F(AssetReloadTest, AFileWrittenAfterAFailedLoadIsRead) {
            ASSERT_EQ(Frames("Main", "Late"), 0u);
            WriteSound("late.wav", 8);
            ReloadAsset(PoolString::Intern(VirtualPath("late.wav")));
            EXPECT_EQ(Frames("Main", "Late"), 8u);
        }

    }  // namespace

}  // namespace BECore::Tests
