# -*- coding: utf-8 -*-
"""生成《氡气检测工装通讯协议详解》Word 文档（python-docx）。

用法：python tools/gen_proto_docx.py
输出：<工程根>/氡气检测工装通讯协议详解_V1.0.docx

内容与 APP/include/proto.h（协议唯一权威说明）、docs/协议帧说明.md 保持一致；
文末附录列出代码评审结论。协议若有变更，改本文件对应章节后重新生成。
"""
import os
import sys

from docx import Document
from docx.enum.section import WD_SECTION
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH, WD_BREAK, WD_LINE_SPACING
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(os.path.dirname(ROOT), u'氡气检测工装通讯协议详解_V1.0.docx')

CJK_BODY = u'宋体'
CJK_HEAD = u'微软雅黑'
MONO = u'Consolas'

C_PRIMARY = RGBColor(0x15, 0x65, 0xC0)
C_HEAD = RGBColor(0x1A, 0x23, 0x7E)
C_TEXT = RGBColor(0x21, 0x21, 0x21)
C_GRAY = RGBColor(0x61, 0x61, 0x61)

CONTENT_W = 15.9          # 可用正文宽度（cm）
TABLE_W = 15.9


# ---------------------------------------------------------------- 基础工具

# ---- OOXML 子元素规范顺序（保证生成的 docx 通过 schema 校验，Word 不报“内容有问题”）----
PPR_ORDER = ['pStyle', 'keepNext', 'keepLines', 'pageBreakBefore', 'framePr', 'widowControl',
             'numPr', 'suppressLineNumbers', 'pBdr', 'shd', 'tabs', 'suppressAutoHyphens',
             'kinsoku', 'wordWrap', 'overflowPunct', 'topLinePunct', 'autoSpaceDE',
             'autoSpaceDN', 'bidi', 'adjustRightInd', 'snapToGrid', 'spacing', 'ind',
             'contextualSpacing', 'mirrorIndents', 'suppressOverlap', 'jc', 'textDirection',
             'textAlignment', 'textboxTightWrap', 'outlineLvl', 'divId', 'cnfStyle', 'rPr',
             'sectPr', 'pPrChange']
TCPR_ORDER = ['cnfStyle', 'tcW', 'gridSpan', 'hMerge', 'vMerge', 'tcBorders', 'shd', 'noWrap',
              'tcMar', 'textDirection', 'tcFitText', 'vAlign', 'hideMark', 'headers',
              'cellIns', 'cellDel', 'cellMerge', 'tcPrChange']
TBLPR_ORDER = ['tblStyle', 'tblpPr', 'tblOverlap', 'bidiVisual', 'tblStyleRowBandSize',
               'tblStyleColBandSize', 'tblW', 'jc', 'tblCellSpacing', 'tblInd', 'tblBorders',
               'shd', 'tblLayout', 'tblCellMar', 'tblLook', 'tblCaption', 'tblDescription',
               'tblPrChange']
TRPR_ORDER = ['cnfStyle', 'divId', 'gridBefore', 'gridAfter', 'wBefore', 'wAfter', 'cantSplit',
              'trHeight', 'tblHeader', 'tblCellSpacing', 'jc', 'hidden', 'ins', 'del',
              'trPrChange']


def insert_ordered(parent, el, order):
    """把 el 按 OOXML 规定顺序插入 parent（否则 Word 可能报文件损坏）。"""
    tag = el.tag.split('}')[1]
    idx = order.index(tag)
    for child in list(parent):
        ctag = child.tag.split('}')[1]
        if ctag in order and order.index(ctag) > idx:
            child.addprevious(el)
            return
    parent.append(el)


def set_run_font(run, name=None, size=None, bold=None, color=None, ascii_name=None):
    """设置 run 字体：name 管中文，ascii_name 管西文（默认同名）。"""
    if size is not None:
        run.font.size = Pt(size)
    if bold is not None:
        run.bold = bold
    if color is not None:
        run.font.color.rgb = color
    latin = ascii_name or name
    if latin:
        run.font.name = latin
    if name:
        rPr = run._element.get_or_add_rPr()
        rFonts = rPr.find(qn('w:rFonts'))
        if rFonts is None:
            rFonts = OxmlElement('w:rFonts')
            rPr.append(rFonts)
        rFonts.set(qn('w:eastAsia'), name)
        rFonts.set(qn('w:ascii'), latin or name)
        rFonts.set(qn('w:hAnsi'), latin or name)


def shade(cell, fill):
    tcPr = cell._tc.get_or_add_tcPr()
    shd = OxmlElement('w:shd')
    shd.set(qn('w:val'), 'clear')
    shd.set(qn('w:color'), 'auto')
    shd.set(qn('w:fill'), fill)
    insert_ordered(tcPr, shd, TCPR_ORDER)


def cell_margins(table, top=40, bottom=40, left=90, right=90):
    tblPr = table._tbl.tblPr
    mar = OxmlElement('w:tblCellMar')
    for tag, val in (('top', top), ('left', left), ('bottom', bottom), ('right', right)):
        el = OxmlElement('w:' + tag)
        el.set(qn('w:w'), str(val))
        el.set(qn('w:type'), 'dxa')
        mar.append(el)
    insert_ordered(tblPr, mar, TBLPR_ORDER)


def table_borders(table, color='D0D7E5', size=6, only=None):
    """only=None 全边框；only='none' 去全部边框。"""
    tblPr = table._tbl.tblPr
    borders = OxmlElement('w:tblBorders')
    for edge in ('top', 'left', 'bottom', 'right', 'insideH', 'insideV'):
        el = OxmlElement('w:' + edge)
        if only == 'none':
            el.set(qn('w:val'), 'none')
            el.set(qn('w:sz'), '0')
        else:
            el.set(qn('w:val'), 'single')
            el.set(qn('w:sz'), str(size))
            el.set(qn('w:space'), '0')
            el.set(qn('w:color'), color)
        borders.append(el)
    insert_ordered(tblPr, borders, TBLPR_ORDER)


def keep_row_header(row):
    trPr = row._tr.get_or_add_trPr()
    el = OxmlElement('w:tblHeader')
    el.set(qn('w:val'), 'true')
    insert_ordered(trPr, el, TRPR_ORDER)


def add_field(paragraph, instr, placeholder=u'1'):
    run = paragraph.add_run()
    fld = OxmlElement('w:fldChar')
    fld.set(qn('w:fldCharType'), 'begin')
    run._r.append(fld)
    it = OxmlElement('w:instrText')
    it.set(qn('xml:space'), 'preserve')
    it.text = instr
    run._r.append(it)
    sep = OxmlElement('w:fldChar')
    sep.set(qn('w:fldCharType'), 'separate')
    run._r.append(sep)
    t = OxmlElement('w:t')
    t.text = placeholder
    run._r.append(t)
    end = OxmlElement('w:fldChar')
    end.set(qn('w:fldCharType'), 'end')
    run._r.append(end)


def para_bottom_border(paragraph, color='1A237E', size=12):
    pPr = paragraph._p.get_or_add_pPr()
    pbdr = OxmlElement('w:pBdr')
    bottom = OxmlElement('w:bottom')
    bottom.set(qn('w:val'), 'single')
    bottom.set(qn('w:sz'), str(size))
    bottom.set(qn('w:space'), '4')
    bottom.set(qn('w:color'), color)
    pbdr.append(bottom)
    insert_ordered(pPr, pbdr, PPR_ORDER)


# ---------------------------------------------------------------- 文档骨架
class Doc(object):
    def __init__(self):
        self.d = Document()
        self._setup_page()
        self._setup_styles()
        self.tbl_no = {}
        self.ch = 0

    # ---- 页面与样式 ----
    def _setup_page(self):
        s = self.d.sections[0]
        s.page_width = Cm(21.0)
        s.page_height = Cm(29.7)
        s.top_margin = Cm(2.4)
        s.bottom_margin = Cm(2.2)
        s.left_margin = Cm(2.55)
        s.right_margin = Cm(2.55)
        s.header_distance = Cm(1.2)
        s.footer_distance = Cm(1.1)

    def _setup_styles(self):
        st = self.d.styles['Normal']
        st.font.name = MONO if False else CJK_BODY
        st.font.size = Pt(10.5)
        rPr = st.element.get_or_add_rPr()
        rFonts = rPr.find(qn('w:rFonts'))
        if rFonts is None:
            rFonts = OxmlElement('w:rFonts')
            rPr.append(rFonts)
        rFonts.set(qn('w:eastAsia'), CJK_BODY)
        rFonts.set(qn('w:ascii'), 'Times New Roman')
        rFonts.set(qn('w:hAnsi'), 'Times New Roman')
        pf = st.paragraph_format
        pf.line_spacing = 1.45
        pf.space_before = Pt(0)
        pf.space_after = Pt(5)
        pf.alignment = WD_ALIGN_PARAGRAPH.JUSTIFY

        conf = [(1, 17, C_HEAD, 16, 8), (2, 13.5, C_PRIMARY, 12, 6), (3, 11.5, C_TEXT, 9, 4)]
        for lvl, size, color, before, after in conf:
            h = self.d.styles['Heading %d' % lvl]
            h.font.name = CJK_HEAD
            h.font.size = Pt(size)
            h.font.bold = True
            h.font.color.rgb = color
            hr = h.element.get_or_add_rPr()
            hf = hr.find(qn('w:rFonts'))
            if hf is None:
                hf = OxmlElement('w:rFonts')
                hr.append(hf)
            hf.set(qn('w:eastAsia'), CJK_HEAD)
            hf.set(qn('w:ascii'), CJK_HEAD)
            hf.set(qn('w:hAnsi'), CJK_HEAD)
            h.paragraph_format.space_before = Pt(before)
            h.paragraph_format.space_after = Pt(after)
            h.paragraph_format.line_spacing = 1.25
            h.paragraph_format.keep_with_next = True

    # ---- 页眉页脚（正文节）----
    def header_footer(self, section, title):
        section.different_first_page_header_footer = False
        # 必须先断开“链接到上一节”，否则写入会落到封面那一份页眉页脚上
        section.header.is_linked_to_previous = False
        section.footer.is_linked_to_previous = False
        hp = section.header.paragraphs[0]
        hp.text = ''
        hp.alignment = WD_ALIGN_PARAGRAPH.LEFT
        r = hp.add_run(u'氡气检测工装通讯协议详解  ·  ' + title)
        set_run_font(r, CJK_BODY, 8.5, color=C_GRAY)
        para_bottom_border(hp, 'C9D3E4', 6)

        fp = section.footer.paragraphs[0]
        fp.text = ''
        fp.alignment = WD_ALIGN_PARAGRAPH.CENTER
        r = fp.add_run(u'第 ')
        set_run_font(r, CJK_BODY, 8.5, color=C_GRAY)
        add_field(fp, r'PAGE', u'1')
        r = fp.add_run(u' 页  共 ')
        set_run_font(r, CJK_BODY, 8.5, color=C_GRAY)
        add_field(fp, r'NUMPAGES', u'1')
        r = fp.add_run(u' 页')
        set_run_font(r, CJK_BODY, 8.5, color=C_GRAY)

    # ---- 内容元素 ----
    def h1(self, text, page_break=True):
        if page_break:
            self.d.add_paragraph().add_run().add_break()
            p = self.d.add_paragraph()
            p.paragraph_format.space_after = Pt(0)
            p.paragraph_format.line_spacing = 1.0
            p.add_run().add_break(WD_BREAK.PAGE)
        h = self.d.add_heading(text, level=1)
        para_bottom_border(h, '1A237E', 10)
        return h

    def h2(self, text):
        return self.d.add_heading(text, level=2)

    def h3(self, text):
        return self.d.add_heading(text, level=3)

    def p(self, text, size=10.5, bold=False, color=None, align=None,
          space_after=5, indent=0, mono=False):
        p = self.d.add_paragraph()
        p.paragraph_format.space_after = Pt(space_after)
        if indent:
            p.paragraph_format.left_indent = Cm(indent)
        if align == 'center':
            p.alignment = WD_ALIGN_PARAGRAPH.CENTER
        elif align == 'left':
            p.alignment = WD_ALIGN_PARAGRAPH.LEFT
        _rich(p, text, size=size, bold=bold, color=color, mono=mono)
        return p

    def bullets(self, items, indent=0.6, size=10.5):
        for it in items:
            p = self.d.add_paragraph()
            p.paragraph_format.left_indent = Cm(indent + 0.45)
            p.paragraph_format.first_line_indent = Cm(-0.45)
            p.paragraph_format.space_after = Pt(2.5)
            p.alignment = WD_ALIGN_PARAGRAPH.JUSTIFY
            r = p.add_run(u'· ')
            set_run_font(r, CJK_BODY, size, bold=True, color=C_PRIMARY)
            _rich(p, it, size=size)

    def code(self, text, size=8.5, fill='F6F8FC'):
        t = self.d.add_table(rows=1, cols=1)
        t.alignment = WD_TABLE_ALIGNMENT.CENTER
        t.autofit = False
        cell = t.cell(0, 0)
        cell.width = Cm(TABLE_W)
        table_borders(t, 'DCE3EF', 6)
        cell_margins(t, 70, 70, 120, 120)
        shade(cell, fill)
        cell.paragraphs[0].text = ''
        lines = text.split('\n')
        for i, ln in enumerate(lines):
            p = cell.paragraphs[0] if i == 0 else cell.add_paragraph()
            p.paragraph_format.space_after = Pt(0)
            p.paragraph_format.space_before = Pt(0)
            p.paragraph_format.line_spacing = 1.12
            p.alignment = WD_ALIGN_PARAGRAPH.LEFT
            r = p.add_run(ln if ln else ' ')
            set_run_font(r, CJK_BODY, size, ascii_name=MONO)
        self.d.add_paragraph().paragraph_format.space_after = Pt(2)

    def note(self, text, kind=u'说明', fill='FFF8E7', border='E3C88E'):
        t = self.d.add_table(rows=1, cols=1)
        t.alignment = WD_TABLE_ALIGNMENT.CENTER
        t.autofit = False
        cell = t.cell(0, 0)
        cell.width = Cm(TABLE_W)
        table_borders(t, border, 6)
        cell_margins(t, 60, 60, 110, 110)
        shade(cell, fill)
        p = cell.paragraphs[0]
        p.paragraph_format.space_after = Pt(0)
        p.paragraph_format.line_spacing = 1.35
        p.alignment = WD_ALIGN_PARAGRAPH.JUSTIFY
        r = p.add_run(kind + u'：')
        set_run_font(r, CJK_HEAD, 9.5, bold=True, color=RGBColor(0x9A, 0x53, 0x00))
        _rich(p, text, size=9.5)
        self.d.add_paragraph().paragraph_format.space_after = Pt(2)

    def caption(self, text):
        p = self.d.add_paragraph()
        p.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p.paragraph_format.space_before = Pt(4)
        p.paragraph_format.space_after = Pt(3)
        r = p.add_run(text)
        set_run_font(r, CJK_BODY, 9, color=C_GRAY)

    def table(self, headers, rows, widths, size=9, header_fill='E8EEF7',
              mono_cols=(), align_center=(), first_col_bold=False):
        n = len(headers)
        assert len(widths) == n, headers
        t = self.d.add_table(rows=len(rows) + 1, cols=n)
        t.alignment = WD_TABLE_ALIGNMENT.CENTER
        t.autofit = False
        table_borders(t, 'D0D7E5', 6)
        cell_margins(t, 30, 30, 80, 80)

        for j, w in enumerate(widths):
            for i in range(len(rows) + 1):
                t.cell(i, j).width = Cm(w)

        for j, h in enumerate(headers):
            cell = t.cell(0, j)
            shade(cell, header_fill)
            p = cell.paragraphs[0]
            p.paragraph_format.space_after = Pt(0)
            p.paragraph_format.line_spacing = 1.2
            p.alignment = WD_ALIGN_PARAGRAPH.CENTER
            r = p.add_run(h)
            set_run_font(r, CJK_HEAD, size, bold=True, color=C_HEAD)
        keep_row_header(t.rows[0])

        for i, row in enumerate(rows, 1):
            for j, val in enumerate(row):
                cell = t.cell(i, j)
                p = cell.paragraphs[0]
                p.paragraph_format.space_after = Pt(0)
                p.paragraph_format.line_spacing = 1.2
                mono = (j in mono_cols)
                if j in align_center:
                    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
                else:
                    p.alignment = WD_ALIGN_PARAGRAPH.LEFT
                _rich(p, u'%s' % val, size=size,
                      bold=(first_col_bold and j == 0), mono=mono)
        self.d.add_paragraph().paragraph_format.space_after = Pt(2)
        return t

    def save(self, path):
        self.d.save(path)


