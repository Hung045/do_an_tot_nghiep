"""Build the Vietnamese graduation-project report DOCX from docs/report_80_100.md.

Uses only Python's standard library so the draft can be regenerated offline.
"""
from pathlib import Path
import re
import zipfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "docs" / "report_80_100.md"
OUTPUT = ROOT / "Bao_cao_do_an_tot_nghiep.docx"

W = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
R = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
REL = "http://schemas.openxmlformats.org/package/2006/relationships"
CT = "http://schemas.openxmlformats.org/package/2006/content-types"
EP = "http://schemas.openxmlformats.org/officeDocument/2006/extended-properties"
DC = "http://purl.org/dc/elements/1.1/"
DCT = "http://purl.org/dc/terms/"
CP = "http://schemas.openxmlformats.org/package/2006/metadata/core-properties"

for prefix, uri in (("w", W), ("r", R), ("rel", REL), ("ct", CT), ("ep", EP),
                    ("dc", DC), ("dcterms", DCT), ("cp", CP)):
    ET.register_namespace(prefix, uri)

def q(ns, name):
    return f"{{{ns}}}{name}"

def element(parent, ns, name, attrs=None, text=None):
    node = ET.SubElement(parent, q(ns, name), attrs or {})
    if text is not None:
        node.text = text
    return node

def run(parent, text, *, bold=False, italic=False, size=None, font=None, color=None):
    p = parent
    r = element(p, W, "r")
    rp = element(r, W, "rPr")
    if bold:
        element(rp, W, "b")
    if italic:
        element(rp, W, "i")
    if size:
        element(rp, W, "sz", {q(W, "val"): str(size)})
        element(rp, W, "szCs", {q(W, "val"): str(size)})
    if font:
        element(rp, W, "rFonts", {q(W, "ascii"): font, q(W, "hAnsi"): font,
                                   q(W, "eastAsia"): font, q(W, "cs"): font})
    if color:
        element(rp, W, "color", {q(W, "val"): color})
    element(r, W, "t", {"{http://www.w3.org/XML/1998/namespace}space": "preserve"}, text)
    return r

def paragraph(parent, text="", style=None, *, align=None, before=None, after=None,
              line=None, keep=False, italic=False, bold=False):
    p = element(parent, W, "p")
    pp = element(p, W, "pPr")
    if style:
        element(pp, W, "pStyle", {q(W, "val"): style})
    if align:
        element(pp, W, "jc", {q(W, "val"): align})
    spacing = {}
    if before is not None:
        spacing[q(W, "before")] = str(before)
    if after is not None:
        spacing[q(W, "after")] = str(after)
    if line is not None:
        spacing[q(W, "line")] = str(line)
        spacing[q(W, "lineRule")] = "auto"
    if spacing:
        element(pp, W, "spacing", spacing)
    if keep:
        element(pp, W, "keepNext")
    if text:
        # Light inline markdown: bold spans and code spans.
        parts = re.split(r"(\*\*.*?\*\*|`.*?`)", text)
        for part in parts:
            if not part:
                continue
            if part.startswith("**") and part.endswith("**"):
                run(p, part[2:-2], bold=True)
            elif part.startswith("`") and part.endswith("`"):
                run(p, part[1:-1], font="Consolas", size=20, color="333333")
            else:
                run(p, part)
    return p

def page_break(parent):
    p = element(parent, W, "p")
    run_node = element(p, W, "r")
    element(run_node, W, "br", {q(W, "type"): "page"})

