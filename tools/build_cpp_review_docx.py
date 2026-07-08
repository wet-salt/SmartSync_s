from pathlib import Path
import re

from docx import Document
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.enum.section import WD_SECTION
from docx.enum.table import WD_CELL_VERTICAL_ALIGNMENT
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Inches, Pt, RGBColor


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "cpp_review_mistakes_2026-06-13.md"
OUT = ROOT / "C++面向对象期末错题注意点_2026-06-13.docx"


def set_cell_shading(cell, fill):
    tc_pr = cell._tc.get_or_add_tcPr()
    shd = tc_pr.find(qn("w:shd"))
    if shd is None:
        shd = OxmlElement("w:shd")
        tc_pr.append(shd)
    shd.set(qn("w:fill"), fill)


def set_cell_border(cell, color="D9E2EF", sz="8"):
    tc_pr = cell._tc.get_or_add_tcPr()
    tc_borders = tc_pr.first_child_found_in("w:tcBorders")
    if tc_borders is None:
        tc_borders = OxmlElement("w:tcBorders")
        tc_pr.append(tc_borders)
    for edge in ("top", "left", "bottom", "right"):
        tag = "w:{}".format(edge)
        element = tc_borders.find(qn(tag))
        if element is None:
            element = OxmlElement(tag)
            tc_borders.append(element)
        element.set(qn("w:val"), "single")
        element.set(qn("w:sz"), sz)
        element.set(qn("w:space"), "0")
        element.set(qn("w:color"), color)


def set_cell_margins(cell, top=80, start=120, bottom=80, end=120):
    tc = cell._tc
    tc_pr = tc.get_or_add_tcPr()
    tc_mar = tc_pr.first_child_found_in("w:tcMar")
    if tc_mar is None:
        tc_mar = OxmlElement("w:tcMar")
        tc_pr.append(tc_mar)
    for m, v in (("top", top), ("start", start), ("bottom", bottom), ("end", end)):
        node = tc_mar.find(qn(f"w:{m}"))
        if node is None:
            node = OxmlElement(f"w:{m}")
            tc_mar.append(node)
        node.set(qn("w:w"), str(v))
        node.set(qn("w:type"), "dxa")


def add_code_block(doc, code):
    table = doc.add_table(rows=1, cols=1)
    table.autofit = True
    cell = table.cell(0, 0)
    cell.vertical_alignment = WD_CELL_VERTICAL_ALIGNMENT.CENTER
    set_cell_shading(cell, "F4F6F9")
    set_cell_border(cell, "D6DEE9", "8")
    set_cell_margins(cell, top=100, bottom=100, start=140, end=140)
    p = cell.paragraphs[0]
    p.paragraph_format.space_before = Pt(0)
    p.paragraph_format.space_after = Pt(0)
    for idx, line in enumerate(code.strip("\n").splitlines()):
        if idx:
            p.add_run().add_break()
        run = p.add_run(line)
        run.font.name = "Consolas"
        run._element.rPr.rFonts.set(qn("w:eastAsia"), "Consolas")
        run.font.size = Pt(9.5)
        run.font.color.rgb = RGBColor(38, 50, 56)
    doc.add_paragraph()


def add_note_box(doc, title, text):
    table = doc.add_table(rows=1, cols=1)
    cell = table.cell(0, 0)
    set_cell_shading(cell, "E8EEF5")
    set_cell_border(cell, "B8C7DA", "8")
    set_cell_margins(cell, top=100, bottom=100, start=160, end=160)
    p = cell.paragraphs[0]
    p.paragraph_format.space_after = Pt(2)
    r = p.add_run(title)
    r.bold = True
    r.font.color.rgb = RGBColor(31, 77, 120)
    r.font.size = Pt(10.5)
    p.add_run("  " + text)
    doc.add_paragraph()


def style_document(doc):
    section = doc.sections[0]
    section.page_width = Inches(8.5)
    section.page_height = Inches(11)
    section.top_margin = Inches(0.75)
    section.bottom_margin = Inches(0.75)
    section.left_margin = Inches(0.85)
    section.right_margin = Inches(0.85)

    normal = doc.styles["Normal"]
    normal.font.name = "Calibri"
    normal._element.rPr.rFonts.set(qn("w:eastAsia"), "Microsoft YaHei")
    normal.font.size = Pt(10.5)
    normal.paragraph_format.line_spacing = 1.18
    normal.paragraph_format.space_after = Pt(5)

    for style_name, size, color, before, after in [
        ("Heading 1", 16, "2E74B5", 14, 8),
        ("Heading 2", 13, "2E74B5", 10, 5),
        ("Heading 3", 11.5, "1F4D78", 8, 3),
    ]:
        style = doc.styles[style_name]
        style.font.name = "Calibri"
        style._element.rPr.rFonts.set(qn("w:eastAsia"), "Microsoft YaHei")
        style.font.size = Pt(size)
        style.font.color.rgb = RGBColor.from_string(color)
        style.font.bold = True
        style.paragraph_format.space_before = Pt(before)
        style.paragraph_format.space_after = Pt(after)


