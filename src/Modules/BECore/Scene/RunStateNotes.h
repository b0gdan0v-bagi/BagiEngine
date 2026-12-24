#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// What a component tells a state dump beside its run state (IComponent::SaveRunState())
    class RunStateNotes {
    public:
        struct Row {
            String what;  ///< what a load does not bring back
            String why;
        };

        /// @p what of the component a load does not bring back; the dump adds the node and the type of the component to the row
        void CannotSave(StringView what, String why) {
            _rows.push_back({String(what.data(), what.size()), eastl::move(why)});
        }

        [[nodiscard]] const Vector<Row>& GetRows() const {
            return _rows;
        }

        /// @p count of the tweens that run are started again from this run state, so the dump does not list them as ended by a load
        void RestartsTweens(size_t count) {
            _restartedTweens += count;
        }

        [[nodiscard]] size_t GetRestartedTweens() const {
            return _restartedTweens;
        }

    private:
        Vector<Row> _rows;
        size_t _restartedTweens = 0;
    };

}  // namespace BECore
