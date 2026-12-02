#pragma once

#include <BECore/File/File.h>

struct SDL_IOStream;

namespace BECore {

    /**
     * The stream under File, for code that has to hand an SDL_IOStream to SDL (the output of a child process); everything else uses File.
     * nullptr on a failure, SDL_GetError() says why. The caller closes it with SDL_CloseIO.
     *
     * Not SDL_IOFromFile on Windows: that one lets nobody read a file while it is open for writing, which every other platform allows.
     */
    [[nodiscard]] SDL_IOStream* OpenFileStream(StringView path, FileMode mode);

}  // namespace BECore
