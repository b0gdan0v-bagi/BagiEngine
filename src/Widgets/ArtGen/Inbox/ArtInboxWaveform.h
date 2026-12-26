#pragma once

#include <BECore/Audio/AudioClip.h>
#include <BECore/Types/Types.h>
#include <imgui.h>

namespace BECore {

    /// The pairs `BuildArtGenWaveform` is asked for, for a row of the Generate panel and of the Art Inbox
    inline constexpr size_t kArtGenWaveformBuckets = 110;

    /// A copy of the samples of a loaded clip, as the waveform and the measures of ArtGenSound.h take them
    [[nodiscard]] DecodedAudio DecodedOfArtGenClip(const AudioClip& clip);

    /// ImGui draw list: the pairs of `BuildArtGenWaveform` in the rectangle at @p origin
    void DrawArtGenWaveform(ImDrawList* drawList, ImVec2 origin, ImVec2 size, const Vector<float>& waveform, ImU32 background, ImU32 color);

}  // namespace BECore
