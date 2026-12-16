"""
Data Models for Meta-Generator

Defines dataclasses for representing C++ reflection metadata:
- FieldData: Reflected field information
- MethodData: Reflected method information
- EventFieldData: Reflected event member information
- ClassData: Reflected class/struct information
- EnumData: Reflected enum information
- FileMetadata: Per-file metadata with hash for caching
"""

from dataclasses import dataclass, field, replace
from typing import List, Optional, Dict, Any


@dataclass
class MethodParam:
    """Information about a method parameter."""
    name: str
    type_name: str


# Primitive types for serialization (attributes vs child elements)
PRIMITIVE_TYPES = frozenset({
    # Boolean
    'bool',
    # Signed integers
    'int8_t', 'int16_t', 'int32_t', 'int64_t',
    'signed char', 'short', 'int', 'long', 'long long',
    # Unsigned integers
    'uint8_t', 'uint16_t', 'uint32_t', 'uint64_t',
    'unsigned char', 'unsigned short', 'unsigned int', 'unsigned long', 'unsigned long long',
    # Floating point
    'float', 'double',
    # Strings
    'eastl::string', 'std::string', 'PoolString',
    'String', 'BECore::String', 'ArenaString', 'BECore::ArenaString',
    'eastl::basic_string<char>', 'std::basic_string<char>',
    # Character
    'char', 'wchar_t', 'char8_t', 'char16_t', 'char32_t',
})

# Patterns that indicate primitive types
PRIMITIVE_PATTERNS = [
    'eastl::basic_string',
    'std::basic_string',
    'PoolString',
    'eastl::fixed_string<',
    'FixedString<',
    'BECore::FixedString<',
]


STRING_TYPES = frozenset({'eastl::string', 'std::string', 'PoolString', 'String', 'BECore::String', 'ArenaString', 'BECore::ArenaString'})


def is_primitive_type(type_name: str) -> bool:
    """Check if a type is a primitive that should be serialized as attribute."""
    # Remove const, volatile, reference, pointer modifiers
    clean_type = type_name.replace('const ', '').replace('volatile ', '')
    clean_type = clean_type.rstrip('&*').strip()
    
    # Check direct match
    if clean_type in PRIMITIVE_TYPES:
        return True
    
    # Check pattern matches (for templated types like eastl::basic_string<char>)
    for pattern in PRIMITIVE_PATTERNS:
        if clean_type.startswith(pattern):
            return True
    
    return False


def is_string_type(type_name: str) -> bool:
    """True for the string types of the engine (`String`, `PoolString`, `FixedString<N>`, `eastl::string`, ...)."""
    clean_type = type_name.replace('const ', '').replace('volatile ', '').rstrip('&*').strip()
    return clean_type in STRING_TYPES or any(clean_type.startswith(pattern) for pattern in PRIMITIVE_PATTERNS)


def is_bool_type(type_name: str) -> bool:
    """True for `bool` (with const / reference)."""
    return type_name.replace('const ', '').replace('volatile ', '').rstrip('&*').strip() == 'bool'


@dataclass
class FieldAttrs:
    """What BE_FIELD_ATTRS(...) says about one field (all defaults when the field has none).

    `tooltip` is the body of the string literal as written in the source (C++ escapes kept), so it
    goes back between quotes unchanged.
    """
    has_range: bool = False
    range_min: float = 0.0
    range_max: float = 0.0
    step: float = 0.0  # 0: no step
    tooltip: str = ""
    readonly: bool = False
    hidden: bool = False
    required: bool = False
    asset: str = ""  # the AssetKind name of asset(<Kind>); empty: no asset field
    drawer: str = ""  # the name of drawer(<name>); empty: the field asks for no editor
    # The generator's own flag: a pointer field of a factory base that is not a factory field (the scene tree). It is not a
    # FieldAttributes member, so it writes nothing into ReflectionTraits and does not make a field "have attributes".
    no_factory: bool = False

    def is_empty(self) -> bool:
        return replace(self, no_factory=False) == FieldAttrs()

    def to_dict(self) -> Dict[str, Any]:
        return {
            "has_range": self.has_range,
            "range_min": self.range_min,
            "range_max": self.range_max,
            "step": self.step,
            "tooltip": self.tooltip,
            "readonly": self.readonly,
            "hidden": self.hidden,
            "required": self.required,
            "asset": self.asset,
            "drawer": self.drawer,
            "no_factory": self.no_factory,
        }

    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'FieldAttrs':
        return cls(
            has_range=data.get("has_range", False),
            range_min=data.get("range_min", 0.0),
            range_max=data.get("range_max", 0.0),
            step=data.get("step", 0.0),
            tooltip=data.get("tooltip", ""),
            readonly=data.get("readonly", False),
            hidden=data.get("hidden", False),
            required=data.get("required", False),
            asset=data.get("asset", ""),
            drawer=data.get("drawer", ""),
            no_factory=data.get("no_factory", False),
        )


