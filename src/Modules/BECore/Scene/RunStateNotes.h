#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// What a component holds at run time and cannot write into a state dump (IComponent::SaveRunState()). The dump adds the node and the component to each row
    class RunStateNotes {
    public:
        struct Row {
            String what;  ///< what a load does not bring back
            String why;
        };

        void CannotSave(StringView what, String why) {
            _rows.push_back({String(what.data(), what.size()), eastl::move(why)});
        }

        [[nodiscard]] const Vector<Row>& GetRows() const {
            return _rows;
        }

    private:
        Vector<Row> _rows;
    };

}  // namespace BECore
