#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Text/TextFonts.h>
#include <BECore/Text/TextSettings.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// The script of @p codePoint, or what it is, when a text with it needs shaping or right-to-left order, which TextLayout does not do; empty for any other code point
    [[nodiscard]] StringView FindShapingScript(char32_t codePoint);

    /**
     * @brief Which characters the fonts of a TextSettings cannot draw: the chain of every face of every family and of the default font, loaded when this is made
     *
     * A chain whose primary does not load is left out (the font loader logs it). Main thread only.
     */
    class TextCoverage {
    public:
        explicit TextCoverage(const TextSettings& settings);

        /// The family of the first chain none of whose fonts has @p codePoint, an empty name for the chain of the default font; nullopt when every chain has it
        [[nodiscard]] Optional<PoolString> FindLackingChain(char32_t codePoint) const;

    private:
        struct Chain {
            PoolString family;
            TextFonts fonts;
        };

        /// Loads the chain of @p paths unless one of the same files is held
        void Add(PoolString family, const FontChainPaths& paths);

        Vector<Chain> _chains;
    };

}  // namespace BECore
