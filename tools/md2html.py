#!/usr/bin/env python3
"""Turns docs/MANUAL.md into one self-contained HTML page (its style is inside it), so the manual can sit beside the app
and open in any browser, and be printed to a PDF from there. Standard library only.

    python3 -I tools/md2html.py docs/MANUAL.md build/Trak92-Manual.html [version]

It reads the small part of Markdown the manual uses: # ## ### #### headings, paragraphs, - and 1. lists (one level of
continuation lines), pipe tables, --- rules, **bold**, *italic*, `code`, and [text](url). Headings get ids, and the numbered
list of chapters under "Contents" is turned into links to them.
"""
import base64
import html
import os
import re
import sys

CSS = """
:root { color-scheme: light dark; }
body { font: 16px/1.55 -apple-system, "Helvetica Neue", Helvetica, Arial, sans-serif; max-width: 46rem; margin: 2rem auto; padding: 0 1.2rem; color: #111; background: #fff; }
h1 { font-size: 2rem; border-bottom: 3px solid #111; padding-bottom: .3rem; }
h2 { font-size: 1.5rem; margin-top: 2.4rem; border-bottom: 1px solid #888; padding-bottom: .2rem; }
h3 { font-size: 1.15rem; margin-top: 1.6rem; }
h4 { font-size: 1rem; margin-top: 1.3rem; }
code { font: .9em Menlo, Consolas, monospace; background: #eee; padding: 0 .25em; border-radius: 3px; }
table { border-collapse: collapse; margin: 1rem 0; width: 100%; font-size: .95rem; }
th, td { border: 1px solid #999; padding: .3rem .55rem; text-align: left; vertical-align: top; }
th { background: #e4e4e4; }
hr { border: 0; border-top: 1px solid #aaa; margin: 2rem 0; }
li { margin: .2rem 0; }
nav ol { columns: 2; }
figure { margin: 1.2rem 0; text-align: center; }
figure img { max-width: 100%; height: auto; image-rendering: pixelated; border: 1px solid #888; }
figcaption { font-size: .9rem; color: #555; margin-top: .3rem; }
@media (prefers-color-scheme: dark) {
  figcaption { color: #aaa; }
  body { color: #e8e8e8; background: #1c1c1c; } h1 { border-color: #e8e8e8; } code { background: #333; } th { background: #333; } th, td { border-color: #666; } a { color: #8ab4ff; }
}
@media print {
  body { max-width: none; margin: 0; font-size: 10.5pt; } h2 { break-before: page; } h2#contents { break-before: auto; } h2, h3, h4 { break-after: avoid; } table, li, figure { break-inside: avoid; }
  a { color: inherit; text-decoration: none; } nav ol { columns: 2; } :root { color-scheme: light; }
}
"""


def slug(text):
    s = re.sub(r"[^a-z0-9 -]", "", re.sub(r"<[^>]+>", "", text).lower()).strip()
    return re.sub(r"[ -]+", "-", s)


def inline(text):
    parts = re.split(r"(`[^`]+`)", text)
    out = []
    for i, p in enumerate(parts):
        if i % 2:
            out.append("<code>%s</code>" % html.escape(p[1:-1]))
            continue
        p = html.escape(p, quote=False)
        p = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", p)
        p = re.sub(r"(?<![\w*])\*(?!\s)(.+?)(?<!\s)\*(?![\w*])", r"<em>\1</em>", p)
        p = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", r'<a href="\2">\1</a>', p)
        out.append(p)
    return "".join(out)


def cells(line):
    line = line.strip()
    if line.startswith("|"):
        line = line[1:]
    if line.endswith("|"):
        line = line[:-1]
    return [c.strip().replace("\\|", "|") for c in re.split(r"(?<!\\)\|", line)]


