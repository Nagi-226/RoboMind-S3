# check_board_status_fields.py —— 交叉断言：板端 status JSON 字段名 == DiskPulse metrics.rs wire 字段。
# 用法：先跑 host test 产两行 JSON（status + ack），再 py tools/check_board_status_fields.py < json.txt
import json
import sys

lines = [l for l in sys.stdin.read().splitlines() if l.strip()]
status = json.loads(lines[0])
ack = json.loads(lines[1])

assert status["type"] == "status", status["type"]
assert ack["type"] == "ack" and ack["ok"] is True

# DiskPulse metrics.rs 字段（FlashPartition / MemoryStats / TaskStack / FileNode）
for p in status["flash"]:
    assert set(p) == {"name", "offset", "size", "used"}, p
for key in ("heap", "psram"):
    m = status[key]
    assert set(m) == {"total", "free", "largest_free_block"}, m
for t in status["tasks"]:
    assert set(t) == {"name", "high_water_mark"}, t
for f in status["files"]:
    assert set(f) == {"path", "size", "type"}, f
    assert f["type"] in ("dir", "file"), f["type"]

print("FIELD-CROSSCHECK PASS: status/ack fields match DiskPulse metrics.rs")