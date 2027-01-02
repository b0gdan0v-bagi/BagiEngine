# A board

You will play the demo's board, then read what it is made of: the zones of a table, a node file for a tile, the list an app publishes, the moves, the looks, the pointer and the wiring between them. At the end you will see what a game of tiles or of chess does to move onto it. Every block below is an excerpt of a real file: the demo's own content and source, or code that the build compiles and a test runs.

You need the build from [Run the demo](run-the-demo.md). The first part is data. The C++ needs only a reader.

## What a board is

Many games are a table with things on it: tiles, cards, pieces, chips. A **board** shows such a table:

- A **zone** is a place on the table with a layout: a hand in a row, a wall in a stack, squares in a grid. It is a node of the scene.
- An **item** is one thing on the table. It is an instance of a node file, made by the board while the app runs.
- A **view** is the list of what is to be seen now: this item in that zone, in that slot, with that face.

The app keeps the rules and publishes a view. The board makes the scene look like it. The app never creates, moves or deletes a node, so a rule and a picture can be changed apart.

## Play the demo's board

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --board
```

You see a face-down wall on the left, a hand at the bottom, the discards of two seats in the middle, a grid of squares with four pieces on the right and a ring of chips under it. Two buttons at the top right step a script and start it over: a tile of the hand is selected and discarded, one is drawn from the wall, the far seat discards, a piece is threatened and captured, the squares are flipped and the ring turns.

The pointer plays too:

- Rest it on a tile of the hand and the tile rises; rest it on a piece and the piece grows a little.
- Click a tile of the hand: it is selected. Click it again to take that back.
- Drag a tile of the hand onto the lower of the two discard mats: it is discarded. Let it go anywhere else and it goes back.
- Drag a piece onto another square: it moves there, and what stood there is gone.

## Zones

A zone is a node below the node of the board, with a zone component. A view names a zone by the name of its node.

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<node name="Hand">
  <components>
    <component type="TransformComponent" x="130" y="595" />
    <component type="RectComponent" width="560" height="70" />
    <component type="RowZoneComponent" align="Center" gapX="8" previewCount="5" previewFace="Gem" />
  </components>
</node>
...
<node name="Squares">
  <components>
    <component type="TransformComponent" x="700" y="130" />
    <component type="RectComponent" width="256" height="256" />
    <component type="GridZoneComponent" columns="4" rows="4" previewCount="16" previewFace="Star" previewPrefab="nodes/DemoPiece" />
  </components>
</node>
```

From `tools/demo/config/SceneConfig.xml`. The transform says where the zone is, the rect how big it is, and the zone component how the slots lie in it. The engine has four layouts:

- `RowZoneComponent`: side by side, aligned to the start, the centre or the end. A row too long for its rect squeezes into it.
- `GridZoneComponent`: `columns` by `rows`, filled row by row. `flipX` and `flipY` mirror it, for the player on the other side.
- `StackZoneComponent`: one on the other, each a step away (`stepX`, `stepY`, `stepZ`).
- `RingZoneComponent`: around the middle of the rect.

`slotWidth` and `slotHeight` give every slot one size, and the item is scaled to it; without them an item keeps its own. `gapX` and `gapY` are the room between neighbours. You may turn and scale the node of a zone: the far seat's discards in the demo are turned upside down that way. The preview fields are for the editor, below.

## The board node

The board is a component on the node above the zones.

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<component type="ItemBoardComponent" prefab="nodes/DemoTile" flightLayer="2">
  <moves>
    <move from="Wall" to="Hand" duration="0.45" arc="60" />
    <move from="Hand" to="Hand" duration="0.25" />
    <move from="Hand" to="DiscardNear" duration="0.4" arc="50" />
```

From `tools/demo/config/SceneConfig.xml`. `prefab` is the node file of an item that names none of its own. The rest is about moves.

## An item is a node file

A tile is an ordinary node file: a root with a transform and a rect, and whatever you like below it. The board places the root. Two children of the demo's tile show the two things to know:

<!-- source: tools/demo/config/nodes/DemoTile.xml -->
```xml
<node name="Shadow" layer="-1">
  <components>
    <component type="TransformComponent" x="4" y="5" />