@dataclass
class FieldData:
    """Information about a reflected field."""
    name: str
    type_name: str
    line: int = 0
    column: int = 0
    is_primitive: bool = False  # Set by parser, used by template for SerializeAttribute vs BeginObject
    is_enum: bool = False  # Set by parser when the field type is an enum
    attributes: FieldAttrs = field(default_factory=FieldAttrs)  # From BE_FIELD_ATTRS(...)

    def __post_init__(self):
        """Automatically determine if type is primitive after initialization."""
        if self.is_enum:
            self.is_primitive = True  # Enums are serialized as XML attributes
        elif not self.is_primitive:
            self.is_primitive = is_primitive_type(self.type_name)
    
    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {
            "name": self.name,
            "type_name": self.type_name,
            "line": self.line,
            "column": self.column,
            "is_primitive": self.is_primitive,
            "is_enum": self.is_enum,
            "attributes": self.attributes.to_dict(),
        }
    
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'FieldData':
        """Create from dictionary."""
        return cls(
            name=data["name"],
            type_name=data["type_name"],
            line=data.get("line", 0),
            column=data.get("column", 0),
            is_primitive=data.get("is_primitive", False),
            is_enum=data.get("is_enum", False),
            attributes=FieldAttrs.from_dict(data.get("attributes", {})),
        )


@dataclass
class MethodData:
    """Information about a reflected method."""
    name: str
    return_type: str
    params: List[MethodParam] = field(default_factory=list)
    is_const: bool = False
    is_virtual: bool = False
    is_override: bool = False
    line: int = 0
    
    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {
            "name": self.name,
            "return_type": self.return_type,
            "params": [{"name": p.name, "type_name": p.type_name} for p in self.params],
            "is_const": self.is_const,
            "is_virtual": self.is_virtual,
            "is_override": self.is_override,
            "line": self.line,
        }
    
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'MethodData':
        """Create from dictionary."""
        params = [MethodParam(name=p["name"], type_name=p["type_name"]) 
                  for p in data.get("params", [])]
        return cls(
            name=data["name"],
            return_type=data["return_type"],
            params=params,
            is_const=data.get("is_const", False),
            is_virtual=data.get("is_virtual", False),
            is_override=data.get("is_override", False),
            line=data.get("line", 0),
        )


@dataclass
class EventFieldData:
    """Information about an event member (`BE_EVENT_FIELD ObjectEvent<Payload> _name;`)."""
    name: str  # the member's name as written, with its leading underscore
    type_name: str
    line: int = 0

    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {"name": self.name, "type_name": self.type_name, "line": self.line}

    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'EventFieldData':
        """Create from dictionary."""
        return cls(name=data["name"], type_name=data["type_name"], line=data.get("line", 0))


@dataclass
class EnumValue:
    """Information about an enum constant."""
    name: str
    value: Optional[int] = None
    
    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {"name": self.name, "value": self.value}
    
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'EnumValue':
        """Create from dictionary."""
        return cls(name=data["name"], value=data.get("value"))


@dataclass
class EnumData:
    """Information about a reflected enum."""
    name: str
    qualified_name: str
    namespace: str
    underlying_type: str = "int"
    values: List[EnumValue] = field(default_factory=list)
    line: int = 0
    
    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {
            "name": self.name,
            "qualified_name": self.qualified_name,
            "namespace": self.namespace,
            "underlying_type": self.underlying_type,
            "values": [v.to_dict() for v in self.values],
            "line": self.line,
        }
    
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'EnumData':
        """Create from dictionary."""
        values = [EnumValue.from_dict(v) for v in data.get("values", [])]
        return cls(
            name=data["name"],
            qualified_name=data["qualified_name"],
            namespace=data["namespace"],
            underlying_type=data.get("underlying_type", "int"),
            values=values,
            line=data.get("line", 0),
        )


