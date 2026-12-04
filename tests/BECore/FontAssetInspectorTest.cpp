#include <BECore/AssetViewTestSupport.h>
#include <BECore/Renderer/RendererManager.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/TextTestSupport.h>
#include <EASTL/algorithm.h>
#include <Events/RenderEvents.h>
#include <Widgets/AssetInspector/FontAssetInspector.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kBroken = "assets/inspected_broken.ttf";
        constexpr const char* kLoadFailure = "could not be loaded";
        constexpr uint32_t kSizes = static_cast<uint32_t>(FontAssetInspector::kSampleCount);
        constexpr uint32_t kQuadIndices = 6;

        /// What a case sees of the textures its renderers made
        struct PageTally {
            Vector<const void*> made;  ///< the texture ids, in the order of their making
            int alive = 0;
        };

        /// A page with a texture id of its own, so a test finds its quads in the draw data
        class PageProbe : public RecordedTexture {
        public:
            PageProbe(Vector<uint8_t> rgba, uint32_t width, uint32_t height, PageTally& tally) : RecordedTexture(std::move(rgba), width, height), _tally(tally) {
                _tally.made.push_back(this);
                ++_tally.alive;
            }
            ~PageProbe() override {
                --_tally.alive;
            }

            void* GetNativeHandle() const override {
                return const_cast<PageProbe*>(this);
            }

        private:
            PageTally& _tally;
        };

        class PageRenderer : public RecordingRenderer {
        public:
            explicit PageRenderer(PageTally& tally) : _tally(tally) {}

            IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips) override {
                return New<PageProbe>(Vector<uint8_t>(rgba, rgba + static_cast<size_t>(width) * height * 4), width, height, _tally);
            }

        private:
            PageTally& _tally;
        };

    }  // namespace

    /// The font window over a renderer that tells its pages apart. A font is loaded from the engine's own content, which the engine's resource manager reads
    class FontAssetInspectorTest : public AssetViewTest {
    protected:
        void SetUp() override {
            AssetViewTest::SetUp();
            MakeDirectory(_dir / "assets/fonts");
            WriteFile(_dir / kDefaultFontPath, "x");  // listed here, loaded from the engine's assets
            WriteFile(_dir / kBroken, "x");
            _renderer = New<PageRenderer>(_pages);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void TearDown() override {
            AssetViewTest::TearDown();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().Evict(kDefaultFontPath);
        }

        FontAssetInspector& Inspector(StringView path = kDefaultFontPath) {
            AssetInspectorWindow& window = Require(_widget->GetHost().Find(path));
            EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(FontAssetInspector::kId).ToStringView());
            return *static_cast<FontAssetInspector*>(window.inspector.get());
        }

        /// The quads of the frame drawn last that show a page made at or after the one number @p first
        uint32_t PageQuads(size_t first = 0) const {
            uint32_t indices = 0;
            for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists) {
                for (const ImDrawCmd& command : list->CmdBuffer) {
                    if (command.TexRef._TexData != nullptr) {
                        continue;
                    }
                    const void* const id = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(command.TexRef._TexID));
                    if (eastl::find(_pages.made.begin() + first, _pages.made.end(), id) != _pages.made.end()) {
                        indices += command.ElemCount;
                    }
                }
            }
            return indices / kQuadIndices;
        }

        PageTally _pages;
        IntrusivePtr<PageRenderer> _renderer;
    };

    TEST_F(FontAssetInspectorTest, TheWindowShowsTheFamilyAndDrawsTheSampleFromItsOwnPages) {
        const size_t libraryAtlases = CoreManager::GetFontAtlasLibrary().GetAtlasCount();
        Open(kDefaultFontPath);
        EXPECT_TRUE(Shows("Family: PT Sans"));
        EXPECT_GE(_pages.alive, static_cast<int>(kSizes));
        EXPECT_GT(PageQuads(), 0u);
        EXPECT_EQ(CoreManager::GetFontAtlasLibrary().GetAtlasCount(), libraryAtlases);
    }

    TEST_F(FontAssetInspectorTest, ANewTextIsBuiltOnceAndDrawnAtEverySize) {
        Open(kDefaultFontPath);
        const uint32_t builds = Inspector().GetBuildCount();
        const size_t pages = _pages.made.size();
        const uint32_t quads = PageQuads();
        Settle();
        EXPECT_EQ(Inspector().GetBuildCount(), builds);

        Click(kDefaultFontPath, "##sample");
        // A letter the default sample lacks: each size needs a page for it
        ImGui::GetIO().AddInputCharactersUTF8("Ω");
        Settle();
        EXPECT_EQ(Inspector().GetBuildCount(), builds + 1);
        EXPECT_EQ(_pages.made.size(), pages + kSizes);
        EXPECT_EQ(PageQuads(), quads + kSizes);

        Settle();
        EXPECT_EQ(Inspector().GetBuildCount(), builds + 1);
        EXPECT_EQ(_pages.made.size(), pages + kSizes);
    }

    TEST_F(FontAssetInspectorTest, AChangeOfTheFileAndAClosedWindowFreeThePagesAfterTheRendererIsIdle) {
        Open(kDefaultFontPath);
        const size_t first = _pages.made.size();
        const int alive = _pages.alive;
        const uint32_t quads = PageQuads();
        const uint32_t waits = _renderer->waitIdleCalls;

        ChangeFiles();
        EXPECT_GT(_renderer->waitIdleCalls, waits);
        EXPECT_GT(_pages.made.size(), first);
        EXPECT_EQ(_pages.alive, alive) << "the old pages are freed";
        EXPECT_EQ(PageQuads(first), quads);

        const uint32_t waitsBeforeClose = _renderer->waitIdleCalls;
        Close(kDefaultFontPath);
        EXPECT_GT(_renderer->waitIdleCalls, waitsBeforeClose);
        EXPECT_EQ(_pages.alive, 0);
    }

    TEST_F(FontAssetInspectorTest, ALostDeviceAndAnotherRendererMakeThePagesAgain) {
        Open(kDefaultFontPath);
        const uint32_t builds = Inspector().GetBuildCount();
        const int alive = _pages.alive;
        const uint32_t quads = PageQuads();

        RenderEvents::DeviceResetEvent::Emit(true);  // the render targets alone
        Settle();
        EXPECT_EQ(Inspector().GetBuildCount(), builds);

        size_t first = _pages.made.size();
        RenderEvents::DeviceResetEvent::Emit(false);
        EXPECT_EQ(_pages.alive, 0);
        Settle();
        EXPECT_EQ(Inspector().GetBuildCount(), builds + 1);
        EXPECT_EQ(_pages.alive, alive);
        EXPECT_EQ(PageQuads(first), quads);

        first = _pages.made.size();
        _renderer = New<PageRenderer>(_pages);
        CoreManager::GetRendererManager().SetRenderer(_renderer);
        Settle();
        EXPECT_EQ(Inspector().GetBuildCount(), builds + 2);
        EXPECT_EQ(_pages.alive, alive);
        EXPECT_EQ(PageQuads(first), quads);
    }

    TEST_F(FontAssetInspectorTest, WithNoRendererTheWindowDrawsNoSample) {
        CoreManager::GetRendererManager().SetRenderer({});
        Open(kDefaultFontPath);
        EXPECT_TRUE(Shows("Family: PT Sans"));
        EXPECT_EQ(Inspector().GetBuildCount(), 0u);
        EXPECT_TRUE(_pages.made.empty());
    }

    TEST_F(FontAssetInspectorTest, AFontThatDoesNotLoadIsALineAndIsTriedAgainAfterAChange) {
        // Listed by the window's content and unknown to the engine's, so the load fails
        Open(kBroken);
        EXPECT_TRUE(Shows(kLoadFailure));
        EXPECT_TRUE(_pages.made.empty());

        _replacement = LoadTestFont();
        ChangeFiles();
        EXPECT_FALSE(Shows(kLoadFailure));
        EXPECT_GT(PageQuads(), 0u);
    }

    TEST_F(FontAssetInspectorTest, SteadyFramesBuildAndAllocateNothing) {
        Open(kDefaultFontPath);
        const uint32_t builds = Inspector().GetBuildCount();
        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
        EXPECT_EQ(Inspector().GetBuildCount(), builds);
    }

}  // namespace BECore::Tests