...
<node name="Face">
  <components>
    <component type="TransformComponent" x="3" y="3" />
    <component type="RectComponent" width="38" height="54" />
    <component type="QuadRendererComponent">
      <color r="240" g="234" b="214" a="255" />
    </component>
    <component type="ItemFaceComponent" spritePrefix="Demo" />
    <component type="SpriteRendererComponent" fit="Contain" />
  </components>
</node>
```

From `tools/demo/config/nodes/DemoTile.xml`.

- **The shadow lies on a layer below.** The board draws its items as one group, so a negative layer inside a tile is under every tile, not only under its own.
- **The face** is the node with an `ItemFaceComponent`. The view says `Gem`, the prefix says `Demo`, so the sprite `DemoGem` is shown. A view with an empty face hides this node, and what is below it is the back of the tile. A face-down tile holds no picture anywhere.

## Publish a view

One item of a view says everything the board needs about it:

<!-- source: src/Modules/BECore/Board/BoardView.h -->
```cpp
struct BoardViewItem {
    BE_CLASS(BoardViewItem)

    BE_REFLECT_FIELD uint32_t key = 0;           ///< names the item from one view to the next; chosen by the game, zero names none
    BE_REFLECT_FIELD PoolString zone;            ///< the name of the node of the zone
    BE_REFLECT_FIELD int32_t index = 0;          ///< of the slot in the zone, from 0
    BE_REFLECT_FIELD PoolString face;            ///< what the item shows (ItemFaceComponent); empty: nothing, as of a tile seen from its back
    BE_REFLECT_FIELD PoolString prefab;          ///< the node file of the item (`nodes/Tile`); empty: the board's
    BE_REFLECT_FIELD PoolString from;            ///< for a key that is new to the board: the zone it comes from, empty to appear on its slot
    BE_REFLECT_FIELD int32_t fromIndex = 0;      ///< of the slot in that zone
    BE_REFLECT_FIELD Vector<PoolString> states;  ///< the names of the view states it is in (ItemStatesComponent of its prefab)
};
```

From `src/Modules/BECore/Board/BoardView.h`. The `key` is the important one. The same key in the next view is the same item, so the board can tell that a tile went from the hand to the discards, and move it. A view is always the whole picture: what is not in it is gone.

The demo's model holds its view in a field and has an event that says it changed:

<!-- source: tools/demo/src/Demo/Components/DemoBoardComponent.h -->
```cpp
BE_REFLECT_FIELD BoardView _view;  // the model: what is published is all there is
BE_EVENT_FIELD ObjectEvent<DemoBoardChange> _published;
```

A move of its script is a change of that list. Here the far seat, whose hand is hidden, discards a tile:

<!-- source: tools/demo/src/Demo/Components/DemoBoardComponent.cpp -->
```cpp
void DemoBoardComponent::DiscardUnseen() {
    // The hand across the table is hidden, so its tile is new to the view and says where it comes from
    Add(DemoBoardNames::farDiscardZone, CountIn(DemoBoardNames::farDiscardZone), TakeFace());
    _view.items.back().from = DemoBoardNames::farSeatZone;
}
```

From `tools/demo/src/Demo/Components/DemoBoardComponent.cpp`. The tile was never in a view, so it gets a new key, and `from` says which zone it flies out of.

## Moves

A change of the view is a jump, unless a rule of the board says it is a flight. The rules are the `moves` of the board, above: from which zone, to which, how long, along which curve (`ease`) and how high the way goes (`arc`). The first rule that fits counts, and an empty `from` or `to` fits every zone. A rule from a zone to itself moves items that change their slot, such as a hand that closes up.

Things to rely on:

- While a move runs, the item is drawn `flightLayer` layers higher.
- An item that a view takes away stays until the moves of that view have landed, so a captured piece waits under the one that takes it.
- The board reports a landing with the event `itemArrived`, and `IsMoving()` says whether anything is on its way.
- `SetDurationScale()` multiplies every duration: an app's animation speed. `FinishMoves()` lands everything at once, for a reset or a load.
- A menu over the table can hold the board. After `SetMotionHeld(true)` every move and every change of a state stands where it is, and the board asks for no frames. `SetMotionHeld(false)` lets it all go on from there. A binding calls it as `board.SetMotionHeld`, a script as `board:SetMotionHeld(true)`.

## How an item looks

A tile can be selected or in danger. Such a **state** is a name; what it looks like is data on the node file:

<!-- source: tools/demo/config/nodes/DemoTile.xml -->
```xml
<component type="ItemStatesComponent">
  <states>
    <state name="hovered" duration="0.1" offsetY="-6" />
    <state name="selected" duration="0.15" offsetY="-14">
      <set>
        <override node="Mark" value="true" />
      </set>
    </state>
