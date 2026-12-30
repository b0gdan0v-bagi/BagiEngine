#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/ArtGen/ArtGenAnswers.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPictures.h>
#include <cstdint>
#include <expected>

/// What ArtGenSession holds of "My GPU machine" (Gpu/CLAUDE.md, "In the session"): the session owns and changes it, others read it through
/// ArtGenSession::GetGpuRun()
namespace BECore {

    // The states of the row `gpu` beside `ready`, and what it says of a machine that is off
    inline constexpr StringView kArtGenGpuSignedOut = "signed_out";
    inline constexpr StringView kArtGenGpuNoOrders = "no_orders";
    inline constexpr StringView kArtGenGpuMachineOff = "the machine is off: orders wait for it";

    /// An order of the project that is to become a run again
    struct ArtGenGpuFound {
        ArtGenRun run;      // as its order's context says, with no id and no state yet
        bool more = false;  // of a set's job: the run is for further variants
        bool open = false;  // the order goes on; else it is done and only its pictures are shown again
    };

    /// The sign-in, the client and the order of "My GPU machine", and how an order shows in a run. It knows no session: what the sets and the
    /// version do about it is the caller's
    struct ArtGenGpuRun {
        ArtGenGpuRun(UniquePtr<IArtGenGpuTransport> transport, const Path& user, Path engine);

        /// Keeps the sign-in and hands it to the client; why @p address cannot be, or the file cannot be written
        std::expected<void, String> SignIn(StringView address, const TodoSecret& token);
        std::expected<void, String> SignOut();
        /// Writes and submits the order of @p run of the project at @p appRoot; @p more marks a job's run for further variants
        std::expected<void, String> Submit(StringView appRoot, const ArtGenRun& run, bool more);
        void RefreshRow();
        /// False while the client has nothing new since the last call; else the row is refreshed
        bool Poll();
        /// Takes what the order says into @p run, giving @p add each new variant (of a set's job: its copy in the job's folder). True when the run
        /// ended
        bool Follow(ArtGenRun& run, const Path& appRoot, FunctionRef<void(ArtGenVariant)> add);
        /// The order to be the run again: an open one, or while @p idle the pictures of a done single run
        [[nodiscard]] Optional<ArtGenGpuFound> FindOrder(bool idle);
        /// Gives @p add every variant of the order, as of one that is only shown again
        void TakeAll(FunctionRef<void(ArtGenVariant)> add);
        /// The `gpu` of `artgen_state` and the row of its providers
        void AddState(ArtGenStateAnswer& state) const;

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

    private:
        /// GetVersion() of the client that the run and the row were taken from
        Optional<uint32_t> _seenVersion;
        /// Variants of the order that were looked at for the run
        size_t _taken = 0;
        /// Why a file of a set's job did not reach the set's folder
        String _copyError;
    };

}  // namespace BECore
