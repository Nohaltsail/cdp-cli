# cdp-cli

A cross-platform (Windows / Linux / macOS) command-line tool that drives
Chrome and Edge browsers via the Chrome DevTools Protocol (CDP). Written in
C++17 with a minimal, header-only dependency footprint.

## Features

- **Universal**: works with any Chromium-based browser (Google Chrome,
  Microsoft Edge, Chromium, Brave, …) that exposes a `--remote-debugging-port`.
- **Cross-platform**: builds and runs on Windows, Linux, and macOS.
- **Structured output**: choose between `table` (default), `json`, or `yaml`
  for easy piping into `jq`, `yq`, or shell scripts.
- **High-level commands** for common tasks (`navigate`, `eval`, `screenshot`,
  `pdf`, `cookies`, `click`, …) plus a generic `send` passthrough that can
  reach **any** of the 661 CDP commands.
- **Browser lifecycle**: `launch` finds Chrome/Edge on the current platform
  and starts it with `--remote-debugging-port`; `shutdown` stops the last
  launched instance.
- **No Boost, no OpenSSL, no zlib** — everything is pulled in via CMake
  `FetchContent`.

## Build

Requirements:
- CMake ≥ 3.15
- A C++17 compiler (MSVC 2019+, g++ 9+, clang++ 10+)
- Internet access on first build (CMake downloads dependencies)

### Windows (MinGW or Visual Studio)

```bat
cmake -B build -S cdp-cli -G "MinGW Makefiles" ^
    -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_CXX_COMPILER=g++ -DCMAKE_C_COMPILER=gcc
cmake --build build --config Release -j
:: → build\cdp-cli.exe
```

With Visual Studio (MSVC):

```bat
cmake -B build -S cdp-cli -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
:: → build\Release\cdp-cli.exe
```

### Linux / macOS

```bash
cmake -B build -S cdp-cli -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
# → build/cdp-cli
```

### Dependencies

All three dependencies are fetched automatically by CMake `FetchContent`:

