# -*- coding: utf-8 -*-
"""从 docs/协议帧说明.md 生成工程版/客户版 HTML（供 html-to-doc 转 Word）。
用法: python tools/gen_proto_html.py
输出: docs/out/formatted-氡气检测工装通讯协议-{工程版,客户版}.html
"""
import io, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MD   = os.path.join(ROOT, 'docs', '协议帧说明.md')
OUT  = os.path.join(ROOT, 'docs', 'out')

CSS = '''  /* 页面规则：正文页脚居中页码，封面与目录页无页码 */
  @page {
    @bottom-center { content: counter(page); }
  }
  @page cover {
    @bottom-center { content: none; }
  }
  section[role="cover"] { page: cover; }

  :root {
    --fs-h1: var(--typography-fontSize-h1, 20pt);
    --fs-h2: var(--typography-fontSize-h2, 16pt);
    --fs-h3: var(--typography-fontSize-h3, 13pt);
    --fs-body: var(--typography-fontSize-body, 12pt);
    --fs-small: var(--typography-fontSize-small, 10pt);
    --fs-cover-title: var(--typography-fontSize-coverTitle, 26pt);
    --fs-cover-category: var(--typography-fontSize-coverCategory, 14pt);
    --ff-heading: var(--typography-fontFamily-heading, "微软雅黑", "Microsoft YaHei", sans-serif);
    --ff-body: var(--typography-fontFamily-body, "宋体", SimSun, serif);
    --ff-mono: var(--typography-fontFamily-code, Consolas, "Courier New", monospace);
    --lh-body: var(--typography-lineHeight-body, 1.6);
    --fw-bold: var(--typography-fontWeight-bold, 700);
    --color-primary: var(--color-primary, #1565C0);
    --color-heading: var(--color-heading, #1A237E);
    --color-text: var(--color-text, #212121);
    --color-muted: var(--color-textSecondary, #616161);
    --color-border: var(--color-divider, #E0E0E0);
    --color-bg: var(--color-background, #FFFFFF);
    --color-highlight: var(--color-surface, #F5F7FA);
    --color-warning: var(--color-warning, #E65100);
    --spacing-paragraph: var(--spacing-paragraph, 0.75em);
    --spacing-section: var(--spacing-section, 1.8em);
    --spacing-block: var(--spacing-block, 1em);
    --margin-page: var(--layout-margin, 2.5cm);
    --page-content-width: var(--layout-contentWidth, 15.6cm);
  }

  * { box-sizing: border-box; margin: 0; padding: 0; }
  body {
    font-family: var(--ff-body);
    font-size: var(--fs-body);
    line-height: var(--lh-body);
    color: var(--color-text);
    background: var(--color-bg);
    max-width: var(--page-content-width);
    margin-left: auto;
    margin-right: auto;
  }

  .cover-inner { min-height: 60vh; padding: var(--margin-page); }
  .cover-category { font-size: var(--fs-cover-category); font-family: var(--ff-heading); font-weight: var(--fw-bold); color: var(--color-primary); letter-spacing: 0.08em; text-align: center; margin-top: var(--spacing-cover-top, 6em); }
  .cover-title { font-size: var(--fs-cover-title); font-family: var(--ff-heading); font-weight: var(--fw-bold); color: var(--color-heading); text-align: center; margin-top: var(--spacing-half, 0.6em); }
  .cover-subtitle { font-size: var(--fs-h2); font-family: var(--ff-heading); color: var(--color-muted); text-align: center; margin-top: var(--spacing-paragraph, 0.75em); }
  .cover-meta { font-size: var(--fs-small); color: var(--color-muted); text-align: center; margin-top: var(--spacing-cover-meta, 5em); }

  .toc-title { font-size: var(--fs-h2); font-family: var(--ff-heading); font-weight: var(--fw-bold); color: var(--color-heading); text-align: center; margin-bottom: var(--spacing-block, 1em); }
  .toc-list, .toc-list ol, .toc-list ul { list-style: none; list-style-type: none; padding-left: var(--spacing-toc-indent, 1.5em); }
  .toc-list > li { margin-bottom: var(--spacing-toc-item, 0.45em); text-indent: 0; font-weight: var(--fw-bold); }
  .toc-list ol > li { font-weight: 400; margin-bottom: var(--spacing-toc-sub, 0.3em); }
  .toc-list a { color: var(--color-text); text-decoration: none; }

  .report-body { padding: var(--spacing-section) var(--margin-page); }
  .report-body h2 { font-size: var(--fs-h2); font-family: var(--ff-heading); font-weight: var(--fw-bold); color: var(--color-heading); margin-top: var(--spacing-section); margin-bottom: var(--spacing-paragraph); }
  .report-body h3 { font-size: var(--fs-h3); font-family: var(--ff-heading); font-weight: var(--fw-bold); color: var(--color-heading); margin-top: var(--spacing-block); margin-bottom: var(--spacing-paragraph); }
  .report-body p { margin-bottom: var(--spacing-paragraph); text-indent: 2em; }
  .report-body p.no-indent { text-indent: 0; }
  .report-body li { margin-bottom: var(--spacing-toc-sub, 0.3em); }
  .report-body code { font-family: var(--ff-mono); font-size: var(--fs-small); }

  table.spec { width: 100%; border-collapse: collapse; margin: var(--spacing-block) 0; font-size: var(--fs-body); }
  table.spec th, table.spec td { padding: var(--spacing-cell, 0.45em 0.7em); border: 1px solid var(--color-border); text-align: left; text-indent: 0; }
  table.spec th { background: var(--color-highlight); font-family: var(--ff-heading); font-weight: var(--fw-bold); }
  table.spec caption { caption-side: top; text-align: left; font-size: var(--fs-small); color: var(--color-muted); padding-bottom: var(--spacing-caption, 0.4em); }

  p.frame { font-family: var(--ff-mono); font-size: var(--fs-small); background: var(--color-highlight); border-left: 3px solid var(--color-primary); padding: var(--spacing-frame-pad, 6px 10px); margin: var(--spacing-frame-margin, 0.6em 0); text-indent: 0; word-break: break-all; }

  p.note { border-left: 3px solid var(--color-warning); background: var(--color-highlight); padding: var(--spacing-frame-pad, 6px 10px); text-indent: 0; margin: var(--spacing-frame-margin, 0.6em 0); }
'''

