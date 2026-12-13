#include "EditorLayoutSource.h"

#include <BECore/Reflection/TypedRef.h>
#include <Generated/EditorLayoutSource.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kSourceName = "layout";

    }  // namespace

    EditorLayoutSource::EditorLayoutSource() : _handle(PanelDataSources::GetInstance().Register(kSourceName, [this] { return TypedRef::Of(_view); })) {}

    void EditorLayoutSource::Set(EditorLayoutKind kind) {
        _view.phone = kind == EditorLayoutKind::Phone;
        _view.desktop = kind == EditorLayoutKind::Desktop;
        _view.chat = kind == EditorLayoutKind::Chat;
    }

}  // namespace BECore
