状态：已批准

# 测试-安装升级脚本 GitHub 兜底

- **日期**：2026-12-16
- **批准对象**：已批准设计 `.dsh/plans/design/设计-安装升级脚本GitHub兜底.md`（2026-12-16）。
- **原则**：先用本地可控 HTTP 夹具证明每种分支，再做有限真实网络烟测。确定性用例不依赖 Gitee/GitHub 当时在线状态；任何用例不修改用户真实安装目录或用户/系统 PATH。

## 一、测试环境与夹具

### T1 运行环境

- Windows 本机两种宿主：**Windows PowerShell 5.1.26100.10248** 与 **PowerShell 7.7.1**。同一套确定性用例逐宿主执行，分别记录结果。
- 新增 `tools/qa_installer_fallback.ps1`（兼容两宿主，自建断言与退出码）和本地回环夹具（Python 标准库，仅开发测试用，不是产品运行依赖）。测试装置不写入 `src/`、`bin/`、`release/`。
- 每个场景用子进程运行修改过的生产脚本文本，避免安装器 `exit` 结束测试进程，并分别捕获 stdout、stderr、退出码。

### T2 隔离与夹具约束

- 子进程设置 `CLFCODE_TEST_INSTALL_DIR=<场景唯一临时目录>\install`、`CLFCODE_TEST_SKIP_PATH=1`，并隔离 `TEMP`/`TMP` 到场景临时目录。断言测试前后真实用户 PATH、真实 `%USERPROFILE%\CLFCode\VERSION` 与旧文件哈希未变。不得为方便测试去掉生产脚本的这些隔离钩子。
- 夹具 HTTP 服务监听环回临时端口，按场景提供：`VERSION`、安装/升级脚本文本、release ZIP、Gitee/GitHub tag API JSON；可注入 403/404/500、延迟超时、空值/非法版本、HTTP 200 的 HTML 登录页、截断 ZIP、错误版本目录；记录每个请求的方法、路径、顺序。
- 测试包用唯一测试版本（如 `v9.9.9`，旧版 `v9.9.8`，另备较新的 `v9.10.0` 作镜像干扰）动态构造。正常包顶层为 `CLFCode-<version>/`，含 `bin/Release/CLFCode.exe` 标记文件和 `VERSION`；安装器只做文件级验证，不需要执行假 exe。测试不调用真实 API Key/模型。
- 生产脚本不加下载地址环境变量后门。测试读取原脚本，在**临时副本**中只把集中定义的 Gitee/GitHub URL 常量替换为环回地址；其余逻辑字节保持。API 返回的资产 URL 也指向对应环回前缀。已有 `CLFCODE_TEST_INSTALL_URL` 本地副本 seam 单独回归。
- 服务端错误页不得带真实凭据；产品脚本任何输出不得包含测试进程环境里的诱饵秘密（可放一个无关哨兵变量，确认不被打印）。

## 二、用例矩阵

以下每项默认在两种宿主各执行一次；专门注明全矩阵即 5.1 与 7.7.1 同时通过。断言同时检查退出码、用户可见关键提示、隔离目录最终状态、临时文件清理和夹具请求序列。

### A. 静态与文档

| ID | 场景/操作 | 预期 |
|---|---|---|
| ST-01 | 读原始 `install.ps1`、`upgrade.ps1` 字节并在两种宿主解析 | 两脚本均 UTF-8 无 BOM、LF、无顶层 `param()`、语法错误 0；不出现仅 PS7 可用语法 |
| ST-02 | 检查集中 URL 常量和请求日志 | raw/release/tag API 指向设计 D5 的官方 HTTPS 地址；活动请求无 `releases/latest`；GitHub 账号为 `wjhwhs888`，Gitee 账号保持 `sherlock0923` |
| ST-03 | 正常安装/升级输出与 README、`release.ps1` 生成模板 | Gitee 默认命令保留；Gitee raw 不可用时可直接执行的 GitHub raw 安装和升级命令均存在；升级提示不引导用户先卸载 |
| ST-04 | 静态回归 `release.ps1` | 两种宿主语法解析通过；只改其生成 README.txt 的文案，不上传、不改 zip/版本 |