def table(parent, rows):
    if not rows:
        return
    t = element(parent, W, "tbl")
    pr = element(t, W, "tblPr")
    element(pr, W, "tblStyle", {q(W, "val"): "TableGrid"})
    element(pr, W, "tblW", {q(W, "w"): "0", q(W, "type"): "auto"})
    element(pr, W, "tblLayout", {q(W, "type"): "autofit"})
    borders = element(pr, W, "tblBorders")
    for edge in ("top", "left", "bottom", "right", "insideH", "insideV"):
        element(borders, W, edge, {q(W, "val"): "single", q(W, "sz"): "4",
                                   q(W, "space"): "0", q(W, "color"): "A6A6A6"})
    grid = element(t, W, "tblGrid")
    width = max(1, 9000 // max(len(rows[0]), 1))
    for _ in rows[0]:
        element(grid, W, "gridCol", {q(W, "w"): str(width)})
    for row_index, values in enumerate(rows):
        tr = element(t, W, "tr")
        for value in values:
            tc = element(tr, W, "tc")
            tcpr = element(tc, W, "tcPr")
            element(tcpr, W, "tcW", {q(W, "w"): str(width), q(W, "type"): "dxa"})
            if row_index == 0:
                shd = element(tcpr, W, "shd", {q(W, "fill"): "D9EAF7", q(W, "val"): "clear"})
            p = paragraph(tc, value.strip(), "TableText", after=30, line=240,
                          bold=(row_index == 0))
    return t

def add_field(p, instruction):
    r = element(p, W, "r")
    element(r, W, "fldChar", {q(W, "fldCharType"): "begin"})
    r = element(p, W, "r")
    element(r, W, "instrText", {"{http://www.w3.org/XML/1998/namespace}space": "preserve"}, instruction)
    r = element(p, W, "r")
    element(r, W, "fldChar", {q(W, "fldCharType"): "separate"})
    r = element(p, W, "r")
    element(r, W, "t", text="1")
    r = element(p, W, "r")
    element(r, W, "fldChar", {q(W, "fldCharType"): "end"})

def parse_markdown(lines):
    blocks = []
    current = None
    i = 0
    while i < len(lines):
        line = lines[i].rstrip()
        if line.strip() == "<!-- PAGE -->":
            if current:
                blocks.append(current)
            current = {"page": True, "items": []}
            i += 1
            continue
        if line.startswith("# ") or line.startswith("## ") or line.startswith("### "):
            if current is None:
                current = {"page": False, "items": []}
            level = len(line) - len(line.lstrip("#"))
            current["items"].append(("heading", level, line[level + 1:].strip()))
            i += 1
            continue
        if current is None:
            current = {"page": False, "items": []}
        if line.startswith("|"):
            rows = []
            while i < len(lines) and lines[i].lstrip().startswith("|"):
                cells = [x.strip() for x in lines[i].strip().strip("|").split("|")]
                if not all(re.fullmatch(r":?-{3,}:?", c) for c in cells):
                    rows.append(cells)
                i += 1
            current["items"].append(("table", rows))
            continue
        if line.startswith("- ") or re.match(r"\d+\. ", line):
            items = []
            while i < len(lines) and (lines[i].startswith("- ") or re.match(r"\d+\. ", lines[i])):
                raw = lines[i].strip()
                items.append(raw[2:] if raw.startswith("- ") else re.sub(r"^\d+\. ", "", raw))
                i += 1
            current["items"].append(("list", items))
            continue
        if line.strip():
            para = [line.strip()]
            i += 1
            while i < len(lines) and lines[i].strip() and not lines[i].startswith("# ") and not lines[i].startswith("## ") and not lines[i].startswith("### ") and not lines[i].startswith("|") and not lines[i].startswith("- ") and not re.match(r"\d+\. ", lines[i]) and lines[i].strip() != "<!-- PAGE -->":
                para.append(lines[i].strip())
                i += 1
            current["items"].append(("paragraph", " ".join(para)))
        else:
            i += 1
    if current:
        blocks.append(current)
    return blocks

def make_styles():
    root = ET.Element(q(W, "styles"))
    normal = element(root, W, "style", {q(W, "type"): "paragraph", q(W, "default"): "1", q(W, "styleId"): "Normal"})
    element(normal, W, "name", {q(W, "val"): "Normal"})
    rpr = element(normal, W, "rPr")
    element(rpr, W, "rFonts", {q(W, "ascii"): "Times New Roman", q(W, "hAnsi"): "Times New Roman", q(W, "eastAsia"): "Times New Roman"})
    element(rpr, W, "sz", {q(W, "val"): "26"})
    element(rpr, W, "szCs", {q(W, "val"): "26"})
    ppr = element(normal, W, "pPr")
    element(ppr, W, "jc", {q(W, "val"): "both"})
    element(ppr, W, "spacing", {q(W, "after"): "140", q(W, "line"): "360", q(W, "lineRule"): "auto"})
    for sid, size, color in (("Title", 36, "17365D"), ("Heading1", 32, "17365D"), ("Heading2", 28, "1F4E79"), ("Heading3", 26, "1F4E79")):
        st = element(root, W, "style", {q(W, "type"): "paragraph", q(W, "styleId"): sid})
        element(st, W, "name", {q(W, "val"): sid})
        element(st, W, "basedOn", {q(W, "val"): "Normal"})
        pp = element(st, W, "pPr")
        element(pp, W, "keepNext")
        element(pp, W, "spacing", {q(W, "before"): "240", q(W, "after"): "160", q(W, "line"): "300", q(W, "lineRule"): "auto"})
        rp = element(st, W, "rPr")
        element(rp, W, "b")
        element(rp, W, "color", {q(W, "val"): color})
        element(rp, W, "rFonts", {q(W, "ascii"): "Times New Roman", q(W, "hAnsi"): "Times New Roman", q(W, "eastAsia"): "Times New Roman"})
        element(rp, W, "sz", {q(W, "val"): str(size)})
    table_style = element(root, W, "style", {q(W, "type"): "paragraph", q(W, "styleId"): "TableText"})
    element(table_style, W, "name", {q(W, "val"): "Table Text"})
    element(table_style, W, "basedOn", {q(W, "val"): "Normal"})
    tp = element(table_style, W, "pPr")
    element(tp, W, "spacing", {q(W, "after"): "30", q(W, "line"): "240", q(W, "lineRule"): "auto"})
    tr = element(table_style, W, "rPr")
    element(tr, W, "rFonts", {q(W, "ascii"): "Times New Roman", q(W, "hAnsi"): "Times New Roman", q(W, "eastAsia"): "Times New Roman"})
    element(tr, W, "sz", {q(W, "val"): "21"})
    return ET.ElementTree(root)

def build():
    source_text = SOURCE.read_text(encoding="utf-8")
    blocks = parse_markdown(source_text.splitlines())
    doc = ET.Element(q(W, "document"))
    body = element(doc, W, "body")
    for block in blocks:
        if block["page"] and len(body):
            page_break(body)
        for item in block["items"]:
            kind = item[0]
            if kind == "heading":
                _, level, text = item
                style = "Title" if level == 1 and text.startswith("BÁO CÁO") else ("Heading1" if level == 1 else "Heading2" if level == 2 else "Heading3")
                paragraph(body, text, style, align="center" if style == "Title" else None, keep=True, after=220)
            elif kind == "paragraph":
                paragraph(body, item[1])
            elif kind == "list":
                for value in item[1]:
                    paragraph(body, "• " + value, after=70, line=300)
            elif kind == "table":
                table(body, item[1])
    sect = element(body, W, "sectPr")
    element(sect, W, "headerReference", {q(W, "type"): "default", q(R, "id"): "rId3"})
    element(sect, W, "footerReference", {q(W, "type"): "default", q(R, "id"): "rId4"})
    element(sect, W, "pgSz", {q(W, "w"): "11906", q(W, "h"): "16838"})
    element(sect, W, "pgMar", {q(W, "top"): "1134", q(W, "right"): "1134", q(W, "bottom"): "1134", q(W, "left"): "1417", q(W, "header"): "567", q(W, "footer"): "567", q(W, "gutter"): "0"})
    element(sect, W, "cols", {q(W, "space"): "708"})
    doc_xml = ET.tostring(doc, encoding="utf-8", xml_declaration=True)

    styles_xml = ET.tostring(make_styles().getroot(), encoding="utf-8", xml_declaration=True)
    rels = ET.Element(q(REL, "Relationships"))
    for rid, typ, target in (("rId1", "styles", "styles.xml"), ("rId2", "settings", "settings.xml"),
                             ("rId3", "header", "header1.xml"), ("rId4", "footer", "footer1.xml")):
        ET.SubElement(rels, q(REL, "Relationship"), {"Id": rid, "Type": f"http://schemas.openxmlformats.org/officeDocument/2006/relationships/{typ}", "Target": target})
    rels_xml = ET.tostring(rels, encoding="utf-8", xml_declaration=True)
    rootrels = ET.Element(q(REL, "Relationships"))
    ET.SubElement(rootrels, q(REL, "Relationship"), {"Id": "rId1", "Type": "http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument", "Target": "word/document.xml"})
    ET.SubElement(rootrels, q(REL, "Relationship"), {"Id": "rId2", "Type": "http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties", "Target": "docProps/core.xml"})
    ET.SubElement(rootrels, q(REL, "Relationship"), {"Id": "rId3", "Type": "http://schemas.openxmlformats.org/officeDocument/2006/relationships/extended-properties", "Target": "docProps/app.xml"})
    settings = ET.Element(q(W, "settings"))
    element(settings, W, "updateFields", {q(W, "val"): "true"})
    settings_xml = ET.tostring(settings, encoding="utf-8", xml_declaration=True)
    header = ET.Element(q(W, "hdr"))
    hp = paragraph(header, "ĐỒ ÁN TỐT NGHIỆP  |  HỆ THỐNG GIÁM SÁT VÀ HỖ TRỢ AN TOÀN XE ĐIỆN", align="right", after=40, line=240)
    for r in hp.findall(q(W, "r")):
        rp = r.find(q(W, "rPr"))
        if rp is None: rp = element(r, W, "rPr")
        element(rp, W, "sz", {q(W, "val"): "18"})
        element(rp, W, "color", {q(W, "val"): "666666"})
    header_xml = ET.tostring(header, encoding="utf-8", xml_declaration=True)
    footer = ET.Element(q(W, "ftr"))
    fp = element(footer, W, "p")
    element(element(fp, W, "pPr"), W, "jc", {q(W, "val"): "center"})
    run(fp, "Trang ", size=20)
    add_field(fp, " PAGE ")
    footer_xml = ET.tostring(footer, encoding="utf-8", xml_declaration=True)
    content_types = ET.Element(q(CT, "Types"))
    ET.SubElement(content_types, q(CT, "Default"), {"Extension": "rels", "ContentType": "application/vnd.openxmlformats-package.relationships+xml"})
    ET.SubElement(content_types, q(CT, "Default"), {"Extension": "xml", "ContentType": "application/xml"})
    for part, typ in (("document.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"),
                      ("styles.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml"),
                      ("settings.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.settings+xml"),
                      ("header1.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.header+xml"),
                      ("footer1.xml", "application/vnd.openxmlformats-officedocument.wordprocessingml.footer+xml"),
                      ("core.xml", "application/vnd.openxmlformats-package.core-properties+xml"),
                      ("app.xml", "application/vnd.openxmlformats-officedocument.extended-properties+xml")):
        ET.SubElement(content_types, q(CT, "Override"), {"PartName": "/word/" + part if part.startswith(("document", "styles", "settings", "header", "footer")) else "/docProps/" + part, "ContentType": typ})
    content_types_xml = ET.tostring(content_types, encoding="utf-8", xml_declaration=True)
    core = ET.Element(q(CP, "coreProperties"))
    element(core, DC, "title", text="Thiết kế hệ thống giám sát và hỗ trợ an toàn cho xe điện sử dụng ESP32")
    element(core, DC, "subject", text="Bản thảo báo cáo đồ án tốt nghiệp")
    element(core, DC, "creator", text="Sinh viên thực hiện")
    element(core, DC, "language", text="vi-VN")
    core_xml = ET.tostring(core, encoding="utf-8", xml_declaration=True)
    app = ET.Element(q(EP, "Properties"))
    element(app, EP, "Application", text="Microsoft Word")
    # The report uses one explicit page section per content block. Word may
    # repaginate overflowing blocks, so this is the planned lower bound.
    element(app, EP, "Pages", text=str(len(blocks)))
    element(app, EP, "Words", text=str(len(re.findall(r"\w+", source_text))))
    element(app, EP, "Paragraphs", text=str(source_text.count("\n\n")))
    app_xml = ET.tostring(app, encoding="utf-8", xml_declaration=True)
    with zipfile.ZipFile(OUTPUT, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", content_types_xml)
        z.writestr("_rels/.rels", ET.tostring(rootrels, encoding="utf-8", xml_declaration=True))
        z.writestr("word/document.xml", doc_xml)
        z.writestr("word/styles.xml", styles_xml)
        z.writestr("word/settings.xml", settings_xml)
        z.writestr("word/_rels/document.xml.rels", rels_xml)
        z.writestr("word/header1.xml", header_xml)
        z.writestr("word/footer1.xml", footer_xml)
        z.writestr("docProps/core.xml", core_xml)
        z.writestr("docProps/app.xml", app_xml)
    print(f"Created {OUTPUT} from {SOURCE}; parsed {len(blocks)} content blocks, {len(re.findall(r'<!-- PAGE -->', source_text))} explicit page starts.")

if __name__ == "__main__":
    build()