def _rich(p, text, size=10.5, bold=False, color=None, mono=False):
    """支持 **粗体** 与 `等宽` 两种行内标记。"""
    import re
    tokens = re.split(r'(\*\*[^*]+\*\*|`[^`]+`)', text)
    for tk in tokens:
        if not tk:
            continue
        if tk.startswith('**') and tk.endswith('**') and len(tk) > 4:
            r = p.add_run(tk[2:-2])
            set_run_font(r, CJK_BODY, size, bold=True, color=color)
        elif tk.startswith('`') and tk.endswith('`') and len(tk) > 2:
            r = p.add_run(tk[1:-1])
            set_run_font(r, CJK_BODY, size - 0.5, bold=bold,
                         color=RGBColor(0xB1, 0x3A, 0x1E), ascii_name=MONO)
        else:
            r = p.add_run(tk)
            set_run_font(r, CJK_BODY, size, bold=bold, color=color)


def frame_bar(labels, widths, sizes):
    """生成对齐的帧结构图：框线、字段名、字节数三行（纯 ASCII，等宽字体下严格对齐）。"""
    W = sum(widths) + len(widths) + 1
    box = '+' + '+'.join('-' * w for w in widths) + '+'
    mid = '|' + '|'.join(l.center(w) for l, w in zip(labels, widths)) + '|'
    arr = [' '] * W
    p = 1
    for w, sz in zip(widths, sizes):
        for i, ch in enumerate(sz):
            if p + 1 + i < W:
                arr[p + 1 + i] = ch
        p += w + 1
    return '\n'.join([box, mid, box, ''.join(arr).rstrip()])


# ---------------------------------------------------------------- 前端（封面/目录）
def build_front(doc):
    d = doc.d

    # ---------- 封面 ----------
    for _ in range(3):
        d.add_paragraph().paragraph_format.space_after = Pt(0)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    r = p.add_run(u'TECHNICAL SPECIFICATION  ·  COMMUNICATION PROTOCOL')
    set_run_font(r, CJK_HEAD, 9.5, bold=True, color=C_PRIMARY)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_before = Pt(26)
    p.paragraph_format.space_after = Pt(6)
    r = p.add_run(u'氡气检测工装')
    set_run_font(r, CJK_HEAD, 30, bold=True, color=C_HEAD)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(18)
    r = p.add_run(u'通讯协议详解')
    set_run_font(r, CJK_HEAD, 34, bold=True, color=C_HEAD)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(4)
    r = p.add_run(u'CH592F 工装  ·  BLE / USB / 串口三通道统一帧协议')
    set_run_font(r, CJK_HEAD, 12, color=C_GRAY)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(30)
    r = p.add_run(u'含氡气模组内部串口协议与上位机接入示例库说明')
    set_run_font(r, CJK_HEAD, 10.5, color=C_GRAY)

    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    para_bottom_border(p, '1A237E', 14)

    meta = [
        (u'文档编号', u'RN-PROTO-DETAIL-001'),
        (u'文档版本', u'V1.0'),
        (u'协议版本', u'V1.0（帧头 0xAA / AA CMD STATUS LEN DATA CHK）'),
        (u'适用固件', u'ch592_gateway  CH592F  ·  固件版本 0x01 0x00'),
        (u'配套示例', u'rn_lib.c / rn_lib.h / main_stm32.c  V1.0'),
        (u'发布日期', u'2026 年 11 月 20 日'),
        (u'密级', u'内部 · 客户联调可用'),
    ]
    t = d.add_table(rows=len(meta), cols=2)
    t.alignment = WD_TABLE_ALIGNMENT.CENTER
    t.autofit = False
    table_borders(t, 'FFFFFF', 0, only='none')
    for i, (k, v) in enumerate(meta):
        c0, c1 = t.cell(i, 0), t.cell(i, 1)
        c0.width = Cm(3.6)
        c1.width = Cm(9.4)
        p0 = c0.paragraphs[0]
        p0.alignment = WD_ALIGN_PARAGRAPH.RIGHT
        r = p0.add_run(k + u'：')
        set_run_font(r, CJK_HEAD, 9.5, bold=True, color=C_GRAY)
        p1 = c1.paragraphs[0]
        r = p1.add_run(v)
        set_run_font(r, CJK_BODY, 9.5, color=C_TEXT)

    # ---------- 目录 ----------
    d.add_paragraph().add_run().add_break(WD_BREAK.PAGE)
    p = d.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(14)
    r = p.add_run(u'目    录')
    set_run_font(r, CJK_HEAD, 18, bold=True, color=C_HEAD)

    p = d.add_paragraph()
    p.paragraph_format.space_after = Pt(6)
    add_field(p, r'TOC \o "1-2" \h \z \u',
              u'（目录域：请在 Word 中右键“更新域”生成目录）')

    # 打开文档时自动更新域
    settings = d.settings.element
    uf = OxmlElement('w:updateFields')
    uf.set(qn('w:val'), 'true')
    compat = settings.find(qn('w:compat'))
    if compat is not None:
        compat.addprevious(uf)          # updateFields 必须排在 compat 之前
    else:
        settings.append(uf)


# ---------------------------------------------------------------- 第 1 章
def ch1(doc):
    doc.h1(u'1  概述', page_break=False)

    doc.h2(u'1.1  文档目的')
    doc.p(u'本文档完整描述氡气检测工装（以下简称“工装”）对外的通讯协议，以及工装与内部氡气模组之间的串口协议。'
          u'目标是让上位机开发者、产品集成方在不阅读固件源码的前提下，能够独立完成链路建立、数据读取、'
          u'参数配置、历史记录导出与故障定位。')
    doc.p(u'协议的唯一权威实现位于固件的 `APP/include/proto.h` 与 `APP/proto.c`；本文档与该实现逐字段对齐，'
          u'所有示例帧的校验字节均按实际算法计算，可直接复制到串口助手发送验证。')

    doc.h2(u'1.2  系统组成')
    doc.p(u'工装以 CH592F（RISC-V，BLE 5.0 + 全速 USB）为主控，向下通过一路 UART 与氡气模组通讯，'
          u'向上提供三路物理通道与外部设备通讯，另带屏幕、按键、三轴加速度计与温湿度传感器。')
    doc.p(u'工装对外提供三路独立通道（BLE、USB CDC、UART1），对内通过 UART3 与氡气模组通讯；'
          u'另有 I2C 挂载 SC7A26 三轴加速度计与 WHT20 温湿度传感器，SPI 驱动 160×80 屏幕，'
          u'并带按键与蜂鸣提示。三路对外通道共用同一套帧格式，仅在物理层参数与分包行为上不同。')

    doc.h2(u'1.3  四路通讯的角色划分')
    doc.table(
        [u'通道', u'对端', u'协议', u'角色与要点'],
        [
            [u'BLE', u'手机 / PC / 蓝牙网关', u'本协议 V1.0',
             u'服务 0xFFF0，上位机写 0xFFF2、订阅 0xFFF1 的 notify；默认 MTU 23，单包 20 字节，**一帧常被拆成多包**'],
            [u'USB CDC', u'PC / 上位机主板', u'本协议 V1.0',
             u'Type-C 枚举为虚拟串口，波特率参数无意义；枚举完成后延时 1 s 主动发 0x81 就绪事件'],
            [u'UART1（调试口）', u'USB-TTL / 上位机 MCU', u'本协议 V1.0',
             u'PB12/PB13，9600-8N1；命令应答回本口，不发 0x81；0x96 D1 开时会收 0x83 震动事件；工程版可用 0x94 调试命令'],
            [u'UART3（模组口）', u'氡气模组', u'模组协议（见第 6 章）',
             u'PA4/PA5，9600-8N1；只跑模组帧，不解析上位机命令；固件每 1 s 发一次查询帧'],
        ],
        widths=[2.6, 3.4, 3.0, 6.9], size=8.5, align_center=(0, 2))

    doc.p(u'三条对外通道**共用同一套帧格式与命令集**，命令与应答内容完全一致，差异只在物理层参数与分包行为。'
          u'因此上位机可以只实现一套解析器，在三种连接方式之间自由切换。')

    doc.h2(u'1.4  协议设计要点')
    doc.bullets([
        u'**统一帧头 0xAA、上下行同构**：`AA | CMD | STATUS | LEN | DATA | CHK`，应答帧的命令码与下行一致，'
        u'靠 STATUS 区分结果，解析器不需要维护两套状态机。',
        u'**固定 5 字节参数区**：查询类命令下行 LEN 恒为 5（D0~D4），用不到的字节填 0。'
        u'好处是任何命令的下行帧都是 10 字节定长，便于上位机手写与脚本生成。',
        u'**应答回原口**：哪个通道收到的命令，应答只发回该通道，不会串到其他口；三个口各自有独立的解析状态机，'
        u'多口并发下发不会互相拼帧。',
        u'**错误静默丢弃**：帧头错、长度超限、校验错的帧不返回任何错误帧，只累加内部计数器。'
        u'上位机收不到应答时，应先自查自己的校验字节，再怀疑链路。',
        u'**事件与应答分离**：0x81（就绪）、0x82（导出完成）是设备主动发送的事件，不属于任何命令的应答，'
        u'可能在任何时刻插入接收流。',
        u'**流式导出**：历史记录用一条 0x90 命令推完全部，不采用“逐条查询”模式；固件按发送队列余量流控，不丢帧。',
    ])

    doc.h2(u'1.5  术语与约定')
    doc.table(
        [u'术语', u'含义'],
        [
            [u'下行帧', u'上位机 → 工装 的命令帧，STATUS 固定填 0x00'],
            [u'上行帧 / 应答帧', u'工装 → 上位机 的命令应答，STATUS 携带执行结果'],
            [u'事件帧', u'工装主动发送、无对应命令的帧（0x81、0x82）'],
            [u'D0 ~ D4', u'DATA 区的第 1~5 个字节（下标从 0 起）'],
            [u'4H / 24H', u'模组输出的两个滚动平均值窗口：最近 4 小时、最近 24 小时'],
            [u'dec', u'浓度原始整数的小数位数（0/1/2），实际浓度 = 整数 ÷ 10^dec'],
            [u'mg', u'毫重力加速度，1 g ≈ 1000 mg'],
            [u'校时', u'把上位机的 Unix 秒写入工装软件 RTC（0x8D）；掉电丢失'],
        ],
        widths=[3.6, 12.3], size=9)

    doc.note(u'本文中所有多字节数值除特别说明外均为**大端（高字节在前）**；'
             u'所有浓度为 Bq/m³ 或 Bq/m³×10，历史记录中的浓度单位固定为 0.1 Bq/m³。')

    doc.h2(u'1.6  版本与兼容性')
    doc.p(u'当前协议版本 V1.0，固件版本 0x01 0x00（由 0x81 事件的 E2/E3 返回）。相对早期版本的变更点：')
    doc.table(
        [u'变更项', u'V1.0 行为', u'对老上位机的影响'],
        [
            [u'0x86 应答', u'LEN=6，增加 D5 模组工作状态', u'按 LEN>=6 判断即可平滑升级；旧解析器忽略 D5'],
            [u'0x86 无数据', u'STATUS=FF 时 LEN=1，带回模组状态', u'旧解析器若假定 FF 必为 LEN=0，需放宽为“按 LEN 取数据”'],
            [u'0x8B', u'改为读/写蓝牙名字，原“读历史”语义删除', u'发旧 0x8B 读历史帧会收到 STATUS=02 不支持'],
            [u'0x90', u'统一历史导出，数据帧为 7 字节记录含状态', u'旧的逐条读取方式不再可用，必须实现 0x90 流式接收'],
            [u'0x83 震动事件', u'恢复为产品级主动上报（DATA 空通知，三口广播），由 0x96 D1 控制', u'老上位机不认识可忽略；二次开发用它接收震动事件'],
            [u'0x96 震动开关', u'新增：D0 控向模组发作废帧（默认开）、D1 控 0x83 事件（默认关）', u'不下发则维持上电默认，行为与旧版一致'],
            [u'0x94 D0=7', u'废弃（原 VDBG 自动上报 USB 开关），子命令号保留未用', u'不要再使用；震动上报改走 0x96'],
            [u'历史记录', u'每条 7 字节（原 6 字节，增加模组状态）', u'0x90 解析器按 7 字节步进'],
        ],
        widths=[2.9, 6.6, 6.4], size=8.5, align_center=(0,))