### B. `install.ps1` 正常与部分降级

| ID | 夹具故障/响应 | 预期 |
|---|---|---|
| IN-01 Gitee 全健康、全新隔离目录 | Gitee `VERSION=v9.9.9`、直链 ZIP 有效 | exit 0；安装到隔离目录，VERSION/可执行文件正确，生成卸载脚本；完成行标 Gitee；日志只有 Gitee VERSION→Gitee 直链 ZIP，无 API/GitHub 请求；临时 ZIP 删除 |
| IN-02 Gitee 健康、已最新 | 隔离目录 VERSION 与 Gitee 返回一致 | exit 0；提示已是最新且显示 GitHub 备用升级命令；只请求 Gitee VERSION；目录文件哈希、临时目录不变 |
| IN-03 版本响应软失败 | Gitee 返回 200 空值，随后另跑非法版本/HTML；GitHub 返回有效 `v9.9.9` | Gitee 警告后切 GitHub；不把非法值写入 URL；最终从 GitHub 安装成功，请求顺序 Gitee raw→GitHub raw→GitHub 候选 |
| IN-04 主版本端点硬失败 | Gitee 403；另跑 Gitee 延迟超过 10 秒 | 快速失败/超时后 GitHub 成功；警告含来源和原因；超时确在约 10 秒量级触发，不无限阻塞 |
| IN-05 回退后来源优先 | Gitee 版本 403，GitHub 版本及直链均有效 | 取得 GitHub 版本后先试 GitHub 直链；成功即停，不再请求 Gitee release/API 或 GitHub API |
| IN-06 Gitee API 内备用 | Gitee 版本 200；直链 404；tag API 返回精确资产 URL，资产有效 | 自动经 Gitee API 下载成功，显示 Gitee/API；无 GitHub 请求；API 路径是 `releases/tags/v9.9.9`，不是 latest |
| IN-07 Gitee 资产全败→GitHub 同版 | Gitee 版本 200；Gitee 直链 403、tag API 404；GitHub 有 `v9.9.9` 有效资产，同时其 latest/VERSION 可设为较新的 `v9.10.0` | 警告切 GitHub；只下载 GitHub 的 `v9.9.9` 精确 URL，绝不安装 `v9.10.0`；无 GitHub VERSION 请求；成功 VERSION=v9.9.9 |
| IN-08 HTTP 200 假成功 | Gitee 直链返回 200 HTML 登录/拦截页；Gitee API 无资产；GitHub 有效 | HTML 被判非 ZIP 且不进入解压；警告后 GitHub 成功；最终安装版本不是 HTML 内容且文件正确 |
| IN-09 发布包损坏/错误版本 | 依次试到：截断/损坏 ZIP、空 ZIP、缺 exe、VERSION 内容不符、仅有一处版本目录错误，最后给有效 GitHub 包 | 每个坏候选都被拒绝并继续，错误说明可定位；最终只安装有效包；失败候选临时包被下一候选覆盖或在全败时清理 |
| IN-10 API 资产名不匹配或 API 资产坏 | Gitee/GitHub tag API 只返回 `other-win64.zip` 或另一 version 的资产；另跑 API URL 返回 200 HTML | 不采用不精确资产/不把 HTML 当成功，继续下一候选；全败进入 IN-14 断言 |
| IN-11 GitHub 直链败、GitHub API 成 | Gitee 版本/资产失败；GitHub 版本有效，直链 500，tag API 精确资产 URL 下载成功 | GitHub/API 成功且退出 0；确认 GitHub API 请求带显式 User-Agent/Accept，不因匿名 API 可访问而缺头失败 |
| IN-12 反向来源次序 | GitHub 提供版本；GitHub 直链与 API 均失败；Gitee 直链（或 API）提供同版有效包 | 顺序为 GitHub→Gitee，仍只装选定版本；Gitee 备用成功；证明不是永远死等 Gitee |

