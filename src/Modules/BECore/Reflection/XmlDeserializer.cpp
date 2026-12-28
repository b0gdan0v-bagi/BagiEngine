#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <EASTL/sort.h>

namespace BECore {

    XmlDeserializer::XmlDeserializer() {}

    void XmlDeserializer::ResetReading() {
        _nodeStack.clear();
        _arrayStack.clear();
        DropScopes();
        ClearPathSegments();
        DropLines();
        _errors.clear();
        ForgetRefusedName();
        ClearWarnings();
    }

    void XmlDeserializer::ResetDocument() {
        // The nodes of the stacks belong to the document: they go before it does, so a refused load leaves nothing that points into it
        ResetReading();
        _document.reset();
    }

    void XmlDeserializer::DropLines() {
        _ownLines.Clear();
        _borrowedLines = nullptr;
    }

    pugi::xml_parse_result XmlDeserializer::ParseDocument(const void* data, size_t size, pugi::xml_encoding encoding) {
        if (!_strictLayout) {
            return _document.load_buffer(data, size, pugi::parse_default, encoding);
        }
        const pugi::xml_parse_result result = LoadXmlKeepingOuterText(_document, data, size, encoding);
        // The offsets of a text of another encoding are those of its conversion
        if (result.encoding == pugi::encoding_utf8) {
            _ownLines.Assign(StringView(static_cast<const char*>(data), size));
        }
        return result;
    }

    bool XmlDeserializer::LoadFromFile(const Path& path) {
        ResetDocument();

        const Optional<FileInfo> info = GetFileInfo(path);
        if (!info || info->kind != FileKind::File) {
            // A folder, a pipe or a device is no document, and has no size to check
            AddError("", info ? "XML path is not a regular file" : "XML file not found", 0);
            return false;
        }
        if (info->size > ReaderLimits::kMaxXmlDocumentBytes) {
            AddError("", "XML file is larger than the limit", 0);
            return false;
        }

        // load_file(const char*) is the ANSI code page on Windows, which a UTF-8 path is not
        const ScratchScope scratch;
        const auto read = ReadFileBytesScratch(path, scratch.GetArena(), ReaderLimits::kMaxScratchXmlBytes, ReaderLimits::kMaxXmlDocumentBytes);
        if (!read) {
            AddError("", "Failed to parse XML file", 0);
            return false;
        }
        const Span<const uint8_t> bytes = read->Bytes();
        const pugi::xml_parse_result result = ParseDocument(bytes.data(), bytes.size(), pugi::encoding_auto);
        if (!result) {
            AddError("", "Failed to parse XML file", GetLines().LineAt(result.offset));
            return false;
        }

        _nodeStack.push_back(_document.document_element());
        return true;
    }

    bool XmlDeserializer::LoadFromVirtualPath(StringView virtualPath) {
        auto realPath = CoreManager::GetFileSystem().ResolveContentPath(virtualPath);
        if (realPath.Empty()) {
            ResetDocument();
            AddError("", "Failed to resolve virtual path", 0);
            return false;
        }
        return LoadFromFile(realPath);
    }

    bool XmlDeserializer::LoadFromString(StringView xmlContent) {
        ResetDocument();

        if (xmlContent.size() > ReaderLimits::kMaxXmlDocumentBytes) {
            AddError("", "XML string is larger than the limit", 0);
            return false;
        }

        // UTF-8 as the engine's strings are: the automatic detection would read a text that starts like a UTF-16 or a UTF-32 mark as words,
        // and a view into the middle of a buffer is not aligned for that
        const pugi::xml_parse_result result = ParseDocument(xmlContent.data(), xmlContent.size(), pugi::encoding_utf8);
        if (!result) {
            AddError("", "Failed to parse XML string", GetLines().LineAt(result.offset));
            return false;
        }

        _nodeStack.push_back(_document.document_element());
        return true;
    }

    bool XmlDeserializer::LoadFromXmlNode(const XmlNode& node, const XmlLineIndex* lines) {
        // The document stays: the node may be one of its own
        ResetReading();

        pugi::xml_node pugiNode = node.GetPugiNode();
        if (!pugiNode) {
            AddError("", "Invalid XmlNode", 0);
            return false;
        }

        _borrowedLines = lines;
        _nodeStack.push_back(pugiNode);
        return true;
    }

