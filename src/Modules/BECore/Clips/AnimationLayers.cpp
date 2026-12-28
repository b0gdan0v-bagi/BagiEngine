#include "AnimationLayers.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>

namespace BECore {

    namespace {

        constexpr StringView kTracksElement = "tracks";
        constexpr StringView kTrackElement = "track";
        constexpr StringView kTrackTime = "time";

    }  // namespace

    void KeptLayerTimes::Save(ISerializer& serializer, uint32_t playerLayers, FunctionRef<float(uint32_t)> timeOf) const {
        size_t count = playerLayers > 0 ? playerLayers : _times.size();
        if (count == 0 || !serializer.BeginArray(kTracksElement, kTrackElement, count)) {
            return;
        }
        for (uint32_t layer = 0; layer < count; ++layer) {
            if (serializer.BeginArrayElement()) {
                serializer.WriteAttribute(kTrackTime, playerLayers > 0 ? timeOf(layer) : _times[layer]);
                serializer.EndArrayElement();
            }
        }
        serializer.EndArray();
    }

    bool KeptLayerTimes::Read(IDeserializer& deserializer) {
        size_t count = 0;
        if (!deserializer.BeginArray(kTracksElement, kTrackElement, count)) {
            return false;
        }
        bool valid = true;
        _times.clear();
        _times.reserve(count);
        for (size_t index = 0; valid && index < count && deserializer.BeginArrayElement(); ++index) {
            float time = 0.0f;
            valid = deserializer.ReadAttribute(kTrackTime, time) && IsFiniteAndNotNegative(time);
            _times.push_back(time);
            deserializer.EndArrayElement();
        }
        deserializer.EndArray();
        return valid;
    }

    bool KeptLayerTimes::Seek(uint32_t playerLayers, FunctionRef<void(uint32_t, float)> seek) {
        if (_times.empty()) {
            return false;
        }
        const uint32_t count = eastl::min(static_cast<uint32_t>(_times.size()), playerLayers);
        for (uint32_t layer = 0; layer < count; ++layer) {
            // At 0 the layer has not stepped, and a seek would take an event at the very start for passed
            if (_times[layer] > 0.0f) {
                seek(layer, _times[layer]);
            }
        }
        _times.clear();
        return true;
    }

    void KeptLayerTimes::Forget(uint32_t layer) {
        if (layer < _times.size()) {
            _times[layer] = 0.0f;
        }
    }

}  // namespace BECore
