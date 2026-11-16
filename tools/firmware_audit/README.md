# 固件安全基线审计（firmware_audit）

RoboMind-S3 的固件安全基线检查工具。**独立 CLI，不接入 ESP-IDF 构建**——它不会影响
`idf.py build`，也不会被构建流程隐式调用。

```bash
py tools/firmware_audit/audit_firmware.py            # 默认 DRY_RUN，只报告
py tools/firmware_audit/audit_firmware.py --apply    # 允许把占位符规范化（只改 sdkconfig.defaults）
py tools/firmware_audit/audit_firmware.py --list-rules
py tools/firmware_audit/audit_firmware.py --root <dir> --rules <file>   # 审计别的树 / CI
```

零第三方依赖（只用标准库，Python 3.12）。

---

## 1. 为什么需要它

体系里记录的嵌入式安全债从来没被自动检查过。这个工具把「凭据是否进了固件」「加密是否
开启」这类**只能靠人记着**的检查，变成可重复执行、可回归的判据。

它解决的问题不是"不知道有风险"，而是"**风险不会因为没人看而消失，但会因为没人看而被忘记**"。

---

## 2. 借了 LightShield 什么 / 没借什么

### 借了（形状，不是代码）

| 借的东西 | 具体内容 |
|---|---|
| **声明式规则 JSON** | `{"rules": [{rule_id, name, match_type, severity, description, remediation, params}]}`。检查逻辑归引擎，项目知识归数据——加一条检查不用改一行 Python |
| **DRY_RUN / APPLY 闭环** | 默认只看不改；显式 `--apply` 才动文件。**先看清楚会发生什么，再允许它发生** |
| **fail-closed 取向** | 无法评估 ≠ 通过。文件缺失、规则未知、没有构建产物、规则集为空 —— 一律非 0 退出，绝不当成"全绿" |
| **severity 分级 + remediation 文案** | 每条规则自带"为什么危险"与"怎么修"，报告本身就能当行动清单 |

字段形状参考 `LightShield/lightshield/rules/vuln_rules.json`（`rule_id` / `name` /
`match_type` / `severity` / `description` / `remediation`）。**唯一的结构差异**：LightShield 把
类型参数平铺在顶层（`port` / `pattern` / `header`…），本工具统一收进 `params`，避免顶层字段
无限膨胀。

### 没借 / 没复制

- **没有复制任何一行 LightShield 的 Python 代码。** 它是 MIT，法律上可以复制，但它的扫描器
  面向的是**服务器资产**（端口、HTTP 头、服务指纹、CVE 版本比对），与嵌入式固件的问题域
  （Kconfig、分区表、flash 加密、二进制里的明文常量）没有交集。搬过来只会带来无关复杂度。
- 没有引入它的依赖（requests / 数据库 / 报告模板等）。
- 两个项目互相独立：本工具不读 LightShield 的任何文件，LightShield 也不知道它存在。

### 许可证

- LightShield：MIT。本工具只借鉴 schema 形状与工作流，不构成衍生作品；即便按最严口径理解，
  MIT 也允许此用法。
- 本工具：随 RoboMind-S3 仓库的许可证。

---

## 3. 规则清单（7 条）

| ID | 名称 | 严重级 | 判定依据 | 当前实测 |
|---|---|---|---|---|
| **FW-001** | Flash 加密未启用 | high | `sdkconfig` 中 `CONFIG_SECURE_FLASH_ENC_ENABLED` **不存在** | 🔴 命中 |
| **FW-002** | Secure Boot 未启用 | high | `sdkconfig` 中 `CONFIG_SECURE_BOOT` **不存在**（`SECURE_BOOT_V2_RSA_SUPPORTED/PREFERRED` 只是能力位，不算启用） | 🔴 命中 |
| **FW-003** | `sdkconfig.defaults` 凭据仍是占位符 | high | 指定键的值以 `your/changeme/xxx/placeholder` 开头 | 🔴 命中 |
| **FW-004** | 固件二进制含明文凭据 | high | 本地 `sdkconfig` 的凭据值（去引号后）出现在 `build/*.bin` 中 | 🔴 命中 |
| **FW-005** | 分区表 Flags 列全空 | high | `partitions.csv` 的 `Flags` 列没有任何值 | 🔴 命中 |
| **FW-006** | `sdkconfig` 被 git 追踪（不应发生） | high | `git ls-files --error-unmatch sdkconfig` 成功 | 🟢 通过（回归护栏） |
| **FW-007** | `sdkconfig` 未被 `.gitignore` 覆盖 | medium | `git check-ignore -q sdkconfig` 失败 | 🟢 通过 |