# ---------------------------------------------------------------- 第 2 章
def ch2(doc):
    doc.h1(u'2  物理层与承载层')

    doc.h2(u'2.1  对外三通道参数')
    doc.table(
        [u'项目', u'BLE', u'USB CDC', u'UART1（调试/对接口）'],
        [
            [u'物理接口', u'板载 2.4 GHz 天线', u'Type-C', u'PB12 (RXD1_) / PB13 (TXD1_)'],
            [u'速率', u'连接间隔 7.5~30 ms', u'全速 12 Mbps', u'9600 bps，8 数据位，无校验，1 停止位'],
            [u'流控', u'无（靠 ATT 流控）', u'无', u'无'],
            [u'单包有效载荷', u'MTU−3（默认 20 字节）', u'64 字节', u'逐字节'],
            [u'是否需要握手', u'连接 + 写 CCCD 订阅', u'打开串口即可', u'共地即可'],
            [u'主动事件 0x81', u'是（订阅后发）', u'是（枚举后 1 s）', u'**否**'],
            [u'0x83 震动事件', u'是（0x96 D1 开时）', u'是（同左）', u'是（同左，唯一进调试口的事件）'],
            [u'0x90 导出', u'支持', u'支持', u'支持'],
            [u'0x94 调试命令', u'支持', u'支持', u'支持（推荐）'],
        ],
        widths=[2.6, 4.2, 4.0, 5.1], size=8.5, align_center=(0,))

    doc.h2(u'2.2  调试串口接线与上电验证')
    doc.code(
        u'   上位机 USB-TTL              工装\n'
        u'     TX  ----------------->   PB12  (RXD1_)\n'
        u'     RX  <-----------------   PB13  (TXD1_)\n'
        u'     GND ------------------   GND          <- 必须共地')
    doc.p(u'上电后用串口助手（HEX 模式）发送 `AA 87 00 05 00 00 00 00 00 74`，'
          u'若收到形如 `AA 87 00 05 00 01 01 00 00 72` 的应答，说明通道正常。'
          u'调试串口**不会主动上报 0x81**，因此不能靠“等就绪帧”判断是否连通，应直接发查询命令。')
    doc.note(u'工装侧另有氡模组口 PA4/PA5（同为 9600），切勿接错。与上位机对接使用的是 PB12/PB13 通讯口。')

    doc.h2(u'2.3  USB CDC')
    doc.p(u'工装以 CDC-ACM 类设备枚举，主机侧表现为一个虚拟串口（Windows 下为 COMx）。'
          u'串口参数（波特率、校验位、停止位）仅用于满足驱动要求，**不参与实际速率控制**，'
          u'任意设置均可通讯。上位机需要等待系统分配 COM 口后再打开，建议在打开失败时重试 1~2 秒。')
    doc.p(u'枚举完成后固件延时 1 秒发送 0x81 就绪事件，留出主机打开串口的时间。'
          u'若上位机在设备插入前就已打开串口，仍可正常收发，只是可能错过这一帧就绪事件，'
          u'此时主动发 0x87 探测即可。')

    doc.h2(u'2.4  BLE 与分包（重要）')
    doc.p(u'BLE 侧使用自定义 GATT 服务，结构如下：')
    doc.table(
        [u'项目', u'UUID / 值', u'方向', u'说明'],
        [
            [u'服务', u'0xFFF0', u'—', u'主服务，包含下面两个特征值'],
            [u'TX 特征值', u'0xFFF1', u'工装 → 上位机', u'notify；上位机必须写 CCCD（0x0001）使能后才能收到数据'],
            [u'RX 特征值', u'0xFFF2', u'上位机 → 工装', u'write / write without response，单次最多 MTU−3 字节'],
            [u'默认 MTU', u'23', u'—', u'有效载荷 20 字节；协商后可到 247（固件按协商值分包）'],
            [u'广播名', u'D200-BLE（可改）', u'—', u'用 0x8B 写入新名字，长度 1~18 字节'],
        ],
        widths=[2.6, 3.4, 3.2, 6.7], size=8.5, align_center=(0, 1, 2))

    doc.p(u'**关键约束：一条协议帧可能被拆成 2~3 个 notify 包。** 最长的 0x90 数据帧为 43 字节，'
          u'在默认 MTU 下会分成 20 + 20 + 3 三包到达。上位机必须按字节流重组，'
          u'绝不能假设“一次 notify 就是一帧”。')
    doc.code(
        u'错误做法：每次 notify 回调都当作一个完整帧去解析   ← 必然失败\n'
        u'正确做法：把 notify 数据追加进接收缓冲，按下面的规则切帧\n'
        u'          1) 在缓冲里找 0xAA\n'
        u'          2) 读到第 4 字节（LEN）\n'
        u'          3) 0x90 数据帧：总长 = 8 + LEN；其余帧：总长 = 5 + LEN\n'
        u'          4) 缓冲长度够了才取走这一帧，剩余字节留在缓冲里\n'
        u'          5) 校验通过才交付业务层，不通过则丢弃并重新找 0xAA')
    doc.p(u'反向（上位机 → 工装）同理：若一条命令帧长 10 字节，一次 write 即可；'
          u'但若上位机自行拼接了多条命令下发，固件能正确按帧边界拆分（固件按字节流解析，支持粘包）。')

    doc.h2(u'2.5  内部模组串口')
    doc.p(u'UART3（PA4 = RX / PA5 = TX，9600-8N1）专用于氡气模组，运行的是**模组厂商的 FF 帧协议**，'
          u'与上位机协议完全独立。该口的字节只做两件事：送模组解析器提取浓度、可选地原始透传到 USB（工程调试）。'
          u'它不解析、也不会响应 0x86~0x96 等上位机命令。模组协议详见第 6 章。')

    doc.h2(u'2.6  各通道能力差异')
    doc.table(
        [u'能力', u'BLE', u'USB', u'UART1', u'说明'],
        [
            [u'0x81 就绪事件', u'✓', u'✓', u'✗', u'调试口不发就绪事件'],
            [u'0x83 震动事件', u'✓', u'✓', u'✓', u'0x96 D1 开时三口广播，是唯一进调试口的事件'],
            [u'0x82 导出完成', u'✓', u'✓', u'✓', u'只发回发起导出的那个口'],
            [u'0x86~0x8F 查询/配置', u'✓', u'✓', u'✓', u'应答回原口'],
            [u'0x90 历史导出', u'✓', u'✓', u'✓', u'分包行为随通道不同'],
            [u'0x92~0x93 传感器', u'✓', u'✓', u'✓', u'—'],
            [u'0x94 调试文本', u'✓', u'✓', u'✓', u'应答为纯文本，非帧'],
            [u'0x95 蓝牙开关', u'✓', u'✓', u'✓', u'关闭时会断开 BLE 连接'],
            [u'0x96 震动开关', u'✓', u'✓', u'✓', u'双字节开关，应答回显两字节'],
        ],
        widths=[4.2, 1.8, 1.8, 1.8, 6.3], size=8.5, align_center=(1, 2, 3))


# ---------------------------------------------------------------- 第 3 章
def ch3(doc):
    doc.h1(u'3  帧格式')

    doc.h2(u'3.1  统一帧结构')
    doc.p(u'上下行使用同一种帧结构，共 6 段，长度可变（由 LEN 决定）：')
    doc.code(frame_bar(['0xAA', 'CMD', 'STATUS', 'LEN', 'DATA (0..32B)', 'CHK'],
                       [6, 5, 8, 5, 14, 5],
                       ['1B', '1B', '1B', '1B', 'LEN', '1B']))
    doc.caption(u'图 3-1  帧结构')

    doc.table(
        [u'字段', u'偏移', u'长度', u'说明'],
        [
            [u'帧头', u'0', u'1', u'固定 0xAA。解析器只在遇到 0xAA 时启动收帧'],
            [u'CMD', u'1', u'1', u'命令码（0x81~0x96），应答帧与命令帧同码'],
            [u'STATUS', u'2', u'1', u'下行固定 0x00（固件忽略其值但参与校验）；上行见表 3-2'],
            [u'LEN', u'3', u'1', u'DATA 区字节数，0~32；大于 32 视为格式错，整帧丢弃'],
            [u'DATA', u'4', u'LEN', u'命令参数或应答数据；无数据时该段不存在'],
            [u'CHK', u'4+LEN', u'1', u'校验字节，算法见表下说明'],
        ],
        widths=[2.0, 1.6, 1.4, 10.9], size=9, align_center=(0, 1, 2))

    doc.p(u'帧总长 = 5 + LEN。常规命令下行 LEN = 5，故帧长恒为 10 字节。')

    doc.h2(u'3.2  校验算法')
    doc.p(u'校验覆盖**帧头之后、CHK 之前**的全部字节，即 CMD、STATUS、LEN 与整个 DATA 区，'
          u'**不包含帧头 0xAA**：')
    doc.code(
        u'CHK = (uint8_t)( ~(CMD + STATUS + LEN + D0 + D1 + … ) + 1 )\n'
        u'    = (0x100 - (CMD..DATA 之和)) & 0xFF\n\n'
        u'等价判据（推荐接收侧使用，无需取反）：\n'
        u'    (CMD + STATUS + LEN + DATA… + CHK) & 0xFF == 0')
    doc.p(u'手算示例（0x87 查询帧）：`87 + 00 + 05 + 00×5 = 0x8C`，`0x100 − 0x8C = 0x74`，'
          u'完整帧为 `AA 87 00 05 00 00 00 00 00 74`。')
    doc.p(u'参考实现（与固件 `proto.c` 的 `chk_range()` 等价）：')
    doc.code(
        u'uint8_t chk_range(const uint8_t *f, uint16_t total)   /* total = 帧总长 */\n'
        u'{\n'
        u'    uint8_t  sum = 0;\n'
        u'    uint16_t i;\n'
        u'    for (i = 1; i < total - 1; i++)      /* 从 CMD 到 DATA 末字节 */\n'
        u'        sum = (uint8_t)(sum + f[i]);\n'
        u'    return (uint8_t)((uint8_t)(~sum) + 1u);\n'
        u'}')
    doc.note(u'校验错时固件**静默丢弃**，不回任何错误帧。如果手算的 CHK 与示例不一致，'
             u'绝大多数情况是漏算了 STATUS 字节或把帧头 0xAA 也算进去了。')

    doc.h2(u'3.3  STATUS 语义')
    doc.table(
        [u'值', u'含义', u'典型场景'],
        [
            [u'0x00', u'成功，数据有效', u'查询到有效浓度、参数写入成功'],
            [u'0x01', u'参数非法 / 条件不满足', u'0x89 阈值超限、0x8D 时间早于 2001 年、0x8F 未校时或无浓度'],
            [u'0x02', u'命令不支持', u'未知命令码；0x8B 收到含不可打印字符的帧'],
            [u'0xFF', u'暂无有效数据', u'未校时读时间、传感器无效、历史为空；一般 LEN=0'],
        ],
        widths=[1.8, 5.4, 8.7], size=9, align_center=(0,))
    doc.p(u'**0x86 是本规则唯一的例外**：当 4H 与 24H 两路平均都无效时，仍然返回 `STATUS=FF + LEN=1`，'
          u'这 1 字节是模组工作状态。原因是模组故障时浓度往往恰好无效，'
          u'若只回空帧，上位机就无法区分“模组故障”和“还没采集到数据”。')

    doc.h2(u'3.4  下行帧约定')
    doc.bullets([
        u'STATUS 一律填 `0x00`（固件忽略其值，但参与校验计算，不能省或填别的值）。',
        u'查询类命令 LEN 一律填 `5`，D0~D4 用不到的填 `0x00`。',
        u'0x8B 读名字、0x95 切换蓝牙是**唯一允许 LEN=0 的下行帧**。',
        u'0x8B 写名字、0x95 指定开关时，LEN 等于实际数据长度（1~18 / 1）。',
    ])

    doc.h2(u'3.5  异常帧处理')
    doc.table(
        [u'异常类型', u'固件行为', u'上位机应对'],
        [
            [u'帧头错误（首字节非 0xAA）', u'不进入收帧状态机，静默跳过', u'检查发送缓冲与串口线路'],
            [u'LEN > 32', u'整帧丢弃，坏帧计数 +1', u'检查是否误发长数据（0x8B 名字上限 18）'],
            [u'CHK 校验错', u'整帧丢弃，坏帧计数 +1', u'核对 STATUS 是否参与计算'],
            [u'半帧（对端中途断电/断链）', u'状态机保持等待，后续字节到达后可能错位', u'发送侧加帧间超时，超时后清空接收缓冲重新找 0xAA'],
            [u'未知命令码', u'回 `AA CMD 02 00 CHK`', u'按 STATUS=02 判定'],
        ],
        widths=[4.0, 6.0, 5.9], size=8.5)

    doc.h2(u'3.6  帧长速查')
    doc.table(
        [u'帧类型', u'LEN', u'帧总长', u'说明'],
        [
            [u'下行查询帧', u'5', u'10', u'0x86~0x93 通用'],
            [u'0x86 有效应答', u'6', u'11', u'dec + 4H + 24H + 状态'],
            [u'0x86 无数据应答', u'1', u'6', u'仅模组状态'],
            [u'0x81 就绪事件', u'5', u'10', u'—'],
            [u'0x82 完成事件', u'4', u'9', u'已发 + 总数'],
            [u'0x90 数据帧', u'7×N（N=1~5）', u'8+7N（15~43）', u'不走 STATUS/LEN 骨架，见 4.11'],
            [u'0x94 文本应答', u'—', u'变长', u'非帧结构，读到 \\n 为止'],
        ],
        widths=[3.8, 3.4, 3.6, 5.1], size=8.5, align_center=(1, 2))


