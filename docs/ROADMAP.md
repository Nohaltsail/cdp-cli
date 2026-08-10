# cdp-cli 新增项清单（按常用度优先级）

> 基于源码直接核对（README + `main.cpp`、`context.hpp`、`cmd_runner.hpp`、`base.hpp`、
> 所有 `domains/*.cpp`、`cli/*.cpp`）整理得出。

## 评估依据

- 直接核对了源码，确认现有覆盖：`Browser`(1) / `Target`(4) / `Page`(4) /
  `Runtime`(1) / `Network`(**仅 cookies 3 个**) / `DOM`(3) /
  `Input`(**仅内部 mouse 1 个**)
- README "Limitations / future work" 段落自列 4 项
- 对齐 puppeteer / playwright / chrome-remote-interface 高频使用场景

---

## Tier 1 — 日常自动化刚需（不做就没法当生产力工具）

| # | 新增项 | 缺口证据 | 拟新增子命令 |
|---|---|---|---|
| 1 | **`type` 键盘输入** | `InputDomain` 只暴露 `dispatch_mouse`，没有 `dispatchKeyEvent` / `insertText`。任何表单/登录自动化都要这个 | `type <selector> <text>` |
| 2 | **`wait selector` / `wait visible` / `wait text`** | 当前 `wait` 只等 CDP 事件（`Page.loadEventFired` 等），不能等 DOM 状态。动态页面交互的命门 | `wait selector <css> [--timeout]`<br>`wait visible <css>`<br>`wait text <substr>` |
| 3 | **Network 请求/响应抓取** | `network.cpp` 只有 cookies 三件套。`Network.enable` + `Network.requestWillBeSent` / `responseReceived` / `loadingFinished` 全缺 | `network log` (stream)<br>`network get <requestId>`<br>`network list [--url-filter]` |
| 4 | **Console 日志捕获** | 无 `Log` / `Runtime.consoleAPICalled` / `Log.entryAdded` 订阅。debug 必备 | `console log` (stream)<br>`console clear` |
| 5 | **`back` / `forward` 历史导航** | `Page` 只有 navigate/reload。`Page.navigate` 用 `javascript:history.back()` 是 hack，应直接 `Runtime.evaluate` 或 `Page` 标准 history API | `back` / `forward` |

## Tier 2 — 高频场景（抓取/测试主力）

| # | 新增项 | 缺口证据 | 拟新增子命令 |
|---|---|---|---|
| 6 | **Emulation 域** | README 在 "Adding a new CDP domain" 示例里点名 `Emulation` 但未实现。设备/UAP/地理/时区/网络限速全缺 | `emulate device --width --height`<br>`emulate ua <string>`<br>`emulate geo --lat --lng`<br>`emulate network --offline\|slow-3g\|4g`<br>`emulate timezone <tz>` |
| 7 | **`scroll`** | 无滚动命令。懒加载页面抓取必备。可用 `Runtime.evaluate` 但要高频封装 | `scroll --x --y`<br>`scroll bottom`<br>`scroll selector <css>` |
| 8 | **`hover`** | 只有 `click`，无 hover。hover 触发的菜单/tooltip 测不了 | `hover <selector>` |
| 9 | **`--watch` 事件流模式** | README Limitations 明确列出 "No --watch event-stream mode"。监听网络/console 必备 | `--watch <Domain.event>[,<event>...]` |
| 10 | **持久会话 / REPL** | README Limitations: "CdpClient opens a new WebSocket per command"。脚本化批量场景每次重连开销大 | `cdp-cli repl`<br>或 `cdp-cli session --script cmds.txt` |
| 11 | **Fetch 域（请求拦截/mock）** | 完全缺失。Mock 后端响应、屏蔽广告/追踪是抓取刚需 | `fetch block --url-pattern`<br>`fetch mock --url --status --body`<br>`fetch continue --url-pattern` |
| 12 | **`title` / `url` / `content` 取值** | 当前要 `eval "document.title"`，没有专用快速命令 | `title`<br>`url`<br>`html [--selector]` |

## Tier 3 — 性能与调试（中频但重要）