| Library | Version | Purpose |
| --- | --- | --- |
| [nlohmann/json](https://github.com/nlohmann/json) | v3.11.3 | JSON parsing |
| [IXWebSocket](https://github.com/machinezone/IXWebSocket) | v11.4.6 | WebSocket + JSON-RPC transport |
| [CLI11](https://github.com/CLIUtils/CLI11) | v2.4.2 | Command-line parsing |

The CMake script applies a small source patch to IXWebSocket at configure
time to allow suppressing the `Origin` header on WebSocket upgrade requests
(required by recent Chrome/Edge CDP servers; see
[Chrome DevTools Protocol — Origin check](https://chromedevtools.github.io/devtools-protocol/)).

## Quick start

```bash
# Let cdp-cli find and launch Edge/Chrome in headless mode
cdp-cli launch --headless --port 9222

# Talk to it
cdp-cli --port 9222 version                       # Browser.getVersion
cdp-cli --port 9222 tabs list                      # /json/list
cdp-cli --port 9222 tabs new "https://example.com"
cdp-cli --port 9222 --target example.com eval "document.title"
cdp-cli --port 9222 --target example.com screenshot --out page.png
cdp-cli --port 9222 --target example.com pdf --out page.pdf

# Raw passthrough to ANY CDP method
cdp-cli --port 9222 send "Network.getAllCookies"
cdp-cli --port 9222 send "Page.captureScreenshot" '{"format":"jpeg","quality":80}'

# JSON output for piping
cdp-cli -f json --port 9222 tabs list | jq '.[] | select(.type=="page") | .url'

# Done
cdp-cli shutdown
```

You can also point `cdp-cli` at a browser you started yourself:

```bash
# Linux / macOS
google-chrome --remote-debugging-port=9222 --user-data-dir=/tmp/cdp-profile --no-first-run

# Windows
msedge --remote-debugging-port=9222 --user-data-dir=%TEMP%\cdp-profile --no-first-run

# Then just use cdp-cli without `launch`
cdp-cli --port 9222 version
```

## Global options

These can appear before the subcommand:

| Flag | Default | Meaning |
| --- | --- | --- |
| `--host <host>` | `127.0.0.1` | CDP endpoint host |
| `--port <port>` | `9222` | CDP endpoint port |
| `-t, --target <id\|url-substring>` | first page target | Which tab to attach to |
| `-f, --format <table\|json\|yaml>` | `table` | Output format |
| `--pretty` | on for table | Pretty-print JSON/YAML |
| `-v, --verbose` | off | Debug logging on stderr |
| `--version` | — | Print `cdp-cli 0.1.0` and exit |
| `-h, --help` | — | Print help |

## Subcommand reference

### `version`
Calls `Browser.getVersion` via the browser-level WebSocket and prints
`product`, `protocolVersion`, `userAgent`, `jsVersion`, `revision`.

### `tabs list` (alias: `tabs ls`)
GET `/json/list` and print all targets (id, type, title, url).

### `tabs new <url>`
`Target.createTarget` — opens a new tab/window and prints its targetId.

### `tabs close <targetId>`
`Target.closeTarget`.

### `tabs activate <targetId>`
`Target.activateTarget` — focus the tab.

### `navigate <url> [--timeout <sec>]`
Enables `Page` on the active target, sends `Page.navigate`, then waits
for `Page.loadEventFired` (up to `--timeout`, default 30 s). Prints
`frameId` and `loaderId`.

### `reload [--ignore-cache]`
`Page.reload`.

### `eval <expression>`
`Runtime.evaluate` with `returnByValue=true`, `awaitPromise=true`.
Prints the result type and value, or exception details on error.

### `screenshot [options]`
`Page.captureScreenshot`.

| Flag | Default | Meaning |
| --- | --- | --- |
| `--out, -o <path>` | stdout | Write to file (binary); if omitted, base64-decoded bytes go to stdout |
| `--format <png\|jpeg>` | `png` | Image format |
| `--quality <1-100>` | `80` | JPEG quality (jpeg only) |
| `--fullpage` | off | `captureBeyondViewport=true` |

### `pdf [options]`
`Page.printToPDF`.

| Flag | Default | Meaning |
| --- | --- | --- |
| `--out, -o <path>` | stdout | Write PDF to file; if omitted, bytes go to stdout |
| `--landscape` | off | Landscape orientation |
| `--paper-format <A4\|Letter\|...>` | `A4` | Paper format |

### `cookies get [--domain <substring>]`
`Network.getAllCookies`, filtered locally by domain substring. Prints
`name`, `value`, `domain`, `path`, `expires`, `secure`, `httpOnly`.

### `cookies set <name> <value> [--domain <d>] [--path <p>]`
`Network.setCookie`.

### `cookies clear`
`Network.clearBrowserCookies`.

### `click <selector>`
High-level: `DOM.getDocument` → `DOM.querySelector` → `DOM.getBoxModel`
→ `Input.dispatchMouseEvent` (pressed + released at element center).

### `wait <Domain.event> [--timeout <sec>]`
Enables the relevant domain (e.g. `Page.enable` for `Page.loadEventFired`)
and blocks until the event fires. Default timeout 60 s. Prints the event
params as JSON.

### `send <Domain.method> [params]`
Raw passthrough — sends any CDP method. The `params` argument accepts:

- A JSON literal: `cdp-cli send "Page.navigate" '{"url":"https://example.com"}'`
- A file: `cdp-cli send "Page.captureScreenshot" @params.json`
- Stdin: `echo '{"format":"jpeg"}' | cdp-cli send "Page.captureScreenshot" -`
- Empty (no params): `cdp-cli send "Browser.getVersion"`

`Browser.*` and `Target.*` methods are routed to the browser-level
WebSocket; everything else goes to the active page target.

### `launch [options]`
Finds Chrome or Edge on the current platform and starts it with
`--remote-debugging-port=<port>` plus a temporary `--user-data-dir`.
Polls `/json/version` until the browser is ready (15 s timeout).

| Flag | Default | Meaning |
| --- | --- | --- |
| `--browser, -b <chrome\|edge\|auto>` | `auto` | Which browser to look for |
| `--headless` | off | Use `--headless=new` (Windows) / `--headless` (Unix) |
| `--port <N>` | `9222` | Debug port |
| `--profile <path>` | temp dir | User data dir |
| `--extra <arg>` | — | Extra browser args (repeatable) |

The launched pid + port + user-data-dir are written to
`~/.cdp-cli/last-launch.json` so `shutdown` can find them later.

### `shutdown`
Reads `~/.cdp-cli/last-launch.json` and kills the recorded pid.

## Output format examples

```
$ cdp-cli --port 9222 eval "1+1"
type    value
------  -----
number  2

$ cdp-cli -f json --port 9222 eval "1+1"
{
  "result": {
    "type": "number",
    "value": 2
  }
}

$ cdp-cli -f yaml --port 9222 eval "1+1"
result:
  type: number
  value: 2
```

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | Success |
| 1 | Bad CLI arguments |
| 2 | Cannot connect to CDP endpoint |
| 3 | CDP method returned an error response |
| 4 | Timeout |
| 5 | Target not found |
| 6 | I/O error |

## Project layout

```
cdp-cli/
├── CMakeLists.txt          # build + FetchContent + IXWebSocket patch
├── README.md
├── .gitignore
└── src/
    ├── main.cpp            # CLI11 entry point + subcommand dispatch
    ├── platform.hpp        # cross-platform process spawn + path lookup
    ├── platform.cpp        # CreateProcessW / fork+execvp, find_browser
    ├── http_client.hpp     # HTTP /json/version and /json/list
    ├── http_client.cpp     # minimal HTTP/1.1 GET for localhost
    ├── cdp_client.hpp      # WebSocket JSON-RPC client (sync API)
    ├── cdp_client.cpp      # IXWebSocket-backed implementation
    ├── browser_launcher.hpp
    ├── browser_launcher.cpp
    ├── output.hpp          # OutputFormatter: table/json/yaml
    ├── output.cpp
    └── commands.hpp        # High-level command implementations
    └── commands.cpp
```

## Troubleshooting

### `cdp-cli: launch failed: browser did not expose CDP at port N within 15 seconds`

The browser binary was found and started, but the HTTP `/json/version`
endpoint didn't come up in time. Possible causes:

- The browser is already running with a different user data dir (close it first).
- An antivirus or sandbox is blocking the debug port.
- The browser requires extra startup time on first launch with a fresh profile
  (try increasing the timeout in `browser_launcher.cpp`).

### `cdp-cli: cannot connect to browser WebSocket: ws://...`

The HTTP discovery endpoint responded but the WebSocket upgrade failed.
On recent Chrome/Edge (v124+) this is the Origin-header check; the CMake
build applies a small patch to IXWebSocket that lets cdp-cli suppress the
Origin header. If you see HTTP 403 here, make sure the patch was applied
(look for `cdp-cli: patched IXWebSocket handshake` in the CMake configure
output).

### Port already in use

Pass `--port <different-port>` to `launch`, or kill whatever is using
`9222`.

### Browser not found

`launch --browser auto` searches a few well-known paths. If you have
Chrome/Edge installed elsewhere, pass the absolute path via
`--profile` is *not* it — instead use your shell to start the browser
manually and let cdp-cli connect to it:

```bash
/path/to/your/chrome --remote-debugging-port=9222 --user-data-dir=/tmp/x
cdp-cli --port 9222 version
```

## Limitations / future work

- No TLS support (only `ws://`, not `wss://`). CDP on localhost doesn't need it.
- No interactive REPL or `--watch` event-stream mode.
- The CdpClient opens a new WebSocket per command. For high-throughput
  scripting, a persistent session mode would be more efficient.
- Linux/macOS paths for `find_browser` cover the common cases but not
  Snap/Flatpak browser installs.
