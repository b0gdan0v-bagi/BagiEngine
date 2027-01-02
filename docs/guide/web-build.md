# The web build

You will build the demo for a browser, serve it from your own machine and open it at `http://127.0.0.1:8080/`. The engine is compiled to WebAssembly, so an app is a folder of static files that any web server can hand out. The first run takes about ten minutes, most of it downloading the compiler once.

You need the checkout of the repository, Python 3.10 or newer, and the two shader tools `slangc` and `spirv-cross`, which turn the engine's shaders into the browser's; the Vulkan SDK 1.4.363.0 or newer has both. The compiler for the web lands inside the checkout and needs no administrator rights.

## 1. What you get

The build writes a **page**: `index.html`, a script, a `.wasm` (the engine and the app), a `.data` file that holds the app's `config/` and `assets/`, and a `manifest.json` that lists them. There is one page per app, so you say which app you build.

The browser is not a desktop, and the page differs from the program of [Run the demo](run-the-demo.md) in a few ways:

- The app draws into a canvas of the page with WebGPU, or with WebGL 2 where the browser has no WebGPU, 3D included. It has no window of its own.
- It has no control port: a page cannot listen on one.
- It does not watch files. The `config/` and `assets/` are packed into the `.data` file when the page is built, so a file you changed on disk reaches the page with the next build. Only the folders named `streamed` stay out of it (section 9).
- Its workers need two headers from the server (section 5), or the page does not start.
- Its saves live in the browser (section 7).

## 2. Set up the compiler, once

<!-- command -->
```bash
python3 CI/scripts/setup_emsdk.py
```

