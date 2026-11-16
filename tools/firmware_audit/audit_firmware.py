#!/usr/bin/env python3
"""RoboMind-S3 固件安全基线审计器。

声明式规则 + DRY_RUN/APPLY 闭环 + fail-closed 取向，形状借鉴 LightShield，
但**没有任何一行代码来自它**（见 README「借了什么 / 不借什么」）。

用法::

    py tools/firmware_audit/audit_firmware.py                 # 默认 DRY_RUN，只报告
    py tools/firmware_audit/audit_firmware.py --apply         # 允许改 sdkconfig.defaults
    py tools/firmware_audit/audit_firmware.py --root <dir>    # 审计别的树（自测/CI）
    py tools/firmware_audit/audit_firmware.py --list-rules    # 只列规则

退出码::

    0  没有 high/critical 级问题
    1  存在 high/critical 级问题
    2  审计器自身出错（文件缺失、JSON 非法、规则未知……）

⚠️ 凭据安全：本工具**在任何输出路径上都不打印凭据正文**，只输出键名、值长度、
命中与否。--apply 也只会把占位符规范化，不会写入任何真实凭据。

只依赖标准库（Python 3.12）。
"""

from __future__ import annotations

import argparse
import csv
import glob
import json
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

EXIT_OK = 0
EXIT_FINDINGS = 1
EXIT_AUDITOR_FAILURE = 2

#: --apply 允许改动的文件白名单（相对审计根）。**只有这一个。**
APPLY_FILE_WHITELIST = ("sdkconfig.defaults",)

#: 视为"阻断发布"的严重级
BLOCKING_SEVERITIES = ("critical", "high")

#: Kconfig 里 `CONFIG_X="value"` 的引号；也兼容单引号与无引号（数字/布尔）
_KCONFIG_LINE = re.compile(r"^(CONFIG_[A-Za-z0-9_]+)=(.*)$")


class AuditError(RuntimeError):
    """审计器自身的问题（配置错误/环境缺失）——必须映射到退出码 2。"""


@dataclass
class RuleResult:
    rule_id: str
    name: str
    severity: str
    passed: bool
    detail: str
    remediation: str = ""

    @property
    def status(self) -> str:
        return "PASS" if self.passed else "FAIL"


# ---------------------------------------------------------------------------
# 基础工具
# ---------------------------------------------------------------------------


def resolve_inside(root: Path, relative: str) -> Path:
    """把规则里的相对路径解析到审计根内，拒绝逃逸（规则是人写的，也要防手滑）。"""
    candidate = (root / relative).resolve()
    try:
        candidate.relative_to(root.resolve())
    except ValueError as exc:
        raise AuditError(f"规则路径逃出审计根: {relative!r}") from exc
    return candidate


def parse_kconfig(text: str) -> dict[str, str]:
    """解析 sdkconfig / sdkconfig.defaults，返回值**保留原始 token**（可能带引号）。"""
    values: dict[str, str] = {}
    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#"):
            continue
        match = _KCONFIG_LINE.match(line)
        if match:
            values[match.group(1)] = match.group(2)
    return values


def unquote_kconfig_value(raw: str) -> str:
    """去掉 Kconfig 的引号。

    Kconfig 把字符串存成 ``CONFIG_X="abc"``（**带引号**）。直接把带引号的 token
    拿去二进制里搜是搜不到的 —— 这个坑会让"凭据泄露"规则永远假绿。
    """
    value = raw.strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in ("'", '"'):
        return value[1:-1]
    return value


def redacted(key: str, value: str) -> str:
    """凭据的安全描述：只说键名与长度，永不输出正文。"""
    return f"{key}(长度={len(value)})"


def read_text_or_fail(path: Path, what: str) -> str:
    if not path.is_file():
        raise AuditError(f"{what} 不存在: {path}")
    try:
        return path.read_text(encoding="utf-8", errors="replace")
    except OSError as exc:
        raise AuditError(f"{what} 读取失败: {path}: {exc}") from exc


