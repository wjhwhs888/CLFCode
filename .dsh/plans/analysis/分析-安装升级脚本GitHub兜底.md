状态：已批准

# 分析-安装升级脚本 GitHub 兜底

- **日期**：2026-12-16
- **来源**：用户更新 CLFCode 时，Gitee raw 安装入口返回 `403`；随后用户提出给安装、升级脚本增加 GitHub 兜底。分析期间用户再次实测 Gitee 入口，已可正常下载 `install.ps1` 并识别本机 `v0.11.0` 为最新版本；本机复测 `VERSION` 已由 `403` 变为 `302`。
- **范围**：只处理 Windows 安装、升级脚本的下载可用性。不处理 Gitee 账号或仓库可见性，不修改程序功能、安装布局、数据保留/回滚逻辑。

## 一、事实基线

### 1.1 两次现场表现

| 时间 | 请求 | 结果 |
|---|---|---|
| 用户首次更新 | `irm https://gitee.com/sherlock0923/CLFCode/raw/master/install.ps1 \| iex` | PowerShell 报 `Route error: ["Access denied", 4]`；脚本正文未执行 |
| 分析中复测 | 本仓库 raw、仓库页、发布页 | `403`，响应头 `Server: ADAS/1.0.214`、`BDWAF-Request-ID`；响应体同上 |
| 分析中复测 | Gitee 首页、个人主页、其他公开仓库 raw | 正常；其他公开仓库 raw 经 `302` 到 `raw.giteeusercontent.com` 后 `200` |
| 分析中复测 | Gitee API 查询本仓库、Gitee 公开仓库列表 | 本仓库 `404 Not Found Project`；账号公开仓库列表只有 `CLFTranslator`、`testCLFCode` |
| 分析中复测 | Gitee Git 读取 | 禁用凭据后要求认证；使用本机已配置凭据可读到 `master` `0b5ce53` |
| 用户稍后重试 | 同一条 Gitee `irm ... \| iex` | 正常取得并执行脚本，提示已是最新 `v0.11.0` |
| 本轮末尾复测 | Gitee raw `VERSION` | `302`；Gitee release API `200` |

**结论**：首次失败是 Gitee 对该仓库匿名 Web/raw 请求的拒绝；当时仓库对匿名读者不可见，仅授权 Git 与后来恢复的匿名入口可用。具体为何恢复、当时为何被限制，Gitee 响应没有给出可验证说明，本任务不猜测、不依赖 Gitee 后台状态。可确定的是：单一 Gitee 下载入口会让用户更新完全受该端可用性影响，而 GitHub 镜像当时及现在均可访问。

### 1.2 两个官方入口当前均可用

- GitHub 仓库 `wjhwhs888/CLFCode` 是项目约定的自动镜像；`AGENTS.md` 规定只推 Gitee，GitHub 由镜像同步。
- 本机实测 GitHub raw 的 `install.ps1`、`upgrade.ps1`、`VERSION` 均可下载，当前 master 的脚本内容与本地一致。
- GitHub Release `v0.11.0` 资产 `CLFCode-v0.11.0-win64.zip` 可下载，API 公布摘要 `sha256:66be584d…ede45eed` 与本地发布包一致；本次恢复安装曾使用该包并验证 `--version`。
- 不能由此假定 GitHub 永远实时：镜像同步可能滞后；未认证 GitHub API 也有速率限制。因此兜底应优先确定性直链，把 API 当次选，不应把 GitHub 当成实时性高于 Gitee 的版本权威。

## 二、现有脚本调用链

### 2.1 `install.ps1`

1. 读取 Gitee raw `VERSION`（10 秒超时）；任何异常直接 `exit 1`。
2. 比较本地 `$INSTALL_DIR\VERSION`；相同则提示已是最新并 `return`。
3. 下载 Gitee `releases/download/<version>/CLFCode-<version>-win64.zip`（300 秒超时）。
4. 仅当直链失败时，查 Gitee `api/v5/.../releases/latest`（10 秒超时），取第一个 `*win64.zip` 资产再下载。
5. 下载成功后沿用现有解压、安装、数据备份/恢复、PATH、卸载脚本写入与验证。

脚本所有地址都写死为 Gitee；步骤 4 的“备用方式”仍依赖同一 Gitee，无法跨服务恢复。入口注释、最终提示、生成的发布说明也主要展示 Gitee。

### 2.2 `upgrade.ps1`

1. 检查安装目录已有 `CLFCode.exe`。
2. 读取 Gitee raw `VERSION`（10 秒）；失败直接 `exit 1`。
3. 本地版本不同时，从 Gitee raw 下载 `install.ps1`（60 秒），转写成带 BOM 临时文件并执行；由安装器再次读取版本并下载/安装发布包。

升级壳没有跨服务兜底；其下载的安装器还必须自己有能力在第二阶段回退，否则只是把失败推迟到执行安装器时。`upgrade.ps1` 的 `CLFCODE_TEST_INSTALL_URL` 已可把安装器下载指向本地测试副本。