### C. 双端失败与副作用

| ID | 场景 | 预期 |
|---|---|---|
| IN-13 双版本端点失败 | Gitee 403、GitHub 500/超时/非法版本 | exit 非 0；输出包含两端失败原因，不出现绿色安装成功；无 ZIP/API 资产请求；隔离目标仍不存在或保持原样 |
| IN-14 版本成功但四资产候选全败 | Gitee 直链403+tag API404/缺资产；GitHub 直链500+API403/限流 | exit 非 0；错误汇总覆盖两个来源，不以“已是最新”或旧版本可用冒充更新成功；已存在目标目录内容哈希不变；隔离 TEMP 无失败 ZIP 残留 |
| IN-15 升级安装段失败仍回滚 | 包通过只读结构验收，但现有 `Expand-Archive` 阶段被夹具破坏（如 CRC/解压错误）；隔离目录已有旧版哨兵 | 非 0；旧目录恢复原名与原内容；不转去其他来源重复安装；仅原安装器错误路径，不改变数据语义。若 .NET 只读校验已能提前拒绝该 CRC，则此用例预期为“提前拒绝并继续兜底/不触碰旧目录”，记录实际边界，不削弱 IN-09/14 |
| IN-16 输出脱敏/无残留进程 | 任一失败和成功场景检查输出和子进程 | 不打印环境秘密；测试 HTTP 子进程退出，临时服务器端口释放；真实目录与 PATH 快照不变 |

### D. `upgrade.ps1`

升级夹具使用隔离旧安装：旧 `bin\Release\CLFCode.exe`、旧 `VERSION=v9.9.8`，并在 `config`、`doc\contextHistory`、`doc\log`、`doc\debug` 放不同内容哨兵。有效新 ZIP 带 `v9.9.9` 新 exe 和默认文件。服务端提供的安装脚本必须是当前生产脚本文本（仅替换 URL 常量），不另写简化版。

| ID | 场景 | 预期 |
|---|---|---|
| UP-01 未安装 | 隔离目标无 exe | exit 非 0，提示未安装；不下载/执行任何脚本；目标保持不存在 |
| UP-02 已最新经 Gitee 壳 | 隔离目录已是 `v9.9.9`，Gitee raw 升级安装脚本有效 | 壳只请求 Gitee 安装脚本一次，由安装器请求 Gitee VERSION 一次后提示已最新 exit 0；不再有壳自己的 VERSION 预查询；文件不变、临时脚本与 BOM 副本清理 |
| UP-03 Gitee 正常升级保留数据 | 旧 `v9.9.8`，Gitee raw 安装脚本及包有效 | 成功升级到 `v9.9.9`，新 exe/默认文件到位；四类哨兵配置/历史/日志内容全部保留；旧目录无 `.old-*` 残留；TEMP 脚本、BOM 及 ZIP 清理；不使用真实 PATH |
| UP-04 Gitee 全断、GitHub 全链回退 | Gitee raw 安装脚本、VERSION、资产均 403/不可用；GitHub raw 安装脚本有效，GitHub 提供版本和有效 ZIP | 壳警告后从 GitHub 取得并验真安装器；安装器再对 Gitee 失败逐级回退 GitHub；成功装 `v9.9.9`、哨兵保留；请求日志证明两段都由 GitHub 完成。**这是本次用户遭遇的主回归用例** |
| UP-05 主安装脚本软失败 | Gitee raw 安装脚本返回 200 HTML/空响应/缺安装器标头；GitHub raw 有效 | Gitee 响应被判无效且绝不执行；切 GitHub 后升级成功；无临时残留 |
| UP-06 两安装脚本来源均失败 | Gitee raw 403、GitHub raw 500/空脚本 | exit 非 0；警告含两端原因；旧安装哈希不变；不下载任何 ZIP；临时文件清理 |
| UP-07 壳取得安装器但内层失败/非零传播 | 两端 raw 均可返回结构有效安装器，但该安装器内容版本端点被夹具全设为失败 | 安装器非 0 后壳 exit 也非 0；若有输出则保留失败原因；无 BOM/临时脚本残留；旧安装不回滚成新版本 |
| UP-08 既有本地钩子回归 | 设 `CLFCODE_TEST_INSTALL_URL` 指向本地副本（其内部 URL 指向夹具） | 壳只使用本地副本，不请求远端 raw；仍完成升级/已最新；临时清理。未设置时生产行为不受影响 |
| UP-09 升级两份脚本路径一致 | 从夹具分别用 Gitee、GitHub 原始入口取得 `upgrade.ps1` 后执行 | 两条入口得到的本地脚本文本相同；不要求 GitHub 服务内容与本地未来版本字节相同，测试夹具用同一生产文本 |

