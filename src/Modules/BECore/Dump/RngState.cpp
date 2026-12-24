#include "RngState.h"

#include <BECore/Random/Rng.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>

namespace BECore {

    namespace {

        constexpr StringView kSeedAttribute = "seed";
        constexpr StringView kCounterAttribute = "counter";

    }  // namespace

    void WriteRng(ISerializer& serializer, StringView name, const Rng& rng) {
        if (serializer.BeginObject(name)) {
            serializer.WriteAttribute(kSeedAttribute, rng.Seed());
            serializer.WriteAttribute(kCounterAttribute, rng.Counter());
            serializer.EndObject();
        }
    }

    bool ReadRng(IDeserializer& deserializer, StringView name, Rng& rng) {
        if (!deserializer.BeginObject(name)) {
            return false;
        }
        uint64_t seed = 0;
        uint64_t counter = 0;
        const bool hasSeed = deserializer.ReadAttribute(kSeedAttribute, seed);
        const bool hasCounter = deserializer.ReadAttribute(kCounterAttribute, counter);
        deserializer.EndObject();
        if (!hasSeed || !hasCounter) {
            return false;
        }
        rng = Rng(seed);
        rng.Skip(counter);
        return true;
    }

}  // namespace BECore
