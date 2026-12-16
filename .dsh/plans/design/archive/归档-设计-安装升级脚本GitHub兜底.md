状态：已批准

# 设计-安装升级脚本 GitHub 兜底

- **日期**：2026-12-16
- **依据**：已批准 `.dsh/plans/analysis/分析-安装升级脚本GitHub兜底.md`（2026-12-16）。
- **目标**：Gitee 任一网络环节失败时，安装器可自动使用项目公开的 GitHub 镜像取得同一版本并完成原安装流程；升级入口能取得带该能力的安装器。正常路径与用户数据语义不变。

## 一、冻结的行为契约

### D1 来源与优先级

- 下载源只有两个：Gitee（主）与 `wjhwhs888/CLFCode` GitHub 镜像（备）。不新增第三个源、不访问私有仓库、不带 token。
- **版本查询**固定顺序：Gitee raw `VERSION` → GitHub raw `VERSION`。Gitee 成功时完全不请求 GitHub 版本接口。
- **安装包下载**按“最近成功的版本来源优先，另一来源其次”排序：
  - Gitee 提供版本时：Gitee → GitHub；
  - Gitee 版本失败、GitHub 提供版本时：GitHub → Gitee。
  每个来源内先走确定性 release 直链，再走该来源的 release API 查同一 tag 的资产。
- 不使用 `releases/latest` 作为下载回退入口。API 使用 `releases/tags/<version>`，防止 Gitee 选定 `vX` 后因 GitHub 最新是 `vY` 而取错包。
- 失败只影响当前候选：继续下一个候选/来源；所有候选均失败才失败。不做并行竞速、不循环重试同一 URL、不静默吞掉错误。

### D2 版本必须可信、同版

- `VERSION` 必须是单个非空字符串，去首尾空白后匹配 `^v[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?$`。空值、HTML、多行/含路径字符的值视为该来源失败，进入下一来源。
- 选定 `$latestVersion` 后，后续直链/资产名都使用该版本且资产名严格为 `CLFCode-$latestVersion-win64.zip`。API 返回其他版本或其他 `*win64.zip` 不采用。
- Gitee 返回有效版本且与本地相同：保留“已是最新版本”并返回，不下载资产、不查询 GitHub。
- GitHub 只用于回退；即使其最新 tag 较新，本流程也只取已选定的 `$latestVersion`。该 tag/资产不可用则报两端失败，不降级、不升级到别的版本。

### D3 可回退的失败面与下载校验

- 版本查询：HTTP 非成功、连接失败、超时、空值/格式非法，均回退。
- 发布包每个候选：直链/API 请求或下载异常、API 无精确资产、返回非 ZIP/损坏 ZIP、缺少正确版本目录或可执行文件，均为该候选失败并继续。HTTP 200 的登录页/拦截页不能当成功。
- ZIP 验收只读打开，规范化 `/`/`\` 后须存在：
  - `CLFCode-<version>/bin/Release/CLFCode.exe`
  - `CLFCode-<version>/VERSION`，且 UTF-8 内容去空白等于 `<version>`
- 不新增哈希/签名强制校验；成功下载的包仍由既有安装段解压、安装、验证。失败的临时包删除；成功包沿用现有安装段生命周期。下载只负责确认“这是正确版本的发布包”，不替代安装器的 PATH、占用探测、备份、回滚等验证。
- 超时沿用现有量级：版本查询 10 秒/次，API 查询 10 秒/次，脚本下载 60 秒/次，ZIP 下载 300 秒/次。每候选最多一次，不新增无界等待。

### D4 来源可观测、错误可定位

- 正常 Gitee 成功不增加失败/切换提示；显示最新版本、下载进度和完成信息。
- 失败候选给黄色警告，至少指出哪个来源/方式失败及原因；发生跨来源时明确显示类似“Gitee 获取失败，已切换到 GitHub 镜像”或“Gitee 发布包下载失败，切换 GitHub 镜像”。
- 两端均失败：退出码非 0，列出 Gitee/GitHub 的最后失败原因，并提示可用发布页/稍后重试；不打印伪造的版本/成功。
- 完成时显示下载来源（Gitee 或 GitHub 镜像，以及直链/API）；正常行的绿色成功语义仍只在真正成功后出现。
- 提示中不打印凭据、环境变量或额外敏感信息。公开 URL、HTTP 错误文本可显示。

## 二、`install.ps1` 结构设计

### D5 常量集中

保留 `irm | iex` 顶层无 `param()`、UTF-8 无 BOM、LF。集中列出两个来源的 raw / release / tag API 基址，不在多个分支散落字符串：

| 来源 | raw | release 直链基址 | tag API 基址 |
|---|---|---|---|
| Gitee | `https://gitee.com/sherlock0923/CLFCode/raw/master` | `https://gitee.com/sherlock0923/CLFCode/releases/download` | `https://gitee.com/api/v5/repos/sherlock0923/CLFCode/releases/tags` |
| GitHub | `https://raw.githubusercontent.com/wjhwhs888/CLFCode/master` | `https://github.com/wjhwhs888/CLFCode/releases/download` | `https://api.github.com/repos/wjhwhs888/CLFCode/releases/tags` |

