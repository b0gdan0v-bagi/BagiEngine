#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioClipLoader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelLoader.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontLoader.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageLoadJob.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <CoreSDL/SDLScreenshot.h>
#include <CoreSDL/SDLTextureLoader.h>
#include <SDL3/SDL.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kWindowConfig = "config/SDLWindowConfig.xml";
        constexpr uint32_t kPictureSide = 4;

        using Bytes = Vector<uint8_t>;

        /// Whether the loader made something of the file at a path
        using Loads = bool (*)(PoolString path);

        bool LoadsAudio(PoolString path) {
            AudioClipLoader loader;
            const IntrusivePtr<IResource> clip = loader.LoadSync(path);
            return clip->GetState() == ResourceState::Loaded;
        }

        bool ReadsAudioFile(PoolString path) {
            return ReadAudioFile(path).has_value();
        }

        bool LoadsModel(PoolString path) {
            return ReadModelFile(CoreManager::GetFileSystem(), path).has_value();
        }

        bool LoadsFont(PoolString path) {
            FontLoader loader;
            const IntrusivePtr<IResource> font = loader.LoadSync(path);
            return font->GetState() == ResourceState::Loaded;
        }

        bool ReadsPicture(PoolString path) {
            return ReadTextureImage(path, {.mips = TextureMips::Full(), .useCooked = false}).has_value();
        }

        Bytes EngineFile(const char* virtualPath) {
            return Tests::ReadFileBytes(CoreManager::GetFileSystem().ResolvePath(virtualPath));
        }

        Bytes Picture() {
            const std::expected<PngImage, String> png = EncodePng(PixelBuffer{kPictureSide, kPictureSide, Vector<uint8_t>(kPictureSide * kPictureSide * 4, 255)}, 0);
            EXPECT_TRUE(png.has_value());
            return png ? Bytes(png->bytes.begin(), png->bytes.end()) : Bytes{};
        }

        Bytes SquareModel() {
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            return builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", square, indices));
        }

        Bytes Sound() {
            return Tests::ReadFileBytes(Path(__FILE__).Parent() / "AudioData" / "stereo-tone.ogg");
        }

        /// `inside/` is mounted as content, `outside/` beside it is nobody's
        class ContentAbsolutePathTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeDirectory(_folder.Root() / "inside");
                MakeDirectory(_folder.Root() / "outside");
                _mount.emplace(_folder.Root() / "inside");
                CoreManager::GetResourceManager().ClearCache();
            }

            void TearDown() override {
                CoreManager::GetResourceManager().ClearCache();
                _mount.reset();
            }

            /// Writes @p bytes and returns the absolute path
            PoolString Write(const char* folder, const char* name, const Bytes& bytes) const {
                const Path file = _folder.Root() / folder / name;
                WriteFile(file, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                return PoolString::Intern(file.View());
            }

            PoolString VirtualInside(const char* name) const {
                return PoolString::Intern(StringView(_mount->VirtualPath(name)));
            }

            /// The same bytes inside and outside: @p loads takes the inside ones by either path and never the outside ones
            void ExpectConfined(const char* name, const Bytes& bytes, Loads loads) const {
                const PoolString inside = Write("inside", name, bytes);
                const PoolString outside = Write("outside", name, bytes);
                const Path climbing = _folder.Root() / "inside" / ".." / "outside" / name;

                EXPECT_TRUE(loads(VirtualInside(name))) << "the control: the file loads by its virtual path";
                EXPECT_TRUE(loads(inside)) << "an absolute path inside the content";
                EXPECT_FALSE(loads(outside)) << "an absolute path outside the content";
                EXPECT_FALSE(loads(PoolString::Intern(climbing.View()))) << "an absolute path that climbs out of the content";
            }

            TestTempFolder _folder{"ContentAbsolutePath"};
            Optional<ScopedContentMount> _mount;
        };

        /// The loader a backend registers, over the software renderer of a headless window
        class ContentAbsolutePathTextureTest : public ContentAbsolutePathTest {
        protected:
            void SetUp() override {
                ContentAbsolutePathTest::SetUp();
                _window = New<SDLMainWindow>();
                _window->SetHeadless(true);
                if (!_window->Initialize(kWindowConfig)) {
                    _window.Reset();
                    GTEST_SKIP() << "no headless window: " << SDL_GetError();
                }
                _renderer = New<SDLRendererBackend>();
                if (!_renderer->Initialize(*_window)) {
                    _renderer.Reset();
                    GTEST_SKIP() << "no software renderer: " << SDL_GetError();
                }
                CoreManager::GetRendererManager().SetRenderer(_renderer);
                _manager.RegisterLoader(New<SDLTextureLoader>());
            }

            void TearDown() override {
                // The textures go before the renderer their SDL textures belong to
                _manager.ClearCache();
                CoreManager::GetRendererManager().SetRenderer({});
                if (_renderer) {
                    _renderer->Destroy();
                }
                if (_window) {
                    _window->Destroy();
                }
                ContentAbsolutePathTest::TearDown();
            }

            /// A refused load still gives a texture, a failed one
            [[nodiscard]] bool Loads(PoolString path) {
                const ResourceHandle<ITexture> texture = _manager.Load<ITexture>(path.ToStringView());
                return texture && texture->GetState() == ResourceState::Loaded;
            }

            IntrusivePtr<SDLMainWindow> _window;
            IntrusivePtr<SDLRendererBackend> _renderer;
            ResourceManager _manager;
        };

    }  // namespace

    TEST_F(ContentAbsolutePathTest, APictureIsReadOnlyFromTheContent) {
        ExpectConfined("picture.png", Picture(), &ReadsPicture);
    }

    TEST_F(ContentAbsolutePathTest, APickedPictureOutsideTheContentLoadsAndItsNeighbourDoesNot) {
        const Bytes picture = Picture();
        const PoolString picked = Write("outside", "picked.png", picture);
        const PoolString neighbour = Write("outside", "neighbour.png", picture);
        ASSERT_FALSE(ReadsPicture(picked));

        CoreManager::GetFileSystem().AllowPickedFile(Path(picked.ToStringView()));

        EXPECT_TRUE(ReadsPicture(picked));
        EXPECT_FALSE(ReadsPicture(neighbour));
    }

    /// Where the variants of the art tools lie: the app's own root needs no grant
    TEST_F(ContentAbsolutePathTest, AFileUnderAContentRootNeedsNoGrantAndANewRootForgetsTheGrants) {
        const Path variant = _folder.Root() / "inside" / "artgen" / "out" / "variant.png";
        MakeDirectory(variant.Parent());
        WriteFile(variant, "variant");
        const PoolString picked = Write("outside", "picked.png", Picture());
        FileSystem files;
        files.AddContentRoot(_folder.Root() / "inside");

        EXPECT_FALSE(files.ResolveContentPath(variant.View()).Empty());
        files.AllowPickedFile(Path(picked.ToStringView()));
        ASSERT_FALSE(files.ResolveContentPath(picked.ToStringView()).Empty());

        files.SetRootPath(_folder.Root() / "inside");

        EXPECT_TRUE(files.ResolveContentPath(picked.ToStringView()).Empty());
    }

    TEST_F(ContentAbsolutePathTextureTest, ATextureIsLoadedOnlyFromTheContent) {
        const Bytes picture = Picture();
        const PoolString inside = Write("inside", "picture.png", picture);
        const PoolString outside = Write("outside", "picture.png", picture);

        EXPECT_TRUE(Loads(VirtualInside("picture.png"))) << "the control: the file loads by its virtual path";
        EXPECT_TRUE(Loads(inside)) << "an absolute path inside the content";
        EXPECT_FALSE(Loads(outside)) << "an absolute path outside the content";
    }

    TEST_F(ContentAbsolutePathTest, ASoundClipIsLoadedOnlyFromTheContent) {
        ExpectConfined("sound.ogg", Sound(), &LoadsAudio);
    }

    TEST_F(ContentAbsolutePathTest, TheFileOfAStreamedSoundIsReadOnlyFromTheContent) {
        ExpectConfined("music.ogg", Sound(), &ReadsAudioFile);
    }

    TEST_F(ContentAbsolutePathTest, AModelIsReadOnlyFromTheContent) {
        ExpectConfined("model.glb", SquareModel(), &LoadsModel);
    }

    TEST_F(ContentAbsolutePathTest, AFontIsLoadedOnlyFromTheContent) {
        ExpectConfined("font.ttf", EngineFile("assets/fonts/PT_Sans-Web-Regular.ttf"), &LoadsFont);
    }

}  // namespace BECore::Tests