def kconfig_of(root: Path, relative: str, what: str) -> dict[str, str]:
    return parse_kconfig(read_text_or_fail(resolve_inside(root, relative), what))


# ---------------------------------------------------------------------------
# match_type 实现（新增类型必须同时改 _EVALUATORS，否则 fail-closed）
# ---------------------------------------------------------------------------


def eval_kconfig_key_absent(root: Path, params: dict) -> tuple[bool, str]:
    """键在 sdkconfig 里完全不存在 → FAIL（说明对应特性没开启）。"""
    keys = kconfig_of(root, params["file"], "kconfig 文件")
    key = params["key"]
    if key in keys:
        return True, f"{key} 存在"
    return False, f"{key} 不存在（{params['file']} 中无此键）"


def eval_kconfig_value_is_placeholder(root: Path, params: dict) -> tuple[bool, str]:
    """指定键的值是否仍以占位符前缀开头。任一键是占位符 → FAIL。"""
    keys = kconfig_of(root, params["file"], "kconfig 文件")
    prefixes = tuple(p.lower() for p in params.get("placeholder_prefixes", ()))
    if not prefixes:
        raise AuditError("placeholder_prefixes 不能为空（否则该规则恒不命中）")

    offenders: list[str] = []
    missing: list[str] = []
    for key in params["keys"]:
        raw = keys.get(key)
        if raw is None:
            missing.append(key)
            continue
        value = unquote_kconfig_value(raw).strip().lower()
        if any(value.startswith(p) for p in prefixes):
            offenders.append(redacted(key, unquote_kconfig_value(raw)))

    if missing:
        # 键缺失不是"通过"，是规则无法评估 —— fail-closed
        raise AuditError(f"{params['file']} 缺少规则所声明的键: {', '.join(missing)}")
    if offenders:
        return False, "仍为占位符: " + ", ".join(offenders)
    return True, f"{len(params['keys'])} 个键均非占位符"


def eval_kconfig_secret_in_binary(root: Path, params: dict) -> tuple[bool, str]:
    """把 sdkconfig 里的真实值（去引号）在 build/*.bin 中逐字节搜索。"""
    keys = kconfig_of(root, params["kconfig_file"], "kconfig 文件")
    min_length = int(params.get("min_length", 4))

    binaries = [Path(p) for p in glob.glob(str(resolve_inside(root, params["binary_glob"])))]
    if not binaries:
        # 没有产物 ≠ 通过：无法评估就 fail-closed，避免"没编译所以看起来安全"
        raise AuditError(
            f"未找到匹配 {params['binary_glob']!r} 的构建产物；请先构建再审计"
            "（无法评估不等于安全）"
        )

    hits: list[str] = []
    checked = 0
    for key in params["keys"]:
        raw = keys.get(key)
        if raw is None:
            continue
        value = unquote_kconfig_value(raw)
        if len(value) < min_length:
            # 过短的值（如空串或 "y"）在二进制里几乎必然误命中，跳过并说明
            continue
        checked += 1
        needle = value.encode("utf-8", errors="replace")
        for binary in binaries:
            if needle in binary.read_bytes():
                hits.append(f"{binary.name}:{redacted(key, value)}")
                break

    if checked == 0:
        raise AuditError("没有任何凭据值达到 min_length，规则无法评估")

    if hits:
        return False, f"{checked} 个凭据中命中 {len(hits)} 个 → " + ", ".join(hits)
    return True, f"{checked} 个凭据均未出现在 {len(binaries)} 个 .bin 中"


