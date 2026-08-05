# CDP-CLI Domain Architecture Refactor — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Refactor cdp-cli so adding a new CDP domain (Page, Network, DOM, …) costs **3 files + 1 line in main.cpp**, by extracting a `BaseDomain` + per-domain wrapper pattern and a `run_cmd` helper that eliminates the per-command try/catch/print boilerplate.

**Architecture:** Borrowed from `D:/WKSP/1my/cdp-docs/examples/browser` (Python reference):
- **Layers (bottom→top):** `platform` → `discovery` + `cdp_client` → `session` → `domains/*` + `cmd_runner` → `cli/*` + `main`.
- **Per-domain file:** each CDP domain gets `domains/<name>.{hpp,cpp}` exposing a `XDomain` class (subclass of `BaseDomain`) + a `register_X_commands(CLI::App&, std::shared_ptr<Context>)` registration function. main.cpp only calls the registrars.
- **No typed result structs** (YAGNI). Domain methods return `nlohmann::json`; CLI formats it. Can add typed structs later if needed.
- **CLI11 callbacks** drive dispatch (no if-got chain in main.cpp).

**Tech Stack:** C++17, CMake ≥ 3.15, nlohmann/json v3.11.3, IXWebSocket v11.4.6, CLI11 v2.4.2.

---

## Design Decisions (LOCKED)

### D1. Domain methods return `nlohmann::json`, not typed structs
Rationale: CLI formats results anyway; typed structs double the per-domain code. Reference Python project uses Pydantic because it has async iteration + programmatic users; the C++ CLI has neither.

### D2. `BaseDomain` is header-only (no .cpp)
```cpp
// domains/base.hpp
class BaseDomain {
public:
    BaseDomain(CdpClient& client, std::string domain_name)
        : client_(client), domain_(std::move(domain_name)) {}
    nlohmann::json send(const std::string& method,
                        const nlohmann::json& params = nlohmann::json::object()) {
        std::string full = domain_.empty() ? method : (domain_ + "." + method);
        return client_.send(full, params);
    }
    CdpClient& client() noexcept { return client_; }
protected:
    CdpClient& client_;
    std::string domain_;
};
```
`CdpClient::send` is declared in `cdp_client.hpp`, so inline `BaseDomain::send` resolves at link time.

### D3. `run_cmd` helper signature
```cpp
struct TableSpec {
    std::vector<std::string> headers;
    std::vector<std::function<std::string(const nlohmann::json&)>> extractors;
    std::string array_field;  // "" → single row from result; else iterate result[array_field]
};

int run_cmd(const Context& ctx,
            const std::string& method_name,           // for error messages
            std::function<nlohmann::json()> fn,       // builds client + calls domain method
            std::optional<TableSpec> table = std::nullopt);
```
Behavior:
1. `try { result = fn(); } catch (CdpError& e) { cerr; return CdpMethodError; } catch (PlatformError& e) { cerr; return ConnectionError; } catch (std::exception& e) { cerr; return IOError; }`
2. If `ctx.format == Format::Table && table`: render table from result; else `print(ctx, result)`.
3. Return `ExitCode::OK`.

### D4. `SessionContext` — NOT a class, free functions in `session.hpp`
Rationale: each command currently opens a fresh WebSocket (stateless). A class would just wrap a `unique_ptr<CdpClient>`. Free functions are simpler:
```cpp
std::unique_ptr<CdpClient> connect_to_page(const Context& ctx, bool enable_page_domain = false);
std::unique_ptr<CdpClient> connect_to_browser(const Context& ctx);
std::string normalize_ws_url(const std::string& url);  // ws://127.0.0.1 → ws://localhost
```

### D5. CLI dispatch via CLI11 callbacks + shared `CommandResult`
```cpp
struct CommandResult { int code = 0; bool ran = false; };
auto result = std::make_shared<CommandResult>();
// each subcommand callback:
nav->callback([result, ctx, &nav_url, nav_timeout]() {
    result->code = run_cmd(*ctx, "Page.navigate", [&](){ /*...*/ }, TableSpec{...});
    result->ran = true;
});
try { app.parse(argc, argv); } catch (const CLI::ParseError& e) { return app.exit(e); }
return result->code;
```
Note: callback captures `ctx` (shared_ptr) — survives CLI11's deferred execution.

### D6. Errors consolidated in `errors.hpp`
Move `CdpError` out of `cdp_client.hpp` and `PlatformError` out of `platform.hpp` into a single `errors.hpp`. Both headers `#include "errors.hpp"` for backwards-compat with internal includes.

### D7. `http_client` renamed to `discovery`
The file currently mixes raw HTTP (`http_get`, `HttpResponse`) with CDP discovery concepts (`TargetInfo`, `find_target`, `list_targets`, `browser_ws_url`). Rename file to `discovery.{hpp,cpp}`. Keep `http_get` / `HttpResponse` as implementation detail (private in .cpp or in `discovery.hpp` since `browser_launcher.cpp` also uses `http_get`).

**Decision:** Keep `http_get` public in `discovery.hpp` (browser_launcher.cpp needs it).

### D8. `write_binary_file` moves from `output` to `platform`
It's file I/O, not output formatting. `platform.hpp` already has `write_file` (text) — add `write_binary_file` next to it.

---

## File Structure Map

### New files
| Path | Responsibility |
|---|---|
| `src/errors.hpp` | `CdpError`, `PlatformError` (header-only, no .cpp) |
| `src/session.hpp` | `connect_to_page`, `connect_to_browser`, `normalize_ws_url` |
| `src/session.cpp` | Implementation |
| `src/cmd_runner.hpp` | `TableSpec`, `run_cmd` declarations |
| `src/cmd_runner.cpp` | Implementation |
| `src/domains/base.hpp` | `BaseDomain` (header-only) |
| `src/domains/browser.hpp` | `BrowserDomain` + `register_browser_commands` |
| `src/domains/browser.cpp` | impl |
| `src/domains/target.hpp` | `TargetDomain` + `register_target_commands` (also handles `tabs list` HTTP discovery) |
| `src/domains/target.cpp` | impl |
| `src/domains/page.hpp` | `PageDomain` + `register_page_commands` |
| `src/domains/page.cpp` | impl |
| `src/domains/runtime.hpp` | `RuntimeDomain` + `register_runtime_commands` |
| `src/domains/runtime.cpp` | impl |
| `src/domains/network.hpp` | `NetworkDomain` + `register_network_commands` |
| `src/domains/network.cpp` | impl |
| `src/domains/dom.hpp` | `DomDomain` + `register_dom_commands` (cmd_click orchestrates DOM + Input) |
| `src/domains/dom.cpp` | impl |
| `src/cli/passthrough.hpp` | `register_passthrough_commands` (cmd_send + cmd_wait — generic, no domain) |
| `src/cli/passthrough.cpp` | impl |
| `src/cli/lifecycle.hpp` | `register_lifecycle_commands` (cmd_launch + cmd_shutdown — no CDP) |
| `src/cli/lifecycle.cpp` | impl |

### Modified files
| Path | Change |
|---|---|
| `src/main.cpp` | Rewrite to use registration pattern + `CommandResult` shared state |
| `src/cdp_client.hpp` | `#include "errors.hpp"` instead of defining `CdpError` inline |
| `src/platform.hpp` | Add `write_binary_file` declaration; `#include "errors.hpp"` |
| `src/platform.cpp` | Add `write_binary_file` impl (moved from output.cpp) |
| `src/output.hpp` | Remove `write_binary_file` declaration |
| `src/output.cpp` | Remove `write_binary_file` impl |
| `src/browser_launcher.cpp` | `#include "discovery.hpp"` (was `http_client.hpp`); use `http_get` |
| `CMakeLists.txt` | Update source list + add subdirs |

### Renamed files
| Old | New |
|---|---|
| `src/http_client.{hpp,cpp}` | `src/discovery.{hpp,cpp}` |

### Deleted files
| Path | Reason |
|---|---|
| `src/commands.hpp` | All declarations moved to `domains/*` and `cli/*` |
| `src/commands.cpp` | All implementations moved to `domains/*` and `cli/*` |

---

## Build & Verification

**Per-task verification** (no test framework exists in this project):
```bat
:: Windows MSVC (assumed; adjust if you use MinGW)
cmake --build build --config Release 2>&1 | findstr /i error
:: Expect: no errors. Exit code 0.
```

If CMake hasn't been configured yet:
```bat
cmake -B build -S . -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

**LSP diagnostics** on changed files (use `lsp_diagnostics` tool with severity=error).

**Final smoke test** (Task 17): run the CLI against a real browser and exercise all 17 commands — verify identical output to pre-refactor behavior.

---

## Task 1: Create `errors.hpp` + re-route existing error types

**Files:**
- Create: `src/errors.hpp`
- Modify: `src/cdp_client.hpp` (remove `CdpError` definition; add `#include "errors.hpp"`)
- Modify: `src/platform.hpp` (remove `PlatformError` definition; add `#include "errors.hpp"`)

- [ ] **Step 1: Write `src/errors.hpp`**

```cpp
// errors.hpp — unified error hierarchy for cdp-cli
#pragma once

#include <stdexcept>
#include <string>

namespace cdpcli {

// CDP-level error: bad method response, connection drop, timeout, etc.
class CdpError : public std::runtime_error {
public:
    explicit CdpError(const std::string& msg) : std::runtime_error(msg) {}
};

// Platform-level error: process spawn, file I/O, browser not found, etc.
class PlatformError : public std::runtime_error {
public:
    explicit PlatformError(const std::string& msg) : std::runtime_error(msg) {}
};

} // namespace cdpcli
```

- [ ] **Step 2: Edit `src/cdp_client.hpp`**

Remove lines 22-25 (the `CdpError` class definition). Add at top, after `#pragma once`:
```cpp
#include "errors.hpp"
```

- [ ] **Step 3: Edit `src/platform.hpp`**

Remove lines 32-35 (the `PlatformError` class definition). Add at top, after `#pragma once`:
```cpp
#include "errors.hpp"
```

- [ ] **Step 4: Verify build**

```bat
cmake --build build --config Release
```
Expected: builds successfully (no source code logic changed, only header reorganization).

- [ ] **Step 5: Run LSP diagnostics** on `errors.hpp`, `cdp_client.hpp`, `platform.hpp`.

- [ ] **Step 6: Commit**
```bat
git add src/errors.hpp src/cdp_client.hpp src/platform.hpp
git commit -m "refactor: extract CdpError and PlatformError into errors.hpp"
```

