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
check("<hr>" in out and "Miditrak 9.9" in out, "a rule and the version")
check("<title>Title</title>" in out, "the title")

with open(os.path.join(root, "docs", "MANUAL.md"), encoding="utf-8") as f:
    page = md2html.convert(f.read(), "x")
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
check("<td>|" not in page and "| ---" not in page, "no table is left as text")

print("  %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
