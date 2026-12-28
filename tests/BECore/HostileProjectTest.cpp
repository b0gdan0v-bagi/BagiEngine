#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioClipLoader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelLoader.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Material/MaterialLoader.h>
#include <BECore/Renderer/Render3D/LutTexture.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/HeightMapLoader.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontLoader.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/ImageLoadJob.h>
#include <CoreSDL/SDLScreenshot.h>
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "hostile-project-test";
        constexpr uint32_t kPictureWidth = 4;
        /// With the width above, a picture that is also a colour strip and a density map
        constexpr uint32_t kPictureHeight = 2;
        constexpr int kJpegQuality = 90;
        /// Too few for the pages of a stream or the frame of a picture
        constexpr size_t kHeaderOnly = 40;

        using Bytes = Vector<uint8_t>;

        /// Whether the loader made something of the file at a virtual path
        using Loads = bool (*)(PoolString path);

        bool LoadsAudio(PoolString path) {
            AudioClipLoader loader;
            const IntrusivePtr<IResource> clip = loader.LoadSync(path);
            return clip->GetState() == ResourceState::Loaded;
        }

        bool LoadsModel(PoolString path) {
            return ReadModelFile(CoreManager::GetFileSystem(), path).has_value();
        }

        bool LoadsMaterial(PoolString path) {
            return ReadMaterialFile(CoreManager::GetFileSystem(), path.ToStringView()).has_value();
        }

        bool LoadsFont(PoolString path) {
            FontLoader loader;
            const IntrusivePtr<IResource> font = loader.LoadSync(path);
            return font->GetState() == ResourceState::Loaded;
        }

        bool LoadsHeightMap(PoolString path) {
            HeightMapLoader loader;
            const IntrusivePtr<IResource> map = loader.LoadSync(path);
            return map->GetState() == ResourceState::Loaded;
        }

        bool LoadsPicture(PoolString path) {
            return ReadTextureImage(path, {.mips = TextureMips::Full(), .useCooked = false}).has_value();
        }

        bool LoadsColourTable(PoolString path) {
            RecordingRenderer renderer;
            renderer.SetImageDecoder(&DecodePngOrJpegImage);
            return LoadLutTexture(renderer, path).has_value();
        }

        /// A scatter field with a model of the project places its copies only when its density map was read
        bool LoadsDensityMap(PoolString path) {
            constexpr const char* kScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" y="1" z="6"/><component type="Camera3DComponent"/>
    </components></node>
    <node name="Field"><components>
      <component type="TransformComponent"/>
      <component type="ModelScatterComponent" flatSize="0" densityMap="{}">
        <models><item model="{}/model.glb"/></models>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";
            const IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
            renderer->SetGpuDevice(New<RecordingGpuDevice>());
            renderer->SetImageDecoder(&DecodePngOrJpegImage);
            CoreManager::GetRendererManager().SetRenderer(renderer);
            bool placed = false;
            {
                const String xml = Format(kScene, path.ToStringView(), kMount);
                const IntrusivePtr<SceneManager> scenes = LoadTestScenes(StringView(xml));
                scenes->Initialize();
                SceneSpatialSystem& system = *scenes->GetSceneByName("Space"_intern)->FindSystem<SceneSpatialSystem>();
                system.Fill(*renderer);
                placed = !system.GetFilledScene().instanceSets.empty();
            }
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            return placed;
        }

        Bytes ToBytes(StringView text) {
            return Bytes(text.begin(), text.end());
        }

        Bytes EngineFile(const char* virtualPath) {
            return Tests::ReadFileBytes(CoreManager::GetFileSystem().ResolvePath(virtualPath));
        }

        Bytes SquareModel() {
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            return builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", square, indices));
        }

    }  // namespace

    /**
     * A project of somebody else: `project/`, mounted under a mount point of the test (SetProjectFolder on the shared FileSystem cannot be taken
     * back), and `outside/` beside it, which nothing of the project may reach.
     *
     * A new loader of content, or a new path field of content, gets a row here; its refusal of an absolute path is in ContentAbsolutePathTest.
     * Not asserted either way: LoggerConfig.xml and the scripts of `tools/` (`foreign-project-trust`), and the fonts of the editor
     * (`editor-fonts-unchecked`).
     */
    class HostileProjectTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            MakeDirectory(_folder.Root() / "project");
            MakeDirectory(_folder.Root() / "outside");
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMount), _folder.Root() / "project"));
            CoreManager::GetResourceManager().ClearCache();
        }

        void TearDown() override {
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMount));
        }

        void Write(const char* folder, const char* name, const Bytes& bytes) const {
            WriteFile(_folder.Root() / folder / name, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }

        static PoolString Virtual(StringView folder, const char* name) {
            return PoolString::Intern(StringView(Format("{}{}{}", kMount, folder, name)));
        }

        Bytes Picture() const {
            const std::expected<PngImage, String> png = EncodePng(PixelBuffer{kPictureWidth, kPictureHeight, Vector<uint8_t>(kPictureWidth * kPictureHeight * 4, 255)}, 0);
            EXPECT_TRUE(png.has_value());
            return png ? Bytes(png->bytes.begin(), png->bytes.end()) : Bytes{};
        }

        /// A picture as SDL writes it: a JPEG when @p jpeg, else a BMP
        Bytes SdlPicture(bool jpeg) const {
            const String path = _folder.PathOf(jpeg ? "made.jpg" : "made.bmp");
            SDL_Surface* surface = SDL_CreateSurface(kPictureWidth, kPictureHeight, SDL_PIXELFORMAT_RGB24);
            EXPECT_NE(surface, nullptr);
            EXPECT_TRUE(jpeg ? IMG_SaveJPG(surface, path.c_str(), kJpegQuality) : SDL_SaveBMP(surface, path.c_str())) << SDL_GetError();
            SDL_DestroySurface(surface);
            return Tests::ReadFileBytes(Path(path));
        }

        TestTempFolder _folder{"HostileProject"};
    };

    TEST_F(HostileProjectTest, APathThatClimbsOutOfItsMountLoadsNothingThroughAnyLoader) {
        struct Row {
            const char* name;
            Bytes bytes;
            Loads loads;
        };
        const Path fixtures = Path(__FILE__).Parent() / "AudioData";
        // The model comes first: the scatter field of the last row uses the project's
        const Row rows[] = {
            {"model.glb", SquareModel(), &LoadsModel},
            {"sound.ogg", Tests::ReadFileBytes(fixtures / "stereo-tone.ogg"), &LoadsAudio},
            {"font.ttf", EngineFile("assets/fonts/PT_Sans-Web-Regular.ttf"), &LoadsFont},
            {"ground.height", ToBytes("any bytes: a tile judges them"), &LoadsHeightMap},
            {"skin.material.xml", ToBytes("<Material/>"), &LoadsMaterial},
            {"picture.png", Picture(), &LoadsPicture},
            {"strip.png", Picture(), &LoadsColourTable},
            {"density.png", Picture(), &LoadsDensityMap},
        };
        static_assert(std::size(rows) > 0);

        for (const Row& row : rows) {
            SCOPED_TRACE(row.name);
            Write("project", row.name, row.bytes);
            Write("outside", row.name, row.bytes);

            EXPECT_TRUE(row.loads(Virtual("/", row.name))) << "the control: the same bytes inside the project load";
            EXPECT_FALSE(row.loads(Virtual("/../outside/", row.name)));
            EXPECT_FALSE(row.loads(Virtual("\\..\\outside\\", row.name)));
            EXPECT_EQ(Tests::ReadFileBytes(_folder.Root() / "outside" / row.name), row.bytes);
        }
    }

    TEST_F(HostileProjectTest, ADamagedFileOfTheProjectIsRefused) {
        struct Row {
            const char* name;
            Bytes bytes;
            size_t kept;  ///< of the bytes, in the damaged file
            Loads loads;
        };
        const Bytes font = EngineFile("assets/fonts/PT_Sans-Web-Regular.ttf");
        const Bytes sound = Tests::ReadFileBytes(Path(__FILE__).Parent() / "AudioData" / "stereo-tone.ogg");
        const Bytes jpeg = SdlPicture(true);
        const Bytes bmp = SdlPicture(false);
        const Row rows[] = {
            {"font.ttf", font, font.size() / 2, &LoadsFont},
            {"sound.ogg", sound, kHeaderOnly, &LoadsAudio},
            {"picture.jpg", jpeg, kHeaderOnly, &LoadsPicture},
            {"picture.bmp", bmp, bmp.size() / 2, &LoadsPicture},
        };
        static_assert(std::size(rows) > 0);

        for (const Row& row : rows) {
            SCOPED_TRACE(row.name);
            ASSERT_LT(row.kept, row.bytes.size());
            Write("project", row.name, row.bytes);
            EXPECT_TRUE(row.loads(Virtual("/", row.name))) << "the control: the whole file loads";

            Write("project", row.name, Bytes(row.bytes.begin(), row.bytes.begin() + row.kept));
            EXPECT_FALSE(row.loads(Virtual("/", row.name)));
        }
    }

}  // namespace BECore::Tests