This installs the Emscripten SDK, the compiler for the web, once for the whole computer, into a folder of your user (`~/.cache/bagi-emsdk/`, on Windows `%LOCALAPPDATA%\bagi-emsdk\`). It is about 2 GB and took seven minutes on the machine this page was written on, mostly download. Every copy of the engine and every app on the computer uses the same SDK, and nothing is written into the checkout. A second run does nothing when the SDK is there; `python3 CI/scripts/setup_emsdk.py --check` only says whether it is, and `--where` prints the folder.

## 3. Build

<!-- command -->
```bash
python3 tools/web/build_and_deploy.py --app BagiDemo --preset web-release
```

The script configures and builds the preset `web-release` for `BagiDemo`, then packs the result into `dist/`. It took about a minute and a half here. It builds and packs and does nothing else: nothing in the command leaves your machine.

Open `dist/`. It holds:

- `index.html`, `BagiDemo.js`, `BagiDemo.wasm` and `BagiDemo.data`: the page, the script that loads the rest, the code and the content. The three loaded files keep their names, because they load each other by name.
- A `.gz` copy of each of them (and a `.br` copy when the Python that ran the build has the `brotli` module). The server hands out the smaller copy when the browser accepts it.
- `manifest.json`, which says what is in the folder.
- `manifest.webmanifest` and `icons/`, which let a phone install the page as an app, and `third-party-notices.txt`, which the page links.

<!-- illustration: the shape of manifest.json of this run; the sizes and hashes are those of one build, cut with ... -->
```json
{
  "commits": { "engine": "...", "game": "..." },
  "files": {
    "BagiDemo.data": { "gzip": 1248723, "sha256": "...", "size": 2658021 },
    "BagiDemo.wasm": { "gzip": 1683989, "sha256": "...", "size": 4951538 },
    ...
  },
  "game": "BagiDemo",
  "threads": true
}
```

`game` says whose page it is and `threads` says whether it needs the headers of section 5. The server reads `threads`, and so can you when a page does not start.

## 4. Serve it

<!-- command -->
```bash
python3 tools/web/serve.py --root dist --host 127.0.0.1 --port 8080
```

`--host 127.0.0.1` makes the server answer this machine only, which is what you want for a page you are testing: without it the server listens on every address of the machine, and the other computers of your network can open it. The start line says what the server decided:

<!-- illustration: the start line of serve.py for this build; the port is the one you pass -->
```text
serve.py: dist on http://127.0.0.1:8080 (cross-origin isolation on: manifest.json says threads: true, a threaded build; access: open; match store: off)
```

Open `http://127.0.0.1:8080/` in a current desktop browser. The page shows a loading bar while the browser fetches about 3 MB (the compressed files), then the demo scene appears, the same as in [Run the demo](run-the-demo.md): the title, the sprites, the sparks and the panel with the name field, `Burst`, `Animate` and the `Emission` slider, which work with a click or a tap. A button at the top right makes the page full screen. Press `Ctrl+C` in the terminal to stop the server.

What the writer saw, in a headless Chromium on a Mac: the page started, `crossOriginIsolated` was true, the log said `Created with 4 threads`, and the scene was drawn. Not observed: Firefox and Safari, a phone, a sound (a headless browser plays none).

If the page stays blank, open the console of the browser (`F12`): a page that needs the headers and did not get them says so in the window itself (next section), and any other failure is a line in the console. A browser that shows an old page after you built again is holding the earlier files: the server sends `no-cache` and an `ETag`, so a plain reload takes the new ones.

## 5. Why the page needs two headers

The default build is **threaded**: the engine's workers are Web Workers that share the memory of the wasm. A browser lets a page share memory like that only when the page is *cross-origin isolated*, which it becomes when the server sends two headers with every answer:

- `Cross-Origin-Opener-Policy: same-origin`
- `Cross-Origin-Embedder-Policy: require-corp`

`serve.py` sends them for a threaded page by itself (the start line above says so). A server that does not send them, any other static server or a file opened from the disk, gets a page that does not start and says why:

<!-- illustration: the text of the page when it has the threads but not the headers (serve.py with --no-cross-origin-isolation) -->
```text
This page needs cross-origin isolation
This app runs its work on worker threads, which need the page to be cross-origin isolated: ...
```

The two headers have a price: they break a page that embeds another site without that site's consent, which this page does not. If you cannot send them, build the page **without threads**:

<!-- command -->
```bash
python3 tools/web/build_and_deploy.py --app BagiDemo --preset web-release --single-thread --dist build/dist-single
python3 tools/web/serve.py --root build/dist-single --host 127.0.0.1 --port 8080
```

`--single-thread` builds the preset `web-release-single-thread` (the engine runs its tasks on the one thread) and says `"threads": false` in the manifest, so `serve.py` sends no headers. Seen in the same headless Chromium: `crossOriginIsolated` was false, the log said `Created inline (no worker threads)`, and the scene was drawn. The price is that the work the workers would do now runs on one thread.

## 6. The editor in a page

A page can carry the editor too. It is a build of its own, because a page must never have it by accident:

<!-- command -->
```bash
python3 tools/web/build_and_deploy.py --app BagiDemo --preset web-editor
```

The preset `web-editor` is the Debug build with the editor, so it takes longer and its `.wasm` is much larger. The package is written to `build/web-editor-dist` (and not to `dist/`), and the page starts in the editor, as `--editor` does on the desktop. [The editor page](editor.md) says what is different in it.

An editor can change everything, so `serve.py` will not start an editor page for others to reach. Without `--host` it refuses:

<!-- command -->
```bash
python3 tools/web/serve.py --root build/web-editor-dist
```

<!-- illustration: the answer of serve.py when the host is not a loopback address (the default is every address); the message is cut with ... -->
```text
serve.py: build/web-editor-dist holds an editor page, which needs access control: ... Without it the page is served to this machine only: --host 127.0.0.1 ...
```

Give it a loopback address and it starts:

<!-- command -->
```bash
python3 tools/web/serve.py --root build/web-editor-dist --host 127.0.0.1
```

It says `access: open`. The page is slow to start: the Debug `.wasm` is about 138 MB, and it took about half a minute here before the editor was drawn. It then opens a notice: what you change in the page is kept in this browser for this page, and a reload brings it back (it says `Nothing is kept` when the browser refuses to store it). To bring the edits back to the app, use File > Export Changes, which downloads a zip, and run the tool on it in the app's checkout (`--dry-run` shows the plan first; in an app the engine's folder is `engine/`, so the path is `engine/tools/webedit/apply_edits.py`):

<!-- command -->
```bash
python3 tools/webedit/apply_edits.py <zip> --dry-run
```

The zip names the build the edits were made on, so the tool can tell your change from what the app's files did since. After a new deploy of the page, the editor shows a window that says the edits are from another build and offers Export Changes, Discard My Edits and Keep Editing; [the editor page](editor.md) tells what each does.

## 7. Saves in the browser

An app that saves ([A save](save-game.md)) writes into a folder that the page keeps in the browser's IndexedDB, and it is loaded again at the next visit. They are the site's data: clearing the data of the site clears the saves. Of two tabs of one address only the first one writes them; the second keeps nothing it saves. The headless browser reported `persistent` for the state of the folder. The control API of a page, which is how a script plays a page, is a later page of this guide.

Putting a page on a server for other people is a separate step that the owner of the repository keeps, and this guide does not describe it.

## 8. Settings of your app's page

The engine has a few config files that only a page reads, in its `web/config/`. One of them replaces the `ApplicationConfig.xml` of every app, because a browser needs other renderers:

<!-- source: web/config/ApplicationConfig.xml -->
```xml
<root
  type="SDL3ApplicationFabric"
  renderer="WebGpuRendererBackend"
  fallbackRenderer="WebGlRendererBackend"
  path="config/SDLWindowConfig.xml"
  mode="Play">
  <clearColor r="30" g="30" b="30" a="255" />
  <assets budgetMB="256" />
</root>
```