GitHub API 请求带明确 `User-Agent: CLFCode-Installer` 与 `Accept: application/vnd.github+json`；匿名、无 token，遵循其限流。raw/release 是普通 HTTPS/重定向，沿用 `Invoke-RestMethod`/`Invoke-WebRequest`，不关闭证书校验、不引入外部命令依赖。

### D6 小函数职责

安装器内新增私有职责函数（实现名可调整，但职责/返回契约不变）：

1. **取版本**：输入有序来源，返回 `{Version, Source, Failures}`；逐项处理并警告，全失败抛汇总错误。不退出进程、不写安装目录。
2. **校验发布包**：输入包路径与期望版本，返回有效/无效及原因；不移动/解压/删除它。
3. **取同一版本发布包**：输入版本、优先来源、目标临时路径；按 D1 的“来源→直链→tag API”生成候选。每候选下载到同一 `$env:TEMP\CLFCode-<version>.zip`，校验失败即删；返回 `{Path, SourceLabel, Via, Failures}`，全失败清理并抛汇总错误。不安装。

函数只做下载与校验；不复制既有解压/备份/回滚代码。安装段仍使用原 `$zipPath`、`Expand-Archive` 及后续流程，尽量保持原行号以后逻辑不变。

### D7 主流程接线

1. 从 Gitee → GitHub 解析最新版本；失败转到统一红色错误 + `exit 1`。
2. 解析成功后做原有本地版本比较与提示；已最新仍 `return`。
3. 调取包函数，按最近版本来源决定 Gitee/GitHub 顺序；成功得到已校验 ZIP 与来源信息。
4. 打印大小与来源，然后**原样**进入现有安装段：备份数据/改名旧目录→解压→目标不存在断言→移动→恢复数据→PATH→写卸载脚本→验证。
5. 跨来源切换不改变安装路径/PATH/脚本模板。`uninstall.ps1` 嵌入内容不改。

### D8 `install.ps1` 的文案

- 顶部用法注释保留原 Gitee 命令，并补 GitHub 镜像 raw 命令。
- “已是最新”与成功后的升级提示同时给出 Gitee 与 GitHub raw 命令：脚本内兜底不能帮助用户取得第一份脚本，因此必须让备用入口可直接复制。
- 版本查询/下载不再用泛化的“请检查网络连接”掩盖两端错误；最终发布页提示给两端仓库 release 地址。`●` 标题等既有正常输出保留，减少用户迁移成本。

## 三、`upgrade.ps1` 结构设计

### D9 薄壳只负责“取得并运行安装器”

- 保留：脚本顶部常量/用法、安装存在性检查（`$INSTALL_DIR\bin\Release\CLFCode.exe`）、隔离测试目录与跳过 PATH 的环境钩子行为、临时文件 `finally` 清理、转写带 BOM 副本后在当前会话执行、传播退出码。
- **移除升级壳自己的 Gitee `VERSION` 查询与版本比较**。版本优先级、本地比较、镜像滞后、资产选择、下载校验全部只在安装器实现一次；升级壳不再可能在第一步被 Gitee `VERSION` 单独卡住，也不再先打印一套版本结果后由安装器重算。
- 获取安装器的顺序：Gitee raw `install.ps1` → GitHub raw `install.ps1`，各一次 60 秒。Gitee 失败明确警告并切换；两端错误可读，均失败 `exit 1`，不执行任何内容。
- 若设置且命中既有 `CLFCODE_TEST_INSTALL_URL` 本地文件，沿用本地测试副本路径，不访问远端；这是既有测试 seam，不用于正常用户。