# ---------------------------------------------------------------- 第 4 章
def ch4(doc):
    doc.h1(u'4  命令详解（上位机 → 工装）')
    doc.p(u'本章逐条给出命令的下行帧、应答帧与字段含义。除特别说明外，下行帧均为 10 字节定长。'
          u'所有示例帧的校验字节均按 3.2 节算法实算，可直接复制发送。')

    # ---------------- 0x86
    doc.h2(u'4.1  0x86  读氡气数据')
    doc.p(u'读取当前 4 小时与 24 小时滚动平均浓度，同时带回模组工作状态。这是上位机最常用的命令。')
    doc.code(u'下行：AA 86 00 05 00 00 00 00 00 75        （D0~D4 忽略，填 0）')
    doc.p(u'应答有两种形态，取决于是否至少有一路平均有效：')
    doc.code(
        u'任一路有效：AA 86 00 06 │ dec │ 4H_H 4H_L │ 24H_H 24H_L │ 模组状态 │ CHK\n'
        u'两路都无效：AA 86 FF 01 │ 模组状态 │ CHK')
    doc.table(
        [u'字节', u'字段', u'说明'],
        [
            [u'D0', u'dec', u'小数位数 0/1/2，跟随模组配置；实际浓度 = 整数 ÷ 10^dec'],
            [u'D1 D2', u'4H 平均', u'原始整数，大端；单路无效时填 `FF FF`'],
            [u'D3 D4', u'24H 平均', u'原始整数，大端；单路无效时填 `FF FF`'],
            [u'D5', u'模组状态', u'0 正常 / 1 电源干扰大 / 2 检测电路故障 / 3 诊断中 / FF 上电后未收到过模组应答'],
        ],
        widths=[2.0, 3.0, 10.9], size=8.5, align_center=(0,))

    doc.p(u'示例（dec=1，4H=1234→123.4，24H=1285→128.5，模组正常）：')
    doc.code(
        u'→ AA 86 00 06 01 04 D2 05 05 00 93\n'
        u'→ AA 86 FF 01 02 78            （两路无效且模组报“检测电路故障”）')
    doc.note(u'**单路有效**是正常现象：模组刚上电时 24H 窗口尚未填满，会只给 4H 数据。'
             u'上位机应分别判断 D1D2 与 D3D4 是否等于 `FF FF`，不要用一个“有效位”概括两路。'
             u'旧版固件应答 LEN=5（无 D5），按 `LEN >= 6` 判断即可兼容。')

    # ---------------- 0x87
    doc.h2(u'4.2  0x87  读工装状态')
    doc.p(u'读取显示单位、连接状态与告警等级。适合在巡检间隙低频调用，也用于链路探测。')
    doc.code(
        u'下行：AA 87 00 05 00 00 00 00 00 74\n'
        u'应答：AA 87 00 05 │ unit │ ble │ usb │ alarm │ rsv │ CHK')
    doc.table(
        [u'字节', u'字段', u'取值'],
        [
            [u'D0', u'unit', u'0 = Bq/m³；1 = pCi/L（仅影响工装屏幕显示，0x86 返回的始终是 Bq/m³）'],
            [u'D1', u'ble', u'0 = 未连接；1 = 已连接'],
            [u'D2', u'usb', u'0 = 未连接；1 = 已连接'],
            [u'D3', u'alarm', u'0 = 正常；1 = ≥ 预警阈值；2 = ≥ 报警阈值'],
            [u'D4', u'rsv', u'保留，恒为 0'],
        ],
        widths=[2.0, 2.4, 11.5], size=8.5, align_center=(0,))
    doc.p(u'告警等级优先按 4H 平均判定；若 4H 无效则退回瞬时值。'
          u'阈值由 0x89 写入、0x8A 读取，默认 150 / 400 Bq/m³。')
    doc.code(u'示例：AA 87 00 05 00 01 01 00 00 72   （Bq/m³、BLE 与 USB 均已连、无告警）')

    # ---------------- 0x88
    doc.h2(u'4.3  0x88  写显示单位')
    doc.code(
        u'下行：AA 88 00 05 | D0 | 00 00 00 00 | CHK        D0: 0 = Bq/m³, 1 = pCi/L\n'
        u'应答：AA 88 | ST | 01 | unit | CHK\n'
        u'      ST = 00 成功 / 01 参数非法；unit 为生效后的单位')
    doc.p(u'该命令只改变工装屏幕的显示单位与量程：Bq/m³ 显示 0~20000 整数；'
          u'pCi/L 显示 0~540.5（1 位小数，按 1 pCi/L = 37 Bq/m³ 换算）。'
          u'**上位机从 0x86 拿到的数值始终是 Bq/m³，不受本命令影响。**')
    doc.code(u'示例：AA 88 00 05 01 00 00 00 00 72  →  AA 88 00 01 01 76')

    # ---------------- 0x89
    doc.h2(u'4.4  0x89  写阈值')
    doc.p(u'写入预警与报警阈值（单位 Bq/m³，整数），掉电保存。')
    doc.code(
        u'下行：AA 89 00 05 │ wH wL │ aH aL │ 00 │ CHK    w=预警, a=报警，均为大端 uint16\n'
        u'应答：AA 89 │ ST │ 04 │ wH wL aH aL │ CHK        回显实际生效值（非请求值）')
    doc.bullets([
        u'取值范围 1~60000；超过 60000 回 `STATUS=01`，参数不生效。',
        u'固件内部强制约束 **warn ≤ alarm**：若请求值违反该关系，报警阈值会被抬到预警值。',
        u'存储位置：Data-Flash `0x73000` 页（magic “THW1” + warn + alarm + chk），**掉电保存**；'
        u'上电自动恢复，无有效记录时回落默认 150 / 400。',
        u'应答回显的是**生效值**，上位机应以应答为准更新本地状态，而不是假定写入值即生效值。',
    ])
    doc.code(u'示例：AA 89 00 05 00 96 01 90 00 4B  →  AA 89 00 04 00 96 01 90 4C   （150 / 400）')
    doc.note(u'协议要求 LEN = 5。请勿下发 LEN < 4 的短帧——当前固件只校验数值上限，'
             u'不校验长度，短帧会被当作“全 0 参数”执行（详见 10.3 节问题 P2）。')

    # ---------------- 0x8A
    doc.h2(u'4.5  0x8A  读阈值')
    doc.code(
        u'下行：AA 8A 00 05 00 00 00 00 00 71\n'
        u'应答：AA 8A 00 04 │ wH wL │ aH aL │ CHK')
    doc.code(u'示例：AA 8A 00 04 00 96 01 90 4B   （预警 150、报警 400）')

    # ---------------- 0x8B
    doc.h2(u'4.6  0x8B  读 / 写蓝牙名字')
    doc.p(u'读写共用一条命令，靠 LEN 区分：**LEN = 0 读，LEN = 1~18 写**。名字即 ASCII 字节本身，'
          u'一个字符一字节，LEN 就是字符数。')
    doc.table(
        [u'操作', u'下行帧', u'应答'],
        [
            [u'读名字', u'`AA 8B 00 00 75`', u'`AA 8B 00 08 44 32 30 30 2D 42 4C 45 97`（默认名 D200-BLE）'],
            [u'写名字（成功）', u'`AA 8B 00 07 52 44 2D 32 30 30 41 D8`（RD-200A）',
             u'`STATUS=00`，同帧回显新名字'],
            [u'写名字（参数非法）', u'超长 / 空 / 含不可打印字符', u'`STATUS=01`，回显当前名字'],
            [u'非名字帧', u'含 <0x20 或 >0x7E 的字节', u'`AA 8B 02 00 73`，**不执行改名**'],
        ],
        widths=[3.0, 6.4, 6.5], size=8.5)
    doc.p(u'约束：1~18 字节，全部为可打印 ASCII（0x20~0x7E）。18 字节上限来自 BLE scan response 的 31 字节预算：'
          u'名字 AD 占 2+N，另需预留连接间隔 6 B、TxPower 3 B、Flags 3 B。')
    doc.p(u'存储位置 `0x72000` 页（magic “BNM1” + len + name + chk），掉电保存，无有效记录回落 `D200-BLE`。'
          u'写入成功后广播数据自动重组；**若当前有 BLE 连接，固件会在应答发出约 0.5 s 后主动断连并重开广播**，'
          u'上位机收到成功应答后应预期一次断连，重新扫描即可看到新名字。USB 产品字符串与 MAC 不随改名变化。')

    # ---------------- 0x8C
    doc.h2(u'4.7  0x8C  清空历史')
    doc.code(u'下行：AA 8C 00 05 00 00 00 00 00 6F   →   应答：AA 8C 00 00 74')
    doc.p(u'擦除整个历史区（Data-Flash `0x70000~0x71FFF`，两个 bank 一起）并清空 RAM 环形缓冲。'
          u'**会同时中止正在进行的 0x90 导出**（不再补发 0x82 完成事件）。')
    doc.note(u'换场地、重新标定、出厂前恢复初始状态时使用。该操作不可撤销，'
             u'执行一次约需数毫秒，期间设备不响应其他命令。')

    # ---------------- 0x8D
    doc.h2(u'4.8  0x8D  校时')
    doc.code(
        u'下行：AA 8D 00 05 │ t3 t2 t1 t0 │ 00 │ CHK      D0..D3 = Unix 秒，大端\n'
        u'应答：AA 8D │ ST │ 04 │ t3 t2 t1 t0 │ CHK')
    doc.p(u'工装使用软件 RTC，**断电即丢失时间**。上电后必须由上位机校时，否则：'
          u'历史记录不采样、0x8E 回 `STATUS=FF`、0x8F 回 `STATUS=01`。')
    doc.bullets([
        u'时间戳小于 1000000000（2001-09-09）视为非法，回 `STATUS=01`；',
        u'建议连接建立后立即校时，并在长连接中每 24 小时重校一次以消除软件 RTC 累积漂移；',
        u'校时后建议发一次 0x8E 回读验证，误差应 ≤ 2 s。',
    ])
    doc.code(u'示例：AA 8D 00 05 6A E4 32 60 00 8E  →  AA 8D 00 04 6A E4 32 60 8F')

    # ---------------- 0x8E
    doc.h2(u'4.9  0x8E  读时间')
    doc.code(
        u'下行：AA 8E 00 05 00 00 00 00 00 6D\n'
        u'已校时：AA 8E 00 04 │ t3 t2 t1 t0 │ CHK\n'
        u'未校时：AA 8E FF 00 73')

    # ---------------- 0x8F
    doc.h2(u'4.10  0x8F  立即采样一条（调试）')
    doc.p(u'跳过“整点 + 间隔 1 小时”的等待，立刻用当前时间与当前 4H 平均写一条历史记录。'
          u'用于产线验证存储链路，正常产品流程不需要。')
    doc.code(
        u'下行：AA 8F 00 05 00 00 00 00 00 6C\n'
        u'应答：AA 8F │ ST │ 02 │ 总条数H 总条数L │ CHK\n'
        u'      ST=00 已写入；ST=01 条件不满足（未校时 / 4H 无有效数据）')
    doc.code(u'示例：AA 8F 00 02 00 49 26   （已写入，当前共 73 条）')

    # ---------------- 0x90
    doc.h2(u'4.11  0x90  导出全部历史')
    doc.p(u'历史记录的唯一导出指令：一条命令把本地全部记录从最旧到最新连续推完，'
          u'不需要逐条请求，也不需要页码与偏移量。')
    doc.code(u'下行：AA 90 00 05 00 00 00 00 00 6B       （D0~D4 保留位，忽略；兼容旧版 LEN=0 空帧）')

    doc.h3(u'4.11.1  应答方式')
    doc.table(
        [u'场景', u'应答'],
        [
            [u'没有任何记录', u'`AA 90 FF 00 71`（STATUS=FF），不启动导出会话'],
            [u'有记录', u'**不回确认帧**，收到命令后的第一帧就是包序 01 的数据帧'],
            [u'全部推完', u'发 0x82 导出完成事件（见 5.2）'],
        ],
        widths=[4.2, 11.7], size=9)

    doc.h3(u'4.11.2  数据帧格式')
    doc.p(u'0x90 数据帧**不使用 STATUS/LEN 通用骨架**，第 2 字节是包序而不是 STATUS，必须单独分支解析。')
    doc.code(frame_bar(['0xAA', '0x90', 'PKG', 'TOTAL', 'CNT', 'LEN', 'REC 0..N-1', 'CHK'],
                       [6, 6, 6, 7, 5, 5, 14, 5],
                       ['1B', '1B', '1B', '2B', '1B', '1B', '7*CNT', '1B']))
    doc.table(
        [u'字段', u'宽度', u'说明'],
        [
            [u'包序', u'1 B', u'从 01 开始每包 +1，供上位机查漏包'],
            [u'总条数', u'2 B 大端', u'本次导出的记录总数，与 0x82 事件中的总数一致'],
            [u'本包条数', u'1 B', u'1~5，每包最多 5 条'],
            [u'LEN', u'1 B', u'记录区字节数 = 7 × 本包条数'],
            [u'记录', u'7 B/条', u'`时间戳 4 B 大端` + `浓度×10 2 B 大端` + `模组状态 1 B`'],
            [u'CHK', u'1 B', u'算法同 3.2，覆盖帧头之后、CHK 之前全部字节'],
        ],
        widths=[2.4, 2.8, 10.7], size=8.5, align_center=(0, 1))
    doc.p(u'单条记录的字段语义：')
    doc.table(
        [u'记录内偏移', u'字段', u'说明'],
        [
            [u'0~3', u'时间戳', u'Unix 秒，大端；采样时刻'],
            [u'4~5', u'浓度', u'单位 0.1 Bq/m³（即实际值 ×10）；无效为 `FF FF`'],
            [u'6', u'模组状态', u'采样瞬间的模组工作状态快照：0/1/2/3，FF = 未知（含旧版记录）'],
        ],
        widths=[2.8, 2.6, 10.5], size=8.5, align_center=(0,))

    doc.h3(u'4.11.3  交互时序')
    doc.code(
        u'  上位机                              工装\n'
        u'    |                                  |\n'
        u'    |-- AA 90 00 05 00*5 6B ---------->|   统计条数 N，启动导出会话\n'
        u'    |<-- AA 90 01 00 03 02 0E ... -----|   第 1 包：pkg=01，2 条\n'
        u'    |<-- AA 90 02 00 03 01 07 ... -----|   第 2 包：pkg=02，1 条\n'
        u'    |<-- AA 82 00 04 00 03 00 03 -----|   完成事件：已发 3 / 共 3\n'
        u'    |                                  |')
    doc.caption(u'图 4-1  0x90 导出时序（3 条记录）')

    doc.h3(u'4.11.4  流控与中止')
    doc.bullets([
        u'固件按发送队列空余量逐块投递，**队列满时自动等待，不会丢帧**；但上位机必须持续取走数据，'
        u'否则导出会停在半路。',
        u'中止条件：链路断开 / 收到 0x8C / 收到新的 0x90。中止时静默结束，**不补发 0x82**。',
        u'导出期间插入其他命令不会中止会话，但那条命令的应答会插进数据流中间，'
        u'上位机解析器必须能容忍非 0x90 帧。建议导出期间不要插入其他命令。',
        u'BLE 通道上每包会被拆成 2~3 个 notify，务必按字节流重组（见 2.4）。',
    ])

    doc.h3(u'4.11.5  完整示例')
    doc.code(
        u'第 1 包（2 条，pkg=01）：\n'
        u'AA 90 01 00 03 02 0E 6A E4 32 60 04 D2 00 6A E4 36 48 04 D2 01 03\n'
        u'   ├ pkg=01  ├ 总数=3  ├ 2 条, LEN=14\n'
        u'   └ 记录1: ts=0x6AE43260 val=1234 st=00  记录2: ts=0x6AE43648 val=1234 st=01\n\n'
        u'第 2 包（1 条，pkg=02）：\n'
        u'AA 90 02 00 03 01 07 6A E4 3A 30 05 05 02 9F\n'
        u'   └ 记录3: ts=0x6AE43A30 val=1285 st=02\n\n'
        u'完成：AA 82 00 04 00 03 00 03 74')
    doc.note(u'示例时间戳 0x6AE43260 = 2026-10-30 14:00:00 (UTC+8)，浓度 1234 即 123.4 Bq/m³。'
             u'上位机应把“已发条数 == 总条数”作为导出成功的判据；不等时按包序定位漏包并重发 0x90。')

    # ---------------- 0x91
    doc.h2(u'4.12  0x91  已移除（原三轴传感器平放校准）')
    doc.p(u'本命令已从固件移除。下发任意 0x91 帧，固件按"命令不支持"应答：'
          u'`AA 91 02 00 CHK`（示例 `AA 91 00 05 00 00 00 00 00 6A` → `AA 91 02 00 6D`）。'
          u'三轴校准的底层逻辑（sc7a26 驱动、CAL 进度显示、Data-Flash 偏移）仍保留，'
          u'但不再通过上位机命令触发；读姿态请用 0x92。')

    # ---------------- 0x92
    doc.h2(u'4.13  0x92  读三轴姿态')
    doc.code(
        u'下行：AA 92 00 05 00 00 00 00 00 69\n'
        u'有效：AA 92 00 06 │ XH XL │ YH YL │ ZH ZL │ CHK      int16 大端，单位 mg\n'
        u'无效：AA 92 FF 00 6F')
    doc.p(u'数据来自后台 20 Hz（每 50 ms）采样缓存，实时性 ≤ 50 ms，可连续高频查询做波形观察。'
          u'传感器量程 ±2 g，灵敏度 0.061 mg/digit；水平静止时约 X≈0、Y≈0、Z≈+1000。')
    doc.code(u'示例：AA 92 00 06 00 0C FF FD 03 E7 76   （X=12, Y=−3, Z=999 mg）')

    # ---------------- 0x93
    doc.h2(u'4.14  0x93  读温湿度')
    doc.code(
        u'下行：AA 93 00 05 00 00 00 00 00 68\n'
        u'有效：AA 93 00 04 │ TH TL │ HH HL │ CHK          int16 大端，均为 ×10\n'
        u'无效：AA 93 FF 00 6E')
    doc.p(u'温度为 °C×10（23.4 °C → 234，−5.2 °C → −52），湿度为 %RH×10（45.6 % → 456）。'
          u'数据由界面层约 2 秒更新一次（测量与读取分在两个 500 ms 周期，全程非阻塞）。')
    doc.code(u'示例：AA 93 00 04 00 EA 01 C8 B6   （23.4 °C / 45.6 %RH）')

    # ---------------- 0x95
    doc.h2(u'4.15  0x95  蓝牙总开关')
    doc.p(u'控制蓝牙总开关，与长按按键等效。关闭后停止广播并断开当前连接，手机扫不到；'
          u'USB 与调试串口不受影响。')
    doc.table(
        [u'下行 DATA', u'含义', u'应答'],
        [
            [u'D0 = 00', u'关蓝牙', u'`AA 95 00 01 00 6A`（S=00 关）'],
            [u'D0 = 01', u'开蓝牙', u'`AA 95 00 01 01 69`（S=01 开）'],
            [u'LEN = 0（空帧）', u'切换（开→关 / 关→开）', u'执行后的状态'],
            [u'D0 非 0/1', u'参数非法', u'`AA 95 01 00 6A`，蓝牙状态不变'],
            [u'常规 5 字节占位（D0=00…）', u'等效“关”', u'同上'],
        ],
        widths=[4.4, 5.6, 5.9], size=8.5)
    doc.p(u'应答中的 S 是**执行后的状态**，不是请求值。幂等：请求状态与当前一致时只应答不动作。'
          u'关闭且存在 BLE 连接时，固件会先把应答通知发出去（约 0.5 s 内），再断开并停广播，'
          u'因此不会出现“命令发出去但没收到应答”的情况。')

    # ---------------- 0x96
    doc.h2(u'4.16  0x96  震动上报开关（双字节双开关）')
    doc.p(u'震动发生时有两条独立上报路径，本命令用 D0 / D1 分别控制，**两路互不干扰**，'
          u'RAM 易失、不写 Flash、上电恢复默认（D0=1 / D1=0）。')
    doc.table(
        [u'字节', u'控制方向', u'值', u'上电默认'],
        [
            [u'D0', u'向氡模组发作废帧 `FF 01 B1 00x5`', u'1=允许 / 0=禁止', u'1（开）'],
            [u'D1', u'向工装三口发 0x83 震动事件', u'1=允许 / 0=禁止', u'0（关）'],
        ],
        widths=[1.6, 7.3, 3.4, 3.6], size=8.5, align_center=(0,))
    doc.code(
        u'下行：AA 96 00 02 D0 D1 CHK      5 字节占位 AA 96 00 05 D0 D1 00 00 00 CHK 同样合法\n'
        u'应答：AA 96 00 02 d0 d1 CHK      回显执行后两字节状态\n'
        u'非法：AA 96 01 00 CHK            STATUS=01，两字节状态均不变\n\n'
        u'01 00 → AA 96 00 02 01 00 67   只发模组（上电默认）\n'
        u'00 01 → AA 96 00 02 00 01 67   只发工装 0x83 事件\n'
        u'01 01 → AA 96 00 02 01 01 66   两路都发\n'
        u'00 00 → AA 96 00 02 00 00 68   都不发，仅内部记账')
    doc.note(u'两路关掉时震动**仍检测并记账**（0x94 D0=6 可查），只是不外报；'
             u'事件触发节奏与向模组发作废帧一致，由 `radon_vib_poll()` 结算出的震动窗口决定。'
             u'二次开发典型配置：`AA 96 00 02 00 01 67`（关 D0、开 D1），只把事件透传给用户 MCU。')

    # ---------------- 未知命令
    doc.h2(u'4.17  未知命令')
    doc.p(u'收到未定义的命令码时，固件返回 `AA CMD 02 00 CHK`（STATUS=02 命令不支持）。'
          u'注意 0x8B 的特殊情形：DATA 区含不可打印字节时，即使命令码本身存在，也按“不支持”应答，'
          u'用于兼容旧版“0x8B 读历史”的全 0 数据区，避免误触发改名。')


