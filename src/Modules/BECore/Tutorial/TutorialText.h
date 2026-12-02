#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Explain/ValueExplain.h>
#include <cstdint>

namespace BECore {

    class UIStrings;

    /**
     * @brief The text of a step with its values, made again only when something it shows has moved (`Tutorial/CLAUDE.md`, "Text")
     *
     * The declaration is that of the contexts `Refresh` is given; it and the string table are borrowed.
     */
    class TutorialText {
    public:
        TutorialText(const ContextDecl& declaration, UIStrings& strings) : _declaration(declaration), _strings(strings) {}

        /// Reads the values of @p step and makes the text again when the step, the strings or a value moved; true when the text differs from the one before. A call that finds nothing moved
        /// allocates nothing
        bool Refresh(const TutorialStep& step, const Context* context);

        /// No step is shown: the text is empty and the next `Refresh` makes it anew
        void Clear();

        [[nodiscard]] StringView Get() const {
            return _text;
        }

    private:
        /// What an argument held when the text was made
        struct Shown {
            /// The bits of a number, so that a NaN equals itself
            uint32_t number = 0;
            PoolString word;
            /// The `VersionKey` of the levels of an explained argument; 0 for a plain one and where a level has no counter
            uint64_t levels = 0;
            bool known = false;

            [[nodiscard]] bool operator==(const Shown&) const = default;
        };

        [[nodiscard]] static Shown Read(const TutorialTextArg& arg, const Context* context);
        [[nodiscard]] ValueExplanation Describe(const TutorialTextArg& arg, const Shown& shown, const Context* context) const;
        [[nodiscard]] String Make(const TutorialStep& step, const Context* context) const;
        /// The string of @p key, the key itself when the table lacks it
        [[nodiscard]] String Translate(PoolString key) const;

        const ContextDecl& _declaration;
        UIStrings& _strings;
        /// One per argument of the step
        Vector<Shown> _shown;
        String _text;
        const TutorialStep* _step = nullptr;
        uint64_t _stringsVersion = 0;
    };

}  // namespace BECore
