#pragma once

#include <BECore/Resource/BackgroundResourceLoader.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The bytes of the sound file at @p path (a virtual path of FileSystem), or why it cannot be read
    [[nodiscard]] std::expected<Vector<uint8_t>, String> ReadAudioFile(PoolString path);

    /// Loads .wav, .ogg and .flac files into AudioClip resources: reads the bytes and decodes them whole on the CPU, so LoadAsync() runs on a pool thread
    class AudioClipLoader : public BackgroundResourceLoader {
        BE_CLASS(AudioClipLoader)
    public:
        AudioClipLoader();
        ~AudioClipLoader() override = default;

        bool CanLoad(StringView extension) const override;

    private:
        IntrusivePtr<IResource> Load(PoolString path) override;
    };

}  // namespace BECore
