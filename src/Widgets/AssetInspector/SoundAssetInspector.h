#pragma once

#include <BECore/Audio/AudioClip.h>
#include <BECore/Audio/AudioTypes.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Resource/ResourceHandle.h>
#include <Widgets/AssetInspector/AssetInspector.h>

namespace BECore {

    /**
     * @brief The window of a sound: its length and format, with Play and Stop
     *
     * It plays on the `Ui` bus of `CoreManager::GetAudio()`, as every preview of the editor does. The sound it started stops when the file changes and
     * when the inspector dies, which is how a closed window stops it.
     */
    class SoundAssetInspector final : public IAssetInspector {
    public:
        static constexpr auto kId = "soundInspector"_intern;

        explicit SoundAssetInspector(const AssetInspectorContext& context);
        ~SoundAssetInspector() override;
        SoundAssetInspector(const SoundAssetInspector&) = delete;
        SoundAssetInspector& operator=(const SoundAssetInspector&) = delete;

        void Draw() override;
        void OnFileChanged() override;

    private:
        /// The decoded sound, loaded once until the file changes; null for one that does not load
        const AudioClip* GetClip();
        void DrawPlayer(const AudioClip& clip);
        void Stop();

        PoolString _path;
        ResourceHandle<AudioClip> _clip;
        AudioHandle _playing;
        bool _loaded = false;  // a load was tried since the last change of the file
    };

}  // namespace BECore
