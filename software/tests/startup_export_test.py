"""Startup summaries must pair the first position with its observation time."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from export_eeprom import startup_rows

rows = [dict(region="STARTUP", session=str(i), seq=str(i), kind="FIRST_FIX",
             time=f"2026-12-02 12:00:0{i}", uptime_ms="60000",
             gps_map_url=f"https://www.google.com/maps?q={i},105") for i in range(1, 7)]
rows[-1].update(kind="BOOT", gps_map_url="")  # Time is independent of GPS.
rows[-2]["time"] = ""  # Position remains useful without a synchronized clock.
rows += [dict(region="EVENT", session="6", seq="100", kind="BOOT"),
         dict(region="EVENT", session="6", seq="101", kind="FIRST_FIX"),
         dict(region="HISTORY", session="6", seq="102", kind="SAMPLE")]
shown = [dict(time="", session="", record="", diagnostics="", gps="", gps_map_url="") for _ in rows]
result = startup_rows(rows, shown)
assert len(result) == 6
assert [r["session"] for r in result[:5]] == [6, 5, 4, 3, 2]
assert result[0]["time"] == "2026-12-02 12:00:06" and result[0]["gps_map_url"] == ""
assert result[1]["time"] == "" and result[1]["gps_map_url"]
assert result[2]["time"] == "2026-12-02 12:00:04"  # No uptime subtraction.
assert result[2]["gps_map_url"].endswith("4,105")
assert len(startup_rows(rows[-1:], shown[-1:])) == 6  # Five placeholders, one sample.
assert startup_rows([], []) == []
assert result[0]["record"] == "Khởi động"
print("PASS: startup ordering, first-fix timestamp, pending GPS, missing clock, no duplicates")