## 三、真实网络与发布后烟测

| ID | 操作 | 证据/边界 |
|---|---|---|
| NET-01 | 只读探测 Gitee 与 GitHub 的 raw VERSION、安装/升级脚本、v0.11.0 release 资产（小范围或 HEAD/Range）及 tag API | 记录各状态码、重定向、资产摘要（若可得）。这是时点观测，不把外部临时波动当作确定性用例失败；失败照实报告 |
| NET-02 | 用原始生产 `install.ps1`（未改逻辑）对隔离安装目录与跳过 PATH 做真实 Gitee 安装 | 若 Gitee 当时在线：隔离目录 `CLFCode.exe --version` 为 v0.11.0；真实用户安装/PATH 哈希前后不变；清理隔离目录。若 Gitee 当时不可用，则记录其失败并由 GitHub 回退用例证明路径 |
| NET-03 | 复制生产安装器到临时文件，仅把 Gitee URL 常量改成不可达环回地址，GitHub 保留真实；隔离安装 | 实际走 PowerShell 网络栈经 GitHub raw/VERSION/release 重定向下载，验证 v0.11.0 可执行文件 `--version` exit0；两种宿主分别做；不修改仓库或真实安装 |
| NET-04 | 实现、提交并推送后（若用户授权推送）验证公开 raw 的 Gitee（主）与 GitHub 镜像（自动同步后）新脚本可取得 | 记录两端提交/内容摘要与同步时差；不向 GitHub 推送。若镜像尚未同步，不改用手动推 GitHub，报告等待/复查结果 |

## 四、通过标准与交付证据

1. ST、IN、UP 全部确定性用例在 Windows PowerShell 5.1 与 PowerShell 7.7.1 **两边均 PASS，无失败、无跳过**；NET 记录实际结果与限制。
2. 测试运行命令可复制（分别两宿主）；保存摘要至 `.dsh/plans/test/` 的验证报告或 PROGRESS 记录（不提交含密钥/真实用户数据的日志）。报告列每用例 PASS、断言数、耗时、退出码。
3. 最终 diff 评审：运行脚本仅 `install.ps1`、`upgrade.ps1`；文档 `README.md`、`release.ps1` 生成说明、计划索引/PROGRESS；新增 QA 工具。无 C++、VERSION、发布 zip、third-party、归档文件改动。无真实安装被测试改变。
4. 回归重点优先级：UP-04/UP-07（首次故障链与退出传播）、IN-07/IN-08（同版、不把拦截页当包）、IN-13/IN-14（双端失败不破坏旧安装）、UP-03（升级保留数据）。

本方案批准前不写测试夹具、不修改脚本；若实现中发现夹具无法在不增加生产后门的前提下覆盖某条，应回写本方案并重新获准，不静默削减覆盖。

2026-12-16 用户批准本测试方案，进入夹具编写、实现与验证。

## 五、实现中补充修订（2026-12-16 用户已批准）：Windows PowerShell 5.1 官方 ZIP 回归