@dataclass
class ClassData:
    """Information about a reflected class."""
    name: str
    qualified_name: str  # For use inside namespace BECore (e.g., "TestData::Player")
    full_qualified_name: str  # For use outside namespaces (e.g., "BECore::TestData::Player")
    namespace: str
    fields: List[FieldData] = field(default_factory=list)
    methods: List[MethodData] = field(default_factory=list)
    event_fields: List[EventFieldData] = field(default_factory=list)
    is_factory_base: bool = False  # True if marked with BE_CLASS(Name, FACTORY_BASE)
    is_event: bool = False  # True if marked with BE_EVENT (lightweight, no _typeMeta)
    is_abstract: bool = False  # True if the class body declares a pure virtual method
    parent_class: Optional[str] = None  # Direct parent class name if inheriting
    source_file: str = ""
    line: int = 0
    marker_line: int = 0  # the line of the BE_CLASS / BE_EVENT marker
    # Custom XML element name from ELEMENT=xxx option in BE_CLASS macro.
    element_name: Optional[str] = None
    # REGISTER_SELF option on a FACTORY_BASE: the base registers itself in its factory even when it has derived classes.
    register_self: bool = False
    # Lucide icon name from ICON=<name> in BE_CLASS (kebab case); empty when the class names none.
    icon: str = ""
    # Asset part from PURPOSE=<sim|visual|editor> in BE_CLASS, lower case; "common" when the class names none.
    purpose: str = "common"
    # Name from CATEGORY=<name> in BE_CLASS (kebab case); empty when the class names none.
    category: str = ""
    # Resolved at generation time (not stored in cache): FQN of the factory base this
    # class derives from, e.g. "BECore::ILogSink". Empty string when not a factory child.
    factory_base_fqn: str = ""

    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {
            "name": self.name,
            "qualified_name": self.qualified_name,
            "full_qualified_name": self.full_qualified_name,
            "namespace": self.namespace,
            "fields": [f.to_dict() for f in self.fields],
            "methods": [m.to_dict() for m in self.methods],
            "event_fields": [e.to_dict() for e in self.event_fields],
            "is_factory_base": self.is_factory_base,
            "is_event": self.is_event,
            "is_abstract": self.is_abstract,
            "parent_class": self.parent_class,
            "source_file": self.source_file,
            "line": self.line,
            "marker_line": self.marker_line,
            "element_name": self.element_name,
            "register_self": self.register_self,
            "icon": self.icon,
            "purpose": self.purpose,
            "category": self.category,
        }
    
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'ClassData':
        """Create from dictionary."""
        fields = [FieldData.from_dict(f) for f in data.get("fields", [])]
        methods = [MethodData.from_dict(m) for m in data.get("methods", [])]
        event_fields = [EventFieldData.from_dict(e) for e in data.get("event_fields", [])]
        return cls(
            name=data["name"],
            qualified_name=data["qualified_name"],
            full_qualified_name=data["full_qualified_name"],
            namespace=data["namespace"],
            fields=fields,
            methods=methods,
            event_fields=event_fields,
            is_factory_base=data.get("is_factory_base", False),
            is_event=data.get("is_event", False),
            is_abstract=data.get("is_abstract", False),
            parent_class=data.get("parent_class"),
            source_file=data.get("source_file", ""),
            line=data.get("line", 0),
            marker_line=data.get("marker_line", 0),
            element_name=data.get("element_name"),
            register_self=data.get("register_self", False),
            icon=data.get("icon", ""),
            purpose=data.get("purpose", "common"),
            category=data.get("category", ""),
        )


@dataclass
class DerivedClassData:
    """Information about a derived class for factory generation."""
    name: str           # Short class name (e.g., "ConsoleSink")
    short_name: str     # Name for enum value (e.g., "Console" if strip suffix)
    full_name: str      # Full qualified name (e.g., "BECore::ConsoleSink")
    source_file: str    # Source file where this class is defined
    include_path: str = ""  # Include path for the header
    
    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {
            "name": self.name,
            "short_name": self.short_name,
            "full_name": self.full_name,
            "source_file": self.source_file,
            "include_path": self.include_path,
        }
    
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'DerivedClassData':
        """Create from dictionary."""
        return cls(
            name=data["name"],
            short_name=data["short_name"],
            full_name=data["full_name"],
            source_file=data["source_file"],
            include_path=data.get("include_path", ""),
        )