# ---------------------------------------------------------------- 第 5 章
def ch5(doc):
    doc.h1(u'5  事件上报（工装 → 上位机）')
    doc.p(u'事件是设备主动发送的帧，不属于任何命令的应答，可能在任何时刻插入接收流。'
          u'上位机的解析状态机必须把它们当作“带外帧”处理：解析出来后置标志，不影响正在等待的命令应答。')

    doc.h2(u'5.1  0x81  设备就绪事件')
    doc.table(
        [u'字节', u'字段', u'说明'],
        [
            [u'0~3', u'AA 81 00 05', u'帧头 / 命令 / 状态 / 长度'],
            [u'E0', u'事件码', u'固定 0x01 = 设备就绪'],
            [u'E1', u'触发口', u'0x01 = BLE（订阅 notify 后发）；0x02 = USB（枚举后延时 1 s 发）'],
            [u'E2 E3', u'固件版本', u'高字节 / 低字节，例 01 00 = V1.0'],
            [u'E4', u'时间有效标志', u'0 = 未校时（需先发 0x8D）；1 = 已校时'],
        ],
        widths=[2.0, 3.0, 10.9], size=8.5, align_center=(0,))
    doc.code(u'示例：AA 81 00 05 01 02 01 00 01 75   （USB 触发、固件 V1.0、已校时）')
    doc.p(u'发送时机：BLE 在手机写 CCCD 使能 notify 后发；USB 在枚举完成后延时 1 秒发（等上位机打开串口）。'
          u'连接期间不重复发送，掉线重连会再发一次。**调试串口不发本事件**。')
    doc.p(u'上位机建议流程：解析版本 → 若 E4=0 则发 0x8D 校时 → 进入巡检。'
          u'不认识 0x81 的老上位机直接忽略即可，不影响其他功能。')

    doc.h2(u'5.2  0x82  导出完成事件')
    doc.code(
        u'AA 82 00 04 │ 已发条数H 已发条数L │ 总条数H 总条数L │ CHK\n'
        u'示例：AA 82 00 04 00 48 00 48 EA      （已发 72 / 共 72）')
    doc.p(u'仅在 0x90 导出全部推完后发送。上位机据此结束会话：如果“已发 == 总数”，'
          u'说明记录完整；不相等说明中途有帧丢失（BLE 分包重组错误或链路中断），应重新发起 0x90。')
    doc.note(u'导出被中止（断链 / 0x8C / 新的 0x90）时**不会**补发 0x82。'
             u'因此上位机应以自身超时（建议 3 s 无数据）作为中止判据，不要无限等待。')

    doc.h2(u'5.3  0x83  震动事件')
    doc.code(
        u'AA 83 00 00 CHK\n'
        u'示例：AA 83 00 00 7D      （DATA 为空，仅表示发生了一次震动）')
    doc.p(u'恢复 V2.1 之前的 0x83 语义，作为产品级主动上报。**与 0x81/0x82 不同，本事件三口都发**'
          u'（USB / BLE / 调试串口）。触发时机与向模组发作废帧一致：`radon_vib_poll()` 每结算出一个'
          u'震动窗口发一帧；是否发出由 0x96 D1 控制（上电默认关）。')
    doc.note(u'本事件 DATA 为空，不携带轴掩码 / 拍数 / 累计帧数；需要时用 0x94 D0=6 查询最近窗口记账。'
             u'老上位机不认识 0x83 直接忽略即可，不影响其他功能。')

    doc.h2(u'5.4  多口路由规则')
    doc.table(
        [u'规则', u'说明'],
        [
            [u'应答回原口', u'USB 查走 USB 回，BLE 查走 BLE 回，调试口查走调试口回'],
            [u'解析状态机独立', u'每个口一份，三个口同时下发命令不会互相拼帧'],
            [u'0x81 只发 USB / BLE', u'调试口不发就绪事件'],
            [u'0x83 三口都发', u'由 0x96 D1 控制，是唯一会主动进调试口的事件'],
            [u'0x90 数据只回发起口', u'在 BLE 发起导出，数据只走 BLE 队列'],
            [u'事件可能插在应答之间', u'上位机按帧边界解析，不要按“一问一答”顺序硬编码'],
        ],
        widths=[4.6, 11.3], size=8.5)