    bool XmlDeserializer::IsNestedTooDeep(StringView name) {
        if (_nodeStack.size() < ReaderLimits::kMaxXmlNesting) {
            return false;
        }
        ReportError(name, "Nesting is deeper than the limit");
        return true;
    }

    namespace {

        /// The first element at or after @p node among its siblings that is named @p name, of any name when it is empty (a comment or a text
        /// is no element)
        pugi::xml_node SkipToElement(pugi::xml_node node, StringView name) {
            while (node && (node.type() != pugi::node_element || (!name.empty() && StringView(node.name()) != name))) {
                node = node.next_sibling();
            }
            return node;
        }

        /// What pugixml makes of a text that need not be a value of T (a bool only of "true" and "1"); a type narrower than the call keeps
        /// the low bits
        template <typename T, typename TSource>
        T ConvertLenient(const TSource& source) {
            if constexpr (std::is_same_v<T, bool>) {
                const StringView text = source.as_string();
                return text == "true" || text == "1";
            } else if constexpr (std::is_same_v<T, float>) {
                return source.as_float();
            } else if constexpr (std::is_same_v<T, double>) {
                return source.as_double();
            } else if constexpr (std::is_signed_v<T> && sizeof(T) > sizeof(int)) {
                return static_cast<T>(source.as_llong());
            } else if constexpr (std::is_signed_v<T>) {
                return static_cast<T>(source.as_int());
            } else if constexpr (sizeof(T) > sizeof(unsigned int)) {
                return static_cast<T>(source.as_ullong());
            } else {
                return static_cast<T>(source.as_uint());
            }
        }

    }  // namespace

    pugi::xml_node XmlDeserializer::GetChild(StringView name) const {
        if (_nodeStack.empty()) {
            return pugi::xml_node();
        }

        if (Scope* const scope = NoteAsked(name, false, true); scope && _strictLayout) {
            AddAskedName(scope->readElements, name);
        }
        return FindXmlChild(_nodeStack.back(), name);
    }

    pugi::xml_node XmlDeserializer::GetValueElement(StringView name) {
        const pugi::xml_node node = GetChild(name);
        if (!node) {
            ReportError(name, "Element not found");
        } else if (_strictLayout) {
            CheckValueElement(name, node);
        }
        return node;
    }

    pugi::xml_attribute XmlDeserializer::GetAttribute(StringView name) const {
        if (_nodeStack.empty()) {
            return pugi::xml_attribute();
        }

        NoteAsked(name, true, false);
        return FindXmlAttribute(_nodeStack.back(), name);
    }

    bool XmlDeserializer::HasKey(StringView name) const {
        // Both are asked, so the one that is found must not hide the other
        const bool hasAttribute = !GetAttribute(name).empty();
        const bool hasElement = !GetChild(name).empty();
        return hasAttribute || hasElement;
    }

    void XmlDeserializer::AttributeNames(Vector<String>& names) const {
        if (_nodeStack.empty()) {
            return;
        }
        for (const pugi::xml_attribute attribute : _nodeStack.back().attributes()) {
            names.push_back(String(attribute.name()));
        }
    }

    // =============================================================================
    // Unknown keys
    // =============================================================================

    namespace {

        /// Each scope keeps a few names, and the arena is rewound with every scope: a small chunk is enough
        constexpr size_t kScopeArenaChunkBytes = 4 * 1024;

        /// The names a scope usually collects, reserved at once because an arena vector leaves its old blocks behind when it grows
        constexpr size_t kExpectedAskedNames = 16;