### 每条为什么判 high / medium

- **FW-001/002**：没有加密与签名，物理接触即可读走整个 flash 内容（含凭据），并可刷入任意固件。
- **FW-003**：占位符会被**编进固件**。运行时用占位符去连 WiFi / 调 API 会静默失败，现象像
  "设备坏了"而不是"没配凭据"；更糟的是有人会把真实值直接写进 defaults，凭据就随仓库泄露。
- **FW-004**：`CONFIG_*` 字符串常量落在 `.rodata`，`strings` 一下就能拿到。镜像一旦分发即视为泄露。
- **FW-005**：即使将来开启 flash 加密，没有 `encrypted` 标记的分区（尤其 `nvs` / `nvs_key`）
  仍然明文存放。
- **FW-006**：`sdkconfig` 含本机真实凭据，入库即泄露。
- **FW-007**：本身不泄露，但它是 FW-006 的前置条件（不被忽略 ⇒ 迟早被 `git add -A` 带走），故 medium。

### 修复建议（remediation）在哪

写在 `firmware_rules.json` 的每条规则里，审计报告会直接打印出来——**报告即行动清单**，
不需要再去别处查。

---

## 4. 设计决定：为什么默认 DRY_RUN、为什么绝不打印凭据

### 为什么默认 DRY_RUN

1. **审计工具的第一职责是"看清"，不是"改掉"。** 默认写文件会让"跑一次看看"变成一次不可逆操作。
2. **凭据类问题无法自动修**。工具不可能知道正确的 WiFi 密码，能做的只有把占位符规范化。
   让它默认"改点什么"会制造"已经处理过"的错觉。
3. **`--apply` 的写入面被硬限制在白名单里**：`APPLY_FILE_WHITELIST = ("sdkconfig.defaults",)`。
   试图改 `sdkconfig` / `.bin` / 源码会被直接拒绝并退出码 2（引擎里是硬编码检查，不是约定）。

### 为什么绝不打印凭据值

1. **审计器本身不能成为泄露渠道。** 报告会被贴进 issue、聊天、CI 日志——一旦打印，凭据就跟着
   报告走。所以输出路径上**只有键名、值长度、命中与否**，没有第三个选择。
2. 实现上做了两层：所有涉及凭据的输出都走 `redacted()`
   （`f"{key}(长度={len(value)})"`），且 FW-004 的命中详情只报 `文件名:键名(长度=N)`。
3. `--apply` 也**从不读取真实值去回填**：它只把占位符改写成标准占位符 `YOUR_*`。

### 另一个刻意的取舍：Kconfig 引号

Kconfig 把字符串存成 `CONFIG_X="abc"`（**带引号**）。若直接拿带引号的 token 去二进制里搜，
**永远搜不到**，规则就会假绿。引擎里统一走 `unquote_kconfig_value()` 再去比对。
这个坑在开发时真的踩到了（第一版 FW-004 全部 `in_binary=False`）。

---

## 5. match_type 参考（新增类型必须同时注册到 `_EVALUATORS`，否则 fail-closed）

