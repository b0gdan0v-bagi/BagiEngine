#include "ReflectedPatch.h"

#include <Generated/ReflectedPatch.gen.hpp>

namespace BECore {

    ReflectedPatch InvertPatch(const ReflectedPatch& patch) {
        ReflectedPatch inverse;
        inverse.type = patch.type;
        inverse.ops.reserve(patch.ops.size());
        for (size_t i = patch.ops.size(); i > 0; --i) {
            const ReflectedPatchOp& op = patch.ops[i - 1];
            ReflectedPatchOp back;
            switch (op.kind) {
                case PatchOpKind::Set:
                    back.kind = PatchOpKind::Set;
                    break;
                case PatchOpKind::Insert:
                    back.kind = PatchOpKind::Remove;
                    break;
                case PatchOpKind::Remove:
                    back.kind = PatchOpKind::Insert;
                    break;
            }
            back.path = op.path;
            back.before = op.after;
            back.after = op.before;
            inverse.ops.push_back(std::move(back));
        }
        return inverse;
    }

}  // namespace BECore
