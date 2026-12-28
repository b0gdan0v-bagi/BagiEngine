#!/usr/bin/env python3
"""Holds that every engine component says how the inspector and the state dump see it (`src/Modules/BECore/Scene/CLAUDE.md`, "Adding a component").

A component is a class whose base chain reaches `IComponent` in the headers of `src/Modules/` (the parser of `check_component_api.py`). A method is
declared "below IComponent" when the class or a base of it, `IComponent` aside, declares it. The rules, by id:

- `inspector`: a class declares `OnPropertyWritten` and does not declare `WantsInspectorWrites` below `IComponent`: the inspector writes fields past
  the setters, so what was made from a field goes stale. Declare it, or add the class to `HEARS_NO_INSPECTOR` with why nothing goes stale.
- `run-state`: a concrete component does not declare `SaveRunState` below `IComponent`: a state dump takes its reflected fields alone. Declare it, or
  add the class to `NO_RUN_STATE` with why nothing is lost, or what is.
- `row`: a row of a table names no component, or one that no longer needs it.

    python3 CI/scripts/check_component_rules.py --root .

Exit code 0 when clean, 1 with findings, 2 on a header it cannot read or understand. Standard library only.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from check_component_api import (EXIT_ERROR, EXIT_FINDINGS, EXIT_OK, ROOT_COMPONENT, HeaderError, Source, component_names,  # noqa: E402
                                 declarations, headers)

# Why a write of the inspector leaves nothing stale
HEARS_NO_INSPECTOR = {
    "AudioSourceComponent": "Play() compares the clip with the one it loaded and loads again",
    "BoneAttachmentComponent": "the system reads the fields each update; the handler only asks for a frame, which the inspector's own edit brings",
    "ClickableComponent": "the handler only adds the action to the library, which the inspector's action combo offers its names from",
}

FIELDS = "no state outside its fields"
DERIVED = "what it holds outside its fields is made again from them"
POINTER = "the hover and the press of a pointer, which a load does not hold"

# Why a state dump loses nothing with the reflected fields alone, or what it does lose
NO_RUN_STATE = {
    "AudioSourceComponent": "a sound that plays is not resumed",
    "BoneAttachmentComponent": DERIVED,
    "BoxColliderComponent": FIELDS,
    "Camera2DComponent": DERIVED,
    "Camera3DComponent": DERIVED,
    "CapsuleColliderComponent": FIELDS,
    "Chain2DColliderComponent": FIELDS,
    "Clickable3DComponent": POINTER,
    "ClickableComponent": POINTER,
    "ClipRectComponent": FIELDS,
    "ConvexHullColliderComponent": FIELDS,
    "DecalComponent": DERIVED,
    "DirectionalLightComponent": DERIVED,
    "DistanceJointComponent": FIELDS,
    "EnvironmentComponent": DERIVED,
    "GridZoneComponent": FIELDS,
    "ItemBoardComponent": "it shows the BoardView the app publishes, which the app's own state holds",
    "ItemFaceComponent": "the board's view sets the face again",
    "ItemGesturesComponent": POINTER,
    "ItemStatesComponent": FIELDS,
    "MeshColliderComponent": FIELDS,
    "MeshRendererComponent": DERIVED,
    "ModelRendererComponent": "the model is loaded from its fields again, and the pose is the animator's, which has a run state",
    "ModelScatterComponent": DERIVED,
    "OriginShiftComponent": FIELDS,
    "ParticleEmitter3DComponent": "particles in the air are not held: the emitter starts again",
    "ParticleEmitterComponent": "particles in the air are not held: the emitter starts again",
    "PhysicsWorld2DComponent": "the world is built again from the components, and each body has its velocities in its own run state",
    "PhysicsWorld3DComponent": "the world is built again from the components, and each body has its velocities in its own run state",
    "PointLightComponent": DERIVED,
    "PointerTarget3DComponent": POINTER,
    "PointerTargetComponent": POINTER,
    "Polygon2DColliderComponent": FIELDS,
    "PrismaticJointComponent": FIELDS,
    "QuadRendererComponent": FIELDS,
    "RectComponent": FIELDS,
    "RenderProbeComponent": DERIVED,
    "RevoluteJointComponent": FIELDS,
    "RingZoneComponent": FIELDS,
    "RmlUiDocumentComponent": "the document is read from its file again: what code changed in it is not held",
    "RopeComponent": "the rope is built again between its ends: the swing it had is not held",
    "RowZoneComponent": FIELDS,
    "SortingGroupComponent": FIELDS,
    "SphereColliderComponent": FIELDS,
    "SpotLightComponent": DERIVED,
    "SpriteRendererComponent": DERIVED,
    "StackZoneComponent": FIELDS,
    "TelemetryConsentComponent": "which question the panel shows is not held",
    "TelemetryFeedbackComponent": "a form half filled in is not held",
    "TerrainColliderComponent": FIELDS,
    "TerrainComponent": "the samples are made again from the height map or the generator its fields name",
    "TextComponent": DERIVED,
    "TransformComponent": DERIVED,
    "TutorialOverlayComponent": "it shows what the tutorial hub asks for, which is no part of a scene",
    "WeldJointComponent": FIELDS,
    "WindComponent": DERIVED,
}

PURE = re.compile(r"\)\s*(?:const\s*)?(?:noexcept\s*)?(?:override\s*)?=\s*0\s*$")


def components(root: Path) -> dict:
    """name -> (header, line, base names, declarations of the class body) of every component but IComponent."""
    sources = [Source(path, rel) for path, rel in headers(root)]
    names = component_names(sources)
    found = {}
    for source in sources:
        for cls in source.classes:
            if cls.nested or cls.name not in names or cls.name == ROOT_COMPONENT:
                continue
            code = [source.text[start:end] for start, end, _ in declarations(source, cls)]
            found[cls.name] = (source.rel, source.line(cls.start), [base for base in cls.bases if base in names], code)
    return found


def declares(classes: dict, name: str, method: str) -> bool:
    """Whether *name* or a base of it below IComponent declares *method*."""
    if name not in classes:
        return False
    _, _, bases, code = classes[name]
    pattern = re.compile(rf"\b{method}\s*\(")
    return any(pattern.search(text) for text in code) or any(declares(classes, base, method) for base in bases)


def check(root: Path, hears_no_inspector: dict[str, str], no_run_state: dict[str, str]) -> list[str]:
    classes = components(root)
    problems: list[str] = []
    needed_inspector: set[str] = set()
    needed_run_state: set[str] = set()
    for name, (rel, line, _, code) in sorted(classes.items()):
        own_handler = any(re.search(r"\bOnPropertyWritten\s*\(", text) for text in code)
        if own_handler and not declares(classes, name, "WantsInspectorWrites"):
            needed_inspector.add(name)
            if name not in hears_no_inspector:
                problems.append(f"{rel}:{line}: [inspector] {name} has OnPropertyWritten and no WantsInspectorWrites: the inspector never tells it")
        abstract = any(PURE.search(text) for text in code)
        if not abstract and not declares(classes, name, "SaveRunState"):
            needed_run_state.add(name)
            if name not in no_run_state:
                problems.append(f"{rel}:{line}: [run-state] {name} has no SaveRunState: say in NO_RUN_STATE why a state dump loses nothing")
    for table, rows, needed in (("HEARS_NO_INSPECTOR", hears_no_inspector, needed_inspector), ("NO_RUN_STATE", no_run_state, needed_run_state)):
        for name, reason in sorted(rows.items()):
            if name not in needed:
                why = "is no component" if name not in classes else "needs no row"
                problems.append(f"CI/scripts/check_component_rules.py: [row] {table}: {name} {why}: remove the row")
            elif not reason.strip():
                problems.append(f"CI/scripts/check_component_rules.py: [row] {table}: {name} has no reason")
    return problems


def main(argv: list[str], hears_no_inspector: dict[str, str] = HEARS_NO_INSPECTOR, no_run_state: dict[str, str] = NO_RUN_STATE) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".", type=Path, help="the repository root")
    try:
        args = parser.parse_args(argv)
    except SystemExit as error:
        return EXIT_ERROR if error.code else EXIT_OK
    try:
        problems = check(args.root.resolve(), hears_no_inspector, no_run_state)
    except HeaderError as error:
        print(error, file=sys.stderr)
        return EXIT_ERROR
    for problem in problems:
        print(problem)
    if problems:
        print(f"{len(problems)} component rule finding(s) to fix")
    return EXIT_FINDINGS if problems else EXIT_OK


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
