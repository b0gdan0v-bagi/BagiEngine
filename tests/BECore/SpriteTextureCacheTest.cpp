#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Widgets/TextureEditor/SpriteTextureCache.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// How many pictures of the usual size fit the bytes kept for unused ones
        constexpr uint64_t kKept = 4;
        constexpr uint64_t kBytes = SpriteTextureCache::kKeptUnusedBytes / kKept;

        class SizedProbe : public RecordedTexture {
        public:
            explicit SizedProbe(uint64_t bytes) : RecordedTexture(Vector<uint8_t>(4, 255), 1, 1), _bytes(bytes) {}

            uint64_t GetMemoryUsage() const override {
                return _bytes;
            }

        private:
            uint64_t _bytes = 0;
        };

    }  // namespace

    /// Pictures are probes put into the resource cache; a path with none there fails to load
    class SpriteTextureCacheTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            _textures.Clear();
            for (const PoolString path : _cached) {
                CoreManager::GetResourceManager().Evict(path.ToStringView());
            }
        }

        static PoolString PathOf(size_t index) {
            return PoolString::Intern("assets/texture_cache_probe_{}.png"_format(index));
        }

        void CacheProbe(PoolString path, uint64_t bytes) {
            IntrusivePtr<SizedProbe> probe = New<SizedProbe>(bytes);
            const_cast<ResourceCache&>(CoreManager::GetResourceManager().GetCache()).Put(path, probe);
            _cached.push_back(path);
            _probes.push_back(std::move(probe));
        }

        void CacheProbes(size_t count, uint64_t bytes) {
            for (size_t i = 0; i < count; ++i) {
                CacheProbe(PathOf(i), bytes);
            }
        }

        /// The cache of the resources and this case hold a probe; the thumbnail cache is the third holder
        [[nodiscard]] bool IsHeld(size_t index) const {
            return _probes[index]->GetRefCount() > 2;
        }

        [[nodiscard]] size_t CountHeld() const {
            size_t count = 0;
            for (size_t i = 0; i < _probes.size(); ++i) {
                count += IsHeld(i) ? 1 : 0;
            }
            return count;
        }

        /// One draw of an owner that shows the pictures [first, end)
        void Draw(size_t first, size_t end) {
            _textures.Trim();
            for (size_t i = first; i < end; ++i) {
                EXPECT_NE(_textures.Get(PathOf(i)), nullptr) << i;
            }
        }

        SpriteTextureCache _textures;
        Vector<PoolString> _cached;
        Vector<IntrusivePtr<SizedProbe>> _probes;
    };

    TEST_F(SpriteTextureCacheTest, WhatEveryDrawAsksForStaysHeldOverTheBound) {
        CacheProbes(kKept * 3, kBytes);
        Draw(0, _probes.size());
        Draw(0, _probes.size());
        Draw(0, _probes.size());

        EXPECT_EQ(CountHeld(), _probes.size());
    }

    TEST_F(SpriteTextureCacheTest, UnusedPicturesGoTheOldestFirstUntilWithinTheBound) {
        CacheProbes(kKept + 3, kBytes);
        Draw(0, _probes.size());
        Draw(0, 0);
        Draw(0, 0);

        EXPECT_EQ(CountHeld(), kKept);
        for (size_t i = 0; i < _probes.size(); ++i) {
            EXPECT_EQ(IsHeld(i), i >= 3) << i;
        }

        ASSERT_EQ(_textures.Get(PathOf(0)), _probes[0].Get());
        EXPECT_TRUE(IsHeld(0)) << "a released path loads again";
    }

    TEST_F(SpriteTextureCacheTest, SmallUnusedPicturesAllStay) {
        CacheProbes(kKept * 8, kBytes / 16);
        Draw(0, _probes.size());
        Draw(0, 0);
        Draw(0, 0);

        EXPECT_EQ(CountHeld(), _probes.size());
    }

    TEST_F(SpriteTextureCacheTest, TheLoadStampStaysWhileThePictureIsHeldAndMovesAfterAnEvict) {
        const PoolString path = PathOf(0);
        CacheProbe(path, kBytes);
        EXPECT_EQ(_textures.GetLoadStamp(path), 0u);

        ASSERT_EQ(_textures.Get(path), _probes[0].Get());
        const uint64_t first = _textures.GetLoadStamp(path);
        ASSERT_EQ(_textures.Get(path), _probes[0].Get());
        EXPECT_EQ(_textures.GetLoadStamp(path), first);

        ASSERT_TRUE(CoreManager::GetResourceManager().Evict(path.ToStringView()));
        CacheProbe(path, kBytes);
        ASSERT_EQ(_textures.Get(path), _probes[1].Get());
        EXPECT_GT(_textures.GetLoadStamp(path), first);
    }

    TEST_F(SpriteTextureCacheTest, TheLoadStampMovesWhenAReleasedPictureIsLoadedAgain) {
        CacheProbes(kKept + 1, kBytes);
        Draw(0, _probes.size());
        const uint64_t first = _textures.GetLoadStamp(PathOf(0));
        Draw(0, 0);
        Draw(0, 0);
        ASSERT_FALSE(IsHeld(0));

        ASSERT_EQ(_textures.Get(PathOf(0)), _probes[0].Get());
        EXPECT_GT(_textures.GetLoadStamp(PathOf(0)), first);
    }

    TEST_F(SpriteTextureCacheTest, AFailedPathStaysFailedThroughATrim) {
        const PoolString path = PathOf(0);
        ASSERT_EQ(_textures.Get(path), nullptr);
        _textures.Trim();
        _textures.Trim();
        CacheProbe(path, kBytes);

        EXPECT_EQ(_textures.Get(path), nullptr);
        _textures.ForgetFailed();
        EXPECT_EQ(_textures.Get(path), _probes[0].Get());
    }

}  // namespace BECore::Tests
