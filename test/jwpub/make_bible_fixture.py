#!/usr/bin/env python3
"""Writes fixtures/bible.jwpub: a made-up Bible publication with a BibleChapter table.

All 1189 chapters are present so rows are found by number as in the real files. Most share
one placeholder text; a few carry the markup that the reader has to handle.

Needs the `cryptography` package. Run: python3 test/jwpub/make_bible_fixture.py
"""

import os
import sqlite3
import tempfile
import zlib

from make_fixture import HERE, encrypt, write_jwpub

CHAPTERS = [50, 40, 27, 36, 34, 24, 21, 4, 31, 24, 22, 25, 29, 36, 10, 13, 10, 42, 150, 31, 12, 8, 66, 52, 5, 48, 12,
            14, 3, 9, 1, 4, 7, 3, 3, 3, 2, 14, 4, 28, 16, 24, 21, 28, 16, 16, 13, 6, 6, 4, 4, 5, 3, 6, 4, 3, 1, 13, 5,
            5, 3, 5, 1, 1, 1, 22]

GENESIS_1 = (
    '<p id="p2" data-pid="2" class="sb"><span id="v1-1-1-1" class="v"><span data-vlid="vl0" class="cl">'
    '<strong>1</strong> <span class="tt cl" data-rel-vlid="vl0"></span></span>First verse about A\u02b9bra\u00b7ham.'
    '<span data-mid="1" class="m">a<span class="tt m" data-rel-mid="1"></span></span></span></p>'
    '<p class="sb"><span class="v"><span data-vlid="2" class="vl">2 <span class="tt vl"></span></span>Second,'
    '<span data-fnid="1" class="fn pr">b<span id="f1" class="tt fn"></span></span> with <em>style</em>.</span></p>'
    '<div class="groupFootnote"><div id="footnote1" class="fcc fn-ref"><p>Or \u201cnote.\u201d</p></div>\n'
    '<div class="fcc fn-ref"><p>Another <em>note</em>.</p></div></div>')


def main():
    placeholder = encrypt(zlib.compress(b"<p>Placeholder</p>"))
    special = {
        (1, 1): (GENESIS_1.encode(), b"<header><h1><strong>GENESIS</strong></h1></header>", None),
        (35, 3): (b"<p>Song</p>", None, b'<p class="ss">Closing line</p>'),
        (66, 22): (b"<p>Last chapter</p>", None, None),
    }
    with tempfile.TemporaryDirectory() as tmp:
        db_path = os.path.join(tmp, "tst27_E.db")
        db = sqlite3.connect(db_path)
        db.execute("PRAGMA page_size = 1024")
        db.execute("CREATE TABLE BibleChapter (BibleChapterId INTEGER PRIMARY KEY, BookNumber INTEGER, "
                   "ChapterNumber INTEGER, Content BLOB, PreContent BLOB, PostContent BLOB)")
        for book, count in enumerate(CHAPTERS, start=1):
            for chapter in range(1, count + 1):
                blobs = [placeholder, None, None]
                if (book, chapter) in special:
                    blobs = [b and encrypt(zlib.compress(b)) for b in special[(book, chapter)]]
                db.execute("INSERT INTO BibleChapter VALUES (NULL, ?, ?, ?, ?, ?)", (book, chapter, *blobs))
        db.commit()
        db.close()
        db_bytes = open(db_path, "rb").read()
    out = os.path.join(HERE, "fixtures", "bible.jwpub")
    write_jwpub(out, db_bytes)
    print(f"bible.jwpub: {os.path.getsize(out)} bytes")


if __name__ == "__main__":
    main()