### D10 下载内容验真与执行

- 每个下载先写唯一临时文件，以 UTF-8 严格读取。必须非空且符合安装脚本的稳定标头（首行 `# CLFCode Windows 安装脚本`，且含 `$ErrorActionPreference = "Stop"` 等安装器结构标记）；普通网页/空响应/截断脚本视为该来源失败，清理后尝试下一来源。不使用可能随版本变化的整文件哈希。
- 只有验真的文本才写 `$tmpBom` 并 `& $tmpBom`；执行阶段异常/非零退出转成非 0。无论是跳过（已最新/升级完成）、失败还是异常，`finally` 删除原名与 `.bom.ps1` 两份临时文件。
- 版本相同是否退出由安装器决定：仍会下载/执行安装器，然后显示“已是最新版本”并正常返回。不再保留升级壳的重复 VERSION 请求/“当前→最新”预提示；安装器的本地版本行提供该信息。

### D11 首次取得脚本的边界

- 新的 Gitee raw `upgrade.ps1` 在 Gitee VERSION（甚至 raw 主机）失败时可从 GitHub 取得安装器，但用户必须已经能执行新 `upgrade.ps1`。
- README 同时给出 GitHub raw 的安装/升级命令，供以下场景首次启动：Gitee raw 完全不可用，或本机仍是旧升级壳。GitHub raw 脚本由镜像同步；发布顺序仍只推 Gitee。

## 四、文档与发布说明

- `README.md`：保留 Gitee 默认安装/升级命令；紧邻增加“GitHub 镜像备用入口（Gitee raw 不可用时）”及两条可直接执行的命令。明确升级保留配置/历史，不建议卸载重装；不改变 API Key 说明与开发文档。
- `release.ps1`：只改生成 `README.txt` 的 here-string 文案，列同两条 GitHub 备用命令。上传逻辑、构建、压缩、`VERSION` 均不改。
- `.dsh/plans/README.md` 与 `.dsh/PROGRESS.md`：按门禁记录状态和实测证据，不改归档。

## 五、兼容、安全与失败边界

| 项目 | 设计 |
|---|---|
| Windows PowerShell 5.1 / PowerShell 7 | 只用两者支持的语法/API（hashtable、`[string]`、正则、`System.IO.Compression.ZipFile`、`Invoke-*`）；两者语法解析和本机测试 |
| `irm \| iex` | 脚本保持无 BOM、LF、无顶层 `param()`；函数名带 `Clf` 前缀避免覆盖用户常见函数。脚本仍沿用全局 `$ErrorActionPreference` 行为 |
| 证书/来源 | 只 HTTPS 官方 Gitee/GitHub；不跳过证书检查。来源切换是项目既定镜像信任，不声称新增供应链签名 |
| 误判成功 | ZIP 必须真实可读并含精确版本目录；升级脚本必须有安装器标头。软 404/登录页不再进入安装/执行 |
| 下载失败 | 只清理自己下载产生的临时包，不碰已有安装目录；安装段失败仍由既有回滚负责。成功下载后安装失败不尝试另一来源重复安装（那会扩大状态机风险） |
| 现有配置/历史 | 不改变备份/恢复、PATH、卸载模板；升级集成测试验证哨兵数据保留 |
| 性能 | 正常 Gitee 路径只多一次轻量 ZIP 只读校验，版本请求次数不增（升级壳反而少一次重复版本查询）；仅失败路径承担后续候选耗时 |

## 六、实现文件与验证入口（测试细节见下一阶段文档）

- 产品或维护脚本：`install.ps1`、`upgrade.ps1`、`README.md`、`release.ps1`（仅生成说明文本）。
- 新增可重复脚本 QA：放 `tools/` 下独立 PowerShell 脚本；自建断言与本地回环 HTTP 夹具，不依赖 Pester/互联网状态，不操作用户真实安装。测试临时副本仅替换 URL 常量；生产脚本不新增下载地址覆盖后门。
- 手工/集成证据：Windows PowerShell 5.1 与 PowerShell 7；正常路径、403/5xx/连接失败、软拦截 HTML、损坏包、全失败、升级保留数据、已最新与未安装边界；真实双端只读探测，真实安装只用隔离目录。
- 未获测试方案批准前不写测试、不改产品脚本。

