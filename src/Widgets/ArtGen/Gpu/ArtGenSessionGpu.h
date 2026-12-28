#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/ArtGenAnswers.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPictures.h>
#include <cstdint>

/// What ArtGenSession holds of "My GPU machine", private to the session's sources (Gpu/CLAUDE.md, "In the session")
namespace BECore {

    // The states of the row `gpu` beside `ready`, and what it says of a machine that is off
    inline constexpr StringView kArtGenGpuSignedOut = "signed_out";
    inline constexpr StringView kArtGenGpuNoOrders = "no_orders";
    inline constexpr StringView kArtGenGpuMachineOff = "the machine is off: orders wait for it";

    struct ArtGenSessionGpu {
        ArtGenSessionGpu(UniquePtr<IArtGenGpuTransport> transport, const Path& user, Path engine) : client(std::move(transport), user), userDirectory(user), engineFolder(std::move(engine)) {}

        ArtGenGpuClient client;
        Path userDirectory;
        /// Holds the engine's `presets/` and `workflows/`
        Path engineFolder;
        /// Shared by the orders of the session, the jobs of a set above all
        ArtGenOrderPictureCache pictures;
        /// The provider `gpu` as the panel and `artgen_state` list it
        ArtGenProvider row;
        /// The address signed in to; empty while signed out
        String url;
        /// Why the kept sign-in cannot be used
        String loginNotice;
        /// The client drives the project of the session's app root
        bool bound = false;
        /// The session's presets and workflows are those of the files, not a service's report
        bool filesListed = false;
        /// GetVersion() of the client that the run and the row were taken from
        Optional<uint32_t> seenVersion;
        /// Variants of the order that were looked at for the run
        size_t taken = 0;
        /// Why a file of a set's job did not reach the set's folder
        String copyError;
    };

    /// The `gpu` of `artgen_state` and the row of its providers
    void AddArtGenGpuState(const ArtGenSessionGpu& gpu, ArtGenStateAnswer& state);

}  // namespace BECore
