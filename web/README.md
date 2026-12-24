# SHAYVERI website

[`index.html`](../index.html) in the repository root is the page, served by
GitHub Pages. Everything it loads is in this folder.

| File                             | Contents                                                |
|----------------------------------|---------------------------------------------------------|
| `site.css`, `site.js`            | The page's style and behaviour, with no dependencies    |
| `worker.js`                      | Runs the engine in a web worker                         |
| `engine/web_engine.cpp`          | Replaces `src/uci.cpp` in the browser build             |
| `engine/wasm_compat.h`           | Software PEXT, which WebAssembly lacks                  |
| `shayveri.js`, `shayveri.wasm`   | The compiled engine, generated                          |
| `net.js`                         | Version, network name, and starting-position view, generated |

The browser engine is the same source as the release, on one thread and without
tablebases. It downloads the release network from the repository root, so the
network isn't stored twice.

## Rebuilding

Rebuild after any change to `src/`, `include/`, or the default network, and
commit the generated files. This needs [Emscripten](https://emscripten.org)
4.0.2 or later.

```bash
make -C web
make -C web test
```

The test compares the engine's `bench` with the signature in
`debug/uci_check.py`, so a browser engine that searches differently from the
native one fails. It also checks that the neurons in the page's network section
add up to the engine's evaluation.

## Previewing

Browsers don't run the engine from a file on disk, so use a local server:

```bash
python3 -m http.server
```

## Publishing ratings

The rating chart, its table, and the "stronger than" line all come from the
JSON block at the top of `index.html`. Entries set to `null` don't appear on
the page. A new rating pool is a new entry in `pools`; its color comes from the
`pool-` rules in `site.css`.
