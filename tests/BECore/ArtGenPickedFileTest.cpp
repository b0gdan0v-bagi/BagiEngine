#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageLoadJob.h>
#include <CoreSDL/SDLScreenshot.h>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Reference/ArtGenReference.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kPictureSide = 4;

    }  // namespace

    /// The Generate panel's reference slot over a game folder of the test and a folder outside every content root
    class ArtGenPickedFileTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        ArtGenPickedFileTest() : _session([] { return 0.0; }) {}

        void SetUp() override {
            MakeDirectory(_folder.Root() / "game");
            MakeDirectory(_folder.Root() / "outside");
            ArtGenPanelServices services;
            services.session = &_session;
            services.control = &_service;
            services.controlStatus = [] { return ControlServerStatus{}; };
            services.launchBridge = [](uint16_t /*port*/, String& /*error*/) { return true; };
            services.startControl = [] {};
            _model.SetServices(std::move(services));
            _model.Initialize();
            _session.SetAppRoot((_folder.Root() / "game").View());
        }

        /// A picture outside the game root; its absolute path
        String OutsidePicture(const char* name) const {
            const std::expected<PngImage, String> png = EncodePng(PixelBuffer{kPictureSide, kPictureSide, Vector<uint8_t>(kPictureSide * kPictureSide * 4, 255)}, 0);
            EXPECT_TRUE(png.has_value());
            const Path file = _folder.Root() / "outside" / name;
            if (png) {
                WriteFile(file, StringView(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
            }
            return String(file.View());
        }

        /// The button "Use file" over what is typed in the field
        void UseFile(const String& typed) {
            _model.GetMutableView().ref.typedPath = typed;
            _model.Update();
            EXPECT_TRUE(_model.RunCommand(PoolString(EditorCommandIds::kArtGenReference).ToStringView(), ArtGenPanelArgs::kUseFile));
            _model.Update();
        }

        /// What the panel's picture of the slot reads
        static bool Loads(const String& path) {
            return ReadTextureImage(PoolString::Intern(StringView(path)), {.mips = TextureMips::Full(), .useCooked = false}).has_value();
        }

        TestTempFolder _folder{"ArtGenPickedFile"};
        ArtGenSession _session;
        ControlService _service;
        ArtGenPanelModel _model;
    };

    TEST_F(ArtGenPickedFileTest, TheFileThePersonPickedLoadsAndItsNeighbourDoesNot) {
        const String picked = OutsidePicture("picked.png");
        const String neighbour = OutsidePicture("neighbour.png");

        UseFile(picked);

        ASSERT_TRUE(_session.GetReferenceSlot().has_value());
        EXPECT_TRUE(Loads(ArtGenReferenceFilePath(_session.GetAppRoot(), _session.GetReferenceSlot()->image)));
        EXPECT_FALSE(Loads(neighbour));
    }

    TEST_F(ArtGenPickedFileTest, ARelativePathTypedPastTheGameFolderIsGrantedToo) {
        const String picked = OutsidePicture("picked.png");

        UseFile("../outside/picked.png");

        ASSERT_TRUE(_session.GetReferenceSlot().has_value());
        EXPECT_TRUE(Loads(ArtGenReferenceFilePath(_session.GetAppRoot(), _session.GetReferenceSlot()->image)));
        EXPECT_TRUE(Loads(picked));
    }

    TEST_F(ArtGenPickedFileTest, ASlotThatNobodyPickedByHandGrantsNothing) {
        const String named = OutsidePicture("named.png");

        _session.SetReferenceSlot(ArtGenReference{String(kArtGenReferenceInitMode), named});
        _model.Update();

        EXPECT_FALSE(Loads(named));
    }

}  // namespace BECore::Tests