2026-12-16 用户批准本设计；以下测试方案获批后方可写测试与实现。

## 七、实现中修订：Windows PowerShell 5.1 解压兼容（2026-12-16 用户已批准）

真实网络对照发现改动前 `HEAD` 在 Windows PowerShell 5.1 对官方 v0.11.0 ZIP 也失败于原 `Expand-Archive` 的三参数重载缺失；详见分析 §六。为让已批准的兜底在两种宿主真实可用，提议只把安装段解压调用替换为：

```powershell
[System.IO.Compression.ZipFile]::ExtractToDirectory($zipPath, $tempExtract)
```

- .NET Framework 4.0 环境已有该二参数 API，PowerShell 7 亦支持；同一官方包在 Windows PowerShell 5.1 隔离诊断已成功解压并得到 `bin\Release\CLFCode.exe`。
- 仍先删除旧 `$tempExtract`，再向空/不存在目标解压；之后的目标存在断言、移动、备份/恢复、失败回滚全部不变。下载包已由 `Test-ClfReleasePackage` 只读校验；正式解压失败仍由原 catch 回滚。
- 不新增外部解压程序、不修改发布 ZIP、不改 `release.ps1` 打包、不重写安装流程。若修订获批，测试新增“带反斜杠条目的 ZIP”回归，并把 Windows PowerShell 5.1 真实网络安装列为必须通过。

2026-12-16 用户批准此修订，实施按本节限定范围执行。

## 八、实现中修订二：GitHub 内部回退改用 REST API（2026-12-16 用户已批准）

依据分析 §七的 Windows PowerShell 5.1/7 真实网络证据，保留 D1–D12 的其余契约，仅替换 GitHub 内部回退的元数据/脚本端点：

- **版本来源**：仍 Gitee raw `VERSION` → GitHub。GitHub 项改为 `GET https://api.github.com/repos/wjhwhs888/CLFCode/releases/latest`，显式 `User-Agent: CLFCode-Installer`、`Accept: application/vnd.github+json`，取 `tag_name` 字符串后仍走 `^v[0-9]+\.[0-9]+\.[0-9]+...$` 校验。Gitee 成功时零 GitHub 请求；GitHub 只在 Gitee 版本失败后被调用。失败/限流/缺 tag 进入现有双端失败。
- **安装包**：不改。仍按最近版本来源顺序；GitHub 先 `github.com/.../releases/download/vX/CLFCode-vX-win64.zip`，失败才 `api.github.com/.../releases/tags/vX`；只取精确名称、校验 ZIP。实测 API `releases/latest` 只用于回退版本标签，不用它选安装包。
- **升级壳取安装器**：仍优先 Gitee raw；失败后改为 `GET https://api.github.com/repos/wjhwhs888/CLFCode/contents/install.ps1?ref=master`（同一 User-Agent，`Accept: application/vnd.github+json`）。响应须 `encoding == "base64"` 且有非空 `content`，去空白后 Base64 解码为字节，以严格 UTF-8 解码为文本，再走既有脚本标头/结构验真/BOM 副本/退出传播。不把 API JSON 原样当脚本执行。API 错误、非 Base64、截断/无效 UTF-8、非安装脚本都算 GitHub 源失败。
- **常量与测试**：集中添加 GitHub latest/contents 基址；本地夹具按路径返回 `{"tag_name":...}` 或标准 contents JSON（base64 内容）。ST-02 从“全脚本无 releases/latest”改为“Gitee API 不使用 latest；GitHub 仅版本发现用 latest，资产仍 tags/<version>”。所有原先预期 `/github/raw/VERSION` 的确定性用例迁移到 `/api/github/releases/latest`；升级壳原 `/github/raw/install.ps1` 迁移到 `/api/github/contents/install.ps1`。README 外部 raw 入口不改。
- 真实网络要求：NET-03/后续升级真网烟测必须跑通新 API 端点；Windows PowerShell 5.1 不再因 raw 超时卡住。若未来 GitHub API 限流，双端错误须明确，不能伪报成功；正常 Gitee 路径不消耗 GitHub 配额。

2026-12-16 用户批准此端点修订，实施按本节执行。
