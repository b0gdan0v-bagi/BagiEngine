#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <RoomStore/IRoomStore.h>

// The behaviour every backend of IRoomStore has, as checks that need no test framework: the tests run them over each backend and a program can run
// them against a real database. The games, accounts and match ids are drawn anew by every call, so a database can be checked again

namespace BECore {

    /// A new store over the one database under test
    using RoomStoreOpener = FunctionRef<UniquePtr<IRoomStore>()>;

    /// What IRoomStore promises of one store; one line per check that failed, empty when all hold
    [[nodiscard]] Vector<String> CheckRoomStoreContract(IRoomStore& store);

    /// What outlives a store, for a backend that keeps its data: what one store wrote, the next over the same database has. The same answer
    [[nodiscard]] Vector<String> CheckRoomStoreKeepsData(RoomStoreOpener open);

    /// What two stores over one database promise while both write at once, as two servers over it do: a match that both are given counts once, and no
    /// match of either is lost under the other's. Runs a thread of its own. The same answer
    [[nodiscard]] Vector<String> CheckRoomStoreSharedByTwo(RoomStoreOpener open);

}  // namespace BECore
