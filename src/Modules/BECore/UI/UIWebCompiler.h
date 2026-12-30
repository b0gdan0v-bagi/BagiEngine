#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UIWebReport.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstddef>

namespace BECore {

    /**
     * @brief The web-style front-end of the UI: HTML-like markup and CSS-like styles in, the text of a `.ui.xml` document out.
     *
     * It builds nothing itself. The result is the XML the engine's own front-end reads, so the elements come from the same factories, the screen is laid
     * out, tested and drawn by the same code, and `UIDocument` / `UICanvasComponent` do not know which front-end wrote the file. The elements, attributes
     * and CSS properties it takes, and what they become, are in `.claude/rules/ui-web.md`.
     *
     * `Compile` never fails: what it cannot take is an entry of the `UIWebReport` and is left out. The conversion is pure: no resource, window or renderer
     * is touched, and style sheets are read only through the loader, so it is tested with strings.
     *
     * **Limits.** The parsers keep the size of the input within bounds (`UIHtmlParser`, `UICssParser`); the cost of matching is a product of the two (elements, rules,
     * declarations, once for the base and again for every `@media` block and every state), so the cascades of one compile together may take `kMaxCascadeWork` steps. Past it
     * the matcher stops at once, the report says so and the rest of the elements are styled by what they inherit and their `style=""` only.
     */
    class UIWebCompiler {
    public:
        /// Steps of matching that all cascades of one compile may take together: one per element (plus its rules and inherited declarations), per selector tried and per compound
        /// checked, and the declarations that matched; the look for an own style of an element inside a text pays the same way, and the look for what would show a `hidden` element pays for the list
        /// it searches. The largest screen of the engine takes a few thousand. The matcher stops at once when they are spent
        static constexpr size_t kMaxCascadeWork = 1'000'000;
        /// Bytes of a `class` attribute scanned for one step: a compound with classes pays for a scan of the whole attribute per class (a miss reads all of it)
        static constexpr size_t kClassScanUnit = 16;
        /// Sets of named states (`data-state`) the style sheets of one compile may ask for: each is another cascade, and one more per media block
        static constexpr size_t kMaxStateSets = 16;

        /// Gives the text of the style sheet at @p href (relative to the document), or nothing when it cannot be read
        using StylesheetLoader = MoveOnlyFunction<Optional<String>(StringView href)>;

        /// @p loadStylesheet may be empty when the document has no `<link>`
        [[nodiscard]] static String Compile(StringView html, const StylesheetLoader& loadStylesheet, UIWebReport& report);
    };

}  // namespace BECore
