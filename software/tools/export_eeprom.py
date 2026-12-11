"""Extract EEPROM_CSV lines from saved Monitor output into a readable CSV."""
import argparse
import csv
import io
import math
from datetime import datetime, timezone, timedelta
from pathlib import Path

STATES = ["LOCKED", "READY", "RELAY_WAIT", "RUNNING", "SENSOR_WAIT", "FAULT_LOCKED"]
STATE_LABELS = {
    "LOCKED": "LOCKED",
    "READY": "READY",
    "RELAY_WAIT": "READY",
    "RUNNING": "RUNNING",
    "SENSOR_WAIT": "SENSOR_WAIT",
    "FAULT_LOCKED": "LOCKED",
    "NOT_STORED": "NOT_STORED",
    "UNKNOWN": "UNKNOWN",
}
FAULTS = ["NONE", "MPU_UNAVAILABLE", "MPU_READ_OR_TIMEOUT", "THROTTLE_ADC",
          "OUTPUT_OR_INIT", "CRASH", "TASK_ALLOCATION", "OTHER"]
FLAGS = ["mpu_valid", "power_valid", "gps_current_valid", "has_position",
         "crash_latched", "relay_command", "servo_ready", "servo_tracking",
         "light_valid", "light_fault_blink"]


def gps_columns(row):
    """Build map links only for explicitly present, valid coordinates."""
    result = {"gps_map_url": "", "gps_position_status": "NO_POSITION", "gps_age_s": ""}
    try:
        lat, lon = float(row["lat"]), float(row["lon"])
        if not row["has_position"]:
            return result
        if not (math.isfinite(lat) and math.isfinite(lon) and -90 <= lat <= 90 and -180 <= lon <= 180):
            return result
    except (KeyError, TypeError, ValueError):
        return result
    result["gps_map_url"] = f"https://www.google.com/maps?q={lat:.7f},{lon:.7f}"
    result["gps_position_status"] = "AGE_UNKNOWN"
    try:
        age = int(row["gps_age_ms"])
        if 0 <= age < 4294967295:
            result["gps_age_s"] = age / 1000
            result["gps_position_status"] = (
                "CURRENT" if row["gps_current_valid"] and age < 5000 else "LAST_KNOWN")
    except (KeyError, TypeError, ValueError):
        pass
    return result


def extract(text):
    header = None
    records = {}
    for line in text.splitlines():
        at = line.find("EEPROM_CSV,")
        if at < 0:
            continue
        values = next(csv.reader(io.StringIO(line[at:])))
        if len(values) > 1 and values[1] == "region":
            header = values
            continue
        if not header or len(values) != len(header):
            continue  # Truncated/interleaved lines must not become plausible data.
        row = dict(zip(header, values))
        try:
            session, seq, slot = (int(row[key]) for key in ("session", "seq", "slot"))
            state, fault, flags = (int(row[key]) for key in ("state", "fault", "flags"))
        except (KeyError, ValueError):
            continue
        row.pop("EEPROM_CSV", None)
        row["state_name"] = STATES[state] if 0 <= state < len(STATES) else "UNKNOWN"
        row["fault_name"] = FAULTS[fault] if 0 <= fault < len(FAULTS) else "UNKNOWN"
        if row["kind"] == "LEGACY":
            row["state_name"] = row["fault_name"] = "NOT_STORED"
        for bit, name in enumerate(FLAGS):
            row[name] = int(bool(flags & (1 << bit)))
        for key, value in row.items():
            if isinstance(value, str) and value.lower() in ("nan", "-nan", "inf", "-inf"):
                row[key] = ""
        row.update(gps_columns(row))
        row["time"] = ""
        try:
            utc = int(row.pop("utc_seconds", 0))
            if 1704067200 <= utc < 4102444800:
                instant = datetime.fromtimestamp(utc, timezone.utc)
                row["time"] = instant.astimezone(timezone(timedelta(hours=7))).strftime("%Y-%m-%d %H:%M:%S")
        except (ValueError, TypeError, OverflowError, OSError):
            pass
        records[(session, seq, row["region"], slot)] = row

    # Older recorder firmware wrote every periodic sample into both the main
    # sample ring and PRE history. Keep one copy per session/sequence in
    # exports, while retaining samples that only remain in the PRE area.
    # Event and startup records are never collapsed here.
    exported = {}
    for key in sorted(records):
        row = records[key]
        if row.get("kind") == "SAMPLE":
            output_key = (key[0], key[1], "SAMPLE")
            if output_key in exported:
                continue
        else:
            output_key = key
        exported[output_key] = row
    return [exported[key] for key in sorted(exported)]


def reset_description(value):
    # esp_reset_reason_t in ESP-IDF 5.5; not the ROM reset reason codes.
    labels = ["Không xác định nguyên nhân reset", "Bật nguồn", "Reset từ chân ngoài",
              "Reset bằng phần mềm", "Reset do lỗi chương trình", "Reset do watchdog ngắt",
              "Reset do watchdog tác vụ", "Reset do watchdog", "Thức dậy từ deep sleep",
              "Reset do sụt áp", "Reset qua SDIO", "Reset qua USB", "Reset qua JTAG",
              "Reset do lỗi eFuse", "Reset do nguồn bất ổn", "Reset do CPU bị khóa"]
    try:
        code = int(value)
        if 0 <= code < len(labels):
            return labels[code]
    except (ValueError, TypeError):
        pass
    return f"Nguyên nhân reset chưa xác định (mã {value})"


