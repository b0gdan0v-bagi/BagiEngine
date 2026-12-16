"""
Code Generator Module

Generates reflection code using Jinja2 templates.
Produces .gen.hpp files compatible with the existing reflection system.
"""

import os
import re
from pathlib import Path
from typing import List, Optional, Set

from jinja2 import Environment, FileSystemLoader

from .models import ClassData, EditorCommandData, EnumData, FactoryBaseData, DerivedClassData, FieldAttrs


# Default templates directory (relative to this file)
DEFAULT_TEMPLATES_DIR = Path(__file__).parent.parent / "templates"

# Pattern to extract inner type from IntrusivePtr<T>, or from the long names IntrusivePtrAtomic<T> and
# IntrusivePtrNonAtomic<T> that a game may still spell. The word boundary keeps MyIntrusivePtr<T> out.
_INTRUSIVE_PTR_PATTERN = re.compile(
    r'\bIntrusivePtr(?:Atomic|NonAtomic)?<\s*([^<>]+?)\s*>'
)


def extract_intrusive_inner_type(type_name: str) -> Optional[str]:
    """Extract the inner type T from IntrusivePtr<T>, IntrusivePtrAtomic<T> or IntrusivePtrNonAtomic<T>.

    Returns the inner type name (possibly namespace-qualified), or None.

    Examples:
        'eastl::vector<IntrusivePtr<ILogSink>>' -> 'ILogSink'
        'IntrusivePtrNonAtomic<Tests::ITest>'   -> 'Tests::ITest'
    """
    m = _INTRUSIVE_PTR_PATTERN.search(type_name)
    return m.group(1) if m else None



def format_field_attributes(attrs: FieldAttrs) -> str:
    """The C++ initializer of a FieldAttributes for one field, or '' when the field has no attributes.

    Designated initializers in the declaration order of FieldAttributes (Reflection/FieldAttributes.h). A double is written with
    repr(), the shortest text that reads back as the same value. The tooltip is the body of the literal as the source had it
    (escapes included), so it goes between quotes unchanged.
    """
    if attrs.is_empty():
        return ''
    parts = []
    if attrs.has_range:
        parts.append(f'.hasRange = true, .rangeMin = {attrs.range_min!r}, .rangeMax = {attrs.range_max!r}')
    if attrs.step:
        parts.append(f'.step = {attrs.step!r}')
    if attrs.tooltip:
        parts.append(f'.tooltip = ::BECore::StringView{{"{attrs.tooltip}"}}')
    for flag, member in (('readonly', 'readOnly'), ('hidden', 'hidden'), ('required', 'required')):
        if getattr(attrs, flag):
            parts.append(f'.{member} = true')
    if attrs.asset:
        parts.append(f'.asset = ::BECore::AssetKind::{attrs.asset}')
    if attrs.drawer:
        parts.append(f'.drawer = ::BECore::StringView{{"{attrs.drawer}"}}')
    return '::BECore::FieldAttributes{ ' + ', '.join(parts) + ' }'


def json_write_fields(fields) -> List[dict]:
    """The fields the generated WriteJson writes: in the sorted order of their serialized names, one per name.

    The serialized name is the field name without its leading underscore. The generated writer sorts the keys by serialized name and, for two fields of one serialized name,
    keeps the later declared one.
    """
    by_key = {}
    for f in fields:
        by_key[f.name[1:] if f.name.startswith('_') else f.name] = f.name
    return [{'key': key, 'name': by_key[key]} for key in sorted(by_key)]


def find_factory_ancestor(parent_class: Optional[str], classes_by_name: dict, factory_base_names: set) -> str:
    """Walk up the chain of parents and return the short name of the first factory base, or ''.

    A class registers in the factory of the nearest factory base above it, however many classes sit in between
    (UISegmented : UIStack : UIElement registers in AbstractFactory<UIElement>).
    """
    seen: set = set()
    current = parent_class
    while current and current not in seen:
        seen.add(current)
        short = current.split('::')[-1]
        if short in factory_base_names:
            return short
        parent = classes_by_name.get(current) or classes_by_name.get(short)
        current = parent.parent_class if parent else None
    return ''


def compute_element_name(base_name: str, first_derived_name: str) -> str:
    """Derive XML element name from the common suffix between base and first derived class.

    Examples:
        ILogSink + ConsoleSink -> suffix 'Sink' -> 'sink'
        IAssertHandler + DebugBreakHandler -> suffix 'Handler' -> 'handler'
        IWidget + ClearScreenWidget -> suffix 'Widget' -> 'widget'
    """
    short = compute_short_name(first_derived_name, base_name)
    suffix = first_derived_name[len(short):]
    return suffix.lower() if suffix else base_name.lstrip('I').lower()


