// The thumbnail of the reference slot (Widgets/ArtGen/Reference), drawn in an ImGui context with no backend
#include <BECore/File/File.h>
#include <BECore/Resource/ResourceCache.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/ImGuiHarness.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Reference/ArtGenReference.h>
#include <Widgets/ArtGen/Reference/ArtGenReferencePanel.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPicture = "ref.evictprobe";
        constexpr float kLongSeconds = 10.0f;  // past the interval the panel looks at the file in
        constexpr int kSteadyFrames = 8;

        class ArtGenReferencePanelTest : public ::testing::Test, public ImGuiHarness {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
                RegisterEvictProbeLoader();
            }

            void SetUp() override {
                // No index: the panel is read by the texture it holds, never by an item
                StartImGui({.displaySize = ImVec2(640.0f, 480.0f), .fonts = ImGuiHarnessFonts::None, .itemIndex = false});
                Write("bytes");
                _session.SetAppRoot(_dir.Root().View());
                ArtGenReference reference;
                reference.mode = "init";
                reference.image = String(kPicture);
                _session.SetReferenceSlot(std::move(reference));
                const String path = ArtGenReferenceFilePath(_dir.Root().View(), kPicture);
                _path = PoolString::Intern(StringView(path));
            }

            void TearDown() override {
                _panel.DropThumbnail();
                StopImGui();
            }

            void Write(StringView bytes) {
                ASSERT_TRUE(WriteFileAtomically((_dir.Root() / kPicture).View(), bytes).has_value());
            }

            /// Over the frame length of the harness: a test says how long its frame takes
            void OnBeforeNewFrame() override {
                ImGui::GetIO().DeltaTime = _seconds;
            }

            void OnDraw() override {
                ImGui::Begin("Reference");
                _panel.DrawPicture(_session);
                ImGui::End();
            }

            /// One frame that is @p seconds long
            void FrameAfter(float seconds) {
                _seconds = seconds;
                Frame();
            }

            /// The texture of the picture after a frame @p seconds later; held, so a later load cannot take its address
            IntrusivePtr<IResource> Shown(float seconds) {
                FrameAfter(seconds);
                CoreManager::GetResourceManager().Update();
                return CoreManager::GetResourceManager().GetCache().Get(_path);
            }

            TestTempFolder _dir{"art_gen_reference_panel"};
            ArtGenSession _session;
            ArtGenReferencePanel _panel;
            PoolString _path;
            float _seconds = 0.0f;
        };

    }  // namespace

    TEST_F(ArtGenReferencePanelTest, APictureWrittenAgainIsLoadedAgain) {
        const IntrusivePtr<IResource> first = Shown(kLongSeconds);
        ASSERT_TRUE(first);
        EXPECT_EQ(Shown(kLongSeconds).Get(), first.Get()) << "the same file keeps the texture";

        Write("other bytes");
        const IntrusivePtr<IResource> second = Shown(kLongSeconds);
        ASSERT_TRUE(second);
        EXPECT_NE(second.Get(), first.Get());
    }

    TEST_F(ArtGenReferencePanelTest, ASteadyFrameAllocatesNothing) {
        ASSERT_TRUE(Shown(kLongSeconds));
        // The window's own buffers grow in the first frames
        FrameAfter(kLongSeconds);
        FrameAfter(kLongSeconds);
        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                FrameAfter(kLongSeconds);
            }
        });
    }

}  // namespace BECore::Tests