---

## Task 2: Rename `http_client` → `discovery` + move `write_binary_file`

**Files:**
- Rename: `src/http_client.hpp` → `src/discovery.hpp`
- Rename: `src/http_client.cpp` → `src/discovery.cpp`
- Modify: `src/browser_launcher.cpp` (`#include "http_client.hpp"` → `#include "discovery.hpp"`)
- Modify: `src/commands.cpp` (`#include "http_client.hpp"` → `#include "discovery.hpp"`)
- Modify: `src/output.hpp` (remove `write_binary_file` declaration)
- Modify: `src/output.cpp` (remove `write_binary_file` impl)
- Modify: `src/platform.hpp` (add `write_binary_file` declaration)
- Modify: `src/platform.cpp` (add `write_binary_file` impl, moved from output.cpp)
- Modify: `CMakeLists.txt` (`http_client.cpp` → `discovery.cpp`)

- [ ] **Step 1: Use `git mv` to rename files** (preserves history)
```bat
git mv src/http_client.hpp src/discovery.hpp
git mv src/http_client.cpp src/discovery.cpp
```

- [ ] **Step 2: Update file header comment in `src/discovery.hpp`**
```cpp
// discovery.hpp — CDP HTTP discovery: /json/version and /json/list,
//   plus minimal HTTP/1.1 GET for localhost.
```

- [ ] **Step 3: Update `#include` in `src/browser_launcher.cpp`**
Change `#include "http_client.hpp"` to `#include "discovery.hpp"`.

- [ ] **Step 4: Update `#include` in `src/commands.cpp`**
Change `#include "http_client.hpp"` to `#include "discovery.hpp"`.

- [ ] **Step 5: Move `write_binary_file` from output to platform**

In `src/output.hpp`, remove lines 45-46 (the `write_binary_file` declaration). Also remove `#include "platform.hpp"` from output.cpp if it was only there for that — actually keep it (output.cpp uses `PlatformError`).

In `src/output.cpp`, remove lines 283-295 (the `write_binary_file` impl).