def compute_short_name(class_name: str, base_name: str) -> str:
    """
    Compute a short name for enum value based on class name and base class.
    
    Strips common suffix between class name and base name.
    
    Examples:
        ConsoleSink + ILogSink -> Console (common suffix: "Sink")
        FileSink + ILogSink -> File (common suffix: "Sink")
        MyWidget + IWidget -> My (common suffix: "Widget")
        ClearScreenWidget + IWidget -> ClearScreen (common suffix: "Widget")
    """
    short_name = class_name
    
    # Strip 'I' prefix from base class name if present
    base_suffix = base_name
    if base_suffix.startswith('I') and len(base_suffix) > 1:
        base_suffix = base_suffix[1:]  # ILogSink -> LogSink
    
    # Find the common suffix between class_name and base_suffix
    common_suffix = ""
    for i in range(1, min(len(class_name), len(base_suffix)) + 1):
        if class_name[-i:] == base_suffix[-i:]:
            common_suffix = class_name[-i:]
        else:
            break
    
    # Strip the common suffix from the class name
    if common_suffix and len(common_suffix) < len(class_name):
        short_name = class_name[:-len(common_suffix)]
    
    # If result is empty, use original
    if not short_name:
        short_name = class_name
    
    return short_name


def compute_enum_type_name(base_name: str) -> str:
    """
    Compute enum type name from base class name.
    
    Strips 'I' prefix if present and adds 'Type' suffix.
    
    Examples:
        ILogSink -> LogSinkType
        IWidget -> WidgetType
    """
    name = base_name
    if name.startswith('I') and len(name) > 1:
        name = name[1:]
    return f"{name}Type"


def compute_factory_name(base_name: str) -> str:
    """
    Compute factory class name from base class name.
    
    Strips 'I' prefix if present and adds 'Factory' suffix.
    
    Examples:
        ILogSink -> LogSinkFactory
        IWidget -> WidgetFactory
    """
    name = base_name
    if name.startswith('I') and len(name) > 1:
        name = name[1:]
    return f"{name}Factory"


def compute_include_path(source_file: str, include_dirs: List[str]) -> str:
    """
    Compute the relative include path for a source file.
    
    Tries to compute path relative to one of the include directories.
    Falls back to filename only if no include_dir matches.
    
    Examples:
        source: D:/Project/src/Widgets/ClearScreenWidget.h
        include_dirs: ["D:/Project/src"]
        -> Widgets/ClearScreenWidget.h
        
        source: D:/Project/src/Modules/BECore/Logger/ConsoleSink.h  
        include_dirs: ["D:/Project/src"]
        -> Modules/BECore/Logger/ConsoleSink.h
    """
    source_path = Path(source_file).resolve()
    
    # Try to make path relative to one of the include directories
    for inc_dir in include_dirs:
        inc_path = Path(inc_dir).resolve()
        try:
            rel_path = source_path.relative_to(inc_path)
            # Convert to forward slashes for cross-platform include paths
            return str(rel_path).replace('\\', '/')
        except ValueError:
            # source_path is not relative to this include directory
            continue
    
    # Fallback: use just the filename (less ideal but better than absolute path)
    return source_path.name



