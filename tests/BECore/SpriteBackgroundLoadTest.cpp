#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/Wait.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 16;
        constexpr StringView kTexturePath = "sprite_background/a.textureprobe";
        constexpr StringView kOtherPath = "sprite_background/b.textureprobe";

        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Sprite"><components>
      <component type="TransformComponent" x="10" y="20"/>
      <component type="RectComponent" width="80" height="60"/>
      <component type="SpriteRendererComponent" texturePath="sprite_background/a.textureprobe" loadInBackground="true"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// `.textureprobe`: a texture without a file or a GPU, made by the default job on the main thread. A path with "missing" loads nothing
        class TextureProbeLoader : public IResourceLoader {
        public:
            [[nodiscard]] bool CanLoad(StringView extension) const override {
                return extension == ".textureprobe";
            }

            Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override {
                co_return LoadSync(path);
            }

            IntrusivePtr<IResource> LoadSync(PoolString path) override {
                if (path.ToStringView().find("missing") != StringView::npos) {
                    return {};
                }
                return New<RecordedTexture>(Vector<uint8_t>(static_cast<size_t>(kSide) * kSide * 4, 255), kSide, kSide);
            }
        };

    }  // namespace

    class SpriteBackgroundLoadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
            static const bool registered = [] {
                CoreManager::GetResourceManager().RegisterLoader(New<TextureProbeLoader>());
                return true;
            }();
            static_cast<void>(registered);
        }

        void SetUp() override {
#if BE_SINGLE_THREAD
            GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
            CoreManager::GetResourceManager().ClearCache();
            _renderer = New<RecordingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            EXPECT_TRUE(Deliver());
            CoreManager::GetResourceManager().ClearCache();
        }

        void LoadScene() {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kSceneXml));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            _manager->SetActiveScene("Main"_intern);
        }

        SceneNode& SpriteNode() const {
            return *Require(_manager->GetSceneByName("Main"_intern)).GetRootNode().GetChildren().front();
        }

        IntrusivePtr<SpriteRendererComponent> Sprite() const {
            return SpriteNode().GetComponent<SpriteRendererComponent>();
        }

        [[nodiscard]] static bool Deliver() {
            return WaitUntil([] {
                ResourceManager& resources = CoreManager::GetResourceManager();
                resources.Update();
                return resources.GetPendingCount() == 0;
            });
        }

        const Vector<DrawCall>& Draw() {
            _renderer->ClearCalls();
            _manager->DrawAll();
            return _renderer->calls;
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(SpriteBackgroundLoadTest, APlaceholderIsDrawnUntilTheTextureIsDelivered) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());

        ASSERT_EQ(Draw().size(), 1u);
        EXPECT_EQ(At(_renderer->calls, 0).kind, DrawKind::Rect);
        EXPECT_TRUE(ColorsEqual(At(_renderer->calls, 0).color, CoreManager::GetResourceManager().GetSettings()._placeholder));
        const Rect box = At(_renderer->calls, 0).rect;
        EXPECT_EQ(box.w, 80.0f);
        EXPECT_EQ(box.h, 60.0f);

        ASSERT_TRUE(Deliver());

        ASSERT_EQ(Draw().size(), 1u);
        EXPECT_EQ(At(_renderer->calls, 0).kind, DrawKind::Texture);
        EXPECT_EQ(At(_renderer->calls, 0).texture, Require(Sprite()).GetTexture().Get());
        EXPECT_EQ(At(_renderer->calls, 0).rect.x, box.x);
        EXPECT_FALSE(Require(Sprite()).IsTextureLoading());
    }

    TEST_F(SpriteBackgroundLoadTest, ACachedTextureIsDrawnInTheFirstFrame) {
        ASSERT_TRUE(CoreManager::GetResourceManager().Load<ITexture>(kTexturePath));

        ASSERT_NO_FATAL_FAILURE(LoadScene());

        ASSERT_EQ(Draw().size(), 1u);
        EXPECT_EQ(At(_renderer->calls, 0).kind, DrawKind::Texture);
    }

    TEST_F(SpriteBackgroundLoadTest, AMissingFileDrawsNothingAndIsSaidOnce) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        LogRecorder log;
        Require(Sprite())._texturePath = "sprite_background/missing.textureprobe"_intern;
        Require(Sprite()).OnPropertyWritten("texturePath");
        ASSERT_TRUE(Deliver());

        EXPECT_TRUE(Draw().empty());
        EXPECT_TRUE(Draw().empty());

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"SpriteRendererComponent", "missing.textureprobe"}), 1u);
    }

    TEST_F(SpriteBackgroundLoadTest, ASetTextureDropsThePendingRequest) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        const Vector<uint8_t> pixels(4, 255);
        const IntrusivePtr<ITexture> own = _renderer->CreateTexture(pixels.data(), 1, 1);

        Require(Sprite()).SetTexture(own);
        ASSERT_TRUE(Deliver());

        ASSERT_EQ(Draw().size(), 1u);
        EXPECT_EQ(At(_renderer->calls, 0).texture, own.Get());
    }

    TEST_F(SpriteBackgroundLoadTest, ANewPathDropsThePendingOne) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());

        Require(Sprite())._texturePath = PoolString::Intern(kOtherPath);
        Require(Sprite()).OnPropertyWritten("texturePath");
        ASSERT_TRUE(Deliver());

        ASSERT_EQ(Draw().size(), 1u);
        EXPECT_EQ(At(_renderer->calls, 0).texture, CoreManager::GetResourceManager().Load<ITexture>(kOtherPath).Get());
    }

    TEST_F(SpriteBackgroundLoadTest, ARemovedSpriteDropsItsRequest) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        const IntrusivePtr<SpriteRendererComponent> sprite = Sprite();
        ASSERT_TRUE(Require(sprite).IsTextureLoading());

        SpriteNode().RemoveComponent(PoolString::Intern(SpriteRendererComponent::GetStaticTypeName()));

        EXPECT_FALSE(sprite->IsTextureLoading());
    }

    TEST_F(SpriteBackgroundLoadTest, TheFieldIsSavedAndLoaded) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        XmlSerializer serializer;
        Require(Sprite()).Serialize(serializer);

        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(serializer.SaveToString()));
        const IntrusivePtr<SpriteRendererComponent> loaded = New<SpriteRendererComponent>();
        loaded->Deserialize(deserializer);

        EXPECT_TRUE(loaded->_loadInBackground);
    }

}  // namespace BECore::Tests
