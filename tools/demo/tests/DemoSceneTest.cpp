#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Components/SkeletonComponent.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        template <typename TVisit>
        void ForEachNode(const SceneNode& node, const TVisit& visit) {
            for (const auto& child : node.GetChildren()) {
                visit(*child);
                ForEachNode(*child, visit);
            }
        }

        constexpr int kSecond = 32;  // frames of kFrame

        constexpr const char* kShaderNodes[] = {"SpriteDissolve", "SpriteOutline", "SpriteFlash", "SpriteGrayscale"};

    }  // namespace

    class DemoSceneTest : public DemoSceneFixture {
    protected:
        void Run(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
        }

        SpriteRendererComponent& Sprite(StringView node) const {
            return Component<SpriteRendererComponent>(node);
        }
    };

    TEST_F(DemoSceneTest, TheShippedSceneDrawsItsSpritesTextAndParticles) {
        LoadScene();
        const Vector<uint8_t> pixels(kAtlasWidth * kAtlasHeight * kBytesPerPixel, 255);
        const auto atlas = _renderer->CreateTexture(pixels.data(), kAtlasWidth, kAtlasHeight);
        size_t sprites = 0;
        ForEachNode(GetScene().GetRootNode(), [&](const SceneNode& node) {
            if (auto sprite = node.GetComponent<SpriteRendererComponent>()) {
                sprite->SetTexture(atlas);
                ++sprites;
            }
        });
        ASSERT_GT(sprites, 0u);

        Update();
        Update();
        Draw();

        size_t spriteDraws = 0;
        size_t glyphDraws = 0;
        size_t geometryDraws = 0;
        for (const auto& call : _renderer->calls) {
            if (call.texture == atlas.Get()) {
                ++spriteDraws;  // a flipped sprite is geometry too, so the texture decides first
            } else if (call.kind == BECore::Tests::DrawKind::Geometry) {
                ++geometryDraws;
            } else if (call.texture != nullptr) {
                ++glyphDraws;
            }
        }
        EXPECT_EQ(spriteDraws, sprites);
        EXPECT_GT(glyphDraws, 0u);
        EXPECT_GE(geometryDraws, 2u) << "one batch per emitter";
        EXPECT_GT(Component<ParticleEmitterComponent>("Fountain").GetLiveCount(), 0u);
        EXPECT_GT(Component<ParticleEmitterComponent>("Sparks").GetLiveCount(), 0u);
    }

    TEST_F(DemoSceneTest, EachSpriteShaderCellHasItsStockMaterialLoaded) {
        LoadScene();
        for (const char* name : kShaderNodes) {
            const SpriteMaterial& material = Sprite(name)._material;
            EXPECT_FALSE(material.materialPath.Empty()) << name;
            EXPECT_NE(material.GetResource(), nullptr) << name;
        }
    }

    TEST_F(DemoSceneTest, TheDissolveClipMovesItsMaterialWithTheSteps) {
        LoadScene();
        const SpriteMaterial& dissolve = Sprite("SpriteDissolve")._material;
        Run(kSecond);

        EXPECT_GT(dissolve.x, 0.0f);
        EXPECT_LT(dissolve.x, 1.0f);
    }

    TEST_F(DemoSceneTest, TheFlashStaysPlainUntilTheFirstBurstAndThenFades) {
        LoadScene();
        const SpriteMaterial& flash = Sprite("SpriteFlash")._material;
        Run(kSecond);
        ASSERT_EQ(flash.x, 0.0f) << "the sprite is plain before a Burst: the scene's pictures rely on it";

        ASSERT_NO_FATAL_FAILURE(Click("Burst"));
        Run(2);
        EXPECT_GT(flash.x, 0.0f);

        Run(kSecond);
        EXPECT_EQ(flash.x, 0.0f) << "the clip ends on the plain picture";
    }

    TEST_F(DemoSceneTest, ThePuppetPlaysItsClipAndItsArmLayer) {
        LoadScene();
        Run(kSecond / 4);  // inside the one-second clips: a loop that has just wrapped reads time 0

        const Vector<SkeletonTrackState>& tracks = Component<SkeletonComponent>("Puppet")._state;
        ASSERT_EQ(tracks.size(), 2u);
        EXPECT_EQ(tracks[0].clip, "walk"_intern);
        EXPECT_FALSE(tracks[0].finished);
        EXPECT_EQ(tracks[1].track, "arm"_intern);
        EXPECT_EQ(tracks[1].clip, "wave"_intern);
        EXPECT_GT(tracks[1].time, 0.0f);
    }

}  // namespace BECore::Demo::Tests