| match_type | params | 命中条件（FAIL） |
|---|---|---|
| `kconfig_key_absent` | `file`, `key` | `key` 不在该 kconfig 文件里 |
| `kconfig_value_is_placeholder` | `file`, `keys[]`, `placeholder_prefixes[]`（可选 `apply`） | 任一键的值以任一前缀开头（不区分大小写） |
| `kconfig_secret_in_binary` | `kconfig_file`, `binary_glob`, `keys[]`, `min_length` | 任一值（去引号、长度 ≥ `min_length`）出现在任一匹配的 `.bin` 中 |
| `csv_column_all_empty` | `file`, `column`, `min_rows` | 表头存在且所有数据行该列都为空 |
| `file_tracked_by_git` | `path`, `expect_tracked` / `expect_ignored` | 实际追踪/忽略状态与期望不符 |

规则文件里的路径一律**相对于审计根**，且引擎会拒绝逃出审计根的路径（`resolve_inside`）。

---

## 6. 退出码与 fail-closed 行为

| 退出码 | 含义 |
|---|---|
| `0` | 没有 critical/high 级问题（medium 不阻断） |
| `1` | 存在 critical/high 级问题 |
| `2` | **审计器自身出错**，本次结果不可作为"通过"依据 |

退出码 2 的触发条件（全部实测过，见 §7）：

- 审计根不是目录
- 规则文件缺失 / JSON 非法 / 顶层不是 `{"rules": [...]}`
- 规则列表为空（**空规则集的"全部通过"是假绿**）
- 规则缺字段 / `rule_id` 重复 / `match_type` 未知
- 规则声明的 kconfig 键不存在（无法评估）
- `binary_glob` 一个文件都没匹配到（没构建 ≠ 安全）
- 不是 git 仓库却要求判定追踪状态
- `--apply` 试图改白名单以外的文件

---

## 7. 验证记录（实测，非声明）

在真实 RoboMind-S3 仓库上：

```
汇总: PASS 2 / FAIL 5 / 共 7；阻断级(critical|high) FAIL 5
退出码: 1
```
FW-001~005 命中，FW-006/007 通过。

**规则确实会红/会绿**（都做了，未只做单向）：

| 验证 | 操作 | 结果 |
|---|---|---|
| FW-003 灵敏度 | 把 `sdkconfig.defaults` 三个凭据键改成非占位符（演示假值） | 从 FAIL 变 **PASS**（"3 个键均非占位符"），改回后立即恢复 FAIL |
| FW-003 逐键粒度 | 只改其中一个键 | 详情从 3 个 offender 减为 2 个 |
| FW-006 护栏 | `git add -f sdkconfig` | **FAIL**（"被追踪=True，期望 False"），`git reset` 后恢复 PASS |
| FW-007 | 同上 | 也随之为 FAIL（已被追踪的文件不再被 ignore，语义正确） |

**fail-closed**（四种场景退出码均为 2）：根目录不存在 / 坏 JSON / 未知 match_type / 空规则集；
另外"没有 `build/*.bin`"与"kconfig 缺键"也走 2。

**`--apply` 边界**：在临时夹具树上执行，改动的只有 `sdkconfig.defaults`；
`sdkconfig` 与 `build/*.bin` 的 sha256 前后一致（未被动过）。

> ⚠️ 注意：`--apply` 规范化占位符后，**FW-003 仍会 FAIL**——占位符还是占位符。
> 这是预期的：真实凭据只能由人写进本地 `sdkconfig`，工具绝不代填。

---

## 8. 已知限制

1. **FW-004 是"值的字面搜索"**，不做编码/压缩检测。若凭据被 base64 或压缩，本规则抓不到
   （此时 flash 加密与 secure boot 才是主要防线）。
2. **不解析 ELF / map**，只搜 `.bin`。想定位"凭据落在哪个符号里"需要另外的工具。
3. **`sdkconfig` 不存在时无法审计**（FW-001/002/004 依赖它）——这是 fail-closed 的设计，
   在未配置的树上"判断加密是否开启"没有意义。
4. **不做熵检测/密钥扫描**（如私钥 PEM 块），范围限于本项目已知的四类凭据。
5. 规则目前只覆盖 README/评估文档里已记录的**既有**安全债，不是通用固件扫描器。