def diagnostic_notes(row):
    if row.get("kind") == "BOOT":
        return [f"Reset: {reset_description(row.get('reset', ''))}"]
    if row.get("kind") == "LEGACY":
        return []
    if row.get("kind") == "FIRST_FIX":
        return []
    notes = []
    fault = row.get("fault_name", "UNKNOWN")
    kind = row.get("kind", "")
    state = row.get("state_name", "UNKNOWN")

    # Keep diagnostics focused on causes; state names remain in the state column.
    if kind == "STATE":
        if state == "READY":
            notes.append("Tay ga ≤2%: hệ thống sẵn sàng, motor đang tắt")
        elif state == "RELAY_WAIT":
            notes.append("Tay ga ≥5%: relay đã bật, chờ 100 ms trước khi cấp PWM")
        elif state == "LOCKED":
            notes.append("Chưa thỏa điều kiện mở khóa: đưa tay ga về ≤2%")
        else:
            notes.append("Điều kiện điều khiển thay đổi")
    elif kind == "START":
        notes.append("Relay đã ổn định 100 ms; bắt đầu cấp PWM theo tay ga")
    elif kind == "MPU_LOST":
        notes.append("MPU6050 không có mẫu hợp lệ; motor bị ngắt an toàn")
    elif kind == "RECOVERED":
        notes.append("MPU6050 đã có mẫu ổn định; cần về ga ≤2% để mở lại")
    elif kind == "CRASH":
        notes.append("MPU6050 phát hiện nghiêng từ 60° liên tục 200 ms; motor bị khóa")
    elif kind == "FAULT":
        if fault == "THROTTLE_ADC":
            notes.append("Lỗi đọc ADC tay ga")
        elif fault == "MPU_UNAVAILABLE":
            notes.append("Không tìm thấy MPU6050")
        elif fault == "MPU_READ_OR_TIMEOUT":
            notes.append("MPU6050 đọc lỗi hoặc timeout")
        elif fault == "TASK_ALLOCATION":
            notes.append("Không tạo được tác vụ điều khiển")
        elif fault == "OUTPUT_OR_INIT":
            notes.append("Lỗi khởi tạo hoặc điều khiển đầu ra")
        else:
            notes.append("Lỗi an toàn chưa phân loại")

    return notes


def compact_rows(rows):
    """Presentation only: preserve record order and retain raw data in the log."""
    def scaled(value, factor):
        try:
            number = float(value) * factor
            return round(number, 3) if math.isfinite(number) else ""
        except (TypeError, ValueError):
            return ""

    result = []
    def rounded_integer(value):
        try:
            number = float(value)
            return int(round(number)) if math.isfinite(number) else ""
        except (TypeError, ValueError):
            return ""

    for row in rows:
        legacy = row.get("kind") == "LEGACY"
        notes = diagnostic_notes(row)
        result.append({
            "time": row.get("time", ""),
            "session": row.get("session", ""),
            "state": STATE_LABELS.get(row.get("state_name"), "UNKNOWN"),
            "diagnostics": "; ".join(notes),
            "throttle": row.get("throttle_pct", ""),
            "pwm": scaled(row.get("pwm_permille"), 0.1),
            "relay": "UNKNOWN" if legacy else ("ON" if row.get("relay_command") else "OFF"),
            "tilt": rounded_integer(row.get("tilt_deg")),
            "roll": rounded_integer(row.get("roll_deg")),
            "servo_cmd": rounded_integer(row.get("servo_cmd_deg")),
            "voltage_v": row.get("voltage_v", ""),
            "current_ma": row.get("current_ma", ""),
            "speed_kmh(GPS)": scaled(row.get("speed_mps"), 3.6),
            "light": row.get("light_pct", ""),
            "lux": rounded_integer(row.get("lux")),
            "gps_map_url": row.get("gps_map_url", ""),
        })
    return startup_rows(rows, result)


def startup_rows(raw_rows, display_rows):
    """Show the first known session time independently of GPS availability."""
    if not display_rows:
        return []
    starts = {}
    for row in raw_rows:
        if row.get("region") != "STARTUP" or row.get("kind") not in ("BOOT", "FIRST_FIX"):
            continue
        session = int(row["session"])
        if session > 0 and (session not in starts or int(row["seq"]) > int(starts[session]["seq"])):
            starts[session] = row
    summaries = []
    for session in sorted(starts, reverse=True)[:5]:
        row = starts[session]
        summary = dict.fromkeys(display_rows[0], "")
        summary.update(session=session)
        summary["time"] = row.get("time", "")
        summary["diagnostics"] = "; ".join(diagnostic_notes(row))
        if row.get("kind") == "FIRST_FIX" and row.get("gps_map_url"):
            summary["gps_map_url"] = row["gps_map_url"]
            summary["time"] = row.get("time", "")
            summary["diagnostics"] = "; ".join(diagnostic_notes(row))
        summaries.append(summary)
    while len(summaries) < 5:
        empty = dict.fromkeys(display_rows[0], "")
        empty.update(diagnostics="Chưa có dữ liệu phiên khởi động")
        summaries.append(empty)
    return summaries + [shown for raw, shown in zip(raw_rows, display_rows)
                        if raw.get("region") not in ("STARTUP", "MARKER")
                        and raw.get("kind") not in ("BOOT", "FIRST_FIX", "FROZEN", "ARMED")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("monitor_log", type=Path)
    parser.add_argument("-o", "--output", type=Path, default=Path("eeprom.csv"))
    args = parser.parse_args()
    rows = extract(args.monitor_log.read_text(encoding="utf-8-sig", errors="replace"))
    if not rows:
        parser.error("No complete EEPROM_CSV records/header found. Save the entire dump and retry.")
    rows = compact_rows(rows)
    with args.output.open("w", newline="", encoding="utf-8-sig") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    print(f"Exported {len(rows)} rows to {args.output}")


if __name__ == "__main__":
    main()
