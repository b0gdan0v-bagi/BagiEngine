#pragma once

#include <BECore/Reflection/NullPropertyVisitor.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief The base of a visitor that looks for the references, or for other values, of an object: it keeps the property path of the place it is at and changes nothing
     *
     * A subclass answers `VisitReference` or overrides the visits of the plain values it reads. @p TText is the text of the path: a fixed one keeps a walk
     * of a tree from allocating.
     */
    template <typename TText>
    class ReferencePathVisitor : public NullPropertyVisitor {
    public:
        bool BeginCompound(StringView name) override {
            _places.push_back(_place.size());
            Append(_place, name);
            return true;
        }

        void EndCompound() override {
            _place.resize(_places.back());
            _places.pop_back();
        }

        // A hidden field is saved and read like any other, so its reference counts
        bool ShowsHidden() const override {
            return true;
        }

    protected:
        ReferencePathVisitor() = default;

        /// A list element is labelled `[i]` and takes no dot
        template <typename TPath>
        static void Append(TPath& path, StringView name) {
            if (!path.empty() && !name.starts_with('[')) {
                path.push_back('.');
            }
            path.append(name.data(), name.size());
        }

        SmallVector<size_t, 8> _places;  // the length of _place before each open compound
        TText _place;
    };

}  // namespace BECore
