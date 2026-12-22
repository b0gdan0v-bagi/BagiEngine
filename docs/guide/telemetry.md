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
