"""Extract EEPROM_CSV lines from saved Monitor output into a readable CSV."""
import argparse
import csv
import math
from datetime import datetime, timezone, timedelta
from pathlib import Path

STATES = ["LOCKED", "READY", "RELAY_WAIT", "RUNNING", "SENSOR_WAIT", "FAULT_LOCKED"]
STATE_LABELS = {
    "RELAY_WAIT": "READY",
    "FAULT_LOCKED": "LOCKED",
}
FAULTS = ["NONE", "MPU_UNAVAILABLE", "MPU_READ_OR_TIMEOUT", "THROTTLE_ADC",
          "OUTPUT_OR_INIT", "CRASH", "TASK_ALLOCATION", "OTHER"]
# Các cờ bản ghi dùng cho vị trí GPS và lệnh relay.
FLAG_HAS_POSITION = 1 << 3
FLAG_RELAY_COMMAND = 1 << 5
VIETNAM_TIMEZONE = timezone(timedelta(hours=7))


def gps_map_url(row):
    """Tạo liên kết bản đồ khi bản ghi chứa tọa độ hợp lệ."""
    if not row["has_position"]:
        return ""
    try:
        lat, lon = float(row["lat"]), float(row["lon"])
    except (KeyError, TypeError, ValueError):
        return ""
    if -90 <= lat <= 90 and -180 <= lon <= 180:
        return f"https://www.google.com/maps?q={lat:.7f},{lon:.7f}"
    return ""


def extract(text):
    """Đọc các bản ghi EEPROM_CSV hợp lệ và loại mẫu định kỳ trùng."""
    header = None
    records = {}
    for line in text.splitlines():
        at = line.find("EEPROM_CSV,")
        if at < 0:
            continue
        values = next(csv.reader([line[at:]]))
        if len(values) > 1 and values[1] == "region":
            header = values
            continue
        if not header or len(values) != len(header):
            continue  # Bỏ dòng bị cắt hoặc xen lẫn log khác.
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
        row["has_position"] = bool(flags & FLAG_HAS_POSITION)
        row["relay_command"] = bool(flags & FLAG_RELAY_COMMAND)
        for key, value in row.items():
            if isinstance(value, str) and value.lower() in ("nan", "-nan", "inf", "-inf"):
                row[key] = ""
        row["gps_map_url"] = gps_map_url(row)
        row["time"] = ""
        try:
            utc = int(row.pop("utc_seconds", 0))
            if 1704067200 <= utc < 4102444800:
                row["time"] = datetime.fromtimestamp(utc, VIETNAM_TIMEZONE).strftime("%Y-%m-%d %H:%M:%S")
        except (ValueError, TypeError, OverflowError, OSError):
            pass
        records[(session, seq, row["region"], slot)] = row

    # Firmware cũ có thể lưu mẫu ở cả vòng mẫu và vùng PRE.
    # Giữ một mẫu mỗi cặp phiên và số thứ tự, cùng toàn bộ sự kiện và phiên khởi động.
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
    """Đổi mã reset esp_reset_reason_t của ESP-IDF thành mô tả tiếng Việt."""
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


def diagnostic_note(row):
    """Trả ghi chú về nguyên nhân của bản ghi nếu có."""
    kind = row.get("kind")
    if kind == "BOOT":
        return f"Reset: {reset_description(row.get('reset', ''))}"
    if kind == "STATE":
        return {
            "READY": "Tay ga ≤2%: hệ thống sẵn sàng, motor đang tắt",
            "RELAY_WAIT": "Tay ga ≥5%: relay đã bật, chờ 100 ms trước khi cấp PWM",
            "LOCKED": "Chưa thỏa điều kiện mở khóa: đưa tay ga về ≤2%",
        }.get(row.get("state_name"), "Điều kiện điều khiển thay đổi")
    if kind == "FAULT":
        return {
            "THROTTLE_ADC": "Lỗi đọc ADC tay ga",
            "MPU_UNAVAILABLE": "Không tìm thấy MPU6050",
            "MPU_READ_OR_TIMEOUT": "MPU6050 đọc lỗi hoặc timeout",
            "TASK_ALLOCATION": "Không tạo được tác vụ điều khiển",
            "OUTPUT_OR_INIT": "Lỗi khởi tạo hoặc điều khiển đầu ra",
        }.get(row.get("fault_name"), "Lỗi an toàn chưa phân loại")
    return {
        "START": "Relay đã ổn định 100 ms; bắt đầu cấp PWM theo tay ga",
        "MPU_LOST": "MPU6050 không có mẫu hợp lệ; motor bị ngắt an toàn",
        "RECOVERED": "MPU6050 đã có mẫu ổn định; cần về ga ≤2% để mở lại",
        "CRASH": "MPU6050 phát hiện nghiêng từ 60° liên tục 200 ms; motor bị khóa",
    }.get(kind, "")


def compact_rows(rows):
    """Chọn cột và định dạng số để tạo bảng xuất gọn."""
    def rounded_number(value, factor=1, digits=None):
        """Đổi đơn vị và làm tròn số hữu hạn, để trống dữ liệu thiếu."""
        try:
            number = float(value) * factor
            return round(number, digits) if math.isfinite(number) else ""
        except (TypeError, ValueError):
            return ""

    result = []
    for row in rows:
        legacy = row.get("kind") == "LEGACY"
        state = row.get("state_name")
        if state not in STATES and state != "NOT_STORED":
            state = "UNKNOWN"
        result.append({
            "time": row.get("time", ""),
            "session": row.get("session", ""),
            "state": STATE_LABELS.get(state, state),
            "diagnostics": diagnostic_note(row),
            "throttle": row.get("throttle_pct", ""),
            "pwm": rounded_number(row.get("pwm_permille"), 0.1, 3),
            "relay": "UNKNOWN" if legacy else ("ON" if row.get("relay_command") else "OFF"),
            "tilt": rounded_number(row.get("tilt_deg")),
            "roll": rounded_number(row.get("roll_deg")),
            "servo_cmd": rounded_number(row.get("servo_cmd_deg")),
            "voltage_v": row.get("voltage_v", ""),
            "current_ma": row.get("current_ma", ""),
            "speed_kmh(GPS)": rounded_number(row.get("speed_mps"), 3.6, 3),
            "light": row.get("light_pct", ""),
            "lux": rounded_number(row.get("lux")),
            "gps_map_url": row.get("gps_map_url", ""),
        })
    return startup_rows(rows, result)


def startup_rows(raw_rows, display_rows):
    """Đặt năm phiên khởi động gần nhất ở đầu bảng, kèm giờ và vị trí nếu có."""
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
        summary["diagnostics"] = diagnostic_note(row)
        if row.get("kind") == "FIRST_FIX" and row.get("gps_map_url"):
            summary["gps_map_url"] = row["gps_map_url"]
        summaries.append(summary)
    while len(summaries) < 5:
        empty = dict.fromkeys(display_rows[0], "")
        empty.update(diagnostics="Chưa có dữ liệu phiên khởi động")
        summaries.append(empty)
    return summaries + [shown for raw, shown in zip(raw_rows, display_rows)
                        if raw.get("region") not in ("STARTUP", "MARKER")
                        and raw.get("kind") not in ("BOOT", "FIRST_FIX", "FROZEN", "ARMED")]


def main():
    """Đọc log Monitor và xuất bản ghi hợp lệ ra CSV."""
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