@dataclass
class FactoryBaseData:
    """Information about a factory base class marked with BE_CLASS(Name, FACTORY_BASE)."""
    name: str                                   # Base class name (e.g., "ILogSink")
    qualified_name: str                         # For use inside namespace
    full_qualified_name: str                    # Full qualified name
    namespace: str                              # Namespace (e.g., "BECore")
    enum_type_name: str = ""                    # Generated enum name (e.g., "LogSinkType")
    factory_name: str = ""                      # Generated factory name (e.g., "LogSinkFactory")
    derived: List[DerivedClassData] = field(default_factory=list)  # List of derived classes
    container_name: str = ""                    # XML container element name (e.g., "sinks")
    element_name: str = ""                      # XML element name (e.g., "sink")
    include_path: str = ""                      # Include path for the base class header
    
    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {
            "name": self.name,
            "qualified_name": self.qualified_name,
            "full_qualified_name": self.full_qualified_name,
            "namespace": self.namespace,
            "enum_type_name": self.enum_type_name,
            "factory_name": self.factory_name,
            "derived": [d.to_dict() for d in self.derived],
            "container_name": self.container_name,
            "element_name": self.element_name,
        }
    
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'FactoryBaseData':
        """Create from dictionary."""
        derived = [DerivedClassData.from_dict(d) for d in data.get("derived", [])]
        return cls(
            name=data["name"],
            qualified_name=data["qualified_name"],
            full_qualified_name=data["full_qualified_name"],
            namespace=data["namespace"],
            enum_type_name=data.get("enum_type_name", ""),
            factory_name=data.get("factory_name", ""),
            derived=derived,
            container_name=data.get("container_name", ""),
            element_name=data.get("element_name", ""),
        )


@dataclass
class ParseWarning:
    """A reflection marker the parser saw but could not turn into metadata."""
    line: int
    kind: str  # "class", "field", "method" or "event"
    message: str

    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {"line": self.line, "kind": self.kind, "message": self.message}

    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'ParseWarning':
        """Create from dictionary."""
        return cls(
            line=data.get("line", 0),
            kind=data.get("kind", ""),
            message=data.get("message", ""),
        )


@dataclass
class EditorCommandData:
    """A `BE_EDITOR_COMMAND(Name, "id", CATEGORY = X);` marker. `error` is set when the marker cannot be used:
    the run stops on it, so a command without a category never reaches the build."""
    name: str
    id: str
    category: str
    line: int
    error: str = ""

    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {"name": self.name, "id": self.id, "category": self.category, "line": self.line, "error": self.error}

    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'EditorCommandData':
        """Create from dictionary."""
        return cls(
            name=data.get("name", ""),
            id=data.get("id", ""),
            category=data.get("category", ""),
            line=data.get("line", 0),
            error=data.get("error", ""),
        )


@dataclass
class FileMetadata:
    """Metadata for a single source file."""
    path: str
    content_hash: str  # SHA-256 hash of file contents
    last_scanned: str  # ISO timestamp
    classes: List[ClassData] = field(default_factory=list)
    enums: List[EnumData] = field(default_factory=list)
    warnings: List[ParseWarning] = field(default_factory=list)
    commands: List[EditorCommandData] = field(default_factory=list)
    
    def to_dict(self) -> Dict[str, Any]:
        """Convert to dictionary for JSON serialization."""
        return {
            "path": self.path,
            "content_hash": self.content_hash,
            "last_scanned": self.last_scanned,
            "classes": [c.to_dict() for c in self.classes],
            "enums": [e.to_dict() for e in self.enums],
            "warnings": [w.to_dict() for w in self.warnings],
            "commands": [c.to_dict() for c in self.commands],
        }
    
    @classmethod
    def from_dict(cls, data: Dict[str, Any]) -> 'FileMetadata':
        """Create from dictionary."""
        classes = [ClassData.from_dict(c) for c in data.get("classes", [])]
        enums = [EnumData.from_dict(e) for e in data.get("enums", [])]
        warnings = [ParseWarning.from_dict(w) for w in data.get("warnings", [])]
        commands = [EditorCommandData.from_dict(c) for c in data.get("commands", [])]
        return cls(
            path=data["path"],
            content_hash=data["content_hash"],
            last_scanned=data["last_scanned"],
            classes=classes,
            enums=enums,
            warnings=warnings,
            commands=commands,
        )
