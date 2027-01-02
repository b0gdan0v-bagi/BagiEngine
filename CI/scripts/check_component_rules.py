#!/usr/bin/env python3
"""Holds that every engine component says how the inspector and the state dump see it (`src/Modules/BECore/Scene/CLAUDE.md`, "Adding a component") and
whether what a script calls of it edits the tree.

A component is a class whose base chain reaches `IComponent` in the headers of `src/Modules/` (the parser of `check_component_api.py`). A method is
declared "below IComponent" when the class or a base of it, `IComponent` aside, declares it. The rules, by id:

- `inspector`: a class declares `OnPropertyWritten` and does not declare `WantsInspectorWrites` below `IComponent`: the inspector writes fields past
  the setters, so what was made from a field goes stale. Declare it, or add the class to `HEARS_NO_INSPECTOR` with why nothing goes stale.
- `run-state`: a concrete component does not declare `SaveRunState` below `IComponent`: a state dump takes its reflected fields alone. Declare it, or
  add the class to `NO_RUN_STATE` with why nothing is lost, or what is.
- `method`: a `BE_FUNCTION` method of a component has no row in `METHODS`: say whether it makes or removes nodes, in the call or at a later update.
- `action`: a method that edits the tree is not called (`:Name(`) by the script actions of `tests/BECore/ScriptHookActionTest.cpp`, which runs each of
  them from every hook of a script. Add it to `kActions` there.
- `row`: a row of a table names no component or method, or one that no longer needs it.

    python3 CI/scripts/check_component_rules.py --root .

Exit code 0 when clean, 1 with findings, 2 on a header it cannot read or understand. Standard library only.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from check_component_api import (EXIT_ERROR, EXIT_FINDINGS, EXIT_OK, FUNCTION, ROOT_COMPONENT, HeaderError, Source,  # noqa: E402
                                 component_names, declarations, headers, parameter_list, strip_decorations)

ACTIONS_TEST = "tests/BECore/ScriptHookActionTest.cpp"
EDITS = "edits the tree"
NO_EDIT = "edits no tree"

# Every BE_FUNCTION method of a component: whether it makes or removes nodes, in the call or at a later update
METHODS = {
    "AnimationPlayerComponent::CrossFade": NO_EDIT,
    "AnimationPlayerComponent::FadeLayer": NO_EDIT,
    "AnimationPlayerComponent::GetLayerWeight": NO_EDIT,
    "AnimationPlayerComponent::GetTime": NO_EDIT,
    "AnimationPlayerComponent::IsPlaying": NO_EDIT,
    "AnimationPlayerComponent::Play": NO_EDIT,
    "AnimationPlayerComponent::PlayLayer": NO_EDIT,
    "AnimationPlayerComponent::Seek": NO_EDIT,
    "AnimationPlayerComponent::SetLayerWeight": NO_EDIT,
    "AnimationPlayerComponent::SetSpeed": NO_EDIT,
    "AnimationPlayerComponent::Stop": NO_EDIT,
    "AnimationPlayerComponent::StopLayer": NO_EDIT,
    "AnimatorComponent::GetTime": NO_EDIT,
    "AnimatorComponent::IsFinished": NO_EDIT,
    "AnimatorComponent::SetLayerWeight": NO_EDIT,
    "AnimatorComponent::SetTime": NO_EDIT,
    "AnimatorComponent::Stop": NO_EDIT,
    "AudioSourceComponent::IsPlaying": NO_EDIT,
    "AudioSourceComponent::Play": NO_EDIT,
    "AudioSourceComponent::Stop": NO_EDIT,
    "Camera3DComponent::CutHistory": NO_EDIT,
    "CharacterControllerComponent::GetGroundNode": NO_EDIT,
    "CharacterControllerComponent::GetGroundNormal": NO_EDIT,
    "CharacterControllerComponent::GetGroundState": NO_EDIT,
    "CharacterControllerComponent::GetVelocity": NO_EDIT,
    "CharacterControllerComponent::GetWalkState": NO_EDIT,
    "CharacterControllerComponent::Jump": NO_EDIT,
    "CharacterControllerComponent::StopWalk": NO_EDIT,
    "CharacterControllerComponent::WalkTo": NO_EDIT,
    "IComponent::IsEnabled": NO_EDIT,
    "IComponent::SetEnabled": EDITS,
    "ItemBoardComponent::FindItemNode": NO_EDIT,
    "ItemBoardComponent::FinishMoves": EDITS,
    "ItemBoardComponent::SetDurationScale": NO_EDIT,
    "ItemBoardComponent::SetItemState": NO_EDIT,
    "ItemBoardComponent::SetMotionHeld": NO_EDIT,
    "ItemBoardComponent::Show": EDITS,
    "OriginShiftComponent::GetOrigin": NO_EDIT,
    "OriginShiftComponent::ToPlace": NO_EDIT,
    "OriginShiftComponent::ToScene": NO_EDIT,
    "ParticleEmitter3DComponent::Burst": NO_EDIT,
    "ParticleEmitterBaseComponent::Clear": NO_EDIT,
    "ParticleEmitterBaseComponent::IsEmitting": NO_EDIT,
    "ParticleEmitterBaseComponent::Play": NO_EDIT,
    "ParticleEmitterBaseComponent::Stop": NO_EDIT,
    "ParticleEmitterComponent::Burst": NO_EDIT,
    "ParticleEmitterComponent::BurstAtCenter": NO_EDIT,
    "RigidBodyComponent::AddForce": NO_EDIT,
    "RigidBodyComponent::AddImpulse": NO_EDIT,
    "RigidBodyComponent::AddTorque": NO_EDIT,
    "RigidBodyComponent::GetAngularVelocity": NO_EDIT,
    "RigidBodyComponent::GetLinearVelocity": NO_EDIT,
    "RigidBodyComponent::IsAwake": NO_EDIT,
    "RigidBodyComponent::SetAngularVelocity": NO_EDIT,
    "RigidBodyComponent::SetLinearVelocity": NO_EDIT,
    "RopeComponent::SetPin": NO_EDIT,
    "SkeletonComponent::GetTime": NO_EDIT,
    "SkeletonComponent::IsFinished": NO_EDIT,
    "SkeletonComponent::SetLayerWeight": NO_EDIT,
    "SkeletonComponent::SetTime": NO_EDIT,
    "SkeletonComponent::Stop": NO_EDIT,
    "TelemetryConsentComponent::AskForFeedback": NO_EDIT,
    "TelemetryFeedbackComponent::IsOpen": NO_EDIT,
    "TerrainComponent::GetHeightAt": NO_EDIT,
    "TerrainComponent::GetNormalAt": NO_EDIT,
    "TransformComponent::GetRotationDegrees": NO_EDIT,
    "TransformComponent::SetRotationDegrees": NO_EDIT,
    "UICanvasComponent::ClearRegions": NO_EDIT,
    "UICanvasComponent::RemoveRegion": NO_EDIT,
    "UICanvasComponent::SetRegion": NO_EDIT,
    "WorldStreamingComponent::AddPathPoint": NO_EDIT,
    "WorldStreamingComponent::AddPiece": EDITS,
    "WorldStreamingComponent::ClearPath": NO_EDIT,
    "WorldStreamingComponent::ClearPieces": EDITS,
    "WorldStreamingComponent::GetLoadedCount": NO_EDIT,
    "WorldStreamingComponent::GetPendingCount": NO_EDIT,
    "WorldStreamingComponent::IsSettled": NO_EDIT,
    "WorldStreamingComponent::LoadNow": EDITS,
}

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
    "SheetLinkComponent": DERIVED,
    "SortingGroupComponent": FIELDS,
    "SphereColliderComponent": FIELDS,
    "SpotLightComponent": DERIVED,
    "SpriteRendererComponent": "a texture given by SetTexture() is in no field, so it is not held",
    "StackZoneComponent": FIELDS,
    "TelemetryConsentComponent": "which question the panel shows is not held",
    "TelemetryFeedbackComponent": "a form half filled in is not held",
    "TerrainColliderComponent": FIELDS,
    "TerrainComponent": "the samples are read from the height map again: heights given by SetHeights() are not held",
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


def exposed_methods(root: Path) -> dict:
    """`Class::Method` -> (header, line) of every BE_FUNCTION method a component class declares, IComponent too."""
    sources = [Source(path, rel) for path, rel in headers(root)]
    names = component_names(sources) | {ROOT_COMPONENT}
    found = {}
    for source in sources:
        for cls in source.classes:
            if cls.nested or cls.name not in names:
                continue
            for start, end, _ in declarations(source, cls):
                code = source.text[start:end]
                located = parameter_list(strip_decorations(code)) if FUNCTION.search(code) else None
                if located and (name := re.search(r"[A-Za-z_]\w*$", located[2].rstrip())):
                    found.setdefault(f"{cls.name}::{name.group()}", (source.rel, source.line(start)))
    return found


def check_methods(root: Path, rows: dict[str, str]) -> list[str]:
    methods = exposed_methods(root)
    test = root / ACTIONS_TEST
    actions = test.read_text(encoding="utf-8") if test.is_file() else ""
    problems: list[str] = []
    for method, (rel, line) in sorted(methods.items()):
        if method not in rows:
            problems.append(f'{rel}:{line}: [method] {method} has no row: say in METHODS of check_component_rules.py "{EDITS}" or "{NO_EDIT}"')
        elif rows[method] == EDITS and not re.search(rf"(?<!:):{method.split('::')[1]}\(", actions):
            problems.append(f"{rel}:{line}: [action] {method} edits the tree and no action of {ACTIONS_TEST} calls it: add it to kActions")
    for method, says in sorted(rows.items()):
        if method not in methods:
            problems.append(f"CI/scripts/check_component_rules.py: [row] METHODS: {method} is no BE_FUNCTION method of a component: remove the row")
        elif says not in (EDITS, NO_EDIT):
            problems.append(f'CI/scripts/check_component_rules.py: [row] METHODS: {method} says neither "{EDITS}" nor "{NO_EDIT}"')
    return problems


def check(root: Path, hears_no_inspector: dict[str, str], no_run_state: dict[str, str], methods: dict[str, str]) -> list[str]:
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
    return problems + check_methods(root, methods)


def main(argv: list[str], hears_no_inspector: dict[str, str] = HEARS_NO_INSPECTOR, no_run_state: dict[str, str] = NO_RUN_STATE,
         methods: dict[str, str] = METHODS) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".", type=Path, help="the repository root")
    try:
        args = parser.parse_args(argv)
    except SystemExit as error:
        return EXIT_ERROR if error.code else EXIT_OK
    try:
        problems = check(args.root.resolve(), hears_no_inspector, no_run_state, methods)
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