### 2.3 无法由脚本内部兜底的一步

用户最先执行的 `irm <脚本地址> | iex` 在脚本尚未下载前就已失败。**脚本内部的兜底无法让一条打不开主地址的命令自行启动**；首次取得新脚本需要可用的另一入口（README 提供 GitHub raw 命令），或 Gitee 入口恢复。已经安装的旧升级壳也没有新兜底代码，不能凭空升级自身。这是交付边界，不是设计可以消除的缺陷。

## 三、需要解决的问题与风险

1. **版本与脚本/资源必须来自同一逻辑流程。** 只把最外层域名改为 GitHub 不够：安装器内部仍可能访问 Gitee。
2. **回退触发要覆盖实际故障面。** 包括 HTTP 403/5xx、连接/超时、空或非法版本、脚本下载失败、发布包直链/API 均失败。不能只针对本次 403 特判。
3. **回退不能降级或混装版本。** Gitee 报告 `vX` 且本机不同，若其资产端失败而 GitHub 可用，应取 GitHub 上同一个 `vX` 的资产；不应因为 GitHub `latest` 更新就悄悄安装另一版本。版本字符串进入 URL/文件名，需基本格式校验，防止空值/异常响应构造错误地址。
4. **顺序与延迟。** 保留 Gitee 首选；只有该路径失败才提示并切换 GitHub。失败下载本来就可能等满超时；兜底不能吞掉错误、无限重试或把两种来源的错误混成一个无法定位的提示。
5. **GitHub API 限额与镜像滞后。** 优先 `github.com/.../releases/download/...` 标准直链，API 仅作次选；不要用 `api.github.com/.../releases/latest` 作为版本主来源。若镜像尚无该版本，明确报告两端失败，不安装其他版本。
6. **升级壳与安装器职责重叠。** 当前版本查询/网络失败在两处各自实现，简单复制一套会让两处顺序、校验、提示漂移。设计应让升级壳只负责取得可执行的安装器（带兜底），版本/资产选择由安装器收口；或明确证明另一分工更小且一致。需保持升级的本地已装检查与临时文件清理。
7. **成功路径的安全边界不能改变。** 回退只更换下载位置；解压前目标存在断言、占用探测、备份/回滚、保留用户数据、PATH 去重、卸载脚本生成与验证均保持。官方 GitHub 镜像是项目既有信任源；不新增 token、不通过私有仓库凭据下载、不绕过证书校验。发布包完整性校验/签名是独立增强，本次不借机扩大到新信任模型。
8. **`irm | iex` 编码兼容。** `install.ps1`、`upgrade.ps1` 当前为无 BOM、LF、无 `param()`，同时用于 Windows PowerShell 5.1 与 PowerShell 7。新增中文提示/函数不得引入 BOM、顶层 param 或仅 PS7 语法。
9. **测试可能污染真实安装。** 安装器会改用户 PATH、目录及文件；必须沿用隔离目录/跳过 PATH 的测试钩子或等价隔离，只用本地可控端点模拟成功/失败/超时，不能拿真实 `%USERPROFILE%\CLFCode` 或正式 API 当测试夹具。

## 四、建议范围

### 4.1 纳入

- `install.ps1`：Gitee 首选的版本查询、发布包下载（直链→API）失败后切 GitHub；修复最终用户提示中仍只展示 Gitee 的文案使其准确。
- `upgrade.ps1`：获取并执行安装器时跨 Gitee/GitHub 兜底；保持保留数据的升级路径。
- `README.md`：说明默认命令、Gitee 不可用时可直接用 GitHub raw 备用入口，以及 `upgrade.ps1` 优先于卸载重装。
- `release.ps1` 生成的 `README.txt`：同步展示 GitHub 备用入口，避免新包说明仍把 Gitee 当唯一入口。
- 可重复的脚本级测试与实测记录；文档索引/进度更新。

### 4.2 不纳入

- 不给私有仓库添加 Gitee token、不绕过 Gitee 权限、不修改 Gitee 可见性。
- 不改 `release.ps1` 的上传逻辑、版本号或已发布 zip。
- 不重写安装器备份/回滚、不改变安装目录/PATH/卸载脚本格式；不新增签名验证体系；不推 GitHub 分支/提交（继续遵守仅推 Gitee）。
- 不处理 CLFCode C++ 主线的 S0/B 等功能排期。

## 五、待批准的方向

1. 采用 **Gitee 主、GitHub 备用**，仅在主路径失败时回退并明确提示当前来源；不是双写、不是并行竞速下载。
2. 版本与安装包保持同一版本；GitHub 落后时宁可给出双端失败信息，也不安装不同版本或报“已是最新”掩盖失败。
3. 文档同步提供 GitHub raw 手动入口；接受“旧客户端第一次取得新脚本”的启动边界。
4. 仅做下载高可用，不扩展成发布完整性/签名方案，也不改变安装数据语义。

2026-12-16 用户批准分析（Gitee 主、GitHub 仅在失败后回退；保持同版本与现有安装语义；文档同步；不扩展签名或私有认证）。批准后再编写对应设计与测试方案；批准前不改脚本或测试。

