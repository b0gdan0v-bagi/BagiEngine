#include "ArtInboxWaveform.h"

namespace BECore {

    DecodedAudio DecodedOfArtGenClip(const AudioClip& clip) {
        DecodedAudio audio;
        audio.format = clip.GetFormat();
        audio.samples.assign(clip.GetSamples().begin(), clip.GetSamples().end());
        return audio;
    }

    void DrawArtGenWaveform(ImDrawList* drawList, ImVec2 origin, ImVec2 size, const Vector<float>& waveform, ImU32 background, ImU32 color) {
        drawList->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), background);
        const size_t buckets = waveform.size() / 2;
        const float middle = origin.y + size.y * 0.5f;
        const float half = size.y * 0.5f;
        for (size_t i = 0; i < buckets; ++i) {
            const float x = origin.x + size.x * (static_cast<float>(i) + 0.5f) / static_cast<float>(buckets);
            const float low = std::clamp(waveform[i * 2], -1.0f, 1.0f);
            const float high = std::clamp(waveform[i * 2 + 1], -1.0f, 1.0f);
            drawList->AddLine(ImVec2(x, middle - high * half), ImVec2(x, middle - low * half + 1.0f), color);
        }
    }

}  // namespace BECore
