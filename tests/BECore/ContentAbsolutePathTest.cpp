#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioClipLoader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelLoader.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Renderer/Material/MaterialLoader.h>
#include <BECore/Renderer/Render3D/EnvironmentTexture.h>
#include <BECore/Renderer/Render3D/LutTexture.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/AssetParts.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/XmlResourceLoader.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/DecalComponent.h>
#include <BECore/Scene/Spatial/EnvironmentComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <BECore/Terrain/HeightMapLoader.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontLoader.h>
#include <BECore/UI/UIDocument.h>
#include <BECore/UI/UIDocumentLoader.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UIWebDocumentLoader.h>
#include <Common/EngineEnvironment.h>
#include <Common/EnvironmentFiles.h>
#include <Common/GlbBuilder.h>
#include <Common/MachineProbes.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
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
        /// With the width above, a picture that is also a colour strip and a density map
        constexpr uint32_t kStripHeight = 2;
        /// A side of a height map is 2^n + 1 samples of two bytes
        constexpr size_t kHeightMapBytes = 5 * 5 * 2;
        /// The red channel of the box of kSheet, which the colour of an unstyled element does not have
        constexpr uint8_t kSheetRed = 0x44;
        constexpr StringView kSheet = "#Box { width: 8px; height: 8px; background: #445566; }";

        using Bytes = Vector<uint8_t>;

        /// Whether the loader made something of the file at a path
        using Loads = FunctionRef<bool(PoolString path)>;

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

        bool LoadsHeightMap(PoolString path) {
            HeightMapLoader loader;
            const IntrusivePtr<IResource> map = loader.LoadSync(path);
            return map->GetState() == ResourceState::Loaded;
        }

        bool LoadsMaterial(PoolString path) {
            return ReadMaterialFile(CoreManager::GetFileSystem(), path.ToStringView()).has_value();
        }

        bool LoadsColourTable(PoolString path) {
            RecordingRenderer renderer;
            renderer.SetImageDecoder(&DecodePngOrJpegImage);
            return LoadLutTexture(renderer, path).has_value();
        }

        bool LoadsEnvironment(PoolString path) {
            RecordingRenderer renderer;
            return LoadEnvironmentTexture(renderer, path).has_value();
        }

        /// Whether @p component, asked what is wrong with it, has a @p severity problem of @p field
        bool Reports(const IComponent& component, ContentSeverity severity, StringView field) {
            const IntrusivePtr<SceneNode> node = New<SceneNode>();
            ComponentProblems problems(&CoreManager::GetFileSystem());
            component.ReportProblems(*node, problems);
            return eastl::any_of(problems.GetAll().begin(), problems.GetAll().end(),
                                 [&](const ComponentProblem& problem) { return problem.severity == severity && StringView(problem.field) == field; });
        }

        /// The read a terrain tile makes past the resource cache, which its check reports
        bool ReadsTileHeights(PoolString path) {
            const IntrusivePtr<TerrainComponent> tile = New<TerrainComponent>();
            tile->_heightMap = path;
            return !Reports(*tile, ContentSeverity::Error, "heightMap");
        }

        bool ChecksEnvironment(PoolString path) {
            const IntrusivePtr<EnvironmentComponent> sky = New<EnvironmentComponent>();
            sky->_environment = path;
            return !Reports(*sky, ContentSeverity::Error, "environment");
        }

        /// The decal's check warns about the shader of a material file only when it has read the file
        bool ReadsDecalMaterial(PoolString path) {
            const IntrusivePtr<DecalComponent> decal = New<DecalComponent>();
            decal->_material.materialPath = path;
            return Reports(*decal, ContentSeverity::Warning, "material");
        }

        bool OpensAssetPart(PoolString path) {
            const auto opened = OpenAssetPart(path.ToStringView(), AssetPurpose::Sim);
            return opened.has_value() && *opened;
        }

        bool SplitsAsset(PoolString path) {
            return SplitAssetFile(path.ToStringView());
        }

        bool LoadsXmlResource(PoolString path) {
            XmlResourceLoader loader;
            return loader.LoadSync(path)->GetState() == ResourceState::Loaded;
        }

        bool LoadsScreen(PoolString path) {
            UIDocumentLoader loader;
            return loader.LoadSync(path)->GetState() == ResourceState::Loaded;
        }

        bool LoadsWebScreen(PoolString path) {
            UIWebDocumentLoader loader;
            return loader.LoadSync(path)->GetState() == ResourceState::Loaded;
        }

        /// Whether the first element of the web screen at @p path got the colour of the style sheets these cases link
        bool TakesTheSheetColour(PoolString path) {
            UIWebDocumentLoader loader;
            const IntrusivePtr<IResource> document = loader.LoadSync(path);
            UIScreenContent content;
            if (document->GetState() != ResourceState::Loaded || !static_cast<UIDocument&>(*document).Instantiate(content) || content.elements.empty()) {
                ADD_FAILURE() << "no screen at " << path.ToStringView().data();
                return false;
            }
            const Color colour = content.elements.front()->color;
            return colour.r == kSheetRed;
        }

        bool OpensDocument(PoolString path) {
            return OpenDeserializer(path.ToStringView()).has_value();
        }

        bool LoadsSkeleton(PoolString path) {
            SkeletonLoader loader;
            return loader.LoadSync(path)->GetState() == ResourceState::Loaded;
        }

        /// A scatter field places its copies of @p model only when its density map was read
        bool PlacesByDensity(PoolString map, PoolString model) {
            constexpr const char* kScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Space"><nodes>
    <node name="Eye"><components>
      <component type="TransformComponent" y="1" z="6"/><component type="Camera3DComponent"/>
    </components></node>
    <node name="Field"><components>
      <component type="TransformComponent"/>
      <component type="ModelScatterComponent" flatSize="0" densityMap="{}">
        <models><item model="{}"/></models>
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
                const String xml = Format(kScene, map.ToStringView(), model.ToStringView());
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

        Bytes Picture(uint32_t height = kPictureSide) {
            const std::expected<PngImage, String> png = EncodePng(PixelBuffer{kPictureSide, height, Vector<uint8_t>(kPictureSide * height * 4, 255)}, 0);
            EXPECT_TRUE(png.has_value());
            return png ? Bytes(png->bytes.begin(), png->bytes.end()) : Bytes{};
        }

        Bytes SquareModel() {
            GlbBuilder builder;
            const uint32_t square = builder.Accessor<float>("VEC3", {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f});
            const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 2, 3});
            return builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", square, indices));
        }

        Bytes BinaryDocument(const Path& scratch) {
            BinarySerializer serializer;
            EXPECT_TRUE(serializer.BeginObject("probe"));
            serializer.EndObject();
            EXPECT_TRUE(serializer.SaveToFile(scratch));
            return Tests::ReadFileBytes(scratch);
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
                ExpectConfined(name, name, bytes, loads);
            }

            /// As above, for a loader that is asked for @p asked and reads the file @p name beside it
            void ExpectConfined(const char* name, const char* asked, const Bytes& bytes, Loads loads) const {
                Write("inside", name, bytes);
                Write("outside", name, bytes);
                const PoolString inside = PoolString::Intern((_folder.Root() / "inside" / asked).View());
                const PoolString outside = PoolString::Intern((_folder.Root() / "outside" / asked).View());
                const Path climbing = _folder.Root() / "inside" / ".." / "outside" / asked;

                EXPECT_TRUE(loads(VirtualInside(asked))) << "the control: the file loads by its virtual path";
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
                if (!HasDummyVideoDriver()) {
                    GTEST_SKIP() << kNoDummyVideoDriverSkip;
                }
                if (!HasSoftwareRenderDriver()) {
                    GTEST_SKIP() << kNoSoftwareRenderDriverSkip;
                }
                _window = New<SDLMainWindow>();
                _window->SetHeadless(true);
                if (!_window->Initialize(kWindowConfig)) {
                    _window.Reset();
                    FAIL() << "no headless window: " << SDL_GetError();
                }
                _renderer = New<SDLRendererBackend>();
                if (!_renderer->Initialize(*_window)) {
                    _renderer.Reset();
                    FAIL() << "no software renderer: " << SDL_GetError();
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

    TEST_F(ContentAbsolutePathTest, AHeightMapIsLoadedOnlyFromTheContent) {
        ExpectConfined("ground.r16", Bytes(kHeightMapBytes, 0), &LoadsHeightMap);
    }

    TEST_F(ContentAbsolutePathTest, ATerrainTileReadsItsHeightsOnlyFromTheContent) {
        ExpectConfined("tile.r16", Bytes(kHeightMapBytes, 0), &ReadsTileHeights);
    }

    TEST_F(ContentAbsolutePathTest, AMaterialFileIsReadOnlyFromTheContent) {
        ExpectConfined("skin.material.xml", ToBytes("<Material/>"), &LoadsMaterial);
    }

    TEST_F(ContentAbsolutePathTest, AColourTableIsLoadedOnlyFromTheContent) {
        ExpectConfined("strip.png", Picture(kStripHeight), &LoadsColourTable);
    }

    TEST_F(ContentAbsolutePathTest, ACookedEnvironmentIsLoadedOnlyFromTheContent) {
        ExpectConfined("sky.hdr.env", "sky.hdr", MakeEnvironmentFileBytes(), &LoadsEnvironment);
    }

    TEST_F(ContentAbsolutePathTest, TheCheckOfAnEnvironmentReadsOnlyTheContent) {
        ExpectConfined("sky.hdr.env", "sky.hdr", MakeEnvironmentFileBytes(), &ChecksEnvironment);
    }

    TEST_F(ContentAbsolutePathTest, TheCheckOfADecalReadsOnlyTheContent) {
        ExpectConfined("mark.material.xml", ToBytes(R"(<Material shader="Terrain"/>)"), &ReadsDecalMaterial);
    }

    TEST_F(ContentAbsolutePathTest, ADensityMapIsReadOnlyFromTheContent) {
        Write("inside", "model.glb", SquareModel());
        const PoolString model = VirtualInside("model.glb");
        const auto places = [model](PoolString map) { return PlacesByDensity(map, model); };
        ExpectConfined("density.png", Picture(kStripHeight), places);
    }

    /// With no whole file the split one is what opens, so it is asked for by the whole file's name
    TEST_F(ContentAbsolutePathTest, ASplitAssetPartIsOpenedOnlyFromTheContent) {
        ExpectConfined("gem.sim.xml", "gem.asset.xml", ToBytes("<sim/>"), &OpensAssetPart);
    }

    TEST_F(ContentAbsolutePathTest, AWholeAssetIsOpenedOnlyFromTheContent) {
        ExpectConfined("gem.asset.xml", ToBytes("<asset><sim/></asset>"), &OpensAssetPart);
    }

    /// A virtual path is also looked up in the working folder, which is no content: the split file found beside such an asset is left alone
    TEST_F(ContentAbsolutePathTest, AnAssetOfTheWorkingFolderOpensByItsWholeFileThoughASplitOneLiesBesideIt) {
        Write("outside", "cwd-gem.asset.xml", ToBytes("<asset><sim/></asset>"));
        Write("outside", "cwd-gem.sim.xml", ToBytes("<sim/>"));
        SetWriteTime(_folder.Root() / "outside" / "cwd-gem.asset.xml", -std::chrono::hours(1));
        const ScopedCurrentDirectory enter(_folder.Root() / "outside");

        EXPECT_TRUE(OpensAssetPart("cwd-gem.asset.xml"_intern));
    }

    TEST_F(ContentAbsolutePathTest, AnXmlResourceIsLoadedOnlyFromTheContent) {
        ExpectConfined("table.xml", ToBytes("<root/>"), &LoadsXmlResource);
    }

    TEST_F(ContentAbsolutePathTest, AScreenInXmlIsLoadedOnlyFromTheContent) {
        ExpectConfined("screen.ui.xml", ToBytes("<ui/>"), &LoadsScreen);
    }

    TEST_F(ContentAbsolutePathTest, AScreenInHtmlIsLoadedOnlyFromTheContent) {
        ExpectConfined("screen.ui.html", ToBytes(R"(<div id="Box"></div>)"), &LoadsWebScreen);
    }

    TEST_F(ContentAbsolutePathTest, AStyleSheetOfAWebScreenIsReadOnlyFromTheContent) {
        Write("inside", "own.css", ToBytes(kSheet));
        Write("outside", "style.css", ToBytes(kSheet));
        const auto screen = [this](const char* name, StringView href) { return Write("inside", name, ToBytes(Format(R"(<link rel="stylesheet" href="{}"><div id="Box"></div>)", href))); };

        EXPECT_TRUE(TakesTheSheetColour(screen("beside.ui.html", "own.css"))) << "the control: a sheet of the content styles its screen";
        EXPECT_FALSE(TakesTheSheetColour(screen("climbs.ui.html", "../outside/style.css")));
    }

    TEST_F(ContentAbsolutePathTest, AnXmlDocumentIsOpenedOnlyFromTheContent) {
        ExpectConfined("values.xml", ToBytes("<root/>"), &OpensDocument);
    }

    TEST_F(ContentAbsolutePathTest, ABinaryDocumentIsOpenedOnlyFromTheContent) {
        ExpectConfined("values.bin", BinaryDocument(_folder.Root() / "written.bin"), &OpensDocument);
    }

    TEST_F(ContentAbsolutePathTest, ASkeletonIsLoadedOnlyFromTheContent) {
        ExpectConfined("arm.skeleton.xml", ToBytes(SaveSkeletonXml(MakeArmSkeleton())), &LoadsSkeleton);
    }

    TEST_F(ContentAbsolutePathTest, AnAssetIsSplitOnlyFromTheContentAndIntoIt) {
        ExpectConfined("gem.asset.xml", ToBytes("<asset><sim/></asset>"), &SplitsAsset);
        EXPECT_FALSE(IsFile(_folder.Root() / "outside" / "gem.sim.xml")) << "a refused source is not split";

        const Path outFolder = _folder.Root() / "outside" / "split";
        MakeDirectory(outFolder);
        EXPECT_FALSE(SplitAssetFile(VirtualInside("gem.asset.xml").ToStringView(), outFolder.View()));
        EXPECT_FALSE(IsFile(outFolder / "gem.sim.xml")) << "nothing is written outside the content";
    }

}  // namespace BECore::Tests