def eval_csv_column_all_empty(root: Path, params: dict) -> tuple[bool, str]:
    """CSV 的某一列是否**全部**为空（例如分区表 Flags）。"""
    text = read_text_or_fail(resolve_inside(root, params["file"]), "CSV 文件")
    column = params["column"]
    min_rows = int(params.get("min_rows", 1))

    header: list[str] | None = None
    try:
        rows = list(csv.reader(text.splitlines()))
    except csv.Error as exc:
        raise AuditError(f"{params['file']} 不是合法 CSV: {exc}") from exc

    data_rows: list[list[str]] = []
    for row in rows:
        if not row or not any(cell.strip() for cell in row):
            continue
        first = row[0].strip()
        # 头行可能是 "# Name,Type,..."，注释行是 "# ..."（没有逗号或首列不是列名）
        header_candidate = first.lstrip("#").strip()
        if header is None and header_candidate.lower() == "name":
            header = [header_candidate] + [c.strip() for c in row[1:]]
            continue
        if first.startswith("#"):
            continue
        data_rows.append([c.strip() for c in row])

    if header is None:
        raise AuditError(f"{params['file']} 未找到表头（首列应为 Name），无法定位 {column!r} 列")
    try:
        index = [h.lower() for h in header].index(column.lower())
    except ValueError as exc:
        raise AuditError(f"{params['file']} 表头没有 {column!r} 列，实际列: {header}") from exc
    if len(data_rows) < min_rows:
        raise AuditError(f"{params['file']} 数据行数 {len(data_rows)} < min_rows={min_rows}")

    filled = [row[index] for row in data_rows if len(row) > index and row[index]]
    if not filled:
        return False, f"{len(data_rows)} 个分区的 {column!r} 列全为空"
    return True, f"{len(filled)}/{len(data_rows)} 个分区的 {column!r} 列有值"


def eval_file_tracked_by_git(root: Path, params: dict) -> tuple[bool, str]:
    """用 git 判定「是否被追踪」与「是否被 .gitignore 覆盖」。"""
    if not (root / ".git").exists() and not _git_succeeds(root, ["rev-parse", "--git-dir"]):
        raise AuditError(f"{root} 不是 git 仓库，无法判定追踪/忽略状态")

    path = params["path"]
    problems: list[str] = []

    if "expect_tracked" in params:
        tracked = _git_succeeds(root, ["ls-files", "--error-unmatch", "--", path])
        expect = bool(params["expect_tracked"])
        if tracked != expect:
            problems.append(f"{path} 被追踪={tracked}，期望 {expect}")

    if "expect_ignored" in params:
        ignored = _git_succeeds(root, ["check-ignore", "-q", "--", path])
        expect = bool(params["expect_ignored"])
        if ignored != expect:
            problems.append(f"{path} 被忽略={ignored}，期望 {expect}")

    if not problems:
        return True, f"{path} 的追踪/忽略状态符合期望"
    return False, "; ".join(problems)


def _git_succeeds(root: Path, args: list[str]) -> bool:
    """跑一条 git 谓词命令。0=真 1=假 其它=审计器出错（fail-closed）。"""
    try:
        completed = subprocess.run(
            ["git", "-C", str(root), *args],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            check=False,
            text=True,
        )
    except OSError as exc:
        raise AuditError(f"无法执行 git: {exc}") from exc
    if completed.returncode == 0:
        return True
    if completed.returncode == 1:
        return False
    raise AuditError(f"git {' '.join(args)} 失败(rc={completed.returncode}): {completed.stderr.strip()}")


_EVALUATORS = {
    "kconfig_key_absent": eval_kconfig_key_absent,
    "kconfig_value_is_placeholder": eval_kconfig_value_is_placeholder,
    "kconfig_secret_in_binary": eval_kconfig_secret_in_binary,
    "csv_column_all_empty": eval_csv_column_all_empty,
    "file_tracked_by_git": eval_file_tracked_by_git,
}


# ---------------------------------------------------------------------------
# 规则加载与执行
# ---------------------------------------------------------------------------