真实烟测暴露改动前已有的 `Expand-Archive` 兼容缺陷，根因与最小修订见分析 §六/设计 §七。若修订获批，在原矩阵追加：

- **IN-17 反斜杠条目 ZIP 跨宿主安装**：夹具用 `ZipArchive.CreateEntry` 构造与官方新包同形的条目名（`CLFCode-v9.9.9\bin\Release\CLFCode.exe` 等，版本正确）作为 Gitee 有效包；安装器必须成功校验并解压、安装到隔离目录、退出 0，且独立启动假 exe 文件检查内容不是乱码路径。Windows PowerShell 5.1 与 PowerShell 7 都通过；改动前 `Expand-Archive` 的 PS5.1 失败已有真实官方包基线与隔离诊断证据。另保留正常正斜杠包用例 IN-01/UP-03 回归。
- **IN-15 回滚回归仍须通过**：解压实现替换后，锁定提取目标使安装段失败，仍须恢复旧目录、不重试另一来源；备份保留策略不变。
- **NET-02/03 判定收紧**：两种宿主均须通过真实官方包的主路径与强制 GitHub 回退隔离验证（可执行文件 `--version` 为 v0.11.0 且退出 0）。先前 Windows PowerShell 5.1 失败作为基线缺陷记录保留，不用“外部波动”豁免。
- 设备/用例总数由原 29 增至 30（ST4 + IN17 + UP9）；断言数按新增实际统计。其余用例与批准范围不变。

2026-12-16 用户批准此补充测试范围，按上述判定执行。

## 六、实现中补充修订二（2026-12-16 用户已批准）：GitHub API 端点迁移验证

真实复验中 GitHub raw 在 Windows PowerShell 5.1/7 多次超时而 GitHub API 稳定，按分析 §七/设计 §八调整内部端点后，确定性用例须同步迁移并加强：

- **IN-03/04/05/11/12/13、UP-04/07** 中模拟 GitHub 版本回退的路由由 `/github/raw/VERSION` 改为 `/api/github/releases/latest`，返回 `{"tag_name":"v9.9.9"}`（失败注入照样 403/500/超时）。预期日志路径、顺序、输出同原用例；IN-07 确保 Gitee 版本成功时未请求 `/api/github/releases/latest`，且 GitHub 干扰 tag `v9.10.0` 不被采用。IN-11 同时断言 latest 请求显式带 User-Agent/Accept。
- **UP-04/05/06/07/09** 中 GitHub raw 安装脚本路由改为 `/api/github/contents/install.ps1`（夹具忽略查询串 `ref=master`）；200 响应为 JSON `encoding=base64, content=<脚本UTF8的Base64>`，可正常解码后验真/执行。其余预期请求序列改记该路径；Gitee 路由与安装包路由不变。
- **新增 UP-10 API 内容异常**：GitHub contents API 分别返回 200 但缺 `content`、`encoding` 非 base64、Base64 非法、解码后非 UTF-8/非安装脚本标头；每种都应判 GitHub 源失败、不执行损坏内容、最终非 0（外层再试对应失败路由），旧安装不变、临时脚本清理。可并入 UP-05 子情形，但须有独立可定位断言/结果。
- **NET-02/03 及真实升级回退复测**：安装器在两种宿主真实网络主路径已通过，修订后必须验证强制 GitHub 回退（版本来自 `releases/latest`、资产来自 GitHub 下载）两宿主均成功 `--version v0.11.0`；升级壳还须实际经 GitHub contents API 取得并执行安装器。受外部 API 速率限制影响时可延后到推送后对公开端点复测，并记录当时剩余配额；不以 mock 通过代替真实失败的原证据。
- 用例数由 30 增至 31（ST4 + IN17 + UP10）；断言按实际新增统计。其余原契约/矩阵不变。

2026-12-16 用户批准此补充测试范围，按上述判定执行。
