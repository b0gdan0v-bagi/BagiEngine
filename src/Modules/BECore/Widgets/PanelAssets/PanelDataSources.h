#pragma once

#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/NamedRegistry.h>
#include <BECore/Utils/Singleton.h>

namespace BECore {

    /// Gives the object of a source as it is now (empty when it has none): called at every read, so an object that appears or dies is found again
    using PanelSourceProvider = MoveOnlyFunction<TypedRef()>;

    /**
     * @brief The registration of one source: unregisters it when destroyed
     *
     * Move-only. It must not outlive the registry it came from. A name registered again replaces the provider and invalidates the older
     * handle of that name: destroying the older handle later removes nothing.
     */
    class PanelSourceHandle : public NamedRegistry<PanelSourceProvider>::Handle {
    private:
        using Token = NamedRegistry<PanelSourceProvider>::Handle;

    public:
        PanelSourceHandle() = default;
        explicit PanelSourceHandle(Token&& token) noexcept : Token(std::move(token)) {}
    };

    /**
     * @brief The named reflected objects a panel asset may bind to (`game.fields`): a model registers its object, the asset names it
     *
     * Main thread only, like `ControlRoots`, so it takes no lock. Names are held as `String` and looked up as text, never interned: a
     * name comes from an asset file. The registry owns no object and a `TypedRef` it gives is not kept past the frame.
     *
     * A registry may have a parent (a widget's own registry behind which the global one stands): a name is looked up in the own sources
     * first and, when the own sources do not hold it, in the parent. A name the own sources hold wins even when its provider gives no object.
     */
    class PanelDataSources : public Singleton<PanelDataSources> {
    public:
        PanelDataSources() = default;

        /// Registers @p provider under @p name; a source of the same name is replaced (logged once)
        [[nodiscard]] PanelSourceHandle Register(StringView name, PanelSourceProvider provider);

        /// The object of @p name now; empty when the name is unknown or the provider gives none. Never interns, allocates nothing
        [[nodiscard]] TypedRef Find(StringView name) const;

        [[nodiscard]] bool Contains(StringView name) const;

        /// The registry looked in when a name is not an own source; not owned, it must outlive this one. A cycle is the caller's bug: @p parent == this is refused and logged
        void SetParent(const PanelDataSources* parent);

    private:
        NamedRegistry<PanelSourceProvider> _sources{"PanelDataSources"};
    };

}  // namespace BECore
