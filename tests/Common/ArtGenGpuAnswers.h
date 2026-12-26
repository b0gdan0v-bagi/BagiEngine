#pragma once

#include <BECore/Control/JsonWriter.h>
#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Sha256.h>
#include <cstdint>

/// Answers the fake server of "My GPU machine" (FakeArtGenGpuServer.h) is scripted with
namespace BECore::Tests {

    /// One file of a done order: a picture of the seed
    struct ArtGenGpuMadeFile {
        String name;
        String bytes;
        int64_t seed = 0;
        /// `chosen` or `rejected`; empty: undecided, so the answer holds no key
        String choice;
    };

    inline String ArtGenGpuDigestOf(StringView bytes) {
        String text;
        for (const uint8_t byte : Sha256(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()))) {
            text += Format("{:02x}", byte);
        }
        return text;
    }

    /// The answer of `GET /orders/{id}`
    inline String ArtGenGpuOrderAnswer(StringView id, StringView state, const Vector<ArtGenGpuMadeFile>& files = {}) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Member("id", id);
        writer.Member("state", state);
        writer.Member("ahead", 2);
        writer.Member("percent", 40);
        writer.Member("note", StringView("a video is made"));
        writer.Key("files");
        writer.BeginArray();
        uint32_t n = 0;
        for (const ArtGenGpuMadeFile& file : files) {
            writer.BeginObject();
            writer.Member("n", n++);
            writer.Member("artifact", StringView("art"));
            writer.Member("name", StringView(file.name));
            writer.Member("size", file.bytes.size());
            writer.Member("sha256", StringView(ArtGenGpuDigestOf(file.bytes)));
            if (!file.choice.empty()) {
                writer.Member("choice", StringView(file.choice));
            }
            writer.Key("provenance");
            writer.BeginObject();
            writer.Member("seed", file.seed);
            writer.EndObject();
            writer.EndObject();
        }
        writer.EndArray();
        writer.EndObject();
        return text;
    }

}  // namespace BECore::Tests