CN_NUM = ['一','二','三','四','五','六','七','八','九','十','十一','十二','十三','十四','十五','十六']

def esc(s):
    """对字符串 s 做 HTML 转义，仅替换 &、<、> 三个字符并返回结果。"""
    return s.replace('&','&amp;').replace('<','&lt;').replace('>','&gt;')

def inline(s):
    """把 Markdown 行内标记转 HTML：先转义，再把行内代码转 <code>、粗体转 <strong>。"""
    s = esc(s)
    s = re.sub(r'`([^`]+)`', r'<code>\1</code>', s)
    s = re.sub(r'\*\*([^*]+)\*\*', r'<strong>\1</strong>', s)
    return s

def parse_md(path):
    """把工程版 md 解析为块列表: (kind, text)
    kind: h2 / h3 / table(多行文本) / code / note / para"""
    blocks = []
    lines = io.open(path, encoding='utf-8').read().splitlines()
    i, n = 0, len(lines)
    while i < n:
        ln = lines[i]
        if ln.startswith('## '):
            blocks.append(('h2', ln[3:].strip())); i += 1
        elif ln.startswith('### '):
            blocks.append(('h3', ln[4:].strip())); i += 1
        elif ln.startswith('|'):
            j = i
            while j < n and lines[j].startswith('|'):
                j += 1
            rows = [r for r in lines[i:j] if not re.match(r'^\|[\s\-:|]+\|$', r.strip())]
            blocks.append(('table', rows)); i = j
        elif ln.startswith('```'):
            j = i + 1
            buf = []
            while j < n and not lines[j].startswith('```'):
                buf.append(lines[j]); j += 1
            blocks.append(('code', buf)); i = j + 1
        elif ln.startswith('> '):
            blocks.append(('note', ln[2:].strip())); i += 1
        elif ln.strip() in ('', '---'):
            i += 1
        else:
            blocks.append(('para', ln.strip())); i += 1
    return blocks

