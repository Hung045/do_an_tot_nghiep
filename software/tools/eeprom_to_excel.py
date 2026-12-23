"""Read EEPROM over serial and create an Excel workbook (no Excel install needed)."""
import argparse
from datetime import datetime
import math
from pathlib import Path
import re
import time
import zipfile
from xml.sax.saxutils import escape, quoteattr

from export_eeprom import extract, compact_rows


def write_excel(rows, path):
    """Tạo file Excel có ô số, bộ lọc, tiêu đề cố định và liên kết GPS."""
    def column(index):
        """Đổi số cột từ 1 thành tên cột Excel như A hoặc AA."""
        result = ""
        while index:
            index, rem = divmod(index - 1, 26)
            result = chr(65 + rem) + result
        return result

    fields = list(rows[0])
    data = [fields] + [[row.get(key, "") for key in fields] for row in rows]
    xml_rows = []
    hyperlinks = []
    relationships = []
    for r, values in enumerate(data, 1):
        cells = []
        for c, value in enumerate(values, 1):
            ref = f'{column(c)}{r}'
            text = str(value)
            if not text:
                continue
            if r > 1 and fields[c - 1] == 'gps_map_url' and text.startswith('https://www.google.com/maps?q='):
                rid = f'rId{len(relationships) + 1}'
                hyperlinks.append(f'<hyperlink ref="{ref}" r:id="{rid}"/>')
                relationships.append(f'<Relationship Id="{rid}" '
                    'Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/hyperlink" '
                    f'Target={quoteattr(text)} TargetMode="External"/>')
            numeric = r > 1 and re.fullmatch(r'-?\d+(?:\.\d+)?', text)
            if numeric and math.isfinite(float(text)):
                cells.append(f'<c r="{ref}"><v>{text}</v></c>')
            else:
                cells.append(f'<c r="{ref}" t="inlineStr"><is><t>{escape(text)}</t></is></c>')
        xml_rows.append(f'<row r="{r}">{"".join(cells)}</row>')
    sheet = ('<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" '
             'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">'
             '<sheetViews><sheetView workbookViewId="0"><pane ySplit="1" topLeftCell="A2" '
             'activePane="bottomLeft" state="frozen"/></sheetView></sheetViews>'
             f'<cols><col min="1" max="{len(fields)}" width="20" customWidth="1"/></cols>'
             f'<sheetData>{"".join(xml_rows)}</sheetData>'
             f'<autoFilter ref="A1:{column(len(fields))}{len(data)}"/>'
             + (f'<hyperlinks>{"".join(hyperlinks)}</hyperlinks>' if hyperlinks else '')
             + '</worksheet>')
    files = {
        '[Content_Types].xml': '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
            '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
            '<Default Extension="xml" ContentType="application/xml"/>'
            '<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>'
            '<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/></Types>',
        '_rels/.rels': '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
            '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/></Relationships>',
        'xl/workbook.xml': '<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" '
            'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">'
            '<sheets><sheet name="EEPROM" sheetId="1" r:id="rId1"/></sheets></workbook>',
        'xl/_rels/workbook.xml.rels': '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
            '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet1.xml"/></Relationships>',
        'xl/worksheets/sheet1.xml': sheet,
    }
    if relationships:
        files['xl/worksheets/_rels/sheet1.xml.rels'] = (
            '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
            + ''.join(relationships) + '</Relationships>')
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as archive:
        for name, xml in files.items():
            archive.writestr(name, '<?xml version="1.0" encoding="UTF-8"?>' + xml)


def capture(port, baud, timeout, log_path):
    """Đọc một lượt xuất EEPROM qua cổng COM và lưu log gốc."""
    try:
        import serial
    except ImportError:
        raise RuntimeError('Can cai thu vien: python -m pip install pyserial') from None
    # Đặt chân điều khiển trước khi mở cổng để tránh chủ động reset ESP32.
    connection = serial.Serial(port=None, baudrate=baud, timeout=0.3)
    connection.dtr = False
    connection.rts = False
    connection.port = port
    try:
        connection.open()
        with connection, log_path.open('w', encoding='utf-8') as log:
            deadline = time.monotonic() + timeout
            next_request = time.monotonic() + 2
            pending = b''
            lines = None
            while time.monotonic() < deadline:
                now = time.monotonic()
                if lines is None and now >= next_request:
                    connection.write(b'\neeprom dump\n')
                    next_request = now + 5
                pending += connection.read(connection.in_waiting or 1)
                while b'\n' in pending:
                    raw, pending = pending.split(b'\n', 1)
                    line = raw.decode('utf-8', errors='replace').rstrip('\r')
                    log.write(line + '\n')
                    if 'EEPROM DUMP BEGIN' in line:
                        lines = []
                        print('Dang doc EEPROM...')
                    if lines is not None:
                        lines.append(line)
                        if 'EEPROM DUMP END' in line:
                            return '\n'.join(lines)
            raise RuntimeError(f'Het thoi gian. Kiem tra firmware co eeprom dump. Log: {log_path}')
    except serial.SerialException as exc:
        raise RuntimeError(f'Khong doc duoc {port}. Dong ESP-IDF Monitor va kiem tra cong COM. {exc}') from exc


def main():
    """Lấy bản ghi từ ESP32 hoặc file log rồi xuất Excel."""
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--port', help='Example: COM9; close Monitor first')
    source.add_argument('--log', type=Path, help='Convert an existing saved dump instead')
    parser.add_argument('--baud', type=int, default=115200)
    parser.add_argument('--timeout', type=float, default=90)
    parser.add_argument('-o', '--output', type=Path)
    args = parser.parse_args()
    output = args.output or Path('exports') / datetime.now().strftime('eeprom_%Y%m%d_%H%M%S.xlsx')
    if output.suffix.lower() != '.xlsx':
        parser.error('Output phai co duoi .xlsx')
    if output.exists():
        parser.error(f'File da ton tai: {output}. Hay chon ten khac.')
    try:
        output.parent.mkdir(parents=True, exist_ok=True)
        text = (args.log.read_text(encoding='utf-8-sig', errors='replace') if args.log else
                capture(args.port, args.baud, args.timeout, output.with_suffix('.log')))
        rows = extract(text)
        if not rows:
            raise RuntimeError('Khong co ban ghi hop le. Kiem tra EEPROM WRITE_ERROR va file log.')
        write_excel(compact_rows(rows), output)
        print(f'Da doc {len(rows)} ban ghi, them 5 dong tong hop khoi dong: {output.resolve()}')
    except (OSError, RuntimeError) as exc:
        parser.exit(1, f'Loi: {exc}\n')


if __name__ == '__main__':
    main()