def load_rules(path: Path) -> list[dict]:
    if not path.is_file():
        raise AuditError(f"规则文件不存在: {path}")
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise AuditError(f"规则文件 JSON 非法: {path}:{exc.lineno}:{exc.colno}: {exc.msg}") from exc

    if not isinstance(payload, dict) or "rules" not in payload:
        raise AuditError("规则文件顶层必须是 {\"rules\": [...]}")
    rules = payload["rules"]
    if not isinstance(rules, list) or not rules:
        # 0 条规则 = "什么都没检查" = 假绿，必须 fail-closed
        raise AuditError("规则列表为空；空规则集的『全部通过』是假绿")

    seen: set[str] = set()
    for rule in rules:
        for field in ("rule_id", "name", "severity", "match_type", "params"):
            if field not in rule:
                raise AuditError(f"规则缺字段 {field!r}: {rule.get('rule_id', rule)!r}")
        if rule["rule_id"] in seen:
            raise AuditError(f"rule_id 重复: {rule['rule_id']}")
        seen.add(rule["rule_id"])
        if rule["match_type"] not in _EVALUATORS:
            raise AuditError(
                f"{rule['rule_id']} 的 match_type 未知: {rule['match_type']!r}"
                f"（已实现: {', '.join(sorted(_EVALUATORS))}）"
            )
        if not isinstance(rule["params"], dict):
            raise AuditError(f"{rule['rule_id']} 的 params 必须是对象")
    return rules


def run_rules(root: Path, rules: list[dict]) -> list[RuleResult]:
    results: list[RuleResult] = []
    for rule in rules:
        evaluator = _EVALUATORS[rule["match_type"]]
        try:
            passed, detail = evaluator(root, rule["params"])
        except AuditError:
            raise
        except KeyError as exc:
            raise AuditError(f"{rule['rule_id']}: params 缺少键 {exc}") from exc
        except Exception as exc:  # 规则自身炸了 → 审计器出错，不是"通过"
            raise AuditError(f"{rule['rule_id']} 评估异常: {type(exc).__name__}: {exc}") from exc
        results.append(
            RuleResult(
                rule_id=rule["rule_id"],
                name=rule["name"],
                severity=rule["severity"],
                passed=passed,
                detail=detail,
                remediation=rule.get("remediation", ""),
            )
        )
    return results


# ---------------------------------------------------------------------------
# APPLY（只允许改 sdkconfig.defaults）
# ---------------------------------------------------------------------------