def gen_html(blocks, customer, title, subtitle, version_line, intro):
    """customer=True 时剔除 0x94 / 承载层 / 内部模组协议相关内容并重排编号"""
    # ---- 过滤 ----
    flt = []
    skip_h2 = False
    skip_h3 = False
    for kind, payload in blocks:
        if kind == 'h2':
            skip_h2 = customer and ('承载层' in payload or '内部模组串口协议' in payload)
            skip_h3 = False                     # 新的一章，小节跳过状态复位
            if skip_h2:
                continue
            flt.append((kind, payload))
        elif kind == 'h3':
            # 客户版：整个 0x94 小节（含标题下的正文/表格）一律剔除。
            # 只跳过标题会留下孤立表格（曾导致客户版残留 0x94 子命令表）。
            skip_h3 = (not skip_h2) and customer and ('0x94' in payload)
            if skip_h2 or skip_h3:
                continue
            flt.append((kind, payload))
        else:
            if skip_h2 or skip_h3:
                continue
            text = payload if isinstance(payload, str) else None
            if customer and text is not None and '0x94' in text:
                continue
            if customer and isinstance(payload, list):
                payload = [r for r in payload if '0x94' not in r]
                if not payload:
                    continue
            flt.append((kind, payload))
    # 顶层引言块（> 开头的版本说明）已由 parse 归为 note；客户版剔除含"工程版"的
    if customer:
        flt = [(k, p) for (k, p) in flt
               if not (k == 'note' and ('工程版' in p or '适用：' in p))]

    # ---- 重排编号（客户版）；工程版保留原编号 ----
    out = []
    h2n = 0
    h3n = 0
    for kind, payload in flt:
        if kind == 'h2':
            h2n += 1; h3n = 0
            t = re.sub(r'^\d+\.\s*', '', payload) if customer else \
                re.sub(r'^(\d+)\.\s*', lambda m: CN_NUM[h2n-1] + '、', payload)
            if customer:
                if t.startswith('附'):
                    t = t                      # 附录标题不加序号
                else:
                    t = CN_NUM[h2n-1] + '、' + t
            out.append(('h2', t))
        elif kind == 'h3':
            h3n += 1
            t = re.sub(r'^\d+\.\d+\s*', '', payload)
            if customer:
                t = '（%s）%s' % (CN_NUM[h3n-1], t)
            out.append(('h3', t))
        else:
            out.append((kind, payload))

    # 标题统一做 HTML 转义（原 payload 可能含 -> 等符号）
    out = [(k, inline(v) if k in ('h2', 'h3') else v) for (k, v) in out]

    # ---- 组 HTML ----
    h = [u'<!DOCTYPE html>\n<html lang="zh-CN">\n<head>\n  <meta charset="UTF-8">\n',
         u'  <meta name="viewport" content="width=device-width, initial-scale=1.0">\n',
         u'  <meta name="docx-page-size" content="A4">\n  <title>%s</title>\n' % title,
         u'  <style>\n', CSS, u'  </style>\n</head>\n<body>\n\n']
    h.append(u'''<section role="cover">
  <div class="cover-inner">
    <p class="cover-category">技术文档 · 通讯协议</p>
    <p class="cover-title">氡气检测工装通讯协议</p>
    <p class="cover-subtitle">%s</p>
    <p class="cover-meta">%s</p>
  </div>
</section>
''' % (subtitle, version_line))

    # 目录
    h.append(u'<section role="cover">\n  <div class="cover-inner">\n    <nav class="doc-toc" aria-label="文档目录">\n      <p class="toc-title">目 录</p>\n      <ol class="toc-list">\n')
    idx = 0
    for kind, text in out:
        if kind == 'h2':
            idx += 1
            h.append(u'        <li><a href="#sec-%d">%s</a>\n          <ol>\n' % (idx, text))
            # 找到该 h2 下的 h3
            sub = 0
            for k2, t2 in out:
                pass
        # 占位，稍后统一生成
    # 重新线性生成目录（简单两遍扫描）
    toc = []
    for i2, (kind, text) in enumerate(out):
        if kind == 'h2':
            subs = []
            for k2, t2 in out[i2+1:]:
                if k2 == 'h2':
                    break
                if k2 == 'h3':
                    subs.append(t2)
            toc.append((text, subs))
    for i2, (text, subs) in enumerate(toc, 1):
        h.append(u'        <li><a href="#sec-%d">%s</a>\n' % (i2, text))
        if subs:
            h.append(u'          <ol>\n')
            for j2, t2 in enumerate(subs, 1):
                h.append(u'            <li><a href="#sec-%d-%d">%s</a></li>\n' % (i2, j2, t2))
            h.append(u'          </ol>\n')
        h.append(u'        </li>\n')
    h.append(u'      </ol>\n    </nav>\n  </div>\n</section>\n\n')

    # 正文
    h.append(u'<section class="report-body">\n')
    h.append(u'  <p>%s</p>\n\n' % inline(intro))
    sec = 0
    sub = 0
    for kind, payload in out:
        if kind == 'h2':
            sec += 1; sub = 0
            h.append(u'  <h2 id="sec-%d">%s</h2>\n\n' % (sec, payload))
        elif kind == 'h3':
            sub += 1
            h.append(u'  <h3 id="sec-%d-%d">%s</h3>\n\n' % (sec, sub, payload))
        elif kind == 'para':
            h.append(u'  <p>%s</p>\n\n' % inline(payload))
        elif kind == 'note':
            h.append(u'  <p class="note">%s</p>\n\n' % inline(payload))
        elif kind == 'code':
            h.append(u'  <p class="frame">%s</p>\n\n' % '<br>'.join(esc(l) for l in payload))
        elif kind == 'table':
            rows = payload
            h.append(u'  <table class="spec">\n')
            for ri, r in enumerate(rows):
                cells = [c.strip() for c in r.strip().strip('|').split('|')]
                tag = 'th' if ri == 0 else 'td'
                h.append(u'    <tr>' + ''.join('<%s>%s</%s>' % (tag, inline(c), tag) for c in cells) + u'</tr>\n')
            h.append(u'  </table>\n\n')
    h.append(u'</section>\n</body>\n</html>\n')
    return ''.join(h)

