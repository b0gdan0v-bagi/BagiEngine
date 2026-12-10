# Clips: animation as data

An `AnimationClip` is a file of tracks of keys that write fields of the components below a node, found by reflection paths. `ClipPlayer.h` binds one to a node and plays it as one `Timeline` of `TweenManager::Play` (`Animation/CLAUDE.md`); this folder, not `Animation/`, holds the data and the binder because `Animation/` has no scene in it.

| File | Purpose |
|------|---------|
| `AnimationClip.h/.cpp` | `AnimationClip`, `ClipTrack`, `ClipKey`, `ClipTrackKind`, `ClipLimits`, `Sanitize()` / `Sanitized()`, `Duration()` |
| `ClipLibrary.h/.cpp` | `ReadClip(deserializer, name)`, `LoadClip(configName)` / `LoadClip(configs, configName)` |

## The file

A clip is a config (`config/<Name>.xml`, the key of `LoadClip` is the file stem; prefix it with the game name, as a node file's). The document element is `Clip`:

```xml
<Clip repeat="2" yoyo="true" frameClass="Interactive">
  <tracks>
    <track path="component/TransformComponent/x" kind="Float">
      <keys>
        <key time="0" value="0"/>
        <key time="0.5" ease="QuadOut" value="120"/>
        <key time="1" value="40"/>
      </keys>
    </track>
    <track path="child/Label/component/SpriteRendererComponent/flipX" kind="Bool">
      <keys>
        <key time="0" on="false"/>
        <key time="0.5" on="true"/>
      </keys>
    </track>
    <track path="component/QuadRendererComponent/color" kind="Color">
      <keys>
        <key time="0"><color r="255" g="0" b="0" a="255"/></key>
        <key time="1" ease="SineInOut"><color r="0" g="0" b="255" a="128"/></key>
      </keys>
    </track>
    <track path="component/TransformComponent/scaleX" kind="Float">
      <keys>
        <key time="0" value="1"/>
        <key time="0.25" value="2"/>
      </keys>
    </track>
  </tracks>
</Clip>
```

- **Times are seconds from the start of the clip**, numbers are in the units of the field they write (a `Color` is 0..255 per channel). `repeat` runs the whole clip that many times, `yoyo` runs every second run backwards, `loop` runs until cancelled (`repeat` is then unused). `frameClass` is optional: not written, a `loop` is `DecorativeLoop` and any other clip `FiniteEffect`.
- **A key holds a value for each kind and reads only its track's**: `value` for `Float` (and the x of `Vec2`), `valueY` for the y of `Vec2`, `on` for `Bool`, the child `<color r g b a/>` for `Color`. The other fields of a key are ignored, so an editor may keep one key shape.
- **`ease` is the curve of the stretch that starts at that key** (`EaseType`, `Linear` by default); the last key's is unused. Two keys at one time are a step: the later one wins from that time on. The keys of a track are sorted by time (equal times keep their order).
- **`Duration()`** is the latest key time of any track. A track holds its last key after its last time and, on playback, its first key before its first time (`ClipPlayer`).
- The array wrappers (`<tracks>`, `<keys>`) take children of any name; the tools write `<item>`.

## Loading

- `LoadClip` refuses with one message per problem, `Clip '<config>': <where>: <what>`, each also one `LOG_ERROR`, and never stops the program: a missing config, an XML one whose document element is not `Clip`, a cooked one stamped as another type (a read by name would take it for an empty clip), and every error of the strict read (a malformed number or boolean, an unknown enum name such as a track `kind`, an unknown key: the read sets the diagnostics to `Error` itself, whatever `ConfigManager::GetDiagnostics()` says). The result is `std::expected<AnimationClip, Vector<String>>`: no default clip stands in for a refused one.
- **Limits** (`ClipLimits`: a clip file is content and reaches the fuzz targets): a file with more tracks, keys of a track or path bytes than the limits, or a track with no key, is refused; `Sanitize()` is what a clip built in code gets, and the loader calls it last: not finite numbers become the default, times and numbers are clamped, `repeat` is at least 1.
- **Cooking:** the cook copies a clip unless the game registers `CookableConfig<AnimationClip>{"<Stem>"}` for its stem (`Cook/CLAUDE.md`, "Registering a config"); a cooked clip is checked by its content stamp. The engine registers none: it has no clip content yet.