## 六、实现中发现的基线缺陷与范围修订（2026-12-16，用户已批准）

真实网络隔离烟测（原分析/设计/测试批准后的验证）发现：新安装器在 PowerShell 7 可经 Gitee 或强制 GitHub 回退安装官方 `v0.11.0`；在 Windows PowerShell 5.1 中，下载与新增 ZIP 校验成功，却在原有 `Expand-Archive -Path $zipPath -DestinationPath $tempExtract -Force` 处失败：“找不到 ExtractToDirectory 的重载，参数计数为 3”。

- **不是本次兜底引入的回归**：用 `git show HEAD:install.ps1` 的改动前原始脚本在同机、同宿主、同官方发布包、全新隔离目录复测，得到同一失败；新逻辑此前尚未写安装段。
- **根因边界**：Windows PowerShell 5.1 运行的 .NET Framework 中 `ZipFileExtensions.ExtractToDirectory` 仅有 `(ZipArchive, String)` 二参数重载；官方包由新工具生成，ZIP 条目录名使用反斜杠，PS 5.1 的 `Expand-Archive` 在该形态下尝试调用不存在的三参数重载。PS 7 正常；PowerShell 5.1 对先前测试夹具的另一种 ZIP 形态也正常，故纯本地小包矩阵未自曝该差异。
- **影响**：不改则受支持宿主 Windows PowerShell 5.1 虽然在本次兜底矩阵全过，真实升级仍会在下载后回滚；用户原来那条 `irm | iex` 无法完成安装，兜底承诺不完整。
- **建议最小修订**：把安装段这一行 `Expand-Archive` 改为 `[System.IO.Compression.ZipFile]::ExtractToDirectory($zipPath, $tempExtract)`（二参数、Windows PowerShell 5.1 与 PowerShell 7 均支持）。已在同一官方包上用 Windows PowerShell 5.1 做只写隔离目录的诊断：二参数直接解压成功，`bin\Release\CLFCode.exe` 存在。其余安装、备份、恢复、回滚不改；需新增针对“反斜杠条目 ZIP”的跨宿主回归用例，再完成真实网络两宿主验证。
- 此修订超出原批准范围（原文要求“安装段仍用 Expand-Archive、不改安装逻辑”），故补记并等待用户批准，不静默扩大实现。

2026-12-16 用户批准上述最小修订；实施与复测结果记入测试报告/PROGRESS。

## 七、真实网络复验发现的 GitHub raw 可达性问题与端点修订（2026-12-16，用户已批准）

解压修订后 Windows PowerShell 5.1 真实 Gitee 安装通过；强制 GitHub 回退却在查询 GitHub raw `VERSION` 时 10 秒超时，未开始下载资产。继续分宿主、分端点实测：

- PowerShell 7：raw `VERSION` 0.53 秒成功，但 raw `install.ps1` 一次 20 秒超时；GitHub REST API 与 release 资产可用。
- Windows PowerShell 5.1：raw `VERSION` 第一次 10 秒超时，放宽到 30 秒曾 22.13 秒成功；随后连续三次 30 秒超时。与此同时 GitHub `releases/latest`、contents API 多轮均 0.12–1 秒成功（两者返回同一 `install.ps1` 的 SHA-256 与 Gitee master 一致、13,733 字节）；GitHub release ZIP 直链 4.8 秒成功且摘要等于官方包。
- curl 能取 raw 不代表产品所用的 .NET/PowerShell HTTP 栈能稳定取到；只加长版本超时或对同一 raw URL 重试，仍会在真实 Windows PowerShell 5.1 回退链卡住，不能作为可靠修复。

**建议端点修订（只影响 GitHub 回退的内部元数据/脚本获取，不改变顺序、同版规则、数据语义或信任源）**：

1. GitHub 版本元数据改用官方匿名 REST `releases/latest` 的 `tag_name`，不再以 GitHub raw `VERSION` 为主。Gitee 仍先走 raw `VERSION`；只有其失败才调用 GitHub API。该接口无最新版本时自然进入双端失败。
2. 升级壳从 GitHub 取 `install.ps1` 改用官方 contents API（`contents/install.ps1?ref=master`，JSON `encoding=base64`，UTF-8 严格解码），使用明确 User-Agent/Accept，沿用同样脚本标头验真。Gitee raw 仍为首选。
3. 发布包仍优先 GitHub release 标准直链（Windows PowerShell 5.1 实测可用），失败才用已有 tag API；不改发布资产/Gitee。
4. 代价：GitHub 匿名 REST 限额 60 次/小时（本机观测剩余约 42）；回退最多多一次 latest 查询、一次 contents 查询，正常 Gitee 主路径零 API 消耗。README 的 GitHub raw 人工入口保留并如实说明脚本内部兜底使用 GitHub API；若 raw 人工入口也打不开，仍可直接访问公开 GitHub 发布页下载。

2026-12-16 用户批准上述端点修订，进入实现与复验。
