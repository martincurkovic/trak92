#!/usr/bin/env python3
"""Checks tools/md2html.py on a small sample and on the real manual (docs/MANUAL.md): every chapter in the Contents is a link to a
heading that exists, ids are unique, tables are tables, and no Markdown marks are left in the page."""
import os
import re
import sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(root, "tools"))
import md2html  # noqa: E402

failed = 0
checks = 0


def check(cond, what):
    global failed, checks
    checks += 1
    if not cond:
        failed += 1
        print("FAIL:", what)


sample = """# Title

Some **bold**, *italic*, `a<b` and [a link](http://x.y/z).

## Contents

1. First thing
2. Second thing

## 1. First thing

- one
  continued
- two

| A | B |
|---|---|
| 1 | x \\| y |

---

## 2. Second thing

#### A small heading

1. step
2. step
"""
out = md2html.convert(sample, "9.9")
check("<h1 id=\"title\">Title</h1>" in out, "h1 with an id")
check("<strong>bold</strong>" in out and "<em>italic</em>" in out, "bold and italic")
check("<code>a&lt;b</code>" in out, "code is escaped and not styled further")
check('<a href="http://x.y/z">a link</a>' in out, "a link")
check('<li><a href="#1-first-thing">First thing</a></li>' in out and '<li><a href="#2-second-thing">Second thing</a></li>' in out, "contents links")
check("<li>one continued</li>" in out, "a continuation line joins its item")
check("<th>A</th>" in out and "<td>x | y</td>" in out, "a table, with an escaped bar")
check("<hr>" in out and "Trak92 v9.9" in out, "a rule and the version")
check("<title>Title</title>" in out, "the title")
check('<h4 id="a-small-heading">A small heading</h4>' in out and "####" not in out, "a fourth-level heading is a heading, not text")

# a picture on a line of its own is embedded, and one that is missing is an error (not a broken page)
import tempfile
with tempfile.TemporaryDirectory() as tmp:
    with open(os.path.join(tmp, "p.png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\nxx")
    pic = md2html.convert("# T\n\n![A *caption*](p.png)\n\nafter\n", "", tmp)
    check('<figure><img src="data:image/png;base64,' in pic and "<figcaption>A <em>caption</em></figcaption>" in pic and "<p>after</p>" in pic, "a picture is a figure with its file inside")
    try:
        md2html.convert("![x](nope.png)\n", "", tmp)
        check(False, "a missing picture is refused")
    except SystemExit:
        check(True, "a missing picture is refused")
check('<img src="p.png"' in md2html.convert("![x](p.png)\n"), "with no folder given the address is kept as it is")

with open(os.path.join(root, "docs", "MANUAL.md"), encoding="utf-8") as f:
    manual = f.read()
page = md2html.convert(manual, "x", os.path.join(root, "docs"))
used = re.findall(r"\]\(images/([^)]+)\)", manual)
check(len(used) >= 20 and len(used) == len(set(used)), "the manual has its pictures, each once (%d)" % len(used))
check(all(os.path.isfile(os.path.join(root, "docs", "images", u)) for u in used), "every picture is a file")
check(page.count("<figure>") == len(used) and 'src="images/' not in page, "every picture is in the page")
have = set(os.listdir(os.path.join(root, "docs", "images")))
check(have == set(used), "every file in docs/images is used (%s)" % sorted(have ^ set(used)))
ids = re.findall(r'<h[123] id="([^"]*)"', page)
check(len(ids) == len(set(ids)) and "" not in ids, "heading ids are unique and not empty")
chapters = re.findall(r'<h2 id="(\d+-[^"]*)"', page)
links = re.findall(r'<li><a href="#([^"]*)">', page)
check(len(chapters) >= 15, "the manual has its chapters (%d)" % len(chapters))
check(links == chapters, "the Contents links every chapter, in order")
check(all(l in ids for l in links), "every link goes to a heading")
check(page.count("<table>") >= 10, "the manual has tables")
body = re.sub(r"<(code|style)[^>]*>.*?</\1>", "", page, flags=re.S)
check("**" not in body and "](" not in body, "no Markdown marks are left")
check(not re.search(r"(?m)^<p>#+ ", body), "no heading mark is left at the start of a paragraph")
check("<td>|" not in page and "| ---" not in page, "no table is left as text")

print("  %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
