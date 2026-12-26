#pragma once

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/RecordingRenderer.h>

namespace BECore::Demo::Tests {

    /// The test environment has no picture decoder, so a texture a scene names would be a logged error: this stands in for it with a white
    /// texture, as the scene's pictures are not what the cases look at. A path with no file gives nothing, so that a wrong one stays an error
    class PictureStandIn : public IResourceLoader {
    public:
        static constexpr uint32_t kSide = 4;
        static constexpr size_t kBytesPerPixel = 4;

        [[nodiscard]] bool CanLoad(StringView extension) const override {
            return _answers && extension == ".png";
        }

        Task<IntrusivePtr<IResource>> LoadAsync(PoolString path) override {
            co_return LoadSync(path);
        }

        IntrusivePtr<IResource> LoadSync(PoolString path) override {
            const StringView name = path.ToStringView();
            const bool isPicture = name.starts_with("assets/textures/") || name.starts_with("assets/terrain/") || name.starts_with("assets/decals/");
            if (!isPicture || !CoreManager::GetFileSystem().Exists(name)) {
                return {};
            }
            return New<BECore::Tests::RecordedTexture>(Vector<uint8_t>(static_cast<size_t>(kSide) * kSide * kBytesPerPixel, 255), kSide, kSide);
        }

        void SetAnswers(bool answers) {
            _answers = answers;
        }

    private:
        bool _answers = false;
    };

    /// Registered once per process, as the resource manager has no way to take a loader back, so it answers only while a case switches it on
    inline PictureStandIn& GetPictureStandIn() {
        static PictureStandIn* const standIn = [] {
            const IntrusivePtr<PictureStandIn> loader = New<PictureStandIn>();
            CoreManager::GetResourceManager().RegisterLoader(loader);
            return loader.Get();
        }();
        return *standIn;
    }

}  // namespace BECore::Demo::Tests