def parse_markdown(md):
    lines = md.splitlines()
    blocks = []
    i = 0
    while i < len(lines):
        line = lines[i]
        if line.startswith("```"):
            code_lines = []
            i += 1
            while i < len(lines) and not lines[i].startswith("```"):
                code_lines.append(lines[i])
                i += 1
            blocks.append(("code", "\n".join(code_lines)))
        elif line.startswith("# "):
            blocks.append(("title", line[2:].strip()))
        elif line.startswith("## "):
            blocks.append(("h1", line[3:].strip()))
        elif line.startswith("错误表现："):
            blocks.append(("label", "错误表现"))
        elif line.startswith("错误写法："):
            blocks.append(("label", "错误写法"))
        elif line.startswith("正确写法："):
            blocks.append(("label", "正确写法"))
        elif line.startswith("知识点："):
            blocks.append(("label", "知识点"))
        elif line.startswith("口诀："):
            blocks.append(("label", "口诀"))
        elif line.startswith("注意："):
            blocks.append(("label", "注意"))
        elif line.startswith("容易漏掉的情况："):
            blocks.append(("label", "容易漏掉的情况"))
        elif line.startswith("例如："):
            blocks.append(("label", "例如"))
        elif line.startswith("如果类里的成员变量是："):
            blocks.append(("label", "如果类里的成员变量是"))
        elif line.startswith("调用时要传"):
            blocks.append(("p", line))
        elif line.strip().startswith(tuple(f"{n}. " for n in range(1, 10))):
            blocks.append(("numbered", line.strip()))
        elif line.strip():
            blocks.append(("p", line.strip()))
        i += 1
    return blocks


def add_inline_code(paragraph, text):
    parts = re.split(r"(`[^`]+`)", text)
    for part in parts:
        if part.startswith("`") and part.endswith("`"):
            run = paragraph.add_run(part[1:-1])
            run.font.name = "Consolas"
            run._element.rPr.rFonts.set(qn("w:eastAsia"), "Consolas")
            run.font.size = Pt(9.5)
            run.font.color.rgb = RGBColor(31, 77, 120)
        else:
            paragraph.add_run(part)


def build():
    md = SOURCE.read_text(encoding="utf-8")
    doc = Document()
    style_document(doc)

    title = doc.add_paragraph()
    title.alignment = WD_ALIGN_PARAGRAPH.CENTER
    title.paragraph_format.space_after = Pt(4)
    r = title.add_run("C++ 面向对象期末模拟错题注意点")
    r.bold = True
    r.font.name = "Calibri"
    r._element.rPr.rFonts.set(qn("w:eastAsia"), "Microsoft YaHei")
    r.font.size = Pt(22)
    r.font.color.rgb = RGBColor(11, 37, 69)

    subtitle = doc.add_paragraph()
    subtitle.alignment = WD_ALIGN_PARAGRAPH.CENTER
    subtitle.paragraph_format.space_after = Pt(12)
    sr = subtitle.add_run("整理日期：2026-06-13｜基于今日模拟题错因整理")
    sr.font.size = Pt(10)
    sr.font.color.rgb = RGBColor(85, 85, 85)

    add_note_box(
        doc,
        "复习重点",
        "优先盯住 const 成员函数、构造/析构顺序、模板类语法、派生类构造和对象切片。"
    )

    skip_source_title = True
    for kind, text in parse_markdown(md):
        if kind == "title":
            if skip_source_title:
                skip_source_title = False
                continue
        if kind == "h1":
            doc.add_heading(text, level=1)
        elif kind == "label":
            p = doc.add_paragraph()
            p.paragraph_format.space_before = Pt(3)
            p.paragraph_format.space_after = Pt(1)
            run = p.add_run(text + "：")
            run.bold = True
            run.font.color.rgb = RGBColor(31, 77, 120)
        elif kind == "code":
            add_code_block(doc, text)
        elif kind == "numbered":
            p = doc.add_paragraph(style="List Number")
            add_inline_code(p, re.sub(r"^\d+\.\s*", "", text))
        elif kind == "p":
            if text.startswith("整理日期："):
                continue
            p = doc.add_paragraph()
            add_inline_code(p, text)

    footer = doc.sections[0].footer.paragraphs[0]
    footer.alignment = WD_ALIGN_PARAGRAPH.CENTER
    run = footer.add_run("C++ 面向对象期末复习｜错题注意点")
    run.font.size = Pt(8.5)
    run.font.color.rgb = RGBColor(120, 120, 120)

    doc.save(OUT)
    print(OUT)


if __name__ == "__main__":
    build()
