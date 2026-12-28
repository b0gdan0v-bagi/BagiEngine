#include "EditorDocuments.h"

#include <BECore/FileSystem/MountPoints.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        struct KindNames {
            static constexpr auto scene = "scene"_intern;
            static constexpr auto nodeFile = "nodeFile"_intern;
            // The wire name of a config document is the word of its mount point
            static constexpr auto config = MountPoints::config;
            static constexpr auto library = "library"_intern;
            static constexpr auto uiDocument = "uiDocument"_intern;
            static constexpr auto material = "material"_intern;
            static constexpr auto appDocument = "appDocument"_intern;
        };

        struct ScopeNames {
            static constexpr auto app = "app"_intern;
            static constexpr auto editor = "editor"_intern;
        };

        /// Whether the write of one dirty row would drop the edits of the other
        bool Overwrites(const EditorDocumentState& a, const EditorDocumentState& b) {
            if (a.kind == EditorDocumentKind::NodeFile && b.kind == EditorDocumentKind::NodeFile) {
                return false;
            }
            return a.id == b.id || (!a.path.empty() && a.path == b.path);
        }

        bool IsHeldElsewhere(const Vector<Vector<EditorDocumentState>>& rows, size_t own, const EditorDocumentState& state) {
            for (size_t i = 0; i < rows.size(); ++i) {
                if (i != own && eastl::any_of(rows[i].begin(), rows[i].end(), [&state](const EditorDocumentState& other) { return other.dirty && Overwrites(state, other); })) {
                    return true;
                }
            }
            return false;
        }

        /// Whether no save of source @p own writes its dirty row @p state
        bool IsHeld(const Vector<Vector<EditorDocumentState>>& rows, size_t own, const EditorDocumentState& state) {
            if (IsHeldElsewhere(rows, own, state)) {
                return true;
            }
            return state.kind == EditorDocumentKind::NodeFile && eastl::any_of(rows[own].begin(), rows[own].end(), [&rows, own](const EditorDocumentState& other) {
                       return other.kind == EditorDocumentKind::Scene && other.dirty && IsHeldElsewhere(rows, own, other);
                   });
        }

        /// Whether a row of @p list is of the document or of the file of @p state. Two scenes are two documents though they share a file
        bool HasFileOf(const Vector<EditorDocumentState>& list, const EditorDocumentState& state) {
            return eastl::any_of(list.begin(), list.end(), [&state](const EditorDocumentState& other) {
                const bool twoScenes = other.kind == EditorDocumentKind::Scene && state.kind == EditorDocumentKind::Scene;
                return other.id == state.id || (!twoScenes && !state.path.empty() && other.path == state.path);
            });
        }

    }  // namespace

    PoolString EditorDocumentKindName(EditorDocumentKind kind) {
        // No default: a new kind is a -Wswitch warning here, not a document that shows as "scene"
        switch (kind) {
            case EditorDocumentKind::Scene:
                return KindNames::scene;
            case EditorDocumentKind::NodeFile:
                return KindNames::nodeFile;
            case EditorDocumentKind::Config:
                return KindNames::config;
            case EditorDocumentKind::Library:
                return KindNames::library;
            case EditorDocumentKind::UIDocument:
                return KindNames::uiDocument;
            case EditorDocumentKind::Material:
                return KindNames::material;
            case EditorDocumentKind::AppDocument:
                return KindNames::appDocument;
        }
        return KindNames::scene;
    }

    PoolString EditorDocumentScopeName(EditorDocumentScope scope) {
        switch (scope) {
            case EditorDocumentScope::App:
                return ScopeNames::app;
            case EditorDocumentScope::Editor:
                return ScopeNames::editor;
        }
        return ScopeNames::app;
    }

    EditorDocumentsHandle::~EditorDocumentsHandle() {
        Reset();
    }

    EditorDocumentsHandle::EditorDocumentsHandle(EditorDocumentsHandle&& other) noexcept : _owner(other._owner), _token(other._token) {
        other._owner = nullptr;
        other._token = 0;
    }

    EditorDocumentsHandle& EditorDocumentsHandle::operator=(EditorDocumentsHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _owner = other._owner;
            _token = other._token;
            other._owner = nullptr;
            other._token = 0;
        }
        return *this;
    }

    void EditorDocumentsHandle::Reset() {
        if (_owner != nullptr) {
            _owner->Remove(_token);
            _owner = nullptr;
            _token = 0;
        }
    }

    EditorDocumentsHandle EditorDocuments::Add(Source source, Saver saver) {
        const uint64_t token = _nextToken++;
        _sources.push_back(Entry{token, std::move(source), std::move(saver)});
        return EditorDocumentsHandle(this, token);
    }

    Vector<EditorDocumentState> EditorDocuments::Collect() const {
        Vector<EditorDocumentState> all;
        Vector<EditorDocumentState> fromSource;
        for (const Entry& entry : _sources) {
            fromSource.clear();
            entry.source(fromSource);
            for (EditorDocumentState& state : fromSource) {
                const bool known = eastl::any_of(all.begin(), all.end(), [&state](const EditorDocumentState& other) { return other.id == state.id; });
                if (!known) {
                    all.push_back(std::move(state));
                }
            }
        }
        eastl::sort(all.begin(), all.end(), [](const EditorDocumentState& a, const EditorDocumentState& b) { return a.id < b.id; });
        return all;
    }

    bool EditorDocuments::HasUnsavedEditsOf(StringView virtualPath) const {
        const Vector<Vector<EditorDocumentState>> rows = ReadRows();
        return eastl::any_of(rows.begin(), rows.end(), [virtualPath](const Vector<EditorDocumentState>& fromSource) {
            return eastl::any_of(fromSource.begin(), fromSource.end(), [virtualPath](const EditorDocumentState& state) { return state.dirty && StringView(state.path) == virtualPath; });
        });
    }

    void EditorDocuments::ReportLost(StringView id) {
        _lost.emplace_back(id);
    }

    void EditorDocuments::SaveAll() {
        _lost.clear();
        // Read before the first write, which changes what the sources report
        const Vector<Vector<EditorDocumentState>> rows = ReadRows();
        for (size_t i = 0; i < _sources.size(); ++i) {
            if (!_sources[i].saver) {
                continue;
            }
            for (const EditorDocumentState& state : rows[i]) {
                if (state.dirty && !state.blocked && !IsHeld(rows, i, state)) {
                    _sources[i].saver(state.id);
                }
            }
        }
    }

    EditorUnsavedDocuments EditorDocuments::CollectUnsaved() const {
        const Vector<Vector<EditorDocumentState>> rows = ReadRows();
        EditorUnsavedDocuments unsaved;
        for (size_t i = 0; i < _sources.size(); ++i) {
            for (const EditorDocumentState& state : rows[i]) {
                if (!state.dirty) {
                    continue;
                }
                const bool held = !_sources[i].saver || IsHeld(rows, i, state);
                Vector<EditorDocumentState>& list = held ? unsaved.held : state.blocked ? unsaved.blocked : unsaved.saveable;
                if (!HasFileOf(list, state)) {
                    list.push_back(state);
                }
            }
        }
        // A node file held by two sources is written when one of them writes it, whatever the other does
        for (Vector<EditorDocumentState>* list : {&unsaved.blocked, &unsaved.held}) {
            list->erase(eastl::remove_if(list->begin(), list->end(), [&unsaved](const EditorDocumentState& state) { return HasFileOf(unsaved.saveable, state); }), list->end());
        }
        for (Vector<EditorDocumentState>* list : {&unsaved.saveable, &unsaved.blocked, &unsaved.held}) {
            eastl::sort(list->begin(), list->end(), [](const EditorDocumentState& a, const EditorDocumentState& b) { return a.id < b.id; });
        }
        return unsaved;
    }

    Vector<Vector<EditorDocumentState>> EditorDocuments::ReadRows() const {
        Vector<Vector<EditorDocumentState>> rows(_sources.size());
        for (size_t i = 0; i < _sources.size(); ++i) {
            _sources[i].source(rows[i]);
        }
        return rows;
    }

    void EditorDocuments::Remove(uint64_t token) {
        const auto found = eastl::find_if(_sources.begin(), _sources.end(), [token](const Entry& entry) { return entry.token == token; });
        if (found != _sources.end()) {
            _sources.erase(found);
        }
    }

}  // namespace BECore