        bool Contains(const ArenaVector<StringView>& names, StringView name) {
            for (const StringView known : names) {
                if (known == name) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    LinearArena& XmlDeserializer::GetScopeArena() const {
        if (!_scopeArena) {
            _scopeArena = MakeUnique<LinearArena>("XmlDeserializer", kScopeArenaChunkBytes);
        }
        return *_scopeArena;
    }

    void XmlDeserializer::DropScopes() {
        _scopes.clear();
        if (_scopeArena) {
            _scopeArena->Reset();
        }
    }

    void XmlDeserializer::AddAskedName(ArenaVector<StringView>& names, StringView name) const {
        if (Contains(names, name)) {
            return;
        }
        if (names.capacity() == 0) {
            names.reserve(kExpectedAskedNames);
        }
        char* const text = GetScopeArena().Allocate<char>(name.size());
        std::memcpy(text, name.data(), name.size());
        names.push_back(StringView(text, name.size()));
    }

    void XmlDeserializer::SyncScopes() const {
        while (_scopes.size() < _nodeStack.size()) {
            LinearArena& arena = GetScopeArena();
            const bool isInnermost = _scopes.size() + 1 == _nodeStack.size();
            Scope& scope = _scopes.emplace_back(_nodeStack[_scopes.size()], arena, arena.GetMark());
            scope.checked = !isInnermost;
        }
    }

    XmlDeserializer::Scope* XmlDeserializer::NoteAsked(StringView name, bool asAttribute, bool asElement) const {
        if (!IsTrackingScopes() || _nodeStack.empty()) {
            return nullptr;
        }
        SyncScopes();
        Scope& scope = _scopes.back();
        if (asAttribute) {
            AddAskedName(scope.askedAttributes, name);
        }
        if (asElement) {
            AddAskedName(scope.askedElements, name);
        }
        return &scope;
    }

    void XmlDeserializer::NoteKnownKey(StringView name) {
        NoteAsked(name, true, true);
    }

    void XmlDeserializer::SkipScope() {
        if (!IsTrackingScopes() || _nodeStack.empty()) {
            return;
        }
        SyncScopes();
        _scopes.back().isSkipped = true;
    }

    XmlDeserializer::Scope* XmlDeserializer::OpenScope() {
        if (!IsTrackingScopes()) {
            return nullptr;
        }
        SyncScopes();
        return &_scopes.back();
    }

    void XmlDeserializer::CloseScope() {
        // A scope exists for every open node only while they are tracked: the two stacks stay in step because a node pushed without tracking has no scope
        if (_scopes.size() != _nodeStack.size()) {
            return;
        }
        CheckScope(_scopes.back());
        // The lists are gone before their memory is given back
        const LinearArena::Mark mark = _scopes.back().mark;
        _scopes.pop_back();
        GetScopeArena().Rewind(mark);
    }

    bool XmlDeserializer::FindingsFull() const {
        const Vector<DeserializeError>& list = GetDiagnostics() == DiagnosticsMode::Warn ? GetWarnings() : GetErrors();
        return list.size() >= ReaderLimits::kMaxRecordedErrors;
    }

    String XmlDeserializer::QuoteName(StringView name) {
        const StringView shown = CutText(name, ReaderLimits::kMaxQuotedValueBytes);
        return Format("'{}{}'", shown, shown.size() < name.size() ? "..." : "");
    }

    void XmlDeserializer::ReportUnknown(const Scope& scope, StringView kind, StringView name) {
        const String hint = MakeDidYouMeanHint(name, {&scope.askedAttributes, &scope.askedElements});
        ReportFinding(name, Format("Unknown {} {}{}", kind, QuoteName(name), hint));
    }

    void XmlDeserializer::CheckScope(Scope& scope) {
        if (scope.checked) {
            return;
        }
        scope.checked = true;
        if (_strictLayout) {
            CheckScopeLayout(scope);
        }
        if (GetDiagnostics() == DiagnosticsMode::Off || scope.isSkipped) {
            return;
        }

        for (const pugi::xml_attribute attribute : scope.node.attributes()) {
            if (FindingsFull()) {
                return;
            }
            const StringView name = attribute.name();
            if (!Contains(scope.askedAttributes, name)) {
                ReportUnknown(scope, "attribute", name);
            }
        }
        if (scope.takesEveryElement) {
            return;
        }

        LinearArena& arena = GetScopeArena();
        const LinearArena::Mark reportedMark = arena.GetMark();
        {
            // Views into the document, which outlives the check; the list is the arena's and goes back with the mark below
            ArenaVector<StringView> reported{ArenaAllocator(arena)};
            for (const pugi::xml_node child : scope.node.children()) {
                if (FindingsFull()) {
                    break;
                }
                if (child.type() != pugi::node_element) {
                    continue;
                }
                const StringView name = child.name();
                if (!Contains(scope.askedElements, name) && !Contains(reported, name)) {
                    if (reported.capacity() == 0) {
                        reported.reserve(kExpectedAskedNames);
                    }
                    reported.push_back(name);
                    ReportUnknown(scope, "element", name);
                }
            }
        }
        arena.Rewind(reportedMark);
    }

    void XmlDeserializer::FinishLoad() {
        // Open scopes are the caller's to close: only a balanced load has a root to finish
        if (!IsTrackingScopes() || _nodeStack.size() != 1) {
            return;
        }
        SyncScopes();
        Scope& root = _scopes.front();
        if (_strictLayout && !root.checked) {
            CheckAroundRoot(root.node);
        }
        CheckScope(root);
    }

    void XmlDeserializer::AddError(StringView path, StringView message, int32_t line) {
        if (line == 0 && _strictLayout) {
            line = GetLines().LineOf(GetCurrentNode());
        }
        StoreError(_errors, path, message, line);
    }

    // =============================================================================
    // Strict layout
    // =============================================================================

    void XmlDeserializer::ReportLayout(StringView key, StringView message, pugi::xml_node at) {
        if (_errors.size() >= ReaderLimits::kMaxRecordedErrors) {
            return;
        }
        const String path = GetCurrentPath(key);
        const int32_t line = GetLines().LineOf(at);
        // One element may be two scopes (a Value<T> skips it and opens it again), and each finds the same fault. Compared as stored
        Vector<DeserializeError> stored;
        StoreError(stored, path, message, line);
        for (const DeserializeError& error : _errors) {
            if (error.line == stored.front().line && error.path == stored.front().path && error.errorMessage == stored.front().errorMessage) {
                return;
            }
        }
        AddError(path, message, line);
    }

    void XmlDeserializer::CheckRepeatedAttributes(pugi::xml_node node, StringView elementKey) {
        size_t count = 0;
        for (pugi::xml_attribute attribute = node.first_attribute(); attribute; attribute = attribute.next_attribute()) {
            ++count;
        }
        if (count < 2) {
            return;
        }

        LinearArena& arena = GetScopeArena();
        const LinearArena::Mark mark = arena.GetMark();
        {
            // Sorted, because the number of attributes is the input's: comparing each with each would be quadratic in it
            ArenaVector<StringView> names{ArenaAllocator(arena)};
            names.reserve(count);
            for (const pugi::xml_attribute attribute : node.attributes()) {
                names.push_back(attribute.name());
            }
            eastl::sort(names.begin(), names.end());
            for (size_t i = 1; i < names.size(); ++i) {
                // The second of a run of one name, so a name is reported once
                if (names[i] != names[i - 1] || (i > 1 && names[i] == names[i - 2])) {
                    continue;
                }
                const String key = elementKey.empty() ? String(names[i].data(), names[i].size()) : Format("{}.{}", elementKey, names[i]);
                ReportLayout(key, Format("Repeated attribute {}", QuoteName(names[i])), node);
            }
        }
        arena.Rewind(mark);
    }

    void XmlDeserializer::CheckScopeLayout(const Scope& scope) {
        CheckRepeatedAttributes(scope.node, {});

        for (const pugi::xml_node child : scope.node.children()) {
            if (IsXmlText(child)) {
                ReportLayout({}, "Text between the elements is not read", child);
                break;
            }
        }

        if (scope.isArray) {
            return;
        }
        // The names are those the code asked for, each of which a read has searched the children for already
        for (const StringView name : scope.readElements) {
            const pugi::xml_node first = FindXmlChild(scope.node, name);
            if (const pugi::xml_node second = first ? SkipToElement(first.next_sibling(), name) : pugi::xml_node(); second) {
                ReportLayout(name, Format("Repeated element {}", QuoteName(name)), second);
            }
        }
    }

    void XmlDeserializer::CheckAroundRoot(pugi::xml_node root) {
        const pugi::xml_node parent = root.parent();
        if (parent.type() != pugi::node_document) {
            return;
        }
        pugi::xml_node otherRoot;
        pugi::xml_node text;
        for (const pugi::xml_node child : parent.children()) {
            if (!otherRoot && child != root && child.type() == pugi::node_element) {
                otherRoot = child;
            }
            if (!text && IsXmlText(child)) {
                text = child;
            }
        }
        if (otherRoot) {
            ReportLayout({}, Format("More than one root element: {}", QuoteName(otherRoot.name())), otherRoot);
        }
        if (text) {
            ReportLayout({}, "Text outside the root element", text);
        }
    }

    void XmlDeserializer::CheckValueElement(StringView name, pugi::xml_node element) {
        CheckRepeatedAttributes(element, name);

        pugi::xml_node inner;
        pugi::xml_node laterText;
        bool hasText = false;
        for (const pugi::xml_node child : element.children()) {
            if (child.type() == pugi::node_element) {
                inner = inner ? inner : child;
            } else if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) {
                // The value is the first text alone, so any other is lost, even a blank one
                laterText = hasText && !laterText ? child : laterText;
                hasText = true;
            }
        }
        if (inner) {
            ReportLayout(name, Format("Element {} inside a value is not read", QuoteName(inner.name())), inner);
        }
        if (laterText) {
            ReportLayout(name, "Text after the first part of a value is not read", laterText);
        }
    }

    template <typename T>
    bool XmlDeserializer::ApplyStrictText(StringView name, StringView text, T& outValue) {
        const StrictText::Status status = StrictText::Parse(text, outValue);
        if (status == StrictText::Status::Ok) {
            return true;
        }
        const StringView shown = CutText(text, ReaderLimits::kMaxQuotedValueBytes);
        ReportError(name, StrictText::InvalidValueMessage<T>(text, shown, status));
        return false;
    }

    template <typename T>
    bool XmlDeserializer::ReadElementValue(StringView name, T& outValue) {
        const pugi::xml_node node = GetValueElement(name);
        if (!node) {
            return false;
        }
        if (_strictValues) {
            return ApplyStrictText(name, node.text().as_string(), outValue);
        }
        outValue = ConvertLenient<T>(node.text());
        return true;
    }

    template <typename T>
    bool XmlDeserializer::ReadAttributeValue(StringView name, T& outValue) {
        pugi::xml_attribute attr = GetAttribute(name);
        if (!attr) {
            // No error: an attribute may be optional
            return false;
        }
        if (_strictValues) {
            return ApplyStrictText(name, attr.as_string(), outValue);
        }
        outValue = ConvertLenient<T>(attr);
        return true;
    }

    // =============================================================================
    // Read methods (child elements)
    // =============================================================================

    bool XmlDeserializer::Read(StringView name, bool& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, int8_t& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, uint8_t& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, int16_t& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, uint16_t& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, int32_t& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, uint32_t& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, int64_t& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, uint64_t& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, float& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, double& outValue) {
        return ReadElementValue(name, outValue);
    }

    bool XmlDeserializer::Read(StringView name, String& outValue) {
        const pugi::xml_node node = GetValueElement(name);
        if (!node) {
            return false;
        }

        const char* text = node.text().as_string();
        outValue = String(text);
        return true;
    }

    bool XmlDeserializer::Read(StringView name, PoolString& outValue) {
        const pugi::xml_node node = GetValueElement(name);
        if (!node) {
            return false;
        }

        const StringView text{node.text().as_string()};
        if (!AcceptPoolStringLength(name, text.size())) {
            return false;
        }
        outValue = PoolString::Intern(text);
        return true;
    }

    // =============================================================================
    // ReadAttribute methods (XML attributes)
    // =============================================================================

    bool XmlDeserializer::ReadAttribute(StringView name, bool& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, int8_t& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, uint8_t& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, int16_t& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, uint16_t& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, int32_t& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, uint32_t& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, int64_t& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, uint64_t& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, float& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, double& outValue) {
        return ReadAttributeValue(name, outValue);
    }

    bool XmlDeserializer::ReadAttribute(StringView name, String& outValue) {
        pugi::xml_attribute attr = GetAttribute(name);
        if (!attr) {
            return false;
        }

        const char* text = attr.as_string();
        outValue = String(text);
        return true;
    }

    bool XmlDeserializer::ReadAttributeView(StringView name, StringView& outView) {
        const pugi::xml_attribute attr = GetAttribute(name);
        if (!attr) {
            return false;
        }
        outView = StringView(attr.as_string());
        return true;
    }

    bool XmlDeserializer::ReadAttribute(StringView name, PoolString& outValue) {
        pugi::xml_attribute attr = GetAttribute(name);
        if (!attr) {
            return false;
        }

        const StringView text{attr.as_string()};
        if (!AcceptPoolStringLength(name, text.size())) {
            return false;
        }
        outValue = PoolString::Intern(text);
        return true;
    }

    // =============================================================================
    // Object nesting
    // =============================================================================

    bool XmlDeserializer::BeginObject(StringView name) {
        pugi::xml_node node = GetChild(name);
        if (!node) {
            return false;
        }
        if (IsNestedTooDeep(name)) {
            return false;
        }
        _nodeStack.push_back(node);
        PushPathSegment(name);
        OpenScope();
        return true;
    }

    void XmlDeserializer::EndObject() {
        if (_nodeStack.size() > 1) {
            CloseScope();
            _nodeStack.pop_back();
            PopPathSegment();
        }
    }

    // =============================================================================
    // Array support
    // =============================================================================

    bool XmlDeserializer::BeginArray(StringView name, StringView elementName, size_t& count) {
        pugi::xml_node node = GetChild(name);
        if (!node || IsNestedTooDeep(name)) {
            return false;
        }

        // Empty: the array takes an element of any name
        const StringView filter = elementName == kGenericElementName ? StringView() : elementName;

        // Counted first, so the count is an upper bound for the caller's reserve and an array over the limit is refused before any element is read
        const pugi::xml_node first = SkipToElement(node.first_child(), filter);
        size_t elementCount = 0;
        for (pugi::xml_node child = first; child; child = SkipToElement(child.next_sibling(), filter)) {
            if (++elementCount > ReaderLimits::kMaxArrayElements) {
                ReportError(name, "Array has more elements than the limit");
                return false;
            }
        }

        ArrayContext ctx;
        ctx.parentNode = node;
        ctx.cursor = first;
        ctx.elementName = filter.empty() ? StringView() : StringView(first.name());
        ctx.count = elementCount;
        count = elementCount;
        _arrayStack.push_back(ctx);
        _nodeStack.push_back(node);
        PushPathSegment(name);
        if (Scope* const scope = OpenScope()) {
            scope->isArray = true;
            scope->takesEveryElement = filter.empty();
        }
        if (!filter.empty()) {
            // So that the check of the array's scope reports the elements of every other name
            NoteAsked(filter, false, true);
        }
        return true;
    }

    void XmlDeserializer::EndArray() {
        if (!_arrayStack.empty()) {
            _arrayStack.pop_back();
        }
        if (_nodeStack.size() > 1) {
            CloseScope();
            _nodeStack.pop_back();
            PopPathSegment();
        }
    }

    bool XmlDeserializer::BeginArrayElement() {
        if (_arrayStack.empty()) {
            return false;
        }
        ArrayContext& ctx = _arrayStack.back();
        if (ctx.index >= ctx.count || !ctx.cursor || IsNestedTooDeep("")) {
            return false;
        }
        PushPathArrayIndex(ctx.index++);
        _nodeStack.push_back(ctx.cursor);
        ctx.cursor = SkipToElement(ctx.cursor.next_sibling(), ctx.elementName);
        OpenScope();
        return true;
    }

    void XmlDeserializer::EndArrayElement() {
        if (_nodeStack.size() > 1) {
            CloseScope();
            _nodeStack.pop_back();
            PopPathSegment();
        }
    }

    // =============================================================================
    // Error tracking
    // =============================================================================

    bool XmlDeserializer::HasErrors() const {
        return !_errors.empty();
    }

    const Vector<DeserializeError>& XmlDeserializer::GetErrors() const {
        return _errors;
    }

    void XmlDeserializer::ClearErrors() {
        _errors.clear();
    }

}  // namespace BECore