# ---------------------------------------------------------------- 第 6 章
def ch6(doc):
    doc.h1(u'6  内部模组串口协议（UART3）')
    doc.p(u'工装通过 UART3（PA4 = RX / PA5 = TX，9600-8N1）与氡气模组通讯，运行模组厂商定义的 FF 帧协议。'
          u'该协议与上位机协议完全独立：帧头不同（0xFF）、长度固定 9 字节、校验覆盖范围不同。'
          u'本章内容供理解数据来源与排查“屏幕无数据”类问题使用，上位机通常不需要实现。')

    doc.h2(u'6.1  两种入帧（模组 → 工装）')
    doc.table(
        [u'帧型', u'字节布局', u'触发'],
        [
            [u'主动上传帧', u'`FF 3B 18 │ dec │ c1H c1L │ c2H c2L │ CHK`',
             u'模组默认行为：上电 20 s 无命令后自动切换，每 1 s 一帧'],
            [u'0x86 应答帧', u'`FF 86 │ c1H c1L │ c2H c2L │ 00 │ 状态 │ CHK`',
             u'收到工装查询帧后立即回'],
        ],
        widths=[3.0, 7.6, 5.3], size=8.5)
    doc.table(
        [u'字段', u'含义'],
        [
            [u'0x3B', u'气体类型：氡气'],
            [u'0x18', u'单位：Bq/m³'],
            [u'dec', u'分辨率：0 = 1、1 = 0.1、2 = 0.01'],
            [u'c1 / c2', u'4 小时 / 24 小时滚动平均的原始整数，大端；`FFFF` = 该窗口暂无有效值'],
            [u'状态', u'模组工作状态，见 6.3；主动帧 9 字节已占满，**不带状态位**'],
        ],
        widths=[3.0, 12.9], size=8.5)
    doc.p(u'两种帧都是 9 字节定长，校验均为「字节 1~7 求和取反加一」（不含帧头 0xFF，状态字节参与校验）。')

    doc.h2(u'6.2  工装 → 模组的两种出帧')
    doc.table(
        [u'帧', u'字节', u'用途'],
        [
            [u'查询帧', u'`FF 01 86 00 00 00 00 00 79`', u'固件每 1 s 发一次，保底取数并刷新模组状态'],
            [u'震动作废帧', u'`FF 01 B1 00 00 00 00 00 4E`', u'内容固定；模组收到即作废当前这一秒的脉冲计数'],
        ],
        widths=[2.8, 7.4, 5.7], size=8.5, mono_cols=(1,))

    doc.h2(u'6.3  模组工作状态字')
    doc.table(
        [u'值', u'含义', u'工装侧表现'],
        [
            [u'0', u'模组正常', u'正常显示浓度'],
            [u'1', u'供电电源干扰大', u'浓度可能仍有效，但数值可信度下降；屏幕照常显示'],
            [u'2', u'模块检测电路故障', u'浓度通常无效；0x86 回 `STATUS=FF + 状态=2`'],
            [u'3', u'正在进行检测电路诊断', u'浓度通常无效；属模组自检过程'],
            [u'0xFF', u'工装尚未收到过 0x86 应答帧', u'上电初期状态；持续为 FF 说明查询帧没发出去或模组无应答'],
        ],
        widths=[1.8, 5.6, 8.5], size=8.5, align_center=(0,))
    doc.p(u'该状态由 0x86 应答帧的 [7] 字节提供（模组协议 V2.3 起把原预留字节定义为状态），'
          u'帧长与校验未变。工装只做字面保存、不替模组判断合法性，异常值原样透传给上位机。'
          u'上位机可通过 0x86 应答的 D5 或历史记录第 7 字节读到它。')

    doc.h2(u'6.4  采样节拍与数据窗口')
    doc.bullets([
        u'模组每秒回一帧，工装实时更新 4H / 24H 两个窗口的原始值与分辨率；',
        u'历史记录每 1 小时采样一条，取**当前 4H 平均**，并写入当时的模组状态快照；',
        u'采样条件：已校时 + 4H 窗口有效（非 `FFFF`）+ 距上一条 ≥ 3600 s；',
        u'`FFFF` 是“该窗口暂无有效值”的协议标记，不是浓度 6553.5，工装按无效处理、不写历史。',
    ])

    doc.h2(u'6.5  震动抑制机制')
    doc.p(u'震动会让模组的脉冲计数异常增大，因此工装检测到异常震动时，会向模组发送“作废帧”，'
          u'让模组丢弃当前这一秒的计数窗口。帧内容固定（`FF 01 B1` + 5 字节 0 + 校验），'
          u'**不携带**标志、轴掩码或拍数——模组只认“收到 B1 帧”这一事件本身。')
    doc.p(u'触发条件由三轴加速度计判定：20 Hz 采样，重力低通估计（τ≈0.5 s），'
          u'1 秒窗内净位移 > 200 mg 判为移动并静默 2 秒；门控窗内相邻拍差值 > 20 mg 记一次抖动。'
          u'抖动持续期间最多每 1 秒发一帧作废帧（9 字节 @9600 约占带宽 1%，不影响每秒一次的查询帧），'
          u'抖动停止即不再发送。')
    doc.note(u'向模组发作废帧由 0x96 D0 控制（默认开）；关掉后模组计数不再被作废。'
             u'同时可用 0x96 D1 打开工装侧 0x83 震动事件向三口广播（默认关），供二次开发接收。'
             u'产线需要核对触发细节时用第 7 章的 0x94 D0=6 查询最近窗口记账。')


# ---------------------------------------------------------------- 第 7 章
def ch7(doc):
    doc.h1(u'7  调试与产线命令 0x94（内部）')
    doc.p(u'0x94 是产线校准与现场排障用的命令组，由 D0 选择子命令。'
          u'**它的应答不是帧**：没有帧头、状态、长度和校验，直接是一行 ASCII 文本 + `\\r\\n`。'
          u'解析时按“读到换行为止”处理，不要丢进帧状态机，否则会被当成坏帧丢弃。')
    doc.p(u'正式上位机可以不实现本章；对外交付文档时整章可删除。')

    doc.h2(u'7.1  子命令一览')
    doc.table(
        [u'D0', u'功能', u'应答示例', u'用途'],
        [
            [u'0（缺省）', u'读三轴毫 g', u'`X 12 Y -3 Z 999`', u'与 0x92 同缓存，十进制免换算'],
            [u'1', u'氡模组诊断计数', u'`RX 1008 F 112 B 0 S 0`', u'RX=收到字节数，F=好帧数，B=坏帧数，S=模组状态'],
            [u'2', u'原始字节透传开关', u'`RAW ON` / `RAW OFF`', u'打开后 UART3 收到的原始字节直转 USB，用于看模组到底发了什么'],
            [u'3', u'RX 引脚电平采样', u'`H 498 L 2`', u'50 ms 内采样 500 次，判断线被拉死 / 有数据 / 空闲'],
            [u'5', u'震动门控观测', u'`T 187 M 0 W 0`', u'T=净位移 mg，M=是否门控，W=静默剩余拍数'],
            [u'6', u'震动上报观测', u'`VIB m 5 n 12 t 348`', u'最近触发窗口掩码 / 拍数 / 累计作废帧数；0x83 事件为空通知，细节用本项查'],
            [u'7', u'保留未用', u'—', u'原「震动自动上报 USB 开关」VDBG 已废弃，统一由 0x96 控制；请勿使用'],
            [u'8', u'历史 Flash 健康观测', u'`HST c 2 b 0 s 2 w 0 x 0 e 0`', u'条数 / bank / 槽位 / 写失败次数 / ROM 状态码 / 擦失败次数'],
        ],
        widths=[1.6, 3.2, 5.4, 5.7], size=8, align_center=(0,))

    doc.h2(u'7.2  判读要点')
    doc.table(
        [u'现象', u'结论'],
        [
            [u'D0=1：`RX` 不增长', u'模组数据没进 PA4 → 查接线（TX/RX 是否交叉）、模组供电、波特率'],
            [u'D0=1：`RX` 涨但 `F`=0', u'有字节但解不出合法帧 → 开 D0=2 看原始字节，核对帧头与校验'],
            [u'D0=1：`RX` 涨、`F` 涨', u'解析正常，屏幕应有浓度'],
            [u'D0=1：`S`=1/2/3', u'模组侧异常（电源干扰 / 检测电路故障 / 诊断中），与 0x86 的 D5 同源'],
            [u'D0=1：`S`=255', u'上电后没收到过 0x86 应答，先确认查询帧是否发出'],
            [u'D0=3：`H≈500 L≈0`', u'RX 线空闲高电平，引脚与上拉正常'],
            [u'D0=3：`L` 明显非 0', u'线上有数据在跑，或存在强噪声'],
            [u'D0=3：`L`=500', u'线被拉死：短路到地、外部强下拉、或对方器件钳位'],
            [u'D0=8：掉电重启后 `c`=0', u'记录从未真正写进 Flash，结合掉电前的 `w`/`x` 定位'],
        ],
        widths=[5.0, 10.9], size=8.5)

    doc.h2(u'7.3  示例帧')
    doc.code(
        u'AA 94 00 05 00 00 00 00 00 67   →  X 0 Y 0 Z 1000\n'
        u'AA 94 00 05 01 00 00 00 00 66   →  RX 1008 F 112 B 0 S 0\n'
        u'AA 94 00 05 02 00 00 00 00 65   →  RAW ON   （再发一次 → RAW OFF）\n'
        u'AA 94 00 05 03 00 00 00 00 64   →  H 498 L 2\n'
        u'AA 94 00 05 05 00 00 00 00 62   →  T 187 M 0 W 0\n'
        u'AA 94 00 05 06 00 00 00 00 61   →  VIB m 5 n 12 t 348')
    doc.note(u'D0=2 打开后会持续往 USB 推原始字节，调试完记得再发一次关闭，避免干扰正常业务数据。'
             u'D0=7 原为震动自动上报 USB 开关，已废弃删除，震动上报改用 0x96。')


# ---------------------------------------------------------------- 第 8 章
def ch8(doc):
    doc.h1(u'8  上位机接入指南')

    doc.h2(u'8.1  推荐时序')
    doc.code(
        u' 1. 建立连接\n'
        u'    ├─ USB ：打开虚拟串口（CDC，波特率参数无意义）\n'
        u'    └─ BLE ：连接 → 订阅 0xFFF1 的 notify（写 CCCD = 0x0001）\n'
        u' 2. 等 0x81 就绪事件；2 s 超时则直接发 0x87 探测（调试串口无 0x81）\n'
        u' 3. 发 0x8D 校时（当前 Unix 秒，大端）——未校时历史不采样，这步不可省\n'
        u' 4. 发 0x8E 回读验证，误差应 ≤ 2 s\n'
        u' 5. 巡检：0x86 拉浓度（D5 同时带回模组状态）、0x87 拉工装状态\n'
        u' 6. 导出历史：发 0x90 → 收 0x90 数据帧（包序递增）→ 直到 0x82\n'
        u' 7. 长连接每 24 h 重发一次 0x8D 消除 RTC 累积漂移\n'
        u' 8. 换场地 / 重新标定：0x8C 清空历史')
    doc.caption(u'图 8-1  推荐接入时序')

    doc.h2(u'8.2  接收解析状态机')
    doc.p(u'解析器必须是**字节流驱动**的变长帧状态机，不能按固定长度切分，也不能假设一次回调正好一帧。')
    doc.code(
        u'状态 0：在缓冲里找 0xAA\n'
        u'  命中 → 状态 1\n'
        u'状态 1：收 CMD\n'
        u'状态 2：收第 3 字节\n'
        u'  ├─ CMD==0x90 且第3字节在 0x01~0x3F → 判为 0x90 数据帧，转状态 10\n'
        u'  └─ 否则当作 STATUS → 状态 3\n'
        u'状态 3：收 LEN，若 LEN > 32 → 格式错，丢弃回状态 0\n'
        u'状态 4：收满 LEN 字节 DATA\n'
        u'状态 5：收 CHK，(CMD+STATUS+LEN+DATA+CHK) & 0xFF 必须为 0\n'
        u'  ├─ 通过 → 按 CMD 分派（0x81/0x82 为事件，0x94 为文本，其余为应答）\n'
        u'  └─ 失败 → 丢弃回状态 0\n'
        u'状态 10~14：0x90 数据帧专用\n'
        u'  收 总条数L → 本包条数(1~5) → LEN(须 = 7×条数) → 7×条数 字节记录 → CHK')
    doc.p(u'关键点：**0x90 数据帧的第 2 字节是包序而不是 STATUS**。若把数据帧丢进通用状态机，'
          u'会把包序当状态码、把总条数高字节当 LEN，直接解析崩掉。')

    doc.h2(u'8.3  超时与重试')
    doc.table(
        [u'场景', u'建议超时', u'处理'],
        [
            [u'普通查询（0x86~0x8F、0x92、0x93）', u'300 ms', u'重发，连续 3 次失败判链路异常'],
            [u'0x8D 校时', u'500 ms', u'重发；仍失败则提示“设备时间无法同步”'],
            [u'0x90 导出过程中的帧间隔', u'3 s', u'视为导出中止，按已收条数决定是否重导'],
            [u'BLE 连接', u'—', u'连接建立后等待 CCCD 写成功再发命令'],
        ],
        widths=[6.4, 2.8, 6.7], size=8.5, align_center=(1,))

    doc.h2(u'8.4  常见错误对照')
    doc.table(
        [u'现象', u'最可能原因', u'排查动作'],
        [
            [u'发命令完全无应答', u'校验字节算错（漏了 STATUS 或把帧头算进去）', u'用 3.2 节手算示例对一遍'],
            [u'发命令完全无应答（校验正确）', u'接错口 / 波特率不符 / 未共地', u'发 0x87 到 PB12，同时用 0x94 D0=3 看 RX 引脚电平'],
            [u'BLE 上偶尔解析失败', u'把一次 notify 当一帧', u'改为字节流重组，按 LEN 切帧'],
            [u'0x86 一直返回 FF', u'模组未就绪 / 未校时 / 模组故障', u'看 D0 状态字节；用 0x94 D0=1 看 RX/F 计数'],
            [u'历史记录为空', u'未校时；或采样未满 1 小时', u'先 0x8D 校时，再用 0x8F 立即采一条验证'],
            [u'导出只有几包就停', u'上位机没有持续取走数据', u'检查读取循环，不要在导出期间做长耗时操作'],
            [u'导出总条数对不上', u'BLE 分包丢帧', u'用包序查漏包，重新发起 0x90'],
            [u'改名后扫描不到新名字', u'仍在旧连接中', u'断开重扫；固件会在应答后约 0.5 s 主动断连'],
        ],
        widths=[4.4, 5.4, 6.1], size=8.5)


