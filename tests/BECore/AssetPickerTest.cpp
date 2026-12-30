#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        /// Longer than ImGui waits before a tooltip
        constexpr int kTooltipFrames = 60;
        /// More rows than the list shows at once
        constexpr int kManyFiles = 100;
        constexpr StringView kBoard = "assets/picker_probe_board.png";
        constexpr StringView kCard = "assets/cards/picker_probe_card.png";
        constexpr StringView kClick = "assets/picker_probe_click.wav";
        constexpr StringView kBoardRow = "##assets/picker_probe_board.png";
        constexpr StringView kCardRow = "##assets/cards/picker_probe_card.png";
        constexpr StringView kClickRow = "##assets/picker_probe_click.wav";
        constexpr StringView kNoneRow = "##picker_none";
        constexpr StringView kPickButton = "##path_pick";
        constexpr StringView kRescanButton = "##picker_rescan";
        constexpr StringView kSearchBox = "##picker_search";
        constexpr StringView kSprite = "picker_probe_sprite";
        constexpr StringView kOtherSprite = "picker_probe_other";

        /// A picture that needs no renderer; the holders of it are the cache, the test and whatever loaded it
        class PickerProbe : public RecordedTexture {
        public:
            static constexpr uint32_t kSide = 8;

            PickerProbe() : RecordedTexture(Vector<uint8_t>(static_cast<size_t>(kSide) * kSide * 4, 255), kSide, kSide) {}

            void* GetNativeHandle() const override {
                return const_cast<PickerProbe*>(this);
            }
        };

        constexpr int32_t kUnheld = 2;  // the cache and the test

        Optional<FieldAttributes> AttributesOf(StringView type, StringView field) {
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            if (const TypeInfo* info = registry.Find(type)) {
                for (const FieldRef& ref : registry.AllFields(*info)) {
                    if (ref.field->name == field) {
                        return ref.field->attributes;
                    }
                }
            }
            return {};
        }

    }  // namespace

    /// One text field of the inspector in an ImGui context with no backend, over a content root of its own. Textures are probes put into the resource cache
    class AssetPickerTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("asset_picker");
            MakeEmptyDirectory(_dir);
            AddFile(kBoard);
            AddFile(kCard);
            AddFile(kClick);
            ASSERT_TRUE(_files.Mount(MountPoints::assets, _dir / "assets"));
            _board = CacheProbe(kBoard);
            _card = CacheProbe(kCard);

            StartImGui({.displaySize = kDisplaySize});
            SetAssetPickerFileSystem(&_files);
            _attributes.asset = AssetKind::Texture;
        }

        void TearDown() override {
            StopImGui();
            for (const PoolString path : _cached) {
                CoreManager::GetResourceManager().Evict(path.ToStringView());
            }
            for (const PoolString name : _sprites) {
                CoreManager::GetTextureLibrary().Remove(name);
            }
            RemoveDirectory(_dir);
        }

        void AddFile(StringView virtualPath) {
            WriteFile(_dir / String(virtualPath), "x");
        }

        IntrusivePtr<PickerProbe> CacheProbe(StringView path) {
            IntrusivePtr<PickerProbe> probe = New<PickerProbe>();
            const PoolString key = PoolString::Intern(path);
            // The manager has no way to hand it a resource, and the object behind the const view is not const
            const_cast<ResourceCache&>(CoreManager::GetResourceManager().GetCache()).Put(key, probe);
            _cached.push_back(key);
            return probe;
        }

        void AddSprite(StringView name, StringView texture) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(texture);
            _sprites.push_back(entry.name);
            CoreManager::GetTextureLibrary().AddOrUpdate(std::move(entry));
        }

        void OnDraw() override {
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(ImVec2(500.0f, 200.0f));
            ImGui::Begin("Inspector");
            ImGui::BeginDisabled(_locked);
            if (_component != nullptr) {
                _changed |= RenderComponentInspector(_component);
            } else if (_drawField) {
                ImGuiPropertyVisitor visitor;
                visitor.BeginField(_attributes);
                _changed |= visitor.Visit("path", _path);
                visitor.EndField();
            }
            ImGui::EndDisabled();
            ImGui::End();
        }

        /// A click on the empty corner of the display, which closes an open list and leaves the pointer over nothing
        void ClickAway() {
            ClickAt(ImVec2(kDisplaySize.x - 1.0f, kDisplaySize.y - 1.0f));
        }

        bool IsOpen() {
            return Shows(kSearchBox);
        }

        Path _dir;
        FileSystem _files;
        Vector<PoolString> _cached;
        Vector<PoolString> _sprites;
        IntrusivePtr<PickerProbe> _board;
        IntrusivePtr<PickerProbe> _card;
        FieldAttributes _attributes;
        PoolString _path;
        IComponent* _component = nullptr;
        bool _drawField = true;
        bool _locked = false;
        bool _changed = false;
    };

    TEST_F(AssetPickerTest, TheListHoldsTheFilesOfTheFieldsKindAndNoneFirst) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));

        const ImGuiItemRecord* none = Find(kNoneRow);
        const ImGuiItemRecord* board = Find(kBoardRow);
        const ImGuiItemRecord* card = Find(kCardRow);
        ASSERT_NE(none, nullptr);
        ASSERT_NE(board, nullptr);
        ASSERT_NE(card, nullptr);
        EXPECT_LT(none->minY, board->minY);
        EXPECT_LT(none->minY, card->minY);
        EXPECT_FALSE(Shows(kClickRow));
        EXPECT_FALSE(_changed);
    }

    TEST_F(AssetPickerTest, AFieldOfAnotherKindListsItsFilesAndLoadsNoTexture) {
        _attributes.asset = AssetKind::Sound;
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));

        EXPECT_TRUE(Shows(kClickRow));
        EXPECT_FALSE(Shows(kBoardRow));
        EXPECT_EQ(_board->GetRefCount(), kUnheld);
    }

    TEST_F(AssetPickerTest, TheSearchNarrowsTheListByTheFileName) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));

        ImGui::GetIO().AddInputCharactersUTF8("CARD");
        Settle();

        EXPECT_TRUE(Shows(kCardRow));
        EXPECT_FALSE(Shows(kBoardRow));
        EXPECT_TRUE(Shows(kNoneRow));
    }

    TEST_F(AssetPickerTest, TheFilesAreListedWhenTheListOpensAndOnRescanOnly) {
        Settle();
        AddFile("assets/picker_probe_early.png");
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        EXPECT_TRUE(Shows("##assets/picker_probe_early.png"));

        AddFile("assets/picker_probe_late.png");
        Settle();
        EXPECT_FALSE(Shows("##assets/picker_probe_late.png"));

        ASSERT_NO_FATAL_FAILURE(Click(kRescanButton));
        EXPECT_TRUE(Shows("##assets/picker_probe_late.png"));
    }

    TEST_F(AssetPickerTest, AClickWritesTheVirtualPathAndNoneEmptiesTheField) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_NO_FATAL_FAILURE(Click(kCardRow));
        EXPECT_EQ(_path.ToStringView(), kCard);
        EXPECT_TRUE(_changed);
        EXPECT_FALSE(IsOpen());

        _changed = false;
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_NO_FATAL_FAILURE(Click(kCardRow));
        EXPECT_FALSE(_changed) << "the value it already has";
        EXPECT_FALSE(IsOpen());

        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_NO_FATAL_FAILURE(Click(kNoneRow));
        EXPECT_TRUE(_path.Empty());
        EXPECT_TRUE(_changed);
    }

    TEST_F(AssetPickerTest, AReadOnlyFieldHasNoPicker) {
        _attributes.readOnly = true;
        Settle();
        EXPECT_FALSE(Shows(kPickButton));
        EXPECT_TRUE(Shows("path##"));
    }

    TEST_F(AssetPickerTest, ALockedInspectorOpensNoList) {
        _locked = true;
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        EXPECT_FALSE(IsOpen());
        EXPECT_EQ(_board->GetRefCount(), kUnheld);
    }

    TEST_F(AssetPickerTest, AnOpenListClosesWhenTheInspectorIsLocked) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_TRUE(IsOpen());

        _locked = true;
        Settle();

        EXPECT_FALSE(IsOpen());
        EXPECT_EQ(_board->GetRefCount(), kUnheld);
        EXPECT_FALSE(_changed);
    }

    TEST_F(AssetPickerTest, OnlyTheRowsInViewLoadATextureAndClosingTheListLetsThemGo) {
        Vector<IntrusivePtr<PickerProbe>> probes;
        for (int i = 0; i < kManyFiles; ++i) {
            const String path = "assets/many/picker_probe_{:03}.png"_format(i);
            AddFile(path);
            probes.push_back(CacheProbe(path));
        }
        const auto held = [&] {
            int count = 0;
            for (const IntrusivePtr<PickerProbe>& probe : probes) {
                count += probe->GetRefCount() > kUnheld ? 1 : 0;
            }
            return count;
        };
        Settle();
        EXPECT_EQ(held(), 0) << "a closed picker loads nothing";

        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        EXPECT_GT(held(), 0);
        EXPECT_LT(held(), kManyFiles / 2);

        ClickAway();
        ASSERT_FALSE(IsOpen());
        EXPECT_EQ(held(), 0);
        EXPECT_EQ(_board->GetRefCount(), kUnheld);
    }

    TEST_F(AssetPickerTest, AListWhoseFieldIsNoLongerDrawnLetsItsTexturesGo) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_GT(_board->GetRefCount(), kUnheld);

        _drawField = false;
        Settle();

        EXPECT_EQ(_board->GetRefCount(), kUnheld);
        EXPECT_EQ(_card->GetRefCount(), kUnheld);
    }

    TEST_F(AssetPickerTest, TheEndOfTheContextWithAnOpenListLetsItsTexturesGo) {
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        ASSERT_GT(_board->GetRefCount(), kUnheld);

        StopImGui();

        EXPECT_EQ(_board->GetRefCount(), kUnheld);
        EXPECT_EQ(_card->GetRefCount(), kUnheld);
    }

    TEST_F(AssetPickerTest, TheButtonShowsTheCurrentPictureWhileItIsHovered) {
        _path = PoolString::Intern(kBoard);
        Settle();
        EXPECT_EQ(_board->GetRefCount(), kUnheld);

        const ImGuiItemRecord* button = Find(kPickButton);
        ASSERT_NE(button, nullptr);
        ImGui::GetIO().AddMousePosEvent(button->CenterX(), button->CenterY());
        Settle(kTooltipFrames);
        EXPECT_GT(_board->GetRefCount(), kUnheld);
        EXPECT_EQ(_card->GetRefCount(), kUnheld);

        ImGui::GetIO().AddMousePosEvent(kDisplaySize.x - 1.0f, kDisplaySize.y - 1.0f);
        Settle(kTooltipFrames);
        EXPECT_EQ(_board->GetRefCount(), kUnheld);
        EXPECT_FALSE(_changed);
    }

    TEST_F(AssetPickerTest, ASettledFrameWithAClosedPickerAllocatesNothing) {
        _path = PoolString::Intern(kBoard);
        Settle();
        _index.Disarm();  // the index copies the labels
        Settle();

        ExpectNoAllocations([this] { Settle(); });
    }

    TEST_F(AssetPickerTest, TheSpriteFieldPicksALibraryNameWithItsPicture) {
        AddSprite(kSprite, kBoard);
        AddSprite(kOtherSprite, kCard);
        _attributes = FieldAttributes{.drawer = "sprite"};
        Settle();
        EXPECT_EQ(_board->GetRefCount(), kUnheld);
        ASSERT_NO_FATAL_FAILURE(Click(kPickButton));
        EXPECT_GT(_board->GetRefCount(), kUnheld);
        EXPECT_TRUE(Shows("##picker_probe_other"));

        ImGui::GetIO().AddInputCharactersUTF8("probe_SPR");
        Settle();
        EXPECT_FALSE(Shows("##picker_probe_other"));

        ASSERT_NO_FATAL_FAILURE(Click("##picker_probe_sprite"));
        EXPECT_EQ(_path.ToStringView(), kSprite);
        EXPECT_TRUE(_changed);

        _attributes.readOnly = true;
        Settle();
        EXPECT_FALSE(Shows(kPickButton));
    }

    TEST_F(AssetPickerTest, TheSpriteInspectorPicksASpriteAndATextureAndLocksTheTextureUnderASprite) {
        AddSprite(kSprite, kBoard);
        const IntrusivePtr<SpriteRendererComponent> sprite = New<SpriteRendererComponent>();
        _component = sprite.Get();
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("##sprite_id_pick"));
        ASSERT_NO_FATAL_FAILURE(Click("##picker_probe_sprite"));
        EXPECT_EQ(sprite->_spriteId.ToStringView(), kSprite);
        EXPECT_EQ(sprite->_texturePath.ToStringView(), kBoard) << "the library gives the path at once";
        EXPECT_TRUE(_changed);

        ASSERT_NO_FATAL_FAILURE(Click("##sprite_texture_pick"));
        EXPECT_FALSE(IsOpen());

        ASSERT_NO_FATAL_FAILURE(Click("##sprite_id_pick"));
        ASSERT_NO_FATAL_FAILURE(Click(kNoneRow));
        EXPECT_TRUE(sprite->_spriteId.Empty());

        _changed = false;
        ASSERT_NO_FATAL_FAILURE(Click("##sprite_texture_pick"));
        ASSERT_NO_FATAL_FAILURE(Click(kCardRow));
        EXPECT_EQ(sprite->_texturePath.ToStringView(), kCard);
        EXPECT_TRUE(_changed);
        ClickAway();
        _component = nullptr;
    }

    TEST_F(AssetPickerTest, TheEnginesSpriteFieldsAskForTheSpritePicker) {
        for (const auto& [type, field] : {Pair<StringView, StringView>{"UIPanel", "sprite"}, Pair<StringView, StringView>{"UIImageComponent", "sprite"},
                                          Pair<StringView, StringView>{"ParticleEffect", "spriteId"}, Pair<StringView, StringView>{"SpriteRendererComponent", "spriteId"}}) {
            const Optional<FieldAttributes> attributes = AttributesOf(type, field);
            ASSERT_TRUE(attributes) << String(type).c_str();
            EXPECT_EQ(attributes->drawer, "sprite") << String(type).c_str();
        }
    }

}  // namespace BECore::Tests