class CodeGenerator:
    """
    Generates reflection code from parsed metadata.
    
    Uses Jinja2 templates to produce .gen.hpp files that are
    compatible with the existing BagiEngine reflection system.
    """
    
    def __init__(self, template_dir: Path = None, output_dir: Path = None):
        """
        Initialize code generator.
        
        Args:
            template_dir: Directory containing Jinja2 templates
            output_dir: Directory for generated files
        """
        self.template_dir = template_dir or DEFAULT_TEMPLATES_DIR
        self.output_dir = output_dir or Path("Generated")
        
        # Setup Jinja2 environment
        self.env = Environment(
            loader=FileSystemLoader(str(self.template_dir)),
            trim_blocks=True,
            lstrip_blocks=True
        )
    
    def generate_reflection(
        self,
        classes: List[ClassData],
        enums: List[EnumData],
        source_file: Path,
        include_dirs: List[str] = None,
        all_classes: List[ClassData] = None,
        factory_bases: List[FactoryBaseData] = None,
        commands: List[EditorCommandData] = None,
    ) -> Optional[Path]:
        """
        Generate reflection code for classes, enums and editor commands.

        Args:
            classes: List of reflected classes
            enums: List of reflected enums
            source_file: Path to the source file
            include_dirs: Include directories for computing include path
            all_classes: All known classes (for parent lookup)
            factory_bases: All known factory bases (for inlining FactoryTraits)
            commands: BE_EDITOR_COMMAND markers of the file (a marker with an error is left out)

        Returns:
            Path to generated file, or None if nothing to generate
        """
        commands_data = [{'id': c.id, 'category': c.category} for c in (commands or []) if not c.error]
        if not classes and not enums and not commands_data:
            return None

        # Ensure output directory exists
        self.output_dir.mkdir(parents=True, exist_ok=True)

        # Load template
        template = self.env.get_template('reflection.gen.hpp.j2')

        # Compute include path for the original header
        include_path = compute_include_path(str(source_file), include_dirs or [])

        # Build map of all known classes for parent class lookup
        all_classes_map = {c.name: c for c in (all_classes or [])}

        # Build map: short factory-base name -> FactoryBaseData
        # e.g. 'ILogSink' -> FactoryBaseData(...)
        factory_base_map: dict[str, FactoryBaseData] = {
            fb.name.split('::')[-1]: fb
            for fb in (factory_bases or [])
        }

        # Also build FQN map for self-registration block in templates
        factory_base_fqn_map: dict[str, str] = {
            name: fb.full_qualified_name
            for name, fb in factory_base_map.items()
        }

        # Prepare class data for template (convert dataclasses to dicts)
        classes_data = []
        for cls in classes:
            # Resolve parent class metadata for base class Deserialize() call generation
            parent_cls = all_classes_map.get(cls.parent_class) if cls.parent_class else None
            parent_has_be_class = parent_cls is not None and not parent_cls.is_event
            parent_full_qualified_name = parent_cls.full_qualified_name if parent_cls else None

            # Resolve factory base FQN for self-registration block
            factory_base_fqn = ""
            if cls.parent_class and not cls.is_event and not cls.is_factory_base and not cls.is_abstract:
                ancestor = find_factory_ancestor(cls.parent_class, all_classes_map, set(factory_base_map))
                factory_base_fqn = factory_base_fqn_map.get(ancestor, "")
            elif cls.is_factory_base and not cls.is_event:
                short = cls.name.split('::')[-1]
                fb = factory_base_map.get(short)
                # A base without derived classes registers itself, unless it cannot be instantiated.
                # REGISTER_SELF makes a concrete base register itself next to its derived classes.
                alone = fb is not None and len(fb.derived) == 1 and fb.derived[0].name == cls.name
                if fb and (alone or cls.register_self) and not cls.is_abstract:
                    factory_base_fqn = cls.full_qualified_name

            cls_dict = {
                'name': cls.name,
                'qualified_name': cls.qualified_name,
                'full_qualified_name': cls.full_qualified_name,
                'namespace': cls.namespace,
                'fields': [
                    {
                        'name': f.name,
                        'type_name': f.type_name,
                        'is_primitive': f.is_primitive,
                        'is_enum': f.is_enum,
                        'attributes_init': format_field_attributes(f.attributes),
                    }
                    for f in cls.fields
                ],
                'json_fields': json_write_fields(cls.fields),
                'methods': [
                    {
                        'name': m.name,
                        'return_type': m.return_type,
                        'params': [{'name': p.name, 'type_name': p.type_name} for p in m.params],
                        'is_const': m.is_const,
                        'is_virtual': m.is_virtual,
                        'is_override': m.is_override,
                    }
                    for m in cls.methods
                ],
                'event_fields': [
                    {'name': e.name, 'event_name': e.name[1:] if e.name.startswith('_') else e.name}
                    for e in cls.event_fields
                ],
                'is_factory_base': cls.is_factory_base,
                'is_event': cls.is_event,
                'icon': cls.icon,
                'purpose': cls.purpose.capitalize(),
                'category': cls.category,
                'parent_class': cls.parent_class,
                'parent_has_be_class': parent_has_be_class,
                'parent_full_qualified_name': parent_full_qualified_name,
                'factory_base_fqn': factory_base_fqn,
            }
            classes_data.append(cls_dict)

        # Collect factory deps data for inlining FactoryTraits into this gen file.
        # One entry per unique factory base referenced by IntrusivePtr fields, except the ones marked no_factory.
        seen_factory_deps: Set[str] = set()
        factory_deps_data: List[dict] = []
        for cls in classes:
            for f in cls.fields:
                inner = None if f.attributes.no_factory else extract_intrusive_inner_type(f.type_name)
                if inner:
                    short = inner.split('::')[-1]
                    if short in factory_base_map and short not in seen_factory_deps:
                        seen_factory_deps.add(short)
                        fb = factory_base_map[short]
                        factory_deps_data.append({
                            'name': fb.name,
                            'full_qualified_name': fb.full_qualified_name,
                            'enum_type_name': fb.enum_type_name,
                            'element_name': fb.element_name,
                            'include_path': fb.include_path,
                            'derived': [{'short_name': d.short_name} for d in fb.derived],
                        })

        # Prepare enum data
        enums_data = []
        for enum in enums:
            enum_dict = {
                'name': enum.name,
                'qualified_name': enum.qualified_name,
                'namespace': enum.namespace,
                'underlying_type': enum.underlying_type,
                'values': [{'name': v.name} for v in enum.values],
            }
            enums_data.append(enum_dict)

        # Render template
        output = template.render(
            input_filename=source_file.name,
            include_path=include_path,
            classes=classes_data,
            enums=enums_data,
            factory_deps=factory_deps_data,
            editor_commands=commands_data,
            factory_bases=[],  # Factory bases are no longer generated separately
        )

        # Write output file
        output_filename = source_file.stem + ".gen.hpp"
        output_path = self.output_dir / output_filename

        with open(output_path, 'w', encoding='utf-8') as f:
            f.write(output)

        return output_path
    
    def build_factory_bases(
        self,
        all_classes: List[ClassData],
        include_dirs: List[str] = None
    ) -> List[FactoryBaseData]:
        """
        Build factory base data by matching derived classes to base classes.
        
        Args:
            all_classes: All parsed classes from cache
            include_dirs: Include directories for computing include paths
            
        Returns:
            List of FactoryBaseData with derived classes populated
        """
        if include_dirs is None:
            include_dirs = []
        
        factory_bases: List[FactoryBaseData] = []
        
        # Find all factory base classes
        base_classes = [cls for cls in all_classes if cls.is_factory_base]
        classes_by_name = {c.name: c for c in all_classes}
        factory_base_names = {c.name.split('::')[-1] for c in base_classes}
        
        for base_cls in base_classes:
            factory_base = FactoryBaseData(
                name=base_cls.name,
                qualified_name=base_cls.qualified_name,
                full_qualified_name=base_cls.full_qualified_name,
                namespace=base_cls.namespace,
                enum_type_name=compute_enum_type_name(base_cls.name),
                factory_name=compute_factory_name(base_cls.name),
                include_path=compute_include_path(base_cls.source_file, include_dirs)
            )
            
            # Find all derived classes, direct or through other classes
            for cls in all_classes:
                if find_factory_ancestor(cls.parent_class, classes_by_name, factory_base_names) == base_cls.name.split('::')[-1]:
                    short_name = compute_short_name(cls.name, base_cls.name)
                    include_path = compute_include_path(cls.source_file, include_dirs)
                    
                    derived = DerivedClassData(
                        name=cls.name,
                        short_name=short_name,
                        full_name=cls.full_qualified_name,
                        source_file=cls.source_file,
                        include_path=include_path
                    )
                    factory_base.derived.append(derived)
            
            if factory_base.derived:
                # An explicit ELEMENT=name in BE_CLASS wins over the name derived from the class names
                element = base_cls.element_name or compute_element_name(base_cls.name, factory_base.derived[0].name)
            else:
                element = base_cls.element_name or base_cls.name.lstrip('I').lower()
                short_name = base_cls.name
                include_path = compute_include_path(base_cls.source_file, include_dirs)
                factory_base.derived.append(DerivedClassData(
                    name=base_cls.name,
                    short_name=short_name,
                    full_name=base_cls.full_qualified_name,
                    source_file=base_cls.source_file,
                    include_path=include_path,
                ))

            factory_base.element_name = element
            factory_base.container_name = element + "s"
            factory_bases.append(factory_base)
        
        return factory_bases
    
    def should_regenerate(self, source_path: Path, output_path: Path) -> bool:
        """
        Check if generated file needs to be regenerated.
        
        Args:
            source_path: Path to source file
            output_path: Path to generated file
            
        Returns:
            True if regeneration is needed
        """
        if not output_path.exists():
            return True
        
        try:
            source_mtime = source_path.stat().st_mtime
            output_mtime = output_path.stat().st_mtime
            return source_mtime > output_mtime
        except OSError:
            return True
