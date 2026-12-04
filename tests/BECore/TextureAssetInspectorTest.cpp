#include <BECore/AssetViewTestSupport.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Widgets/AssetInspector/TextureAssetInspector.h>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kBoard = "assets/inspected_board.png";
        constexpr const char* kAtlas = "assets/inspected_atlas.png";
        constexpr const char* kPlain = "inspected_plain";
        constexpr const char* kPacked = "inspected_packed";
        constexpr const char* kElsewhere = "inspected_elsewhere";
        constexpr const char* kLoadFailure = "could not be loaded";

        /// A picture that needs no renderer and has a texture id of its own, so a test finds it in the draw data
        class PictureProbe : public RecordedTexture {
        public:
            PictureProbe(uint32_t width, uint32_t height) : RecordedTexture(Vector<uint8_t>(static_cast<size_t>(width) * height * 4, 255), width, height) {}

            void* GetNativeHandle() const override {
                return const_cast<PictureProbe*>(this);
            }
        };

        bool IsDrawn(const ITexture& texture) {
            const auto id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture.GetNativeHandle()));
            for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists) {
                for (const ImDrawCmd& command : list->CmdBuffer) {
                    if (command.TexRef._TexData == nullptr && command.TexRef._TexID == id) {
                        return true;
                    }
                }
            }
            return false;
        }

        SpriteEntry MakeSprite(const char* name, StringView texture) {
            SpriteEntry sprite;
            sprite.name = PoolString::Intern(name);
            sprite.texturePath = PoolString::Intern(texture);
            sprite.srcRect = Rect{1.0f, 2.0f, 3.0f, 4.0f};
            return sprite;
        }

        /// A sprite drawn from @p atlas that unpacks back onto @p source
        SpriteEntry MakePackedSprite(const char* name, StringView atlas, StringView source) {
            SpriteEntry sprite = MakeSprite(name, atlas);
            SpriteSource from;
            from.texturePath = PoolString::Intern(source);
            from.rect = Rect{5.0f, 6.0f, 7.0f, 8.0f};
            SpriteAtlasLink link;
            link.name = "inspected_group"_intern;
            link.source = from;
            sprite.atlas = link;
            return sprite;
        }

        /// `name x y packed` of every sprite of @p library that uses @p path
        Vector<String> UsersOf(const TextureLibrary& library, StringView path) {
            Vector<String> users;
            ForEachSpriteOfTexture(library, PoolString::Intern(path), [&users](const SpriteEntry& sprite, const Rect& rect, bool packed) {
                users.push_back(Format("{} {} {}{}", sprite.name.ToStringView(), rect.x, rect.y, packed ? " packed" : ""));
            });
            return users;
        }

    }  // namespace

    /// The texture window; the sprites it adds to the engine's live library are taken back
    class TextureAssetInspectorTest : public AssetViewTest {
    protected:
        void SetUp() override {
            AssetViewTest::SetUp();
            WriteFile(_dir / kBoard, "x");
        }

        void TearDown() override {
            for (const char* name : {kPlain, kPacked, kElsewhere}) {
                CoreManager::GetTextureLibrary().Remove(PoolString::Intern(name));
            }
            AssetViewTest::TearDown();
        }

        IntrusivePtr<PictureProbe> CachePicture(StringView path, uint32_t width, uint32_t height) {
            IntrusivePtr<PictureProbe> picture = New<PictureProbe>(width, height);
            Cache(path, picture);
            return picture;
        }
    };

    TEST_F(TextureAssetInspectorTest, ASpriteUsesThePictureItIsDrawnFromAndTheOneItUnpacksOnto) {
        TextureLibrary library;
        library.AddOrUpdate(MakeSprite(kPlain, kBoard));
        library.AddOrUpdate(MakePackedSprite(kPacked, kAtlas, kBoard));
        library.AddOrUpdate(MakeSprite(kElsewhere, "assets/inspected_other.png"));

        EXPECT_EQ(UsersOf(library, kBoard), (Vector<String>{"inspected_plain 1 2", "inspected_packed 5 6 packed"}));
        EXPECT_EQ(UsersOf(library, kAtlas), (Vector<String>{"inspected_packed 1 2"}));
    }

    TEST_F(TextureAssetInspectorTest, TheWindowShowsThePictureItsSizesAndTheSpritesOfTheLiveLibrary) {
        const IntrusivePtr<PictureProbe> picture = CachePicture(kBoard, 8, 4);
        const AssetInspectorWindow& window = Open(kBoard);
        EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(TextureAssetInspector::kId).ToStringView());
        EXPECT_TRUE(IsDrawn(*picture));
        EXPECT_TRUE(Shows("Pixels: 8 x 4"));
        EXPECT_TRUE(Shows("On disk: 1 B"));
        EXPECT_FALSE(Shows(kPlain));

        // Added as an edit of the Sprite Library that nothing saved
        CoreManager::GetTextureLibrary().AddOrUpdate(MakePackedSprite(kPacked, kAtlas, kBoard));
        CoreManager::GetTextureLibrary().AddOrUpdate(MakeSprite(kPlain, kBoard));
        CoreManager::GetTextureLibrary().AddOrUpdate(MakeSprite(kElsewhere, kAtlas));
        const String shown = Shown();
        EXPECT_NE(shown.find(kPlain), String::npos) << shown.c_str();
        EXPECT_NE(shown.find(kPacked), String::npos) << shown.c_str();
        EXPECT_NE(shown.find("inspected_group (packed)"), String::npos) << shown.c_str();
        EXPECT_EQ(shown.find(kElsewhere), String::npos) << shown.c_str();
    }

    TEST_F(TextureAssetInspectorTest, AChangeOfTheFileShowsTheNewPictureAndTriesAFailedLoadAgain) {
        // The file is no picture and nothing is cached, so the load fails
        Open(kBoard);
        EXPECT_TRUE(Shows(kLoadFailure));

        const IntrusivePtr<PictureProbe> first = New<PictureProbe>(8, 4);
        _replacement = first;
        WriteFile(_dir / kBoard, "xxxxx");
        ChangeFiles();
        EXPECT_FALSE(Shows(kLoadFailure));
        EXPECT_TRUE(Shows("Pixels: 8 x 4"));
        EXPECT_TRUE(Shows("On disk: 5 B"));
        EXPECT_TRUE(IsDrawn(*first));

        const IntrusivePtr<PictureProbe> second = New<PictureProbe>(16, 2);
        _replacement = second;
        ChangeFiles();
        EXPECT_TRUE(Shows("Pixels: 16 x 2"));
        EXPECT_TRUE(IsDrawn(*second));
        EXPECT_FALSE(IsDrawn(*first));
        EXPECT_EQ(first->GetRefCount(), 1) << "the window let go of the evicted picture";
    }

    TEST_F(TextureAssetInspectorTest, SteadyFramesAllocateNothing) {
        CachePicture(kBoard, 8, 4);
        CoreManager::GetTextureLibrary().AddOrUpdate(MakeSprite(kPlain, kBoard));
        CoreManager::GetTextureLibrary().AddOrUpdate(MakePackedSprite(kPacked, kAtlas, kBoard));
        Open(kBoard);
        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
