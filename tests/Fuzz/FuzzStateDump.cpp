#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Dump/RunDump.h>
#include <BECore/Dump/SceneDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Utils/EngineVersion.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        /// The first @p token of @p text replaced by @p value; false when there is none
        bool ReplaceFirst(String& text, StringView token, StringView value) {
            const size_t at = text.find(token.data(), 0, token.size());
            if (at == String::npos) {
                return false;
            }
            text.replace(at, token.size(), value.data(), value.size());
            return true;
        }

        /// A refusal says why and never blames the disk: there is no file
        void CheckRefusal(const StateDumpError& error) {
            FUZZ_CHECK(error.kind != StateDumpErrorKind::Disk);
            FUZZ_CHECK(!error.detail.empty());
        }

        void CheckDump(Span<const uint8_t> bytes) {
            const auto dump = ParseStateDump(bytes, kFuzzDumpApp);
            if (!dump) {
                CheckRefusal(dump.error());
                return;
            }
            // Both readers see every dump, so a fault in one part does not hide the other from the fuzzer
            const auto scenes = SceneDump::Read(dump->body);
            const auto run = RunDump::Read(dump->body);
            if (!scenes) {
                CheckRefusal(scenes.error());
            }
            if (!run) {
                CheckRefusal(run.error());
            }
            if (!scenes || !run) {
                return;
            }

            // What is taken whole is written and taken again
            const auto written = SerializeStateDump(*dump);
            FUZZ_CHECK(written.has_value());
            const auto again = ParseStateDump({reinterpret_cast<const uint8_t*>(written->data()), written->size()}, kFuzzDumpApp);
            FUZZ_CHECK(again.has_value());
            FUZZ_CHECK(again->unsaved.size() == dump->unsaved.size());
            FUZZ_CHECK(SceneDump::Read(again->body).has_value());
            FUZZ_CHECK(RunDump::Read(again->body).has_value());
        }

    }  // namespace

    Vector<uint8_t> WithBuildDumpStamps(const uint8_t* data, size_t size) {
        String text(reinterpret_cast<const char*>(data), size);
        const bool engine = ReplaceFirst(text, kDumpEngineToken, kEngineVersion);
        const bool content = ReplaceFirst(text, kDumpContentToken, Format("{}", kContentVersion));
        if (!engine && !content) {
            return {};
        }
        return Vector<uint8_t>(text.begin(), text.end());
    }

    void FuzzStateDump(const uint8_t* data, size_t size) {
        // As FuzzSceneNode: a component that plays when it is attached reads the clips it names from the config manager, which asserts until initialized
        CoreManager::GetConfigManager().Initialize();

        CheckDump({data, size});
        const Vector<uint8_t> stamped = WithBuildDumpStamps(data, size);
        if (!stamped.empty()) {
            CheckDump({stamped.data(), stamped.size()});
        }
    }

}  // namespace BECore::Fuzz