def convert(md, version="", base=None):
    lines = md.split("\n")
    body = []
    heads = []          # (level, text, id)
    i = 0
    n = len(lines)
    while i < n:
        line = lines[i]
        if not line.strip():
            i += 1
            continue
        m = re.match(r"^(#{1,4}) +(.*)$", line)
        if m:
            level, text = len(m.group(1)), m.group(2).strip()
            hid = slug(text)
            taken = {h[2] for h in heads}
            stem, k = hid, 2
            while hid in taken:                                              # two headings of one name: the later one gets -2
                hid = "%s-%d" % (stem, k)
                k += 1
            heads.append((level, text, hid))
            body.append('<h%d id="%s">%s</h%d>' % (level, hid, inline(text), level))
            i += 1
        elif re.match(r"^-{3,}\s*$", line):
            body.append("<hr>")
            i += 1
        elif re.match(r"^!\[[^\]]*\]\([^)]+\)\s*$", line):                       # a picture on a line of its own: embedded, so the page stays one file
            m = re.match(r"^!\[([^\]]*)\]\(([^)]+)\)", line)
            caption, ref = m.group(1), m.group(2)
            if base is not None:
                path = os.path.join(base, ref)
                if not os.path.isfile(path):
                    raise SystemExit("md2html: the picture %s is not there" % path)
                with open(path, "rb") as f:
                    src = "data:image/png;base64," + base64.b64encode(f.read()).decode("ascii")
            else:
                src = ref
            body.append('<figure><img src="%s" alt="%s"><figcaption>%s</figcaption></figure>' % (src, html.escape(caption, quote=True), inline(caption)))
            i += 1
        elif line.startswith("|") and i + 1 < n and re.match(r"^\|[\s:|-]+\|?\s*$", lines[i + 1]):
            head = cells(line)
            i += 2
            rows = []
            while i < n and lines[i].startswith("|"):
                rows.append(cells(lines[i]))
                i += 1
            t = ["<table>", "<thead><tr>" + "".join("<th>%s</th>" % inline(c) for c in head) + "</tr></thead>", "<tbody>"]
            for r in rows:
                r = (r + [""] * len(head))[:len(head)]
                t.append("<tr>" + "".join("<td>%s</td>" % inline(c) for c in r) + "</tr>")
            t.append("</tbody></table>")
            body.append("\n".join(t))
        elif re.match(r"^(\d+\.|-) ", line):
            ordered = line[0].isdigit()
            items = []
            while i < n and lines[i].strip() and (re.match(r"^(\d+\.|-) ", lines[i]) or lines[i].startswith("   ") or lines[i].startswith("  ")):
                if re.match(r"^(\d+\.|-) ", lines[i]):
                    items.append(re.sub(r"^(\d+\.|-) +", "", lines[i]).strip())
                else:
                    items[-1] += " " + lines[i].strip()
                i += 1
            tag = "ol" if ordered else "ul"
            body.append("<%s>%s</%s>" % (tag, "".join("<li>%s</li>" % inline(x) for x in items), tag))
        else:
            para = []
            while i < n and lines[i].strip() and not re.match(r"^(#{1,3} |-{3,}\s*$|\||!\[|(\d+\.|-) )", lines[i]):
                para.append(lines[i].strip())
                i += 1
            body.append("<p>%s</p>" % inline(" ".join(para)))
    text = "\n".join(body)

    # The chapter list under "Contents" becomes links to the "## N. Title" headings.
    chapters = {}
    for level, t, hid in heads:
        m = re.match(r"^(\d+)\. +(.*)$", t)
        if level == 2 and m:
            chapters[m.group(2).strip()] = hid

    def link_toc(match):
        block = match.group(0)
        def one(li):
            name = re.sub(r"<[^>]+>", "", li.group(1)).strip()
            hid = chapters.get(name)
            return '<li><a href="#%s">%s</a></li>' % (hid, li.group(1)) if hid else li.group(0)
        return re.sub(r"<li>(.*?)</li>", one, block)

    text = re.sub(r'(?s)(?<=<h2 id="contents">Contents</h2>\n)<ol>.*?</ol>', link_toc, text)
    title = heads[0][1] if heads else "Manual"
    foot = '<p><small>Trak92 v%s</small></p>' % html.escape(version) if version else ""
    return ('<!DOCTYPE html>\n<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">'
            "<title>%s</title><style>%s</style></head><body>\n%s\n%s\n</body></html>\n") % (html.escape(title), CSS, text, foot)


def main(argv):
    if len(argv) < 3:
        sys.stderr.write(__doc__)
        return 2
    with open(argv[1], encoding="utf-8") as f:
        md = f.read()
    out = convert(md, argv[3] if len(argv) > 3 else "", os.path.dirname(os.path.abspath(argv[1])))
    with open(argv[2], "w", encoding="utf-8") as f:
        f.write(out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