```

From `tools/demo/config/nodes/DemoTile.xml`. A selected tile rises by 14 and shows its child `Mark`. A view puts an item into a state (`states`), and code can add one the view knows nothing of (`SetItemState()`), such as where the pointer is.

## The pointer

`ItemGesturesComponent`, beside the board, says what the pointer may do, by rules:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<component type="ItemGesturesComponent">
  <rules>
    <rule gesture="Hover" from="Hand" state="hovered" />
    <rule gesture="Hover" from="Squares" state="hovered" />
    <rule gesture="Tap" from="Hand" action="DemoBoardSelect" />
    <rule gesture="Drag" from="Hand" action="DemoBoardDiscard">
      <to>
        <zone value="DiscardNear" />
      </to>
    </rule>
```

From `tools/demo/config/SceneConfig.xml`. A `Hover` puts a state on the item under the pointer. A `Tap` and a `Drag` send their `action`; a drag may only end in the zones of `to`. The board decides nothing after a drop: the app does, and publishes the new view. An item whose drop gets no such answer goes back to its slot, flying if a move rule says so.

## The wiring

Nothing in the model knows the board, and nothing in the board knows the model. A bindings document joins them:

<!-- source: tools/demo/config/DemoBoardBindings.xml -->
```xml
<context ui="BindingUi" model="DemoBoardComponent" board="ItemBoardComponent" gestures="ItemGesturesComponent"/>
<bindings>
  <binding id="show" on="model.published" call="board.Show" args="model.view"/>
  <!-- A start over takes no time: what the view takes back would travel there -->
  <binding id="startOver" on="model.startedOver" call="board.FinishMoves"/>
  <binding id="select" on="gestures.tapped" when="event.action == 'DemoBoardSelect'" call="model.SelectTile" args="event.key"/>
  <binding id="discard" on="gestures.dropped" when="event.action == 'DemoBoardDiscard'" call="model.DiscardTile" args="event.key"/>
  <binding id="movePiece" on="gestures.dropped" when="event.action == 'DemoBoardMovePiece'" call="model.MovePiece" args="event.key, event.targetIndex"/>
```

From `tools/demo/config/DemoBoardBindings.xml`. Read the first binding as a sentence: when the model says it published, call the board's `Show` with the model's view. The others bring the pointer back: a tap and a drop call functions of the model, with the key of the item and, for a piece, the square it was dropped on. The same document has a state machine whose `enter` shows the first view.

You can write the same calls in C++ (`board.Show(view)`). The document is for an app that wants to change the wiring without a build.

## A board of your own

Put the parts above together in this order. You can see each step in the editor before the next one.

1. A node with an `ItemBoardComponent`.
2. Below it, a node for each zone: a transform, a rect and a zone component, with a name of its own and a `previewCount`, so that you see its slots.
3. A node file for an item, in the `nodes/` folder of your content, and its name in the `prefab` of the board.
4. A model in C++ that keeps the rules, holds a `BoardView` in a reflected field and has an event that says the view changed. The view is not part of the scene file: the model says so with `IsFieldSaved()`.
5. The bindings that show the view, or `Show()` from your C++.
6. If the player touches the table: `ItemGesturesComponent` beside the board, and the functions of the model that its events call.