# ---------------------------------------------------------------- 第 9 章
def ch9(doc):
    doc.h1(u'9  程序示例库（rn_lib）')
    doc.p(u'工程附带一套纯 C99 的协议解析/组帧库，方便产品方把工装直接集成到自己的 MCU 工程中。'
          u'该库无动态内存、无平台依赖，不使用 printf 与浮点库函数以外的任何外部符号，'
          u'可直接加入 Keil / IAR / STM32CubeIDE 工程编译。')

    doc.h2(u'9.1  文件构成')
    doc.table(
        [u'文件', u'说明'],
        [
            [u'rn_lib.h', u'对外接口：结果变量（rn_ 前缀）+ 一个解析函数 + 组帧函数'],
            [u'rn_lib.c', u'核心实现：收帧状态机、0x90 特殊分支、组帧与校验'],
            [u'main_stm32.c', u'STM32 HAL 参考主程序：接线、中断收发、完整业务流'],
            [u'README.md', u'快速接入说明与变量/函数速查'],
        ],
        widths=[3.4, 12.5], size=9)

    doc.h2(u'9.2  三步接入')
    doc.p(u'**第 1 步：把串口收到的字节喂给解析器。** 逐字节中断、DMA 批量都可以，粘包/拆包自动处理：')
    doc.code(
        u'void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)\n'
        u'{\n'
        u'    if (huart == &huart1) {\n'
        u'        rn_parse(&rx_byte, 1);\n'
        u'        HAL_UART_Receive_IT(&huart1, &rx_byte, 1);\n'
        u'    }\n'
        u'}')
    doc.p(u'**第 2 步：要发命令就组帧写串口。** 组好的帧在 `rn_tx[]`，返回长度为帧长：')
    doc.code(
        u'uint8_t n = rn_build_read_radon();\n'
        u'HAL_UART_Transmit(&huart1, rn_tx, n, 100);')
    doc.p(u'**第 3 步：直接读全局变量拿结果。** float 已换算好，无需再处理小数位与补码：')
    doc.code(
        u'if (rn_radon_valid) {\n'
        u'    /* rn_radon_4h / rn_radon_24h：Bq/m3 */\n'
        u'}\n'
        u'if (rn_th_valid) {\n'
        u'    /* rn_temp：°C，rn_humi：%RH */\n'
        u'}')

    doc.h2(u'9.3  结果变量')
    doc.table(
        [u'变量', u'含义', u'来源命令'],
        [
            [u'rn_radon_4h / rn_radon_24h', u'4h / 24h 平均浓度，float，Bq/m³', u'0x86'],
            [u'rn_radon_valid', u'1=至少一路有效；0=两路都无效', u'0x86'],
            [u'rn_mod_status', u'模组状态：0/1/2/3，0xFF=未知', u'0x86'],
            [u'rn_temp / rn_humi / rn_th_valid', u'温度 °C / 湿度 %RH / 有效性', u'0x93'],
            [u'rn_warn / rn_alarm', u'预警 / 报警阈值（Bq/m³）', u'0x8A / 0x89'],
            [u'rn_gw_unit / rn_gw_ble / rn_gw_usb / rn_gw_alarm', u'工装状态四要素', u'0x87'],
            [u'rn_dev_time / rn_time_valid', u'设备时间（Unix 秒）/ 是否已校时', u'0x8E'],
            [u'rn_ble_name[19]', u'蓝牙名字，\\0 结尾', u'0x8B'],
            [u'rn_hist_ts/val/st[5]', u'当前包的最多 5 条历史记录', u'0x90'],
            [u'rn_hist_total / rn_hist_pkg / rn_hist_cnt', u'总条数 / 包序 / 本包条数', u'0x90'],
            [u'rn_ready', u'收到 0x81 就绪事件（UART 通道无此上报）', u'0x81'],
            [u'rn_export_done / rn_export_sent', u'导出完成标志 / 实际已发条数', u'0x82'],
            [u'rn_bad_frames / rn_rx_frames', u'坏帧计数 / 已解析帧总数（诊断用）', u'—'],
        ],
        widths=[5.6, 7.6, 2.7], size=8.5, align_center=(2,))

    doc.h2(u'9.4  组帧函数')
    doc.table(
        [u'函数', u'对应命令', u'备注'],
        [
            [u'rn_build_read_radon()', u'0x86', u'读氡气'],
            [u'rn_build_read_status()', u'0x87', u'读工装状态；也用于链路探测'],
            [u'rn_build_read_threshold()', u'0x8A', u'读阈值'],
            [u'rn_build_set_threshold(w, a)', u'0x89', u'写阈值，单位 Bq/m³'],
            [u'rn_build_sync_time(sec)', u'0x8D', u'校时，传 Unix 秒'],
            [u'rn_build_read_time()', u'0x8E', u'读时间'],
            [u'rn_build_read_temp_hum()', u'0x93', u'读温湿度'],
            [u'rn_build_export_history()', u'0x90', u'导出全部历史'],
            [u'rn_build_read_ble_name() / rn_build_write_ble_name(s)', u'0x8B', u'写名非法返回 0'],
            [u'rn_build(cmd, data, len)', u'任意', u'通用组帧，返回 0 表示参数非法'],
        ],
        widths=[6.4, 2.6, 6.9], size=8.5, align_center=(1,))

    doc.h2(u'9.5  移植注意')
    doc.bullets([
        u'**接入的是 PB12/PB13 通讯口（9600-8N1）**，不是 PA4/PA5 的模组口，两者都是 9600、极易接错。',
        u'UART 通道**没有 0x81 就绪事件**，不能用“等 ready 标志”判断上电，应发 0x87 并观察 `rn_rx_frames` 是否增加。',
        u'示例用 printf 打印浮点：Keil 需勾选 Use MicroLIB；STM32CubeIDE(GCC) 需在链接选项加 `-u _printf_float`，'
        u'否则 `%.1f` 打不出数字。rn_lib 本身不使用 printf，可整体替换为自己的日志函数。',
        u'`rn_tx[]` 长度 24 字节，最长帧为 0x8B 写 18 字节名字（23 字节）；'
        u'调用通用组帧 `rn_build()` 时 len 不要超过 19。',
        u'库内部使用一个静态接收缓冲（48 字节），**不可重入**：多串口共用一个实例会串帧，'
        u'需要多路时请为每路复制一份编译单元或自行加实例化改造。',
    ])

    doc.h2(u'9.6  验收测试结论')
    doc.p(u'随文档对示例库做了 30 项主机侧验收测试（gcc 编译，模拟固件真实应答帧），全部通过。覆盖：')
    doc.table(
        [u'测试项', u'覆盖内容', u'结果'],
        [
            [u'0x86', u'有效 / 无数据（FF+1 字节）/ 单路无效 / 小数位换算 / 状态透传', u'通过'],
            [u'0x87 / 0x8A / 0x8E', u'工装状态、阈值、时间（含未校时）', u'通过'],
            [u'0x8B', u'名字回显、18 字节边界、超长与非法字符拒收', u'通过'],
            [u'0x93', u'正温 / 负温 / 湿度换算', u'通过'],
            [u'0x90 + 0x82', u'3 条记录分 2 包，按 20 字节 BLE 分包喂入、再按 7 字节切包；空历史', u'通过'],
            [u'组帧', u'0x87/0x89/0x8D/0x90 下行帧校验字节与文档示例逐字节一致', u'通过'],
            [u'异常', u'LEN=255 伪造帧被丢弃且不越界', u'通过'],
        ],
        widths=[3.4, 9.7, 2.8], size=8.5, align_center=(2,))
    doc.p(u'测试代码位于 `ch592_gateway/tools/`（主机侧编译，不进固件）。')


# ---------------------------------------------------------------- 第 10 章
def ch10(doc):
    doc.h1(u'10  实现评审与已知问题')
    doc.p(u'本章记录最近一次代码评审的范围、结论与遗留问题，供后续维护参考。'
          u'**对外交付文档前请删除本章**（客户不需要看到内部问题清单）。')

    doc.h2(u'10.1  评审范围与方法')
    doc.table(
        [u'项目', u'内容'],
        [
            [u'评审对象', u'`APP/proto.c`、`Driver/radon.c`、`Driver/history.c`、`Driver/threshold.c`、'
                          u'`Driver/ble_name.c`、`APP/gateway.c`、`APP/peripheral.c`、'
                          u'`Driver/usb_cdc.c`、`程序示例/rn_lib.*`、`程序示例/main_stm32.c`'],
            [u'静态检查', u'`-Wall -Wextra -Wshadow -Wcast-align -pedantic` 编译无告警；边界与长度校验逐条核对'],
            [u'动态验证', u'固件命令行构建通过；协议单测 107 项、模组解析单测 17 项、示例库验收 30 项，全部通过'],
            [u'文档一致性', u'扫描文档内 93 条示例帧，校验字节全部正确'],
        ],
        widths=[2.8, 13.1], size=8.5)

    doc.h2(u'10.2  总体结论')
    doc.p(u'协议实现与文档高度一致，帧解析状态机在拆包、粘包、多口并发、坏帧丢弃等场景下行为正确，'
          u'示例库可直接交付客户使用。发现的问题集中在**入参鲁棒性、中断上下文中的耗时操作、'
          u'以及少量文档/示例与实际行为的偏差**，不影响正常业务流，建议在下一版固件中一并处理。')

    doc.h2(u'10.3  问题清单')
    doc.table(
        [u'编号', u'级别', u'问题', u'位置'],
        [
            [u'P1', u'高', u'USB 中断里执行 Data-Flash 擦写，关中断时间长', u'usb_cdc.c:246 → proto.c:501/547'],
            [u'P2', u'中', u'0x89 / 0x88 不校验 LEN，短帧按全 0 参数执行', u'proto.c handle()'],
            [u'P3', u'中', u'0x82 完成事件的总数取 history_count()，与数据帧头可能不一致', u'proto.c:301'],
            [u'P4', u'低-中', u'发送队列多生产者，ring_put 的 head 更新非原子', u'gateway.c:63'],
            [u'P5', u'低', u'示例硬编码校时值与其注释不符（差一年）', u'main_stm32.c:104'],
            [u'P6', u'低', u'文档称“导出期间插入命令会中止导出”，实际不会', u'docs/协议帧说明.md'],
            [u'P7', u'低', u'示例库 0x8B 忽略 STATUS=01 回显；通用组帧无长度保护', u'rn_lib.c'],
            [u'P8', u'低', u'历史单测缺桩，按文件头命令无法链接', u'tools/test_history.c'],
        ],
        widths=[1.3, 1.6, 9.4, 3.6], size=8.5, align_center=(0, 1))

    doc.h3(u'P1  USB 中断里执行 Data-Flash 擦写')
    doc.p(u'`usb_cdc.c` 的 EP1 OUT 分支在 USB 中断中直接调用 `proto_feed()`，'
          u'而 `handle()` 里 0x8C 会调 `history_clear()` 擦除 8 KB（两个 4 KB 页），'
          u'0x89 / 0x8B / 0x8F 会擦写一个 4 KB 页，且 `history.c` 的 Flash 操作内部用 '
          u'`SYS_DisableAllIrq()` 全程关中断。在中断上下文里连续关中断数毫秒，'
          u'可能丢失 USB 令牌、拖延 BLE 连接事件，极端情况下导致 USB 掉线或 BLE 超时断连。')
    doc.p(u'**佐证**：工程对调试串口已经做了正确处理——`uart_dbg.c` 的中断只把字节搬进环形缓冲，'
          u'由 `SBP_DBG_RX_EVT` 事件在主任务里跑 `proto_feed`，注释也写明“proto 会读 Flash，不能进中断”。'
          u'USB 口没有做同样的处理，属于遗漏。')
    doc.p(u'建议：USB EP1 OUT 只做内存拷贝入队（与调试口一致），置一个 `SBP_USB_RX_EVT` 事件，'
          u'在主任务中解析；或至少把含 Flash 操作的命令（0x89/0x8B/0x8C/0x8F）延后到事件上下文执行。')

    doc.h3(u'P2  短帧被当作全 0 参数执行')
    doc.p(u'`handle()` 不检查 LEN 就读取 `d[0..3]`，而 `proto_feed` 在调用前已把 32 字节参数区清零，'
          u'因此 LEN < 4 的帧会被当成“参数全 0”正常执行。实测：')
    doc.code(
        u'下发 AA 89 00 00 77（LEN=0）\n'
        u'→ 应答 STATUS=00\n'
        u'→ 预警阈值=0、报警阈值=0   （实测复现）')
    doc.p(u'后果：0x87 的 alarm 恒为 2、屏幕常红、并擦写一次 Data-Flash `0x73000`；'
          u'由于 `threshold.c` 的校验要求 warn ≠ 0，重启后又会回落 150/400，'
          u'表现为“故障时好时坏、难以复现”。0x88 的短帧会把显示单位静默改为 Bq/m³。')
    doc.p(u'建议：在 `handle()` 入口按命令做最小长度校验，例如 0x88/0x89 要求 `len >= 4`、'
          u'0x8D 要求 `len >= 4`，不满足直接回 `PROTO_ST_BAD_PARAM`。')

    doc.h3(u'P3  导出完成事件的总数来源不一致')
    doc.p(u'0x90 启动时把总数记为 `s_exp_end`，数据帧头的“总条数”取自它；'
          u'但收尾发 0x82 时用的是 `history_count()`（proto.c:301）。'
          u'若导出期间整点采样恰好插入一条记录，0x82 的总数会比数据帧头多 1，'
          u'上位机按“已发 == 总数”判定会误判为不完整。'
          u'此外 RAM 环形满 168 条后新记录会整体前移索引，导出中途插入还可能造成漏一条或重一条。')
    doc.p(u'建议：0x82 的总数改用 `s_exp_end`（与数据帧头保持一致）；'
          u'如需更强的一致性，可在导出开始时把待导出的记录快照到临时序列表。')

    doc.h3(u'P4  发送队列的多生产者问题')
    doc.p(u'`gateway.h` 注释声明环形缓冲区是“单生产者/单消费者，无需关中断保护”。'
          u'但实际生产中，USB 中断（`proto_feed` → `gw_send_host` / `gw_dispatch`）'
          u'与主任务（BLE 写回调、调试口事件、0x83 震动事件三口广播）都可能向**同一条**发送队列写数据。'
          u'`ring_put()` 中 `ring->head = head + 1` 是读-改-写，被中断打断时会丢失更新，'
          u'表现为偶发的“应答帧校验错”“半帧”“少一帧”。')
    doc.p(u'建议：在 `ring_put()` 的 head 更新段用 `SYS_DisableAllIrq/RecoverIrq` 保护（改动极小），'
          u'或按 P1 的方案把 USB 收数也搬到任务上下文，从根上恢复单生产者模型。')

    doc.h3(u'P5  示例校时值与注释不符')
    doc.p(u'`main_stm32.c` 中 `rn_build_sync_time(1763606400u)` 的注释写“2026-11-20 00:00:00”，'
          u'但 1763606400 实际是 **2025-11-20 10:40:00 (UTC+8)**，相差一年。'
          u'客户照抄会把设备时间校到一年前，历史记录时间戳整体偏移，且不会报错（大于 1e9 即为合法）。'
          u'2026-11-20 00:00:00 (UTC+8) 应为 `1795104000`（0x6AFF1D00）。')
    doc.p(u'建议：示例改为从 RTC 或编译时间取值，或明确注释为“占位值，请替换为真实时间”。')

    doc.h3(u'P6  文档与实现的行为描述不一致')
    doc.p(u'协议文档与示例注释均称“0x90 导出期间插入其他命令会中止导出且不再发 0x82”。'
          u'实际固件只在断链、0x8C、新的 0x90 三种情况下中止导出；'
          u'插入 0x86 等命令**不会**中止，但应答会插进数据流中间。'
          u'“不要插入命令”的建议依然正确，只是原因需要更正，否则排查时会误判故障原因。')

    doc.h3(u'P7  示例库的两处小缺口')
    doc.bullets([
        u'0x8B 写名失败时固件回 `STATUS=01` 并回显**当前**名字，而 `rn_lib` 只在 `STATUS=00` 时更新 '
        u'`rn_ble_name`，导致失败场景下宿主看到的是上一次的名字，无法区分“失败”与“未更新”。'
        u'建议增加一个 `rn_ble_name_st` 结果变量。',
        u'`rn_build()` 是公开接口，但没有 len 上限保护；传入 len > 19 会写越 `rn_tx[24]`。'
        u'建议加一行 `if (len > 19) return 0;`。',
    ])

    doc.h3(u'P8  历史单测无法链接')
    doc.p(u'`tools/test_history.c` 头部的编译命令已不适用：`proto.c` 新增了对 `threshold_*`、`ble_name_*`、'
          u'`Peripheral_*` 的依赖，而该测试文件没有提供这些桩，按注释命令编译会报一片 `undefined reference`，'
          u'历史与 0x90 的回归测试实际上处于停用状态（`tools/` 下的 exe 是早期产物）。'
          u'建议补齐桩，或把 `test_proto.c` 里的桩抽成公共头文件供两套测试共用。')

    doc.h2(u'10.4  已通过的验证项')
    doc.table(
        [u'验证项', u'方法', u'结果'],
        [
            [u'固件构建', u'`bash tools/build_cli.sh`（MRS3 工具链）', u'通过，FLASH 40.1%，RAM 约 16.6 KB'],
            [u'协议单元测试', u'`gcc -DTEST_UNIT_BUILD test_proto.c proto.c`', u'107 项全部通过'],
            [u'模组解析测试', u'`gcc test_radon.c radon.c`', u'17 项全部通过'],
            [u'示例库验收', u'30 项主机侧验收（含 BLE 分包重组）', u'全部通过'],
            [u'文档示例帧', u'93 条示例帧逐条验算 CHK', u'全部正确'],
            [u'严格编译', u'`-Wall -Wextra -Wshadow -pedantic`', u'无告警'],
        ],
        widths=[3.2, 8.2, 4.5], size=8.5)


