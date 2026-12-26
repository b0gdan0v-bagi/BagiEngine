#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Projects/Builds/BagiCi.h>
#include <expected>

namespace BECore {

    /// Runs one command of the program at a time without blocking. A test replaces it
    class IBagiCiRunner {
    public:
        virtual ~IBagiCiRunner() = default;

        /// Starts @p arguments, the program first; an error while another command still runs
        [[nodiscard]] virtual std::expected<void, String> Start(Vector<String> arguments) = 0;

        /// The end of the command, answered once; nothing while it runs and when none does
        [[nodiscard]] virtual Optional<BagiCiAnswer> Poll() = 0;

        /// How far the running command says it is, as of the last Poll
        [[nodiscard]] virtual BagiCiProgress GetProgress() const = 0;

        /// Asks the command to end; Poll still answers its end
        virtual void Cancel() = 0;

        [[nodiscard]] virtual bool IsRunning() const = 0;
    };

    /// The real program. Its end wakes a sleeping main loop; a line of progress does not. Destroying a running one ends the command and waits
    [[nodiscard]] UniquePtr<IBagiCiRunner> MakeBagiCiRunner();

}  // namespace BECore