## See the board while you edit

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --board --editor
```

Before you press **Play** no app runs, and the board still shows items: a **preview**. Each zone shows as many as its `previewCount` says, with its `previewFace`, as instances of its `previewPrefab` or of the board's.

- Select the node of a zone: its slots are outlined, the first one filled. Select the board node: every zone is.
- Drag a zone or change a field in the inspector: the preview follows.
- Click a preview item in the viewport: its zone is selected, since the item is not yours to edit.
- Save writes no item. Press **Play** and the preview is gone, the model's view is there; **Stop** brings the preview back.

## Ask a running board

The control API has a method, `board_state`, that says what every board shows, in scene units, so a script can click a tile where it stands. The demo's scenario does that:

<!-- command -->
```bash
python3 tools/control/bagi_play.py build/macos-debug/bin/BagiDemo tools/demo/tests/scenarios/board.jsonl
```

<!-- source: tools/demo/tests/scenarios/board.jsonl -->
```json
{"method": "click_at", "params": {"x": 306, "y": 630, "space": "scene"}, "expect": {"equal": {"consumed": true}}, "note": "the centre of the first tile of the hand, as board_state answered it"}
```

There is no method that drags yet. How the control API works is in [The control API from Python](control-api.md).

## Move an app onto the board

An app that draws its table by hand moves over piece by piece.

- **Keep the rules and what is hidden in C++.** Publish a view of what the player may see. A tile of an opponent has an empty face, and a key that tells nothing about it.
- **Your flights become `moves`.** A tile that comes out of a hidden hand has no key yet: give it a new one, with `from`.
- **A panel that waited for your animation** asks `IsMoving()` right after `Show()`, and waits for `itemArrived` only when the answer is yes. A view that moves nothing reports nothing.
- **Your animation speed** is `SetDurationScale()`. Zero makes every move instant.
- **Your table solver and its layout profiles** become a zone of your own: a class derived from `ItemZoneComponent` that holds what the solver found, and calls `Invalidate()` when it changes. The board then asks for the places again.

Here is a zone of an app's own. In it a claimed tile lies sideways, and the tiles after it make room:

<!-- source: tests/BECore/GuideBoardExampleZone.h -->
```cpp
[[nodiscard]] ItemPlacement PlaceSlot(const ItemSlotQuery& query) const override {
    const ItemSlotQuery slotQuery = Sanitized(query);
    const Vec2 slot = ResolveSlotSize(slotQuery.itemSize);
    const bool sideways = slotQuery.index == _sideways;
    const bool pushed = _sideways != kNoneSideways && slotQuery.index > _sideways;
    // A tile on its side takes its height of the row's length, and sits lower to stand on the same line
    const float extra = slot.y - slot.x;
    const float left = static_cast<float>(slotQuery.index) * (slot.x + GetGap().x) + (pushed ? extra : 0.0f);
    const float width = sideways ? slot.y : slot.x;
    const float drop = sideways ? extra * 0.5f : 0.0f;
    ItemPlacement placement = MakePlacement(slotQuery, {left + width * 0.5f, slotQuery.area.y * 0.5f + drop, 0.0f});
    if (sideways) {
        placement.rotation = Quat::FromAxisAngle({0.0f, 0.0f, 1.0f}, kQuarterTurn);
    }
    return placement;
}

/// Lays the tile of slot @p index on its side, none for kNoneSideways
void SetSideways(int32_t index) {
    const int32_t sideways = index < 0 ? kNoneSideways : index;
    if (sideways != _sideways) {
        _sideways = sideways;
        Invalidate();  // the board asks for the places again
    }
}
```

From `tests/BECore/GuideBoardExampleZone.h`. `PlaceSlot()` answers one question: where does the item of slot `index` stand? It is given the number of slots, the size of the zone's rect and the size of the item. `Sanitized()` makes those numbers safe, because a file can write anything. The class has `BE_CLASS`, so a scene file can name it; run `cmake --preset` again after you add it.

Which tile lies sideways is not in the view: it is the layout's own state. Write it before you show the view that goes with it:

<!-- source: tests/BECore/GuideBoardExampleZone.h -->
```cpp
inline void ShowClaim(ItemBoardComponent& board, ClaimRowZoneComponent& meld, const BoardView& view, int32_t claimedSlot) {
    meld.SetSideways(claimedSlot);
    board.Show(view);
}
```

From the same file. The order matters. What the layout moves, the tiles that make room, is simply in its new place. What the view moves, the claimed tile, flies. `GuideBoardExampleTest` runs this and checks both.

**A chess board** needs no class of its own:

- A `GridZoneComponent` with `columns="8" rows="8"` and a slot size, so that every square can be tapped and dropped on, also while the board is empty.
- The player on the other side flips it (`SetFlip()`, before the next view).
- `Drag` rules from and to the squares move the pieces. Your model answers a drop by publishing the new position; for a move it refuses it publishes nothing, and the piece goes back.
- The event `lifted` of the gestures tells the model that a piece was picked up. It publishes a view with marks on the squares the piece may go to.
- A mark is either an item in a zone of its own over or under the pieces, or a state of the piece or of the item on that square. A drag whose `to` names only the squares passes through the marks of another zone.
