# Large 3D worlds: the scene origin follows the camera or the player, so far places stay exact

- Version: 1.40.0
- Entry: render-world-origin
- Date: 2026-12-25
- Bump: minor

## Added
- `OriginShiftComponent`: put it on the node of the camera or the player. When that node gets further than `shiftDistance` (1024 units, horizontally) from zero, the origin of the scene moves under it: transforms, 3D physics, characters, ropes, particles, shadows and wind move together and the picture stays. Without the component nothing changes.
- `Scene::GetOrigin()`, `ToScene()` and `ToPlace()` turn a scene position into a place in the world (in double) and back; the component has the same three for scripts. An app keeps places, not scene positions, in its saves.
- `SceneOriginShiftedEvent`, `IComponent::OnOriginShift()` and `KeepsPlaceOnOriginShift()`, `SceneSystem::BeforeOriginShift()` and `OnOriginShift()`: for code that keeps scene positions of its own.
- `scene_tree` of the control API and a state dump say the origin of a shifted scene.

## Changed
- A scene whose origin was shifted is not saved to its file: the save is refused. It can only happen while the app runs.
