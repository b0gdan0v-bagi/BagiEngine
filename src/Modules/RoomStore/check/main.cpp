// BagiRoomStoreCheck: the contract of IRoomStore run against the database that BAGI_ROOMS_DATABASE names, so that a backend is held to it by a real
// server too (tools/rooms/docker_check.py --postgres). It writes records there, under names drawn anew by every run, and leaves some behind: give it a
// database of its own. Exit code 0: every check holds; 1: one does not, or the variable names no store of this build

#include <BECore/Utils/Environment.h>
#include <RoomStore/MakeRoomStore.h>
#include <RoomStore/RoomStoreContract.h>
#include <cstdio>

int main() {
    using namespace BECore;

    constexpr const char* kDatabaseVariable = "BAGI_ROOMS_DATABASE";
    const Optional<String> variable = ReadEnvironmentVariable(kDatabaseVariable);
    const StringView url = variable ? StringView(*variable) : StringView();
    if (const auto named = MakeRoomStore(url); !named) {
        std::fprintf(stderr, "BagiRoomStoreCheck: %s: %s\n", kDatabaseVariable, named.error().message.c_str());
        return 1;
    }
    const auto open = [url]() -> UniquePtr<IRoomStore> {
        auto store = MakeRoomStore(url);
        return store ? std::move(*store) : nullptr;
    };

    Vector<String> failures = CheckRoomStoreContract(*open());
    for (const Vector<String>& more : {CheckRoomStoreKeepsData(open), CheckRoomStoreSharedByTwo(open)}) {
        failures.insert(failures.end(), more.begin(), more.end());
    }
    for (const String& failure : failures) {
        std::fprintf(stderr, "BagiRoomStoreCheck: %s\n", failure.c_str());
    }
    const String backend(GetRoomStoreKind(url));
    if (!failures.empty()) {
        std::fprintf(stderr, "BagiRoomStoreCheck: %s: %zu checks failed\n", backend.c_str(), failures.size());
        return 1;
    }
    std::printf("BagiRoomStoreCheck: %s: every check holds\n", backend.c_str());
    return 0;
}
