# What an app sends to its makers

An app on the engine can report back to the people who make it: crashes, how long it is played, how fast it runs, and what a player writes in a feedback form. This page says what goes, what never goes, how a player says no, and how you switch it on. Nothing is recorded until the app switches it on **and** the player says yes.

A build sends nothing unless it was configured with the address of a server. Until then the engine only writes what is to be sent into the app's save folder. No receiving server comes with the engine.

## What is collected

| Record | When | What is in it |
|--------|------|---------------|
| Session start | once a run | the platform, the size and density of the window, the language |
| Load time | once a run | seconds from the start to the first frame |
| Session summary | when the app goes to the background or closes | time spent in the app, the number of frames, how long they took, the slowest ones |
| Crash | at the next start after a crash or a failed check | the kind and reason, the stack, the last log lines, the versions of the app and the engine, the platform |
| Feedback | when the player sends the form | the player's words, the scene, the language, the last log lines, a screenshot and the state of the app |
| The app's own | when the app says so | what the app's makers chose to record about what happens in it |

Every file also says which app and version wrote it, and carries a **random number of the installation**. The number is made when the player first says yes. It is the only thing that ties two runs together.

## What is never collected

- No name, e-mail, phone number, account or contacts.
- No location and no advertising identifier.
- Nothing the player types, except in the feedback form.

Before a text leaves, your home folder in a path is replaced with `~` and the value after `token=` with `***`. This works on text only. **A screenshot shows what the screen shows**, so an app must not put personal data on its screen if it offers the form, or into its log and state. A server that receives data also sees the network address it came from, as any web server does; the engine writes it into no record.

## When it is sent, and how long it stays

The files are sealed every couple of minutes, and when the app goes to the background or closes. A file waits in the save folder until a server has taken or refused it, and is then removed. What is in the folder survives a crash or a lost connection: the next run goes on from there. The folder has a size limit, over which the oldest files go. Files of runs older than 90 days are removed, which is also how long a receiving server is asked to keep the data.

## How a player says no

- The first time, the app asks. **No, thanks** records the answer and the app works as before.
- The privacy screen has a switch. Turning it off deletes what is waiting to be sent.
- **Delete my data** on the same screen turns sending off and sends one request with the installation's number, so that the server can remove what it holds. If the player says yes again later, a new number is made.
- The feedback button asks again when the answer is not yes, because a feedback cannot be sent without it.

## How an app switches it on

Tell the build where to send, when you configure it. For a desktop or a phone app the address is an `https://` one, with a key that may only post; `MyApp` is the name of your executable:

<!-- illustration: the address and the key are the reader's own -->
```bash
cmake --preset macos-release -DBAGI_TELEMETRY_URL_MyApp=https://example.com/telemetry/myapp -DBAGI_TELEMETRY_KEY_MyApp=your-key
```

The key can be read out of the program you give away, so let the server accept nothing but new files with it. A web page gets no key: give it a path of its own site, such as `/telemetry/myapp`, and the page posts there with what the visitor is signed in with.

Open the channel once, in the app's start, with the folder the app saves into. The demo does it when you ask with a flag, and in a browser when its build has a server to send to:

<!-- source: tools/demo/src/Demo/DemoGame.cpp -->
```cpp
void OpenTelemetry() {
    Telemetry& telemetry = CoreManager::GetTelemetry();
    Path folder(CoreManager::GetCommandLine().FindValue(DemoNames::telemetryFlag).value_or(StringView()));
#ifdef __EMSCRIPTEN__
    if (telemetry.HasTransport()) {
        folder = PersistentSaveDirectory();
    }
#endif
    if (folder.Empty() || telemetry.IsOpen()) {
        return;
    }
    telemetry.Open({.directory = folder, .app = "BagiDemo", .appVersion = String(kEngineVersion.data(), kEngineVersion.size())});
}
```

Then put the engine's question on a top layer of your scene. It shows itself while there is no answer:

<!-- source: tools/demo/config/SceneConfig.xml -->
```xml
<node name="Consent" layer="95">
  <components>
    <component type="TelemetryConsentComponent" />
    <component type="UICanvasComponent" minScale="0.7" useSafeArea="true" modal="true" visible="false" source="assets/ui/consent.ui.xml" />
  </components>
</node>
```