There are two renderers because not every browser has WebGPU. The page asks for it first; where the browser gives no device, the same app is drawn with WebGL 2, and the console has a line that says so. Add `?webgpu=0` to the address to try the WebGL 2 side in a browser that has WebGPU.

`budgetMB` is how many megabytes of loaded files the page keeps in memory, because a browser tab has less of it than a computer. Past that, the files that were not used for the longest time and that nothing holds are dropped, and are loaded again when they are needed.

So a value you wrote in your app's `config/ApplicationConfig.xml` does not reach the page. To set it there, copy the engine's file into a folder `web/config/` of your app and change the copy, for example `clearColor`, the colour around the app when the window has another shape than it. Keep the other lines: your file replaces the engine's as a whole, and the page needs them.

Build the page again as in section 3. The build notices a new, changed or deleted file of that folder by itself. Only `web/config/` goes into the page, nothing else of the `web/` folder.

## 9. Files the page fetches later

A large world does not have to be downloaded before the page starts. A world that is loaded in pieces (the component `WorldStreamingComponent`, which loads what is around a point and drops what is behind it) can keep its files in a folder named `streamed` inside `config/` or `assets/` of your app. The build leaves them out of the `.data` file and puts them into a folder `streamed/` beside the page, and the page downloads the files of a piece when the piece is wanted. Upload all of `dist/`, that folder included.

Put there only what a piece of such a world needs: the node files of the piece, and the models, materials, pictures and sounds that only pieces use. A piece appears when its files have arrived, and until then its place is empty, so give the world a load distance that leaves time for the download. When a download fails, the piece stays missing, the console has one error that names it, and the page tries again after the point has left the piece and come back.

Keep these out of the two folders:

- What the first scene needs as it loads. The build stops and names the file when `SceneConfig.xml`, or a node file it nests, asks for a streamed one.
- What the code or a script of your app loads by name. The page downloads for the pieces of a world only, so the name would find nothing.
- The pictures of a UI screen, the density map of a scatter and the sky picture of an `EnvironmentComponent` with the `.env` file beside it, which the engine does not fetch ahead.

Only a web page without the editor does this. The desktop, a phone app and the editor page have every file, so a file in the wrong place shows on the web page alone: try your world there.

## 10. A page of a project folder

A [project folder](editor-app.md#4-make-a-project), the kind the editor makes with **New app...**, has no C++, so it needs no `--app`: one command puts it into a page. The downloaded Mac editor makes the same page [with its Export button](editor-app.md#a-web-page-of-your-project), with nothing to install. The command needs what the start of this page and section 2 name, on a Mac or on Windows. Run it from the engine's checkout, here for the sample project of the repository:

<!-- command -->
```bash
python3 tools/export/export.py build --project tools/player/projects/sample --platform web --config release --out build/sample-web
```

The first run builds the player for the web, which takes a while; a later run builds only what changed. The last line starts with `== export ok:`, and the folder it names, here `build/sample-web`, is the page. `Sample` comes from the name in `project.xml`. For your own project, put its folder after `--project`; without `--out` the page lands in `dist/<Name>-web-release` inside the project. Beside the player, the folder holds:

| File | What it is |
|------|------------|
| `project.data`, `project.json` | your project's `config/` and `assets/`, and the list of what is where |
| `Sample-web.zip` | the whole page in one file, with `index.html` at its top |

The page is built without threads, so it needs none of the headers of section 5. Try it:

<!-- command -->
```bash
python3 tools/export/export.py serve --dir build/sample-web --open
```

It serves the folder to your machine only, prints the address and opens your browser. `Ctrl+C` stops it. Opening `index.html` from the disk does not work, because a browser does not let such a page load the files beside it.

To give it to a friend, put the page on a web server: upload the zip to a host that takes a web game as a zip, or unzip it into a folder your server hands out. The host has two things to do:

- hand out the files as they are, over `https://` or `http://`;
- send `.wasm` files as `application/wasm`.

All your content travels in the one file `project.data`, and the player waits for all of it before the first frame. A project with large pictures and models makes a large download, and some hosts limit the size of one file.

The tab of the page takes the name in `project.xml`. For another name, colours or an icon, put a file `app.json` into a folder `web/` of the project, with any of the keys `name`, `short_name`, `orientation`, `background_color`, `theme_color` and `icons` (PNG files beside it).

What the writer saw, in a headless Chromium on a Mac: the sample's menu, and **Play** opening its level. A project with 300 MB of content started and played there too. Not observed: Firefox and Safari, a phone, a sound, a host on the internet.

## What you did

You installed a compiler into the checkout, built the demo for the web, looked at what the page is made of, served it on your own machine, saw why a threaded page needs two headers and how the single-thread build avoids them, learnt where a page gets its own settings, and made a page of a project folder.

Next: [The control API from Python](control-api.md), how a script starts the demo, drives it and records what it did as a test.
