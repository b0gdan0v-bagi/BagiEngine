#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>

namespace BECore {

    /// A page of the Phone layout as the bar lists it
    struct PhonePageRow {
        BE_CLASS(PhonePageRow)

        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD String icon;
        BE_REFLECT_FIELD bool current = false;
    };

    /// What `PhoneBarPanel.xml` binds to for its panel list: the pages in the order the bar offers them and the title of the current one
    struct PhonePagesView {
        BE_CLASS(PhonePagesView)

        BE_REFLECT_FIELD Vector<PhonePageRow> pages;
        BE_REFLECT_FIELD String title;
    };

    /**
     * @brief Which panel the Phone layout shows: one open panel at a time, the page
     *
     * Plain data without ImGui and without the registry: the layout widget tells it the open panels (SetOpenPanels) in every frame, and what a panel is
     * in the Phone layout comes from PhonePanelTable. The page is state of the process, never written to a file. A panel the table does not name (a game's)
     * is offered.
     */
    class PhoneLayoutModel {
    public:
        /**
         * @brief Tells which panels are open now, as EditorPanelRegistry lists them
         *
         * A panel that was closed at the last call and is open now becomes the page (NotifyOpened), the last of them when several opened at once; the first call
         * only learns the set. When the page is no longer open it falls back to the Viewport, else to the first page offered.
         */
        void SetOpenPanels(Span<const PoolString> open);

        /// A panel was opened: it becomes the page, unless the Phone layout hides it. Counts it as open when the last SetOpenPanels did not list it yet
        void NotifyOpened(PoolString id);

        /// Makes @p id the page; false (and no change) for a panel that is not offered: a Hidden one, one that is not open or one nobody knows
        bool Open(PoolString id);

        [[nodiscard]] PoolString GetCurrent() const {
            return _current;
        }

        /// The open panels the Phone layout offers: the table's order first, then the others in the order they were given
        [[nodiscard]] Span<const PoolString> GetPages() const {
            return {_pages.data(), _pages.size()};
        }

        /**
         * @brief Writes @p pages (ids as `GetPages` or `Offer` give them) and the title of the current one into @p view, keeping its storage
         *
         * The bar passes every panel it lists, open or not, since choosing a closed one opens it.
         */
        void FillView(PhonePagesView& view, Span<const PoolString> pages) const;

        /// Writes into @p pages the panels of @p ids the Phone layout offers: the table's order first, then the others as given; a Hidden panel is left out.
        /// @p pages keeps its storage, so a caller that holds it allocates nothing in a steady frame
        static void Offer(Span<const PoolString> ids, Vector<PoolString>& pages);

    private:
        void RebuildPages();
        void KeepCurrentOffered();

        Vector<PoolString> _open;
        Vector<PoolString> _pages;
        PoolString _current = EditorPanelIds::kViewport;
        bool _known = false;  // SetOpenPanels was called once
    };

}  // namespace BECore