| # | 新增项 | 缺口证据 | 拟新增子命令 |
|---|---|---|---|
| 13 | **Performance 指标** | README 在示例里点名 `Performance` 但未实现。`Performance.getMetrics` 简单且 ROI 高 | `perf metrics`<br>`perf trace --out trace.json` |
| 14 | **Tracing 域** | 完全缺失。Chrome performance trace 是 perf 分析标配 | `trace start --categories`<br>`trace stop --out trace.json` |
| 15 | **Storage 域** | README 点名 `Storage` 但未实现。localStorage/indexedDB/clearForStorageOverride 缺 | `storage clear [--origin]`<br>`storage ls --type=local\|session` |
| 16 | **Profiler（CPU profile）** | 完全缺失 | `profile cpu start`<br>`profile cpu stop --out cpuprofile.json` |
| 17 | **元素级截图** | `screenshot --fullpage` 有了，但不能截指定 element 的 clip | `screenshot --selector <css>` |
| 18 | **`select` (下拉选项)** | 无 select 命令。可绕 `eval` 但应封装 | `select <selector> <value>` |

## Tier 4 — 生态/可用性（低频但加分）

| # | 新增项 | 缺口证据 | 拟新增子命令/变更 |
|---|---|---|---|
| 19 | **配置文件 `~/.cdpclirc`** | 每次都要带 `--port` 等参数。常见 CLI 默认都支持 | `~/.cdpclirc` (INI/JSON) |
| 20 | **Shell 补全脚本** | CLI11 自带，未导出。bash/zsh/fish/pwsh | `cdp-cli completion bash > ...` |
| 21 | **`--target` 按 title 匹配** | `Context::target_spec` 只支持 id 或 url 子串 | 扩展 `--target` 语义 |
| 22 | **Snap/Flatpak 浏览器检测** | README Limitations: "Linux/macOS paths cover common cases but not Snap/Flatpak" | `platform.cpp` 扩路径 |
| 23 | **TLS / `wss://` 支持** | README Limitations: "No TLS support"。非 localhost 场景需要 | `--tls --cert` 选项 |
| 24 | **`--dry-run`** | 无。脚本调试不便 | 全局 flag |
| 25 | **批量脚本模式** | 当前无。结合持久会话(#10) 价值更高 | `cdp-cli run script.cdp` |
| 26 | **`download` 跟踪** | `Page.downloadWillBegin` / `downloadProgress` 事件未订阅 | `wait download [--timeout]` |

---

## 推荐实施顺序（依赖关系 + ROI）

```
第 1 批 (基础交互闭环):  #1 type → #2 wait-selector → #5 back/forward
                       → #12 title/url/content
第 2 批 (抓取调试闭环):  #3 network log → #4 console log → #9 --watch
第 3 批 (环境模拟):     #6 emulate → #7 scroll → #8 hover → #11 fetch block/mock
第 4 批 (持久化):        #10 REPL/persistent session → #25 batch script
第 5 批 (性能):         #13 perf metrics → #14 trace → #16 cpu profile
第 6 批 (生态):         #19 config → #20 completion → #21 target-by-title → #22 snap/flatpak → #23 TLS
```

---

## 关键设计约束（已从源码核实）

每个 Tier 1-3 新增项均**符合 README "Adding a new CDP domain" 三文件 + 一行**的扩展模式：

1. `src/domains/<name>.{hpp,cpp}` 继承 `BaseDomain`，用 `send("method", params)`
   自动加域前缀
2. `CMakeLists.txt` 加一行 `.cpp`
3. `main.cpp` 加一行 `register_*_commands()`

**例外**：#2 `wait-selector`、#7 `scroll`、#8 `hover`、#12 `title/url/content` 是
**高层复合命令**（DOM.querySelector + Runtime.evaluate + Input.dispatch 组合），
应归入 `cli/` 而非 `domains/`，沿用 `dom.cpp` 里 `click` 的复合模式。

---

## 信号验证（来自 README 自陈 Limitations）

- "No TLS support (only `ws://`)" → 对应 #23
- "No interactive REPL or `--watch` event-stream mode" → 对应 #9、#10
- "CdpClient opens a new WebSocket per command" → 对应 #10 持久会话
- "Linux/macOS paths cover the common cases but not Snap/Flatpak" → 对应 #22

这 4 项是作者自己承认的 roadmap，优先级高，但放 Tier 2-4 是因为日常使用频率
不如 `type` / `wait-selector` / `network-log` / `console-log` 高。