In `src/platform.hpp`, add after `write_file`:
```cpp
// Write raw bytes to a file (binary mode). Creates parent directories.
void write_binary_file(const std::filesystem::path& path,
                       const unsigned char* data, size_t size);
```
(Use `std::filesystem::path` to match `write_file` style — the old signature used `const std::string&`; we'll update callers in commands.cpp during migration.)

In `src/platform.cpp`, add at end (before `}` closing namespace):
```cpp
void write_binary_file(const std::filesystem::path& path,
                       const unsigned char* data, size_t size) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw PlatformError("cannot open file for writing: " + path.string());
    if (size > 0) {
        out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    if (!out) throw PlatformError("write failed: " + path.string());
}
```

- [ ] **Step 6: Update callers of `write_binary_file`** (commands.cpp lines 303 and 341)
The old signature was `(const std::string&, const unsigned char*, size_t)`. New signature takes `std::filesystem::path`. Change call sites:
```cpp
// old: write_binary_file(out_path, bytes.data(), bytes.size());
// new: write_binary_file(std::filesystem::path(out_path), bytes.data(), bytes.size());
```
Apply to both `cmd_screenshot` (commands.cpp:303) and `cmd_pdf` (commands.cpp:341).

- [ ] **Step 7: Update `CMakeLists.txt`** line 96
```cmake
src/http_client.cpp   →   src/discovery.cpp
```

- [ ] **Step 8: Verify build**
```bat
cmake --build build --config Release
```

- [ ] **Step 9: Commit**
```bat
git add -A
git commit -m "refactor: rename http_client to discovery, move write_binary_file to platform"
```

---

## Task 3: Create `session.{hpp,cpp}` — extract connection helpers from commands.cpp

**Files:**
- Create: `src/session.hpp`
- Create: `src/session.cpp`
- Modify: `src/commands.cpp` (remove `connect_to_page_target` + `connect_to_browser`, add `#include "session.hpp"`)
- Modify: `CMakeLists.txt` (add `src/session.cpp`)

- [ ] **Step 1: Write `src/session.hpp`**

```cpp
// session.hpp — connection lifecycle for a single CDP command.
// Hides HTTP discovery + ws://127.0.0.1→ws://localhost normalization +
// Page.enable side-effect.
#pragma once

#include "cdp_client.hpp"
#include "commands_fwd.hpp"  // forward decl of Context (see Task 3a below)

#include <memory>
#include <string>

namespace cdpcli {

// Normalize ws://127.0.0.1:PORT/... → ws://localhost:PORT/...
// Recent Chrome/Edge rejects raw-IP Host header on WS upgrade.
std::string normalize_ws_url(const std::string& url);

// Connect to a page-level target. Resolves ctx.target_spec via /json/list,
// connects to its webSocketDebuggerUrl. If enable_page_domain, calls
// Page.enable after connecting. Throws CdpError on failure.
std::unique_ptr<CdpClient> connect_to_page(const Context& ctx,
                                           bool enable_page_domain = false);

// Connect to the browser-level endpoint (/devtools/browser).
// Throws CdpError on failure.
std::unique_ptr<CdpClient> connect_to_browser(const Context& ctx);

} // namespace cdpcli
```

**Note on `commands_fwd.hpp`**: We don't want `session.hpp` to depend on `commands.hpp` (which itself depends on lots of things). Instead, since `Context` is currently defined in `commands.hpp`, we need to extract it. Do that as Task 3a below.

- [ ] **Step 3a (do this first): Extract `Context` to `src/context.hpp`**

Create `src/context.hpp`:
```cpp
// context.hpp — global CLI context shared across all subcommand callbacks.
#pragma once

#include "output.hpp"  // for Format

#include <string>

namespace cdpcli {

struct Context {
    std::string host = "127.0.0.1";
    int port = 9222;
    std::string target_spec;   // "" = first page; otherwise id or url-substring
    Format format = Format::Table;
    bool pretty = true;
    bool verbose = false;
};

} // namespace cdpcli
```

In `src/commands.hpp`:
- Remove the `Context` struct definition (lines 16-24).
- Add `#include "context.hpp"` at top.
- Keep `print`, `print_table`, `ExitCode`, `cmd_*` declarations for now (they'll migrate in later tasks).

- [ ] **Step 2: Update `src/session.hpp`** — replace `#include "commands_fwd.hpp"` with `#include "context.hpp"`. Final session.hpp:

```cpp
#pragma once

#include "cdp_client.hpp"
#include "context.hpp"

#include <memory>
#include <string>

namespace cdpcli {

std::string normalize_ws_url(const std::string& url);

std::unique_ptr<CdpClient> connect_to_page(const Context& ctx,
                                           bool enable_page_domain = false);

std::unique_ptr<CdpClient> connect_to_browser(const Context& ctx);

} // namespace cdpcli
```

- [ ] **Step 3: Write `src/session.cpp`** (move implementation from commands.cpp:32-82)

```cpp
// session.cpp — connection lifecycle implementation
#include "session.hpp"

#include "discovery.hpp"  // find_target, browser_ws_url

#include <cstring>

namespace cdpcli {

std::string normalize_ws_url(const std::string& url) {
    const std::string prefix = "ws://127.0.0.1";
    if (url.rfind(prefix, 0) == 0) {
        std::string out = url;
        out.replace(0, prefix.size(), "ws://localhost");
        return out;
    }
    return url;
}

std::unique_ptr<CdpClient> connect_to_page(const Context& ctx,
                                           bool enable_page_domain) {
    auto target = find_target(ctx.host, ctx.port, ctx.target_spec);
    if (target.ws_url.empty()) {
        throw CdpError("no CDP page target found" +
                       (ctx.target_spec.empty() ? "" :
                        " matching: " + ctx.target_spec));
    }
    std::string ws_url = normalize_ws_url(target.ws_url);
    if (ctx.verbose) {
        std::cerr << "[cdp-cli] connecting to page target: " << target.url
                  << " (" << target.id << ") ws=" << ws_url << "\n";
    }
    auto client = std::make_unique<CdpClient>(ws_url);
    ConnectOptions co;
    co.timeout = std::chrono::seconds(5);
    if (!client->connect(co)) {
        throw CdpError("cannot connect to WebSocket: " + ws_url);
    }
    if (enable_page_domain) {
        client->send("Page.enable");
    }
    return client;
}

std::unique_ptr<CdpClient> connect_to_browser(const Context& ctx) {
    auto url = browser_ws_url(ctx.host, ctx.port);
    if (url.empty()) {
        throw CdpError("browser endpoint not reachable at " + ctx.host + ":" +
                       std::to_string(ctx.port));
    }
    std::string url_local = normalize_ws_url(url);
    if (ctx.verbose) {
        std::cerr << "[cdp-cli] connecting to browser endpoint: " << url_local << "\n";
    }
    auto client = std::make_unique<CdpClient>(url_local);
    ConnectOptions co;
    co.timeout = std::chrono::seconds(5);
    if (!client->connect(co)) {
        throw CdpError("cannot connect to browser WebSocket: " + url_local);
    }
    return client;
}

} // namespace cdpcli
```

- [ ] **Step 4: Remove `connect_to_page_target` + `connect_to_browser` from `src/commands.cpp`** (lines 32-82) and remove the duplicate `#include <cstring>` if now unused.

- [ ] **Step 5: Update `src/commands.cpp` top includes**

```cpp
#include "commands.hpp"
#include "session.hpp"  // NEW

#include <atomic>
// ... existing includes
```

- [ ] **Step 6: Update commands.cpp callers** — replace `connect_to_page_target(ctx, ...)` with `connect_to_page(ctx, ...)`. There are 8 call sites (lines 191, 220, 238, 286, 328, 363, 406, 426, 442, 493). Use ast_grep_replace or manual edits.

Manual list (search for `connect_to_page_target` and `connect_to_browser`):
- `commands.cpp:90` (`cmd_version`): `connect_to_browser(ctx)` — unchanged name
- `commands.cpp:142` (`cmd_tabs_new`): `connect_to_browser(ctx)` — unchanged
- `commands.cpp:160` (`cmd_tabs_close`): `connect_to_browser(ctx)` — unchanged
- `commands.cpp:173` (`cmd_tabs_activate`): `connect_to_browser(ctx)` — unchanged
- `commands.cpp:191` (`cmd_navigate`): `connect_to_page_target(ctx, true)` → `connect_to_page(ctx, true)`
- `commands.cpp:220` (`cmd_reload`): `connect_to_page_target(ctx, true)` → `connect_to_page(ctx, true)`
- `commands.cpp:238` (`cmd_eval`): `connect_to_page_target(ctx)` → `connect_to_page(ctx)`
- `commands.cpp:286` (`cmd_screenshot`): `connect_to_page_target(ctx)` → `connect_to_page(ctx)`
- `commands.cpp:328` (`cmd_pdf`): `connect_to_page_target(ctx)` → `connect_to_page(ctx)`
- `commands.cpp:363` (`cmd_cookies_get`): `connect_to_page_target(ctx)` → `connect_to_page(ctx)`
- `commands.cpp:406` (`cmd_cookies_set`): `connect_to_page_target(ctx)` → `connect_to_page(ctx)`
- `commands.cpp:426` (`cmd_cookies_clear`): `connect_to_page_target(ctx)` → `connect_to_page(ctx)`
- `commands.cpp:442` (`cmd_click`): `connect_to_page_target(ctx)` → `connect_to_page(ctx)`
- `commands.cpp:493` (`cmd_wait`): `connect_to_page_target(ctx)` → `connect_to_page(ctx)`
- `commands.cpp:557` (`cmd_send`): both `connect_to_browser(ctx)` and `connect_to_page_target(ctx)` → `connect_to_page(ctx)`

Also remove the declarations from `src/commands.hpp` (lines 26-35).

- [ ] **Step 7: Update `CMakeLists.txt`** — add `src/session.cpp` to the source list.

- [ ] **Step 8: Verify build**
```bat
cmake --build build --config Release
```

- [ ] **Step 9: Run LSP diagnostics** on `session.hpp`, `session.cpp`, `context.hpp`, `commands.hpp`, `commands.cpp`.

- [ ] **Step 10: Commit**
```bat
git add -A
git commit -m "refactor: extract connection helpers into session.{hpp,cpp}; extract Context to context.hpp"
```

---

## Task 4: Create `domains/base.hpp` (header-only `BaseDomain`)

**Files:**
- Create: `src/domains/base.hpp`

- [ ] **Step 1: Create directory `src/domains/`**

- [ ] **Step 2: Write `src/domains/base.hpp`**

```cpp
// domains/base.hpp — base class for all CDP domain wrappers.
//
// Subclasses set `domain_` to the CDP domain name (e.g. "Page") and call
// `send("navigate", {...})` — the base prepends "Page." automatically.
// Method names mirror CDP command names (camelCase) for trivial mapping.
#pragma once

#include "../cdp_client.hpp"
#include "../errors.hpp"

#include <nlohmann/json.hpp>
#include <string>

namespace cdpcli::domains {

class BaseDomain {
public:
    BaseDomain(CdpClient& client, std::string domain_name)
        : client_(client), domain_(std::move(domain_name)) {}

    // Send a CDP command. `method` is the command part (e.g. "navigate");
    // the domain prefix is applied automatically.
    nlohmann::json send(const std::string& method,
                        const nlohmann::json& params = nlohmann::json::object()) {
        std::string full = domain_.empty() ? method : (domain_ + "." + method);
        return client_.send(full, params);
    }

    // Access the underlying client (for wait_for_event, on_event, etc.)
    CdpClient& client() noexcept { return client_; }

protected:
    CdpClient& client_;
    std::string domain_;
};

} // namespace cdpcli::domains
```

- [ ] **Step 3: Verify build** (header-only, no CMake change yet; just check it compiles by including it in commands.cpp temporarily)

Actually skip the temp include; the next task will use it. Just verify LSP diagnostics on `base.hpp` are clean.

- [ ] **Step 4: Commit**
```bat
git add src/domains/base.hpp
git commit -m "feat: add BaseDomain class for per-domain wrappers"
```

---

## Task 5: Create `cmd_runner.{hpp,cpp}` — `run_cmd` + `TableSpec`

**Files:**
- Create: `src/cmd_runner.hpp`
- Create: `src/cmd_runner.cpp`
- Modify: `CMakeLists.txt` (add `src/cmd_runner.cpp`)

- [ ] **Step 1: Write `src/cmd_runner.hpp`**

```cpp
// cmd_runner.hpp — eliminates per-command try/catch + print boilerplate.
#pragma once

#include "context.hpp"
#include "errors.hpp"

#include <nlohmann/json.hpp>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cdpcli {

// Describes how to render a JSON result as a table.
// `headers` and `extractors` must have the same length.
// `array_field`:
//   - "" (default): single row; each extractor receives the result object
//   - otherwise: iterate result[array_field]; each extractor receives one element
struct TableSpec {
    std::vector<std::string> headers;
    std::vector<std::function<std::string(const nlohmann::json&)>> extractors;
    std::string array_field;
};

// Run a command implementation, handling:
//   - try/catch for CdpError/PlatformError/std::exception
//   - Format-aware output (Table → render TableSpec; Json/Yaml → print JSON)
//   - Exit code mapping
// `method_name` is used in error messages (e.g. "Page.navigate").
// `fn` is called to produce the result; it should build the client + call the
// domain method.
// `table` is the optional table layout for Format::Table.
int run_cmd(const Context& ctx,
            const std::string& method_name,
            std::function<nlohmann::json()> fn,
            std::optional<TableSpec> table = std::nullopt);

} // namespace cdpcli
```

- [ ] **Step 2: Write `src/cmd_runner.cpp`**

```cpp
// cmd_runner.cpp — run_cmd implementation
#include "cmd_runner.hpp"

#include "output.hpp"

#include <iostream>
#include <vector>

namespace cdpcli {

int run_cmd(const Context& ctx,
            const std::string& method_name,
            std::function<nlohmann::json()> fn,
            std::optional<TableSpec> table) {
    nlohmann::json result;
    try {
        result = fn();
    } catch (const CdpError& e) {
        std::cerr << "cdp-cli: " << method_name << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::CdpMethodError);
    } catch (const PlatformError& e) {
        std::cerr << "cdp-cli: " << e.what() << "\n";
        return static_cast<int>(ExitCode::ConnectionError);
    } catch (const std::exception& e) {
        std::cerr << "cdp-cli: " << method_name << " failed: " << e.what() << "\n";
        return static_cast<int>(ExitCode::IOError);
    }

    if (ctx.format == Format::Table && table.has_value()) {
        const auto& spec = *table;
        std::vector<std::vector<std::string>> rows;
        if (spec.array_field.empty()) {
            // Single row from the result object.
            std::vector<std::string> row;
            row.reserve(spec.extractors.size());
            for (const auto& ex : spec.extractors) row.push_back(ex(result));
            rows.push_back(std::move(row));
        } else {
            // Iterate result[array_field] as an array of objects.
            auto arr = result.value(spec.array_field, nlohmann::json::array());
            for (const auto& el : arr) {
                std::vector<std::string> row;
                row.reserve(spec.extractors.size());
                for (const auto& ex : spec.extractors) row.push_back(ex(el));
                rows.push_back(std::move(row));
            }
        }
        print_table(ctx, spec.headers, rows);
    } else {
        print(ctx, result);
    }
    return static_cast<int>(ExitCode::OK);
}

} // namespace cdpcli
```

**Note:** `print` and `print_table` are still in `commands.{hpp,cpp}` for now. They'll move to `output` or `cmd_runner` later. For now, `cmd_runner.cpp` includes `commands.hpp` to get them — wait, actually `commands.hpp` includes lots of stuff. Let me reconsider.

**Better approach:** Move `print` and `print_table` to `output.{hpp,cpp}` (they're just thin wrappers around `OutputFormatter`). Then `cmd_runner.cpp` only needs `#include "output.hpp"`.

- [ ] **Step 2b: Move `print` and `print_table` to output**

In `src/output.hpp`, add:
```cpp
// Convenience: print using a Context's format/pretty settings.
void print(const Context& ctx, const nlohmann::json& data);
void print_table(const Context& ctx,
                 const std::vector<std::string>& headers,
                 const std::vector<std::vector<std::string>>& rows);
```
This requires `output.hpp` to know about `Context` — so add `#include "context.hpp"` in output.hpp.

In `src/output.cpp`, add:
```cpp
void print(const Context& ctx, const nlohmann::json& data) {
    OutputFormatter(ctx.format, ctx.pretty).print(data);
}
void print_table(const Context& ctx,
                const std::vector<std::string>& headers,
                const std::vector<std::vector<std::string>>& rows) {
    OutputFormatter(ctx.format, ctx.pretty).print_table(headers, rows);
}
```

In `src/commands.hpp`, remove the `print`/`print_table` declarations (lines 37-41).
In `src/commands.cpp`, remove the `print`/`print_table` definitions (lines 18-28).

- [ ] **Step 3: Update `src/cmd_runner.cpp`** — replace `#include "output.hpp"` (already there) and use `print`/`print_table` from output.hpp.

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/cmd_runner.cpp`.

- [ ] **Step 5: Verify build**
```bat
cmake --build build --config Release
```

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: add run_cmd helper + TableSpec; move print/print_table to output"
```

---

## Task 6: Migrate `Browser` domain — `domains/browser.{hpp,cpp}`

**Files:**
- Create: `src/domains/browser.hpp`
- Create: `src/domains/browser.cpp`
- Modify: `src/commands.hpp` (remove `cmd_version` declaration)
- Modify: `src/commands.cpp` (remove `cmd_version` impl)
- Modify: `CMakeLists.txt` (add `src/domains/browser.cpp`)

- [ ] **Step 1: Write `src/domains/browser.hpp`**

```cpp
// domains/browser.hpp — CDP Browser domain wrapper + CLI registration.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>

namespace cdpcli::domains {

class BrowserDomain : public BaseDomain {
public:
    explicit BrowserDomain(CdpClient& client)
        : BaseDomain(client, "Browser") {}

    nlohmann::json get_version() { return send("getVersion"); }
    nlohmann::json close()       { return send("close"); }
    nlohmann::json crash()       { return send("crash"); }
};

// Register `version` subcommand (Browser.getVersion).
void register_browser_commands(CLI::App& app,
                                std::shared_ptr<Context> ctx);

} // namespace cdpcli::domains
```

- [ ] **Step 2: Write `src/domains/browser.cpp`**

```cpp
// domains/browser.cpp — Browser domain CLI registration.
#include "browser.hpp"

#include "../session.hpp"

namespace cdpcli::domains {

void register_browser_commands(CLI::App& app, std::shared_ptr<Context> ctx) {
    app.add_subcommand("version",
        "Show browser version (calls Browser.getVersion)")
        ->callback([ctx]() {
            int code = run_cmd(*ctx, "Browser.getVersion", [&]() {
                auto client = connect_to_browser(*ctx);
                BrowserDomain d(*client);
                return d.get_version();
            }, TableSpec{
                {"product", "protocol", "userAgent", "jsVersion", "revision"},
                {
                    [](const nlohmann::json& r){ return r.value("product",""); },
                    [](const nlohmann::json& r){ return r.value("protocolVersion",""); },
                    [](const nlohmann::json& r){ return r.value("userAgent",""); },
                    [](const nlohmann::json& r){ return r.value("jsVersion",""); },
                    [](const nlohmann::json& r){ return r.value("revision",""); },
                },
            });
            // Stash exit code somewhere — see Task 14 for CommandResult wiring.
            (void)code;
        });
}

} // namespace cdpcli::domains
```

**Note:** The `(void)code;` is a placeholder — Task 14 will introduce a `CommandResult` shared state that the callback writes to. For now, this builds but doesn't propagate exit codes. Acceptable intermediate state since we'll wire it up before deleting commands.cpp.

Actually, to make this work end-to-end without breaking existing behavior, let me have `register_*_commands` take a `std::shared_ptr<CommandResult>` too. Update signature:

```cpp
struct CommandResult { int code = 0; bool ran = false; };
void register_browser_commands(CLI::App& app,
                                std::shared_ptr<Context> ctx,
                                std::shared_ptr<CommandResult> result);
```

Put `CommandResult` in `src/context.hpp` (alongside `Context`).

- [ ] **Step 2b: Update `src/context.hpp`** to add `CommandResult`:
```cpp
struct CommandResult {
    int code = 0;
    bool ran = false;
};
```

- [ ] **Step 2c: Update `browser.hpp` signature** to take `std::shared_ptr<CommandResult>`:
```cpp
void register_browser_commands(CLI::App& app,
                                std::shared_ptr<Context> ctx,
                                std::shared_ptr<CommandResult> result);
```

- [ ] **Step 2d: Update `browser.cpp` callback** to write to `result`:
```cpp
->callback([ctx, result]() {
    result->code = run_cmd(*ctx, "Browser.getVersion", [&]() {
        auto client = connect_to_browser(*ctx);
        BrowserDomain d(*client);
        return d.get_version();
    }, TableSpec{ /*...*/ });
    result->ran = true;
});
```

- [ ] **Step 3: Remove `cmd_version` from `src/commands.{hpp,cpp}`**

In `src/commands.hpp`, remove line 56 (`int cmd_version(const Context& ctx);`).
In `src/commands.cpp`, remove lines 84-110 (the `cmd_version` impl block).

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/domains/browser.cpp`.

- [ ] **Step 5: Verify build**
```bat
cmake --build build --config Release
```
Expected: builds, but `version` subcommand won't yet dispatch (main.cpp still has the old if-got chain). That's fine — Task 14 wires main.cpp.

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: migrate Browser domain (cmd_version) to domains/browser"
```

---

## Task 7: Migrate `Target` domain — `domains/target.{hpp,cpp}` (cmd_tabs_*)

**Files:**
- Create: `src/domains/target.hpp`
- Create: `src/domains/target.cpp`
- Modify: `src/commands.hpp` (remove `cmd_tabs_*` declarations)
- Modify: `src/commands.cpp` (remove `cmd_tabs_*` impl)
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write `src/domains/target.hpp`**

```cpp
// domains/target.hpp — CDP Target domain wrapper + CLI registration.
// Also handles `tabs list` which is HTTP discovery (not a CDP method).
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>

namespace cdpcli::domains {

class TargetDomain : public BaseDomain {
public:
    explicit TargetDomain(CdpClient& client)
        : BaseDomain(client, "Target") {}

    nlohmann::json create_target(const std::string& url) {
        return send("createTarget", {{"url", url}});
    }
    nlohmann::json close_target(const std::string& target_id) {
        return send("closeTarget", {{"targetId", target_id}});
    }
    nlohmann::json activate_target(const std::string& target_id) {
        return send("activateTarget", {{"targetId", target_id}});
    }
};

void register_target_commands(CLI::App& app,
                              std::shared_ptr<Context> ctx,
                              std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
```

- [ ] **Step 2: Write `src/domains/target.cpp`**

```cpp
// domains/target.cpp — Target domain CLI registration.
#include "target.hpp"

#include "../discovery.hpp"  // list_targets
#include "../session.hpp"

namespace cdpcli::domains {

void register_target_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                              std::shared_ptr<CommandResult> result) {
    auto* tabs = app.add_subcommand("tabs", "List and operate on browser targets");
    tabs->require_subcommand(0, 1);

    // tabs list (HTTP /json/list)
    auto* tabs_list = tabs->add_subcommand("list", "List all targets");
    tabs_list->alias("ls");
    tabs_list->callback([ctx, result]() {
        // Special: doesn't use CDP — uses HTTP /json/list directly.
        try {
            auto targets = list_targets(ctx->host, ctx->port);
            if (ctx->format != Format::Table) {
                nlohmann::json arr = nlohmann::json::array();
                for (const auto& t : targets) {
                    arr.push_back({
                        {"id", t.id}, {"type", t.type}, {"title", t.title},
                        {"url", t.url}, {"webSocketDebuggerUrl", t.ws_url},
                    });
                }
                print(*ctx, arr);
            } else {
                std::vector<std::vector<std::string>> rows;
                for (const auto& t : targets) {
                    rows.push_back({t.id, t.type, t.title, t.url});
                }
                print_table(*ctx, {"id", "type", "title", "url"}, rows);
            }
            result->code = 0;
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: tabs list failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // tabs new <url>
    std::string new_url;
    auto* tabs_new = tabs->add_subcommand("new", "Open a new tab/window");
    tabs_new->add_option("url", new_url, "Initial URL")->required();
    tabs_new->callback([ctx, result, &new_url]() {
        result->code = run_cmd(*ctx, "Target.createTarget", [&]() {
            auto client = connect_to_browser(*ctx);
            TargetDomain d(*client);
            return d.create_target(new_url);
        }, TableSpec{
            {"targetId"},
            { [](const nlohmann::json& r){ return r.value("targetId",""); } },
        });
        result->ran = true;
    });

    // tabs close <targetId>
    std::string close_id;
    auto* tabs_close = tabs->add_subcommand("close", "Close a target by id");
    tabs_close->add_option("targetId", close_id, "Target id")->required();
    tabs_close->callback([ctx, result, &close_id]() {
        result->code = run_cmd(*ctx, "Target.closeTarget", [&]() {
            auto client = connect_to_browser(*ctx);
            TargetDomain d(*client);
            return d.close_target(close_id);
        });
        result->ran = true;
    });

    // tabs activate <targetId>
    std::string activate_id;
    auto* tabs_activate = tabs->add_subcommand("activate", "Activate (focus) a target");
    tabs_activate->add_option("targetId", activate_id, "Target id")->required();
    tabs_activate->callback([ctx, result, &activate_id]() {
        result->code = run_cmd(*ctx, "Target.activateTarget", [&]() {
            auto client = connect_to_browser(*ctx);
            TargetDomain d(*client);
            return d.activate_target(activate_id);
        });
        result->ran = true;
    });
}

} // namespace cdpcli::domains
```

**Note:** `tabs list`'s subcommands (new_url, close_id, activate_id) capture by reference. This is safe because CLI11 parses synchronously before any callback fires; the variables live in the `register_target_commands` stack frame which is alive during `app.parse()`. (Same pattern as the original main.cpp.)

- [ ] **Step 3: Remove `cmd_tabs_list`, `cmd_tabs_new`, `cmd_tabs_close`, `cmd_tabs_activate` from `src/commands.{hpp,cpp}`**

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/domains/target.cpp`.

- [ ] **Step 5: Verify build**
```bat
cmake --build build --config Release
```

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: migrate Target domain (cmd_tabs_*) to domains/target"
```

---

## Task 8: Migrate `Page` domain — `domains/page.{hpp,cpp}` (navigate, reload, screenshot, pdf)

**Files:**
- Create: `src/domains/page.hpp`
- Create: `src/domains/page.cpp`
- Modify: `src/commands.{hpp,cpp}` (remove `cmd_navigate`, `cmd_reload`, `cmd_screenshot`, `cmd_pdf`)
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write `src/domains/page.hpp`**

```cpp
// domains/page.hpp — CDP Page domain wrapper + CLI registration.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <chrono>
#include <memory>
#include <string>

namespace cdpcli::domains {

class PageDomain : public BaseDomain {
public:
    explicit PageDomain(CdpClient& client)
        : BaseDomain(client, "Page") {}

    nlohmann::json navigate(const std::string& url) {
        return send("navigate", {{"url", url}});
    }
    nlohmann::json reload(bool ignore_cache = false) {
        nlohmann::json params;
        if (ignore_cache) params["ignoreCache"] = true;
        return send("reload", params);
    }
    nlohmann::json capture_screenshot(const std::string& format, int quality, bool fullpage) {
        nlohmann::json params = {{"format", format}};
        if (format == "jpeg") params["quality"] = quality;
        if (fullpage) {
            params["captureBeyondViewport"] = true;
            params["fromSurface"] = true;
        }
        return send("captureScreenshot", params);
    }
    nlohmann::json print_to_pdf(bool landscape, const std::string& paper_format) {
        nlohmann::json params;
        if (landscape) params["landscape"] = true;
        if (!paper_format.empty()) params["paperFormat"] = paper_format;
        params["printBackground"] = true;
        return send("printToPDF", params);
    }
};

void register_page_commands(CLI::App& app,
                            std::shared_ptr<Context> ctx,
                            std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
```

- [ ] **Step 2: Write `src/domains/page.cpp`**

```cpp
// domains/page.cpp — Page domain CLI registration.
#include "page.hpp"

#include "../session.hpp"
#include "../platform.hpp"  // base64_decode, write_binary_file
#include "../output.hpp"     // OutputFormatter (for binary stdout)

#include <chrono>
#include <future>
#include <string>

namespace cdpcli::domains {

void register_page_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                            std::shared_ptr<CommandResult> result) {
    // navigate <url> [--timeout <sec>]
    std::string nav_url; int nav_timeout = 30;
    auto* nav = app.add_subcommand("navigate", "Navigate the active target to a URL");
    nav->add_option("url", nav_url, "Destination URL")->required();
    nav->add_option("--timeout", nav_timeout, "Load timeout (seconds)")->capture_default_str();
    nav->callback([ctx, result, &nav_url, nav_timeout]() {
        // Special: kicks off Page.navigate in a thread, then waits for
        // Page.loadEventFired. Falls back if event already fired.
        try {
            auto client = connect_to_page(*ctx, /*enable_page=*/true);
            PageDomain d(*client);
            auto nav_future = std::async(std::launch::async, [&]() {
                return d.navigate(nav_url);
            });
            try {
                (void)d.client().wait_for_event("Page.loadEventFired",
                                                 std::chrono::seconds(nav_timeout));
            } catch (const CdpError&) { /* may have already fired */ }
            auto nav = nav_future.get();
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                rows.push_back({nav.value("frameId",""), nav.value("loaderId","")});
                print_table(*ctx, {"frameId", "loaderId"}, rows);
            } else {
                print(*ctx, nav);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Page.navigate failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: navigate failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // reload [--ignore-cache]
    bool reload_ignore_cache = false;
    auto* reload_cmd = app.add_subcommand("reload", "Reload the active page");
    reload_cmd->add_flag("--ignore-cache", reload_ignore_cache, "Bypass the cache on reload");
    reload_cmd->callback([ctx, result, &reload_ignore_cache]() {
        result->code = run_cmd(*ctx, "Page.reload", [&]() {
            auto client = connect_to_page(*ctx, /*enable_page=*/true);
            PageDomain d(*client);
            return d.reload(reload_ignore_cache);
        });
        result->ran = true;
    });

    // screenshot [options]
    std::string shot_out, shot_format = "png"; int shot_quality = 80; bool shot_fullpage = false;
    auto* shot = app.add_subcommand("screenshot", "Capture a screenshot of the page");
    shot->add_option("--out,-o", shot_out, "Output file path (omit for stdout)");
    shot->add_option("--format", shot_format, "Image format: png|jpeg")->capture_default_str();
    shot->add_option("--quality", shot_quality, "JPEG quality 1-100 (jpeg only)")->capture_default_str();
    shot->add_flag("--fullpage", shot_fullpage, "Capture beyond the viewport (whole page)");
    shot->callback([ctx, result, &shot_out, &shot_format, &shot_quality, &shot_fullpage]() {
        // Special: writes raw binary, not JSON. Custom handling.
        try {
            auto client = connect_to_page(*ctx);
            PageDomain d(*client);
            auto r = d.capture_screenshot(shot_format, shot_quality, shot_fullpage);
            std::string data_b64 = r.value("data", "");
            if (data_b64.empty()) {
                std::cerr << "cdp-cli: screenshot returned no data\n";
                result->code = static_cast<int>(ExitCode::CdpMethodError);
            } else {
                auto bytes = base64_decode(data_b64);
                if (!shot_out.empty()) {
                    write_binary_file(std::filesystem::path(shot_out), bytes.data(), bytes.size());
                    if (ctx->verbose) std::cerr << "[cdp-cli] wrote " << bytes.size() << " bytes to " << shot_out << "\n";
                } else {
                    OutputFormatter(ctx->format, ctx->pretty).print_raw_bytes(bytes.data(), bytes.size());
                }
                result->code = static_cast<int>(ExitCode::OK);
            }
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Page.captureScreenshot failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: screenshot failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // pdf [options]
    std::string pdf_out, pdf_format = "A4"; bool pdf_landscape = false;
    auto* pdf_cmd = app.add_subcommand("pdf", "Print the page to PDF");
    pdf_cmd->add_option("--out,-o", pdf_out, "Output file path (omit for stdout)");
    pdf_cmd->add_flag("--landscape", pdf_landscape, "Landscape orientation");
    pdf_cmd->add_option("--paper-format", pdf_format, "Paper format: A4|Letter|...")->capture_default_str();
    pdf_cmd->callback([ctx, result, &pdf_out, &pdf_format, &pdf_landscape]() {
        try {
            auto client = connect_to_page(*ctx);
            PageDomain d(*client);
            auto r = d.print_to_pdf(pdf_landscape, pdf_format);
            std::string data_b64 = r.value("data", "");
            if (data_b64.empty()) {
                std::cerr << "cdp-cli: printToPDF returned no data\n";
                result->code = static_cast<int>(ExitCode::CdpMethodError);
            } else {
                auto bytes = base64_decode(data_b64);
                if (!pdf_out.empty()) {
                    write_binary_file(std::filesystem::path(pdf_out), bytes.data(), bytes.size());
                    if (ctx->verbose) std::cerr << "[cdp-cli] wrote " << bytes.size() << " bytes to " << pdf_out << "\n";
                } else {
                    OutputFormatter(ctx->format, ctx->pretty).print_raw_bytes(bytes.data(), bytes.size());
                }
                result->code = static_cast<int>(ExitCode::OK);
            }
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Page.printToPDF failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: pdf failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::domains
```

- [ ] **Step 3: Remove `cmd_navigate`, `cmd_reload`, `cmd_screenshot`, `cmd_pdf` from `src/commands.{hpp,cpp}`**

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/domains/page.cpp`.

- [ ] **Step 5: Verify build**
```bat
cmake --build build --config Release
```

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: migrate Page domain (navigate, reload, screenshot, pdf)"
```

---

## Task 9: Migrate `Runtime` domain — `domains/runtime.{hpp,cpp}` (cmd_eval)

**Files:**
- Create: `src/domains/runtime.hpp`
- Create: `src/domains/runtime.cpp`
- Modify: `src/commands.{hpp,cpp}` (remove `cmd_eval`)
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write `src/domains/runtime.hpp`**

```cpp
// domains/runtime.hpp — CDP Runtime domain wrapper + CLI registration.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class RuntimeDomain : public BaseDomain {
public:
    explicit RuntimeDomain(CdpClient& client)
        : BaseDomain(client, "Runtime") {}

    nlohmann::json evaluate(const std::string& expression) {
        return send("evaluate", {
            {"expression", expression},
            {"returnByValue", true},
            {"awaitPromise", true},
            {"userGesture", true},
        });
    }
};

void register_runtime_commands(CLI::App& app,
                               std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
```

- [ ] **Step 2: Write `src/domains/runtime.cpp`**

```cpp
// domains/runtime.cpp — Runtime domain CLI registration (eval).
#include "runtime.hpp"

#include "../session.hpp"

#include <string>

namespace cdpcli::domains {

void register_runtime_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result) {
    std::string eval_expr;
    auto* ev = app.add_subcommand("eval", "Evaluate a JavaScript expression");
    ev->add_option("expression", eval_expr, "JavaScript to evaluate")->required();
    ev->callback([ctx, result, &eval_expr]() {
        // Special: surfaces exceptionDetails separately in table mode.
        try {
            auto client = connect_to_page(*ctx);
            RuntimeDomain d(*client);
            auto r = d.evaluate(eval_expr);
            if (r.contains("exceptionDetails") && !r["exceptionDetails"].is_null()) {
                if (ctx->format == Format::Table) {
                    auto d2 = r["exceptionDetails"];
                    std::vector<std::vector<std::string>> rows;
                    rows.push_back({
                        d2.value("text", ""),
                        d2.value("exceptionId", 0) ? std::to_string(d2["exceptionId"].get<int>()) : "",
                        d2.contains("exception") ? d2["exception"].value("description", "") : "",
                    });
                    print_table(*ctx, {"text", "exceptionId", "description"}, rows);
                } else {
                    print(*ctx, r);
                }
                result->code = static_cast<int>(ExitCode::CdpMethodError);
            } else if (ctx->format == Format::Table) {
                auto res = r.value("result", nlohmann::json::object());
                std::vector<std::vector<std::string>> rows;
                rows.push_back({res.value("type",""), res.value("value", nlohmann::json{}).dump()});
                print_table(*ctx, {"type", "value"}, rows);
                result->code = static_cast<int>(ExitCode::OK);
            } else {
                print(*ctx, r);
                result->code = static_cast<int>(ExitCode::OK);
            }
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Runtime.evaluate failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: eval failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::domains
```

- [ ] **Step 3: Remove `cmd_eval` from `src/commands.{hpp,cpp}`**

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/domains/runtime.cpp`.

- [ ] **Step 5: Verify build**

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: migrate Runtime domain (cmd_eval)"
```

---

## Task 10: Migrate `Network` domain — `domains/network.{hpp,cpp}` (cmd_cookies_*)

**Files:**
- Create: `src/domains/network.hpp`
- Create: `src/domains/network.cpp`
- Modify: `src/commands.{hpp,cpp}` (remove `cmd_cookies_*`)
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write `src/domains/network.hpp`**

```cpp
// domains/network.hpp — CDP Network domain wrapper + CLI registration.
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class NetworkDomain : public BaseDomain {
public:
    explicit NetworkDomain(CdpClient& client)
        : BaseDomain(client, "Network") {}

    nlohmann::json get_all_cookies() { return send("getAllCookies"); }
    nlohmann::json set_cookie(const std::string& name, const std::string& value,
                              const std::string& domain, const std::string& path) {
        nlohmann::json params = {{"name", name}, {"value", value}};
        if (!domain.empty()) params["domain"] = domain;
        if (!path.empty())   params["path"] = path;
        params["httpOnly"] = false;
        params["secure"] = false;
        return send("setCookie", params);
    }
    nlohmann::json clear_browser_cookies() { return send("clearBrowserCookies"); }
};

void register_network_commands(CLI::App& app,
                               std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
```

- [ ] **Step 2: Write `src/domains/network.cpp`**

```cpp
// domains/network.cpp — Network domain CLI registration (cookies).
#include "network.hpp"

#include "../session.hpp"

#include <string>

namespace cdpcli::domains {

void register_network_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                               std::shared_ptr<CommandResult> result) {
    auto* cookies = app.add_subcommand("cookies", "Get/set/clear cookies");
    cookies->require_subcommand(0, 1);

    // cookies get [--domain]
    std::string cookies_domain;
    auto* cookies_get = cookies->add_subcommand("get", "List cookies");
    cookies_get->add_option("--domain,-d", cookies_domain, "Filter cookies by domain substring");
    cookies_get->callback([ctx, result, &cookies_domain]() {
        // Special: filters cookies locally by domain substring + custom table.
        try {
            auto client = connect_to_page(*ctx);
            NetworkDomain d(*client);
            auto r = d.get_all_cookies();
            auto cs = r.value("cookies", nlohmann::json::array());
            if (!cookies_domain.empty()) {
                nlohmann::json filtered = nlohmann::json::array();
                for (const auto& c : cs) {
                    if (c.value("domain","").find(cookies_domain) != std::string::npos) {
                        filtered.push_back(c);
                    }
                }
                cs = filtered;
            }
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                for (const auto& c : cs) {
                    rows.push_back({
                        c.value("name",""), c.value("value",""),
                        c.value("domain",""), c.value("path",""),
                        c.contains("expires") ? std::to_string(c["expires"].get<double>()) : "",
                        c.value("secure", false) ? "true" : "false",
                        c.value("httpOnly", false) ? "true" : "false",
                    });
                }
                print_table(*ctx, {"name","value","domain","path","expires","secure","httpOnly"}, rows);
            } else {
                print(*ctx, cs);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: Network.getAllCookies failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: cookies get failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // cookies set <name> <value> [--domain] [--path]
    std::string set_name, set_value, set_domain, set_path;
    auto* cookies_set = cookies->add_subcommand("set", "Set a cookie");
    cookies_set->add_option("name", set_name, "Cookie name")->required();
    cookies_set->add_option("value", set_value, "Cookie value")->required();
    cookies_set->add_option("--domain,-d", set_domain, "Cookie domain");
    cookies_set->add_option("--path", set_path, "Cookie path");
    cookies_set->callback([ctx, result, &set_name, &set_value, &set_domain, &set_path]() {
        result->code = run_cmd(*ctx, "Network.setCookie", [&]() {
            auto client = connect_to_page(*ctx);
            NetworkDomain d(*client);
            return d.set_cookie(set_name, set_value, set_domain, set_path);
        });
        result->ran = true;
    });

    // cookies clear
    cookies->add_subcommand("clear", "Delete all cookies")
        ->callback([ctx, result]() {
            result->code = run_cmd(*ctx, "Network.clearBrowserCookies", [&]() {
                auto client = connect_to_page(*ctx);
                NetworkDomain d(*client);
                return d.clear_browser_cookies();
            });
            result->ran = true;
        });
}

} // namespace cdpcli::domains
```

- [ ] **Step 3: Remove `cmd_cookies_get`, `cmd_cookies_set`, `cmd_cookies_clear` from `src/commands.{hpp,cpp}`**

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/domains/network.cpp`.

- [ ] **Step 5: Verify build**

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: migrate Network domain (cmd_cookies_*)"
```

---

## Task 11: Migrate `DOM` domain — `domains/dom.{hpp,cpp}` (cmd_click)

**Files:**
- Create: `src/domains/dom.hpp`
- Create: `src/domains/dom.cpp`
- Modify: `src/commands.{hpp,cpp}` (remove `cmd_click`)
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write `src/domains/dom.hpp`**

```cpp
// domains/dom.hpp — CDP DOM domain wrapper + CLI registration.
// cmd_click orchestrates DOM + Input (composite high-level command).
#pragma once

#include "../cmd_runner.hpp"
#include "../context.hpp"
#include "base.hpp"

#include <CLI/CLI.hpp>
#include <memory>
#include <string>

namespace cdpcli::domains {

class DomDomain : public BaseDomain {
public:
    explicit DomDomain(CdpClient& client)
        : BaseDomain(client, "DOM") {}

    nlohmann::json get_document(int depth = 0) {
        return send("getDocument", {{"depth", depth}});
    }
    nlohmann::json query_selector(int node_id, const std::string& selector) {
        return send("querySelector", {
            {"nodeId", node_id}, {"selector", selector},
        });
    }
    nlohmann::json get_box_model(int node_id) {
        return send("getBoxModel", {{"nodeId", node_id}});
    }
};

class InputDomain : public BaseDomain {
public:
    explicit InputDomain(CdpClient& client)
        : BaseDomain(client, "Input") {}

    void dispatch_mouse(double x, double y, const std::string& type) {
        send("dispatchMouseEvent", {
            {"type", type},
            {"x", x}, {"y", y},
            {"button", "left"}, {"clickCount", 1},
        });
    }
};

void register_dom_commands(CLI::App& app,
                           std::shared_ptr<Context> ctx,
                           std::shared_ptr<CommandResult> result);

} // namespace cdpcli::domains
```

- [ ] **Step 2: Write `src/domains/dom.cpp`**

```cpp
// domains/dom.cpp — DOM domain CLI registration (click).
#include "dom.hpp"

#include "../session.hpp"

#include <string>

namespace cdpcli::domains {

void register_dom_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                           std::shared_ptr<CommandResult> result) {
    std::string click_selector;
    auto* click = app.add_subcommand("click",
        "Click the first element matching a CSS selector");
    click->add_option("selector", click_selector, "CSS selector")->required();
    click->callback([ctx, result, &click_selector]() {
        // Composite: DOM.getDocument → DOM.querySelector → DOM.getBoxModel
        //           → Input.dispatchMouseEvent × 2
        try {
            auto client = connect_to_page(*ctx);
            DomDomain dom(*client);
            InputDomain input(*client);

            auto doc = dom.get_document(0);
            int node_id = doc.value("root", nlohmann::json::object()).value("nodeId", 0);
            auto q = dom.query_selector(node_id, click_selector);
            int target_id = q.value("nodeId", 0);
            if (target_id == 0) {
                std::cerr << "cdp-cli: selector matched no node: " << click_selector << "\n";
                result->code = static_cast<int>(ExitCode::NotFound);
                result->ran = true;
                return;
            }
            auto box = dom.get_box_model(target_id);
            auto content = box.value("model", nlohmann::json::object())
                                 .value("content", nlohmann::json::array());
            if (content.empty() || content.size() < 8) {
                std::cerr << "cdp-cli: could not determine click coordinates\n";
                result->code = static_cast<int>(ExitCode::CdpMethodError);
                result->ran = true;
                return;
            }
            double x = (content[0].get<double>() + content[4].get<double>()) / 2.0;
            double y = (content[1].get<double>() + content[5].get<double>()) / 2.0;
            input.dispatch_mouse(x, y, "mousePressed");
            input.dispatch_mouse(x, y, "mouseReleased");

            nlohmann::json r = {
                {"selector", click_selector},
                {"x", x}, {"y", y},
                {"clicked", true},
            };
            print(*ctx, r);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: click failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: click failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::domains
```

- [ ] **Step 3: Remove `cmd_click` from `src/commands.{hpp,cpp}`**

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/domains/dom.cpp`.

- [ ] **Step 5: Verify build**

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: migrate DOM+Input domain (cmd_click)"
```

---

## Task 12: Migrate passthrough commands — `cli/passthrough.{hpp,cpp}` (cmd_send, cmd_wait)

**Files:**
- Create: `src/cli/passthrough.hpp`
- Create: `src/cli/passthrough.cpp`
- Modify: `src/commands.{hpp,cpp}` (remove `cmd_send`, `cmd_wait`, the `load_params_input` helper)
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write `src/cli/passthrough.hpp`**

```cpp
// cli/passthrough.hpp — raw CDP passthrough commands (send, wait).
// These aren't tied to a specific domain — they call any CDP method or event.
#pragma once

#include "../context.hpp"

#include <CLI/CLI.hpp>
#include <memory>

namespace cdpcli::cli {

void register_passthrough_commands(CLI::App& app,
                                   std::shared_ptr<Context> ctx,
                                   std::shared_ptr<CommandResult> result);

} // namespace cdpcli::cli
```

- [ ] **Step 2: Write `src/cli/passthrough.cpp`**

```cpp
// cli/passthrough.cpp — send + wait command implementations.
#include "passthrough.hpp"

#include "../cmd_runner.hpp"
#include "../platform.hpp"   // read_file
#include "../session.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <sstream>
#include <string>

namespace cdpcli::cli {

namespace {

// Parse params input: JSON literal, "@file.json" for file, "-" for stdin,
// empty for {}.
nlohmann::json load_params_input(const std::string& input) {
    if (input.empty()) return nlohmann::json::object();
    if (input == "-") {
        std::stringstream ss;
        ss << std::cin.rdbuf();
        std::string s = ss.str();
        if (s.empty()) return nlohmann::json::object();
        return nlohmann::json::parse(s);
    }
    if (input.size() >= 1 && input[0] == '@') {
        std::string path = input.substr(1);
        std::string content = read_file(std::filesystem::path(path));
        return nlohmann::json::parse(content);
    }
    return nlohmann::json::parse(input);
}

} // namespace

void register_passthrough_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                                   std::shared_ptr<CommandResult> result) {
    // wait <Domain.event> [--timeout <sec>]
    std::string wait_event; int wait_timeout = 60;
    auto* wait = app.add_subcommand("wait", "Block until a CDP event fires");
    wait->add_option("event", wait_event, "Event name (Domain.event)")->required();
    wait->add_option("--timeout", wait_timeout, "Timeout in seconds")->capture_default_str();
    wait->callback([ctx, result, &wait_event, wait_timeout]() {
        try {
            auto client = connect_to_page(*ctx);
            // Auto-enable the domain hinted by the event name.
            auto dot = wait_event.find('.');
            if (dot != std::string::npos) {
                std::string domain = wait_event.substr(0, dot);
                try { client->send(domain + ".enable"); }
                catch (...) { /* some domains have no .enable */ }
            }
            auto ev = client->wait_for_event(wait_event,
                                              std::chrono::seconds(wait_timeout));
            print(*ctx, ev);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: wait failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::Timeout);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: wait failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // send <Domain.method> [params]
    std::string send_method, send_params;
    auto* send_cmd = app.add_subcommand("send",
        "Send an arbitrary CDP method (raw passthrough)");
    send_cmd->add_option("method", send_method, "Domain.method")->required();
    send_cmd->add_option("params", send_params,
                         "JSON literal, @file.json or - for stdin");
    send_cmd->callback([ctx, result, &send_method, &send_params]() {
        nlohmann::json params;
        try {
            params = load_params_input(send_params);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: failed to parse params: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::BadArgs);
            result->ran = true;
            return;
        }
        try {
            bool is_browser_method = send_method.rfind("Browser.", 0) == 0 ||
                                     send_method.rfind("Target.", 0) == 0;
            std::unique_ptr<CdpClient> client = is_browser_method
                ? connect_to_browser(*ctx)
                : connect_to_page(*ctx);
            auto r = client->send(send_method, params);
            print(*ctx, r);
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const CdpError& e) {
            std::cerr << "cdp-cli: " << send_method << " failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::CdpMethodError);
        } catch (const nlohmann::json::parse_error& e) {
            std::cerr << "cdp-cli: JSON parse error: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::BadArgs);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: " << send_method << " failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });
}

} // namespace cdpcli::cli
```

- [ ] **Step 3: Remove `cmd_send`, `cmd_wait`, and the `load_params_input` helper (anonymous namespace) from `src/commands.{hpp,cpp}`**

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/cli/passthrough.cpp`.

- [ ] **Step 5: Verify build**

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: migrate passthrough commands (send, wait) to cli/passthrough"
```

---

## Task 13: Migrate lifecycle commands — `cli/lifecycle.{hpp,cpp}` (cmd_launch, cmd_shutdown)

**Files:**
- Create: `src/cli/lifecycle.hpp`
- Create: `src/cli/lifecycle.cpp`
- Modify: `src/commands.{hpp,cpp}` (remove `cmd_launch`, `cmd_shutdown`)
- Modify: `CMakeLists.txt`

- [ ] **Step 1: Write `src/cli/lifecycle.hpp`**

```cpp
// cli/lifecycle.hpp — browser launch/shutdown commands (no CDP).
#pragma once

#include "../context.hpp"
#include "../platform.hpp"  // BrowserType

#include <CLI/CLI.hpp>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace cdpcli::cli {

void register_lifecycle_commands(CLI::App& app,
                                 std::shared_ptr<Context> ctx,
                                 std::shared_ptr<CommandResult> result);

} // namespace cdpcli::cli
```

- [ ] **Step 2: Write `src/cli/lifecycle.cpp`**

```cpp
// cli/lifecycle.cpp — launch + shutdown command implementations.
#include "lifecycle.hpp"

#include "../browser_launcher.hpp"
#include "../output.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace cdpcli::cli {

void register_lifecycle_commands(CLI::App& app, std::shared_ptr<Context> ctx,
                                 std::shared_ptr<CommandResult> result) {
    // launch
    std::string launch_browser = "auto";
    bool launch_headless = false;
    int launch_port = 9222;
    std::string launch_profile;
    std::vector<std::string> launch_extra;
    auto* launch = app.add_subcommand("launch",
        "Launch Chrome/Edge with --remote-debugging-port");
    launch->add_option("--browser,-b", launch_browser,
                       "Browser: chrome|edge|auto")->capture_default_str();
    launch->add_flag("--headless", launch_headless, "Run headless");
    launch->add_option("--port", launch_port, "Debug port")->capture_default_str();
    launch->add_option("--profile", launch_profile, "User data dir (default: temp dir)");
    launch->add_option("--extra", launch_extra, "Extra args appended to browser invocation")
        ->allow_extra_args(false);
    launch->callback([ctx, result, &launch_browser, &launch_headless, &launch_port,
                      &launch_profile, &launch_extra]() {
        BrowserType bt = BrowserType::Auto;
        if (launch_browser == "chrome") bt = BrowserType::Chrome;
        else if (launch_browser == "edge") bt = BrowserType::Edge;
        else if (launch_browser == "auto") bt = BrowserType::Auto;
        else {
            std::cerr << "cdp-cli: invalid --browser '" << launch_browser
                      << "'. Valid: chrome|edge|auto\n";
            result->code = static_cast<int>(ExitCode::BadArgs);
            result->ran = true;
            return;
        }
        try {
            LaunchOptions opts;
            opts.type = bt;
            opts.port = launch_port;
            opts.headless = launch_headless;
            opts.user_data_dir = launch_profile.empty()
                ? std::filesystem::path()
                : std::filesystem::path(launch_profile);
            opts.extra_args = launch_extra;
            auto b = launch_browser(opts);
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                rows.push_back({b.exe_path, std::to_string(b.port), b.pid.to_string(),
                                b.user_data_dir.string()});
                print_table(*ctx, {"exe","port","pid","user_data_dir"}, rows);
            } else {
                nlohmann::json r = {
                    {"exe", b.exe_path},
                    {"port", b.port},
                    {"pid", b.pid.to_string()},
                    {"user_data_dir", b.user_data_dir.string()},
                };
                print(*ctx, r);
            }
            result->code = static_cast<int>(ExitCode::OK);
        } catch (const PlatformError& e) {
            std::cerr << "cdp-cli: launch failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::ConnectionError);
        } catch (const std::exception& e) {
            std::cerr << "cdp-cli: launch failed: " << e.what() << "\n";
            result->code = static_cast<int>(ExitCode::IOError);
        }
        result->ran = true;
    });

    // shutdown
    app.add_subcommand("shutdown", "Shut down the last launched browser")
        ->callback([ctx, result]() {
            LastLaunchState state;
            if (!read_last_launch(state)) {
                std::cerr << "cdp-cli: no prior launch recorded in "
                          << launch_state_file_path().string() << "\n";
                result->code = static_cast<int>(ExitCode::NotFound);
                result->ran = true;
                return;
            }
            bool ok = shutdown_browser(state.pid);
            if (ctx->format == Format::Table) {
                std::vector<std::vector<std::string>> rows;
                rows.push_back({state.pid.to_string(), ok ? "true" : "false"});
                print_table(*ctx, {"pid","ok"}, rows);
            } else {
                nlohmann::json r = {{"pid", state.pid.to_string()}, {"ok", ok}};
                print(*ctx, r);
            }
            result->code = static_cast<int>(ExitCode::OK);
            result->ran = true;
        });
}

} // namespace cdpcli::cli
```

- [ ] **Step 3: Remove `cmd_launch`, `cmd_shutdown` from `src/commands.{hpp,cpp}`**

- [ ] **Step 4: Update `CMakeLists.txt`** — add `src/cli/lifecycle.cpp`.

- [ ] **Step 5: Verify build**

- [ ] **Step 6: Commit**
```bat
git add -A
git commit -m "feat: migrate lifecycle commands (launch, shutdown) to cli/lifecycle"
```

---

## Task 14: Rewrite `main.cpp` using the registration pattern

**Files:**
- Rewrite: `src/main.cpp`

- [ ] **Step 1: Replace contents of `src/main.cpp`** with the slim version:

```cpp
// main.cpp — cdp-cli entry point. Wires CLI11 subcommands via per-domain
// registration functions; main itself only parses args and dispatches.
#include "cli/lifecycle.hpp"
#include "cli/passthrough.hpp"
#include "context.hpp"
#include "domains/browser.hpp"
#include "domains/dom.hpp"
#include "domains/network.hpp"
#include "domains/page.hpp"
#include "domains/runtime.hpp"
#include "domains/target.hpp"

#include <CLI/CLI.hpp>

#include <iostream>
#include <memory>

int main(int argc, char** argv) {
    CLI::App app{"cdp-cli — Chrome DevTools Protocol CLI for Chrome/Edge"};
    app.set_version_flag("--version", "cdp-cli 0.1.0\n");
    app.require_subcommand(0, 1);

    // Shared context — subcommand callbacks capture it by shared_ptr.
    auto ctx = std::make_shared<cdpcli::Context>();
    auto result = std::make_shared<cdpcli::CommandResult>();

    // Global options (must be added before subcommands for proper grouping).
    app.add_option("--host", ctx->host, "CDP endpoint host")
        ->capture_default_str()->group("Connection");
    app.add_option("--port", ctx->port, "CDP endpoint port")
        ->capture_default_str()->group("Connection");
    app.add_option("-t,--target", ctx->target_spec,
                   "Target id or URL substring (default: first page target)")
        ->group("Connection");
    std::string fmt = "table";
    app.add_option("-f,--format", fmt, "Output format: table|json|yaml")
        ->capture_default_str()->group("Output");
    app.add_flag("--pretty", ctx->pretty, "Pretty-print JSON/YAML output")
        ->group("Output");
    app.add_flag("-v,--verbose", ctx->verbose, "Verbose logging on stderr")
        ->group("Output");

    // Register all subcommand groups. Each call wires its own subcommands +
    // flags + callbacks. Adding a new domain = add one new file + one line here.
    cdpcli::domains::register_browser_commands(app, ctx, result);
    cdpcli::domains::register_target_commands(app, ctx, result);
    cdpcli::domains::register_page_commands(app, ctx, result);
    cdpcli::domains::register_runtime_commands(app, ctx, result);
    cdpcli::domains::register_network_commands(app, ctx, result);
    cdpcli::domains::register_dom_commands(app, ctx, result);
    cdpcli::cli::register_passthrough_commands(app, ctx, result);
    cdpcli::cli::register_lifecycle_commands(app, ctx, result);

    try {
        CLI11_PARSE(app, argc, argv);
    } catch (const CLI::ParseError& e) {
        return app.exit(e);
    }

    // Post-parse: validate --format (must happen after parse so the string is set).
    bool fmt_ok = true;
    ctx->format = cdpcli::parse_format(fmt, &fmt_ok);
    if (!fmt_ok) {
        std::cerr << "cdp-cli: invalid --format '" << fmt << "'\n";
        std::cerr << "  valid values: table | json | yaml\n";
        return static_cast<int>(cdpcli::ExitCode::BadArgs);
    }

    // Note: CLI11 callbacks fired during CLI11_PARSE; if a subcommand ran,
    // result->code holds its exit code. If none ran, result->ran == false.
    if (result->ran) {
        return result->code;
    }

    // No subcommand selected — print help and exit 0.
    std::cout << app.help("", CLI::AppFormatMode::Normal);
    return static_cast<int>(cdpcli::ExitCode::OK);
}
```

**Note on `ExitCode`:** It's currently declared in `commands.hpp`. Move it to `context.hpp` so main.cpp doesn't depend on commands.hpp. Do that as part of this task.

- [ ] **Step 1b: Move `ExitCode` to `src/context.hpp`**

In `src/context.hpp`, add after `Context`:
```cpp
enum class ExitCode : int {
    OK = 0,
    BadArgs = 1,
    ConnectionError = 2,
    CdpMethodError = 3,
    Timeout = 4,
    NotFound = 5,
    IOError = 6,
};
```

In `src/commands.hpp`, remove the `ExitCode` enum (lines 44-52). Add `#include "context.hpp"` (already there for `Context`).

- [ ] **Step 2: Verify build**
```bat
cmake --build build --config Release
```
Expected: builds successfully. main.cpp is now ~50 lines (was 346).

- [ ] **Step 3: Run LSP diagnostics on main.cpp, context.hpp, commands.hpp**

- [ ] **Step 4: Commit**
```bat
git add -A
git commit -m "refactor: rewrite main.cpp as thin registration-based dispatcher"
```

---

## Task 15: Delete `commands.{hpp,cpp}` and clean up stale includes

**Files:**
- Delete: `src/commands.hpp`
- Delete: `src/commands.cpp`
- Modify: `CMakeLists.txt` (remove `src/commands.cpp`)
- Modify: any file that still `#include "commands.hpp"` — should be none after Tasks 6-13.

- [ ] **Step 1: Search for any remaining `#include "commands.hpp"` references**

Use grep for `commands.hpp` across `src/`. Should find zero matches (all domain/cli files use their own headers + `context.hpp`/`session.hpp`/`cmd_runner.hpp`).

- [ ] **Step 2: Delete `src/commands.hpp` and `src/commands.cpp`**
```bat
git rm src/commands.hpp src/commands.cpp
```

- [ ] **Step 3: Update `CMakeLists.txt`** — remove `src/commands.cpp` from the source list.

- [ ] **Step 4: Verify build**
```bat
cmake --build build --config Release
```
Expected: builds successfully with no commands.* files.

- [ ] **Step 5: Commit**
```bat
git add -A
git commit -m "refactor: delete commands.{hpp,cpp} — all logic migrated"
```

---

## Task 16: Update `CMakeLists.txt` source list (final pass) + README.md

**Files:**
- Modify: `CMakeLists.txt`
- Modify: `README.md` (update "Project layout" section)

- [ ] **Step 1: Verify `CMakeLists.txt` source list matches the new structure**

The `add_executable` block should now read:
```cmake
add_executable(cdp-cli
    src/main.cpp
    src/platform.cpp
    src/discovery.cpp
    src/cdp_client.cpp
    src/browser_launcher.cpp
    src/output.cpp
    src/session.cpp
    src/cmd_runner.cpp
    src/domains/browser.cpp
    src/domains/target.cpp
    src/domains/page.cpp
    src/domains/runtime.cpp
    src/domains/network.cpp
    src/domains/dom.cpp
    src/cli/passthrough.cpp
    src/cli/lifecycle.cpp
)
```
(base.hpp, errors.hpp, context.hpp, session.hpp, cmd_runner.hpp, output.hpp, platform.hpp, discovery.hpp, cdp_client.hpp, browser_launcher.hpp, plus all domain/cli .hpp files are header-only and don't go in the source list.)

Also update `target_include_directories` to make sure `src/` and `src/domains/` and `src/cli/` are all on the include path. Since all `#include`s use relative paths like `../session.hpp`, the existing `src` include dir should work — but verify by building.

- [ ] **Step 2: Update `README.md` "Project layout" section** (lines 258-277)

Replace with the new structure:
```
cdp-cli/
├── CMakeLists.txt          # build + FetchContent + IXWebSocket patch
├── README.md
├── .gitignore
└── src/
    ├── main.cpp            # CLI11 parse + per-domain registration calls (slim)
    ├── context.hpp         # Context, CommandResult, ExitCode
    ├── errors.hpp          # CdpError, PlatformError
    ├── platform.hpp        # cross-platform process spawn + path/file/base64
    ├── platform.cpp
    ├── discovery.hpp       # /json/version, /json/list, find_target, http_get
    ├── discovery.cpp
    ├── cdp_client.hpp      # WebSocket JSON-RPC client (sync API)
    ├── cdp_client.cpp
    ├── browser_launcher.hpp
    ├── browser_launcher.cpp
    ├── output.hpp          # OutputFormatter + print/print_table helpers
    ├── output.cpp
    ├── session.hpp         # connect_to_page / connect_to_browser (lifecycle)
    ├── session.cpp
    ├── cmd_runner.hpp      # TableSpec + run_cmd (eliminates try/catch boilerplate)
    ├── cmd_runner.cpp
    ├── domains/            # one file per CDP domain
    │   ├── base.hpp        # BaseDomain (header-only)
    │   ├── browser.{hpp,cpp}
    │   ├── target.{hpp,cpp}
    │   ├── page.{hpp,cpp}
    │   ├── runtime.{hpp,cpp}
    │   ├── network.{hpp,cpp}
    │   └── dom.{hpp,cpp}
    └── cli/                # non-domain commands
        ├── passthrough.{hpp,cpp}  # send, wait
        └── lifecycle.{hpp,cpp}    # launch, shutdown
```

Also add a new section "Adding a new CDP domain" before "Troubleshooting":
```markdown
## Adding a new CDP domain

To add e.g. `Emulation`:

1. Create `src/domains/emulation.hpp` + `emulation.cpp`:
   - Subclass `BaseDomain`, set `domain_` to `"Emulation"`.
   - One method per CDP command (camelCase), e.g. `set_device_metrics_override(...)`.
   - Define `register_emulation_commands(CLI::App&, std::shared_ptr<Context>, std::shared_ptr<CommandResult>)`.

2. Add `src/domains/emulation.cpp` to `CMakeLists.txt`.

3. Add one line in `src/main.cpp`:
   `cdpcli::domains::register_emulation_commands(app, ctx, result);`

That's it — no infra changes, no main.cpp dispatch edits.
```

- [ ] **Step 3: Verify build**
```bat
cmake --build build --config Release
```

- [ ] **Step 4: Commit**
```bat
git add -A
git commit -m "docs: update README with new project layout + adding-a-domain guide"
```

---

## Task 17: Final smoke test — verify all 17 commands behave identically

- [ ] **Step 1: Configure + build a Release binary**

```bat
cmake -B build -S . -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```
Expected: `build\Release\cdp-cli.exe` exists.

- [ ] **Step 2: Launch a headless browser for testing**

```bat
build\Release\cdp-cli.exe launch --headless --port 9222
```
Expected: prints table with exe/port/pid/user_dataDir; exit 0.

- [ ] **Step 3: Exercise each command and verify output is unchanged vs README examples**

Run each, expect non-error exit:
```bat
build\Release\cdp-cli.exe --port 9222 version
build\Release\cdp-cli.exe --port 9222 tabs list
build\Release\cdp-cli.exe --port 9222 tabs new "https://example.com"
build\Release\cdp-cli.exe --port 9222 --target example.com navigate "https://example.com"
build\Release\cdp-cli.exe --port 9222 --target example.com reload
build\Release\cdp-cli.exe --port 9222 --target example.com eval "document.title"
build\Release\cdp-cli.exe --port 9222 --target example.com eval "1+1"
build\Release\cdp-cli.exe -f json --port 9222 --target example.com eval "1+1"
build\Release\cdp-cli.exe -f yaml --port 9222 --target example.com eval "1+1"
build\Release\cdp-cli.exe --port 9222 --target example.com screenshot --out page.png
build\Release\cdp-cli.exe --port 9222 --target example.com pdf --out page.pdf
build\Release\cdp-cli.exe --port 9222 --target example.com cookies get
build\Release\cdp-cli.exe --port 9222 send "Network.getAllCookies"
build\Release\cdp-cli.exe --port 9222 send "Page.captureScreenshot" "{\"format\":\"jpeg\",\"quality\":80}"
build\Release\cdp-cli.exe --port 9222 --target example.com click "body"
build\Release\cdp-cli.exe --port 9222 --target example.com wait Page.loadEventFired --timeout 5
build\Release\cdp-cli.exe shutdown
```

- [ ] **Step 4: Verify exit codes match README table** (0=success, 3=CDP error, etc.)

Run a deliberately-failing command, e.g. connect to a non-existent port:
```bat
build\Release\cdp-cli.exe --port 12345 version
```
Expected: exit code 2 (ConnectionError) and stderr message `cdp-cli: Browser.getVersion failed: ...`.

- [ ] **Step 5: Run LSP diagnostics across all new/modified files**

```
lsp_diagnostics on: src/main.cpp, src/context.hpp, src/errors.hpp,
  src/session.{hpp,cpp}, src/cmd_runner.{hpp,cpp}, src/discovery.{hpp,cpp},
  src/output.{hpp,cpp}, src/platform.{hpp,cpp}, src/cdp_client.hpp,
  src/domains/*.{hpp,cpp}, src/cli/*.{hpp,cpp}
```
Expected: no errors.

- [ ] **Step 6: Final commit (if any cleanup)**
```bat
git add -A
git commit -m "test: smoke test all 17 commands pass identically to pre-refactor"
```
(Or skip commit if no changes.)

---

## Self-Review Notes

### Spec coverage check
- ✅ "代码结构清晰" → file-per-domain, slim main.cpp, clear layering
- ✅ "可读性强" → run_cmd eliminates 12+ try/catch/print templates; TableSpec makes layouts declarative
- ✅ "不要太晦涩" → no typed structs (YAGNI), no template metaprogramming, raw JSON throughout
- ✅ "利于后期增加 cdp domain" → adding a domain = 3 files + 1 line in main.cpp (Task 16 README update documents this)

### Placeholder scan
- No "TBD", no "implement later", no vague "handle edge cases" — every step has concrete code or exact line refs.

### Type consistency
- `Context`, `CommandResult`, `ExitCode` all in `context.hpp` (Task 3a + Task 14 step 1b).
- `TableSpec` and `run_cmd` signature consistent across cmd_runner.hpp and all domain/cli files.
- `BaseDomain::send` matches `CdpClient::send` signature (returns `nlohmann::json`, takes `method` + `params`).
- `connect_to_page` / `connect_to_browser` consistent across session.hpp and all callers.

### Risk notes
- CLI11 callback captures by reference for stack-local option vars (e.g. `&new_url`). This is safe because `app.parse()` runs synchronously and the registration function's stack frame lives until then. If a future refactor defers callback execution, switch to value capture or heap-allocate option vars.
- The `commands_fwd.hpp` reference in Task 3 Step 1 was a placeholder; the actual Task 3a (extract `Context` to `context.hpp`) is the correct solution. Task 3 Step 2 reflects the post-3a state.
- No behavior change is intended; if smoke test (Task 17) reveals any diff, investigate per the "Bugfix Rule: Fix minimally" — don't refactor while fixing.

---

## Execution Handoff

**Plan complete and saved to `docs/superpowers/plans/2026-08-05-domain-architecture-refactor.md`. Two execution options:**

1. **Subagent-Driven (recommended)** — I dispatch a fresh subagent per task, review between tasks, fast iteration. Best for catching issues early since each task builds on prior ones.

2. **Inline Execution** — Execute tasks in this session using executing-plans, batch execution with checkpoints for review.

**Which approach?**