def main():
    """命令行入口：解析 docs/协议帧说明.md，生成工程版与客户版 HTML 到 docs/out，打印字节数与 0x94 残留计数。"""
    blocks = parse_md(MD)
    common_intro = (u'本文档描述氡气检测工装与上位机之间的通讯协议。上位机按本文档即可完成'
                    u'数据读取、参数配置与历史记录导出。{extra}')
    os.makedirs(OUT, exist_ok=True)

    # 工程版
    eng = gen_html(
        blocks, customer=False,
        title=u'氡气检测工装通讯协议（工程版）',
        subtitle=u'研发调试手册（BLE / USB / 调试串口通用，含内部调试命令）',
        version_line=u'文档版本 V1.0 ｜ 2026 年 11 月 20 日',
        intro=common_intro.format(extra=u'本文为<strong>工程版</strong>，额外包含 0x94 调试命令、'
                                          u'调试串口承载层与内部模组串口协议；对外交付请使用客户版。'))
    p1 = os.path.join(OUT, u'formatted-氡气检测工装通讯协议-工程版.html')
    io.open(p1, 'w', encoding='utf-8').write(eng)
    print('eng:', p1, len(eng), '0x94 count:', eng.count('0x94'))

    # 客户版
    cus = gen_html(
        blocks, customer=True,
        title=u'氡气检测工装通讯协议（客户版）',
        subtitle=u'客户联调手册（BLE / USB 通用）',
        version_line=u'文档版本 V1.0 ｜ 2026 年 11 月 20 日',
        intro=common_intro.format(extra=u'协议可通过 BLE（蓝牙）或 USB 连接使用，二者帧格式完全一致。'))
    p2 = os.path.join(OUT, u'formatted-氡气检测工装通讯协议-客户版.html')
    io.open(p2, 'w', encoding='utf-8').write(cus)
    print('cus:', p2, len(cus), '0x94 count:', cus.count('0x94'))

if __name__ == '__main__':
    main()
