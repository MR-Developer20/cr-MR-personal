#!/usr/bin/env python3
"""Writes fixtures/dated.jwpub: a made-up workbook with a DatedText table.

fixtures/dated_packed.jwpub is the same workbook with a compressed `contents` entry.

Each DatedText row covers FirstDateOffset..LastDateOffset (YYYYMMDD) and has its own
zlib-then-AES Content, like the daily-text and meeting-workbook publications. Rows are
stored out of date order so the lookup cannot rely on table order.

Needs the `cryptography` package. Run: python3 test/jwpub/make_dated_fixture.py
"""

import os
import sqlite3
import tempfile
import zipfile
import zlib

from make_fixture import HERE, encrypt, write_jwpub

WEEK2 = ('<header><h1 class="x" id="p1"><strong>JANUARY 11-17</strong></h1></header>'
         '<div class="bodyTxt"><p id="p3" data-pid="3">Song 1 &amp; Prayer<br>(1&#160;min.)</p>'
         '<div id="f1"><figure><img src="jwpub-media://a.jpg" alt="x > y" /></figure></div>'
         '<ul><li><p>Question?</p><label for="t">Your answer</label><textarea id="t"></textarea></li></ul>'
         '<p><a href="jwpub://b/1">Eze 12:1</a> <em>w22.11</em></p></div>')


def main():
    rows = [
        # (first, last, html)
        (20270111, 20270117, WEEK2.encode()),
        (20270104, 20270110, b"<p>Week one</p>"),
        (20270201, 20270207, b"<p>February</p>"),
    ]
    with tempfile.TemporaryDirectory() as tmp:
        db_path = os.path.join(tmp, "tst27_E.db")
        db = sqlite3.connect(db_path)
        db.execute("CREATE TABLE Document (DocumentId INTEGER PRIMARY KEY, Title TEXT, Content BLOB)")
        db.execute("CREATE TABLE DatedText (DatedTextId INTEGER PRIMARY KEY, DocumentId INTEGER, Link TEXT, "
                   "FirstDateOffset DATE, LastDateOffset DATE, Caption TEXT, Content BLOB)")
        for i, (first, last, html) in enumerate(rows, start=1):
            db.execute("INSERT INTO DatedText VALUES (?, ?, '', ?, ?, '', ?)",
                       (i, i, first, last, encrypt(zlib.compress(html))))
        db.commit()
        db.close()
        db_bytes = open(db_path, "rb").read()
    out = os.path.join(HERE, "fixtures", "dated.jwpub")
    write_jwpub(out, db_bytes)
    write_jwpub(os.path.join(HERE, "fixtures", "dated_packed.jwpub"), db_bytes, zipfile.ZIP_DEFLATED)
    print(f"dated.jwpub: {os.path.getsize(out)} bytes")


if __name__ == "__main__":
    main()