def apply_fixes(root: Path, rules: list[dict], results: list[RuleResult]) -> int:
    """对声明了 params.apply 的失败规则执行修复。返回改动条数。"""
    by_id = {rule["rule_id"]: rule for rule in rules}
    changed = 0

    for result in results:
        if result.passed:
            continue
        rule = by_id[result.rule_id]
        apply_spec = rule["params"].get("apply")
        if not apply_spec:
            print(f"  · {result.rule_id}: 无自动修复动作，需人工处理")
            continue

        target = apply_spec.get("file", "")
        if target not in APPLY_FILE_WHITELIST:
            raise AuditError(
                f"{result.rule_id} 试图修改 {target!r}；--apply 只允许 "
                f"{', '.join(APPLY_FILE_WHITELIST)}"
            )
        if rule["match_type"] != "kconfig_value_is_placeholder":
            raise AuditError(f"{result.rule_id}: 目前只为 kconfig_value_is_placeholder 实现了 apply")

        path = resolve_inside(root, target)
        text = read_text_or_fail(path, "待修复文件")
        normalized: dict[str, str] = apply_spec.get("normalized_values", {})
        if not normalized:
            raise AuditError(f"{result.rule_id}: apply.normalized_values 为空")

        lines = text.splitlines()
        rule_changed = 0
        prefixes = tuple(p.lower() for p in rule["params"].get("placeholder_prefixes", ()))
        for index, raw_line in enumerate(lines):
            line = raw_line.strip()
            match = _KCONFIG_LINE.match(line)
            if not match:
                continue
            key, raw_value = match.group(1), match.group(2)
            if key not in normalized:
                continue
            current = unquote_kconfig_value(raw_value)
            if not any(current.strip().lower().startswith(p) for p in prefixes):
                continue  # 已经是真实值，绝不覆盖
            if current == normalized[key]:
                continue  # 已是标准占位符
            lines[index] = f'{key}="{normalized[key]}"'
            print(f"  · {result.rule_id}: {target} 中 {key} 已规范化为标准占位符")
            changed += 1
            rule_changed += 1

        if rule_changed:
            path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return changed


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="RoboMind-S3 固件安全基线审计（默认 DRY_RUN，不修改任何文件）",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "退出码: 0=无 high 级问题, 1=有 high 级问题, 2=审计器自身出错\n"
            "本工具不会输出任何凭据正文，只输出键名/长度/命中与否。"
        ),
    )
    parser.add_argument("--root", default=None, help="审计根目录（默认：本脚本上两级，即仓库根）")
    parser.add_argument("--rules", default=None, help="规则文件（默认：与脚本同目录的 firmware_rules.json）")
    parser.add_argument("--apply", action="store_true", help="执行修复（只允许改 sdkconfig.defaults）")
    parser.add_argument("--list-rules", action="store_true", help="只列出规则，不做审计")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)

    script_dir = Path(__file__).resolve().parent
    root = Path(args.root).resolve() if args.root else script_dir.parents[1]
    rules_path = Path(args.rules).resolve() if args.rules else script_dir / "firmware_rules.json"

    try:
        if not root.is_dir():
            raise AuditError(f"审计根不是目录: {root}")
        rules = load_rules(rules_path)

        if args.list_rules:
            print(f"规则文件: {rules_path}")
            print(f"共 {len(rules)} 条:")
            for rule in rules:
                print(f"  {rule['rule_id']:<7} [{rule['severity']:<8}] {rule['name']}"
                      f"  (match_type={rule['match_type']})")
            return EXIT_OK

        mode = "APPLY" if args.apply else "DRY_RUN"
        print(f"=== RoboMind-S3 固件安全基线审计（{mode}） ===")
        print(f"root : {root}")
        print(f"rules: {rules_path}")
        print()

        results = run_rules(root, rules)
        for result in results:
            print(f"[{result.status}] {result.rule_id} ({result.severity}) {result.name}")
            print(f"       详情: {result.detail}")
            if not result.passed and result.remediation:
                print(f"       修复: {result.remediation}")
        if any(not r.passed for r in results):
            print()

        blocking = [r for r in results if not r.passed and r.severity in BLOCKING_SEVERITIES]
        passed = sum(1 for r in results if r.passed)
        print(f"汇总: PASS {passed} / FAIL {len(results) - passed} / 共 {len(results)}；"
              f"阻断级(critical|high) FAIL {len(blocking)}")

        if args.apply:
            print("\n--- APPLY ---")
            changed = apply_fixes(root, rules, results)
            print(f"已规范化 {changed} 处占位符；未改动 sdkconfig / .bin / 源码")
            print(
                "注意：规范化**不会**让 FW-003 转绿 —— 占位符仍是占位符。"
                "真实凭据必须由人写进本地 sdkconfig（已被 .gitignore 忽略），"
                "本工具绝不代填、也绝不读取真实值去填默认值。"
            )
        else:
            print("\n(DRY_RUN：未修改任何文件；加 --apply 才会规范化 sdkconfig.defaults)")

        return EXIT_FINDINGS if blocking else EXIT_OK

    except AuditError as exc:
        print(f"[AUDITOR-ERROR] {exc}", file=sys.stderr)
        print("退出码 2：审计器自身出错，本次结果不可作为『通过』依据。", file=sys.stderr)
        return EXIT_AUDITOR_FAILURE


if __name__ == "__main__":
    raise SystemExit(main())