# ---------------------------------------------------------------- 附录
def appendix(doc):
    doc.h1(u'附录 A  命令速查表')
    doc.table(
        [u'命令', u'功能', u'下行帧示例', u'应答帧示例'],
        [
            [u'0x81', u'就绪事件（主动）', u'—', u'`AA 81 00 05 01 02 01 00 01 75`'],
            [u'0x82', u'导出完成（主动）', u'—', u'`AA 82 00 04 00 48 00 48 EA`'],
            [u'0x83', u'震动事件（主动·三口）', u'—', u'`AA 83 00 00 7D`（空通知，0x96 D1 控制）'],
            [u'0x86', u'读氡气数据', u'`AA 86 00 05 00 00 00 00 00 75`', u'`AA 86 00 06 01 04 D2 05 05 00 93`'],
            [u'0x87', u'读工装状态', u'`AA 87 00 05 00 00 00 00 00 74`', u'`AA 87 00 05 00 01 01 00 00 72`'],
            [u'0x88', u'写显示单位', u'`AA 88 00 05 01 00 00 00 00 72`', u'`AA 88 00 01 01 76`'],
            [u'0x89', u'写阈值', u'`AA 89 00 05 00 96 01 90 00 4B`', u'`AA 89 00 04 00 96 01 90 4C`'],
            [u'0x8A', u'读阈值', u'`AA 8A 00 05 00 00 00 00 00 71`', u'`AA 8A 00 04 00 96 01 90 4B`'],
            [u'0x8B', u'读/写蓝牙名', u'读 `AA 8B 00 00 75`', u'`AA 8B 00 08 44 32 30 30 2D 42 4C 45 97`'],
            [u'0x8C', u'清空历史', u'`AA 8C 00 05 00 00 00 00 00 6F`', u'`AA 8C 00 00 74`'],
            [u'0x8D', u'校时', u'`AA 8D 00 05 6A E4 32 60 00 8E`', u'`AA 8D 00 04 6A E4 32 60 8F`'],
            [u'0x8E', u'读时间', u'`AA 8E 00 05 00 00 00 00 00 6D`', u'`AA 8E 00 04 6A E4 32 60 8E`'],
            [u'0x8F', u'立即采样', u'`AA 8F 00 05 00 00 00 00 00 6C`', u'`AA 8F 00 02 00 49 26`'],
            [u'0x90', u'导出全部历史', u'`AA 90 00 05 00 00 00 00 00 6B`', u'数据帧 + `AA 82 …`'],
            [u'0x91', u'已移除', u'`AA 91 00 05 00 00 00 00 00 6A`', u'`AA 91 02 00 6D`（不支持）'],
            [u'0x92', u'读三轴姿态', u'`AA 92 00 05 00 00 00 00 00 69`', u'`AA 92 00 06 00 0C FF FD 03 E7 76`'],
            [u'0x93', u'读温湿度', u'`AA 93 00 05 00 00 00 00 00 68`', u'`AA 93 00 04 00 EA 01 C8 B6`'],
            [u'0x94', u'调试（文本）', u'`AA 94 00 05 01 00 00 00 00 66`', u'`RX 1008 F 112 B 0 S 0\\r\\n`'],
            [u'0x95', u'蓝牙开关', u'`AA 95 00 01 00 6A`（关）', u'`AA 95 00 01 00 6A`'],
            [u'0x96', u'震动上报开关', u'`AA 96 00 02 01 01 66`（两路都开）', u'`AA 96 00 02 01 01 66`（回显）；非法 `AA 96 01 00 69`'],
        ],
        widths=[1.4, 2.8, 5.6, 6.1], size=8, align_center=(0,))
    doc.p(u'说明：表中示例时间戳 0x6AE43260 = 2026-10-30 14:00:00 (UTC+8)；数值均为示例，以设备实际返回为准。',
          size=9, color=C_GRAY)

    doc.h1(u'附录 B  状态码与错误码')
    doc.table(
        [u'类别', u'值', u'含义', u'处理建议'],
        [
            [u'STATUS', u'00', u'成功、数据有效', u'正常解析'],
            [u'STATUS', u'01', u'参数非法 / 条件不满足', u'检查参数范围；0x8F 则先校时'],
            [u'STATUS', u'02', u'命令不支持', u'核对命令码与固件版本'],
            [u'STATUS', u'FF', u'暂无有效数据', u'读 LEN 判断是否带附带数据（0x86）'],
            [u'模组状态', u'0', u'模组正常', u'—'],
            [u'模组状态', u'1', u'供电电源干扰大', u'检查供电质量与走线'],
            [u'模组状态', u'2', u'模块检测电路故障', u'返修 / 更换模组'],
            [u'模组状态', u'3', u'正在检测电路诊断', u'等待自检结束'],
            [u'模组状态', u'FF', u'未知（未收到过 0x86 应答）', u'查 UART3 接线与查询帧'],
            [u'0x91', u'02', u'命令不支持（0x91 已移除）', u'改用 0x92 读三轴姿态'],
            [u'0x96', u'01', u'参数非法（D0/D1 非 0/1 或 LEN<2）', u'两字节填 00 或 01；状态未被改动'],
        ],
        widths=[2.4, 1.6, 6.4, 5.5], size=8.5, align_center=(0, 1))

    doc.h1(u'附录 C  Data-Flash 分区与掉电保存')
    doc.table(
        [u'绝对地址', u'大小', u'用途', u'擦写时机'],
        [
            [u'0x70000 ~ 0x71FFF', u'8 KB', u'历史记录（双 bank，各 168 条）', u'每条采样写 8 字节；bank 满时擦另一页；0x8C 全擦'],
            [u'0x72000', u'4 KB', u'蓝牙名字（magic “BNM1”）', u'0x8B 写名字时擦写'],
            [u'0x73000', u'4 KB', u'预警/报警阈值（magic “THW1”）', u'0x89 写阈值时擦写'],
            [u'0x76000', u'4 KB', u'三轴校准偏移（底层保留）', u'不再由上位机命令写入'],
            [u'0x77000', u'4 KB', u'BLE SNV（协议栈占用）', u'由协议栈管理，不可擦'],
            [u'0x78000 起', u'—', u'Bootloader 与芯片配置（含 MAC）', u'**绝对不可写**'],
        ],
        widths=[3.6, 1.8, 5.6, 4.9], size=8.5, align_center=(1,))
    doc.note(u'烧录固件会擦除整个 Data-Flash，历史记录、阈值、蓝牙名、校准参数都会丢失，属预期行为；'
             u'量产标定后如需保留，请使用不擦 Data-Flash 的烧录方式。')

    doc.h1(u'附录 D  历史记录机制')
    doc.table(
        [u'项目', u'参数'],
        [
            [u'采样周期', u'每 60 s 检查一次，距上一条 ≥ 3600 s 才写入（按绝对时间戳判断，重启不影响）'],
            [u'采样条件', u'已校时 + 4H 窗口有效'],
            [u'容量', u'RAM 环形 168 条（= 7 天 × 24 条）；Flash 双 bank 各 168 条'],
            [u'记录内容', u'时间戳 4 B + 浓度×10 2 B + 模组状态 1 B（Flash 内另加 +1 编码与 1 B 保留）'],
            [u'覆盖策略', u'满 168 条后写入另一 bank 并擦除该页（页内是更早一轮、已滑出 7 天窗口的数据）'],
            [u'掉电保护', u'每条写入后读回逐字节比对；失败计入内部计数器（0x94 D0=8 可查）'],
            [u'导出', u'0x90 一条命令推完全部，每包最多 5 条'],
        ],
        widths=[3.2, 12.7], size=8.5)

    doc.h1(u'附录 E  修订记录')
    doc.table(
        [u'版本', u'日期', u'说明'],
        [
            [u'V1.0', u'2026-11-20', u'首版。覆盖 0x81~0x95 全部命令、0x94 调试命令、模组串口协议、'
                                       u'上位机接入指南与示例库说明，附代码评审结论'],
            [u'V1.1', u'2026-12-03', u'0x91 三轴校准命令移除（底层保留）；新增 0x96 震动上报双开关'
                                       u'（D0 向模组 / D1 向工装 0x83 事件）；0x83 恢复为产品级三口广播事件'
                                       u'（DATA 空通知）；0x94 D0=7 VDBG 开关废弃'],
        ],
        widths=[2.0, 3.2, 10.7], size=9, align_center=(0, 1))


# ---------------------------------------------------------------- main
def main():
    doc = Doc()
    build_front(doc)

    # 正文单独一节：页眉页脚只在正文出现
    body = doc.d.add_section(WD_SECTION.NEW_PAGE)
    body.page_width = Cm(21.0)
    body.page_height = Cm(29.7)
    body.top_margin = Cm(2.4)
    body.bottom_margin = Cm(2.2)
    body.left_margin = Cm(2.55)
    body.right_margin = Cm(2.55)
    # 封面/目录节：独立的空白页眉页脚（先在正文节之前建立，正文节才不会继承它）
    first = doc.d.sections[0]
    first.header.is_linked_to_previous = False
    first.footer.is_linked_to_previous = False
    first.header.paragraphs[0].text = ''
    first.footer.paragraphs[0].text = ''

    # 正文节：独立的页眉页脚（标题 + 页码）
    doc.header_footer(body, u'V1.0')

    ch1(doc)
    ch2(doc)
    ch3(doc)
    ch4(doc)
    ch5(doc)
    ch6(doc)
    ch7(doc)
    ch8(doc)
    ch9(doc)
    ch10(doc)
    appendix(doc)

    doc.save(OUT)
    print('saved:', OUT)
    print('size :', os.path.getsize(OUT), 'bytes')


if __name__ == '__main__':
    main()