The engine has no words of its own: your string table holds the `consent.*` keys. The text of `consent.text` is what the player agrees to, so keep it true when you record something new. A button that sends the action `TelemetryPrivacy` opens the privacy screen. The exact actions and keys are in [the telemetry notes](../../src/Modules/BECore/Telemetry/CLAUDE.md), and what a server has to do with the files is in [the receiver's contract](../../src/Modules/BECore/Telemetry/RECEIVER.md).

To try it, start the demo with a folder of your own and answer the question:

<!-- illustration: the folder is one of the reader's own -->
```bash
build/macos-debug/bin/BagiDemo --catalog --telemetry=/tmp/bagi-telemetry
```

The panel's `Feedback` button opens the form and `Privacy` opens the privacy screen. The files appear in `/tmp/bagi-telemetry/telemetry/`.

## Your own events

The engine records how long a run lasts and whether it crashed. What happens in your app is yours to say: declare a record for it and send it.

A record is a struct with `BE_EVENT`. Its `BE_REFLECT_FIELD` members are what is sent, under the name of the struct:

<!-- source: tests/BECore/GuideTelemetryExample.h -->
```cpp
/// A level the player finished: how it went, and nothing about who played it
struct LevelFinished {
    BE_EVENT(LevelFinished)

    BE_REFLECT_FIELD int32_t level = 0;
    BE_REFLECT_FIELD int32_t moves = 0;
    BE_REFLECT_FIELD float seconds = 0.0f;
};

/// The player asked for a hint
struct HintUsed {
    BE_EVENT(HintUsed)

    BE_REFLECT_FIELD int32_t level = 0;
    BE_REFLECT_FIELD PoolString hint;  // a name from the game's content, never a text a person typed
};
```

Send it where the thing happens:

<!-- source: tests/BECore/GuideTelemetryExample.h -->
```cpp
inline void ReportLevelFinished(int32_t level, int32_t moves, float seconds) {
    CoreManager::GetTelemetry().Send(LevelFinished{.level = level, .moves = moves, .seconds = seconds});
}
```

One `.cpp` of the app includes `<Generated/YourHeader.gen.hpp>` for the header that declares your records. After adding a record, configure again (`cmake --preset`), as for any [reflected type](config-and-reflection.md).

`Send` needs no check of your own. While the channel is closed or the player has not said yes, nothing is recorded.

Rules for what goes into a record:

- **Nothing personal.** No name, address, file path or text a person typed. A record leaves the device.
- **Keep it small.** A record too long for one file is dropped, and only counted.
- **Keep the question true.** `consent.text` is what the player agrees to. When you record something new that it does not cover, change it.

Something large, such as every move of a level, goes as an attachment: a file of bytes of its own. A record names it, so you can find it later:

<!-- source: tests/BECore/GuideTelemetryExample.h -->
```cpp
inline void ReportReplay(int32_t level, Span<const uint8_t> moves) {
    Telemetry& telemetry = CoreManager::GetTelemetry();
    if (const Optional<uint32_t> attachment = telemetry.Attach(moves)) {
        telemetry.Send(LevelReplay{.level = level, .attachment = *attachment});
    }
}
```

## Reading what arrived

You read with a second secret, the collect token of your server. It reads and deletes, so it stays on your machine and goes into no build. Put it and the address into the `.env` file of the folder you run the tool from, which git must not track:

<!-- illustration: the address and the token are the reader's own -->
```bash
BAGI_TELEMETRY_READ_URL=https://example.com/telemetry/myapp
BAGI_TELEMETRY_COLLECT_TOKEN=your-collect-token
```

Then fetch what the server holds and make a report of it:

<!-- command -->
```bash
python3 tools/telemetry/telemetry.py pull
```

The tool prints where the report is: `report/report.md` in a folder under `~/.bagi/telemetry/mirror/`. It holds numbers per build, the crashes grouped by where they happened, how often each of your events was sent, and the feedback with its files. **This is players' data**: keep it out of git, and do not copy it around. What the server removes, the next `pull` removes from your copy too.

The report only counts your events. Their fields are in the files the tool fetched, one JSON line a record:

<!-- illustration: the folder is named after the reader's own server -->
```bash
grep -h '"event":"LevelFinished"' ~/.bagi/telemetry/mirror/*/streams/*/*.jsonl
```

An attachment is the file `streams/<run>/<number>.bin` next to the lines, where `<run>` is the folder of the record that names it and `<number>` is its `attachment` field.

If you keep your work in the engine's todo store, one command files an entry for each new kind of crash. Ask first what it would file:

<!-- command -->
```bash
python3 tools/telemetry/telemetry.py file-crashes --area myapp --dry-run
```

A crash is readable only with the symbols of the build it came from. A build that sends telemetry keeps them by itself on the machine that built it, in `~/.bagi/telemetry/symbols`, so read the reports there. For a web page they are kept when you package it with `--commit`. Folders you no longer need are deleted by hand.

The commands above are run from the engine's folder. From an app, the tool is `engine/tools/telemetry/telemetry.py`. Every option is in [the tool's notes](../../tools/telemetry/CLAUDE.md).
