#!/usr/bin/env python3
"""Writes fixtures/synthetic.jwpub and fixtures/synthetic.expected.txt.

The publication is made up, so it can live in the repository. It follows the real format:
an outer ZIP with manifest.json and a `contents` ZIP holding a SQLite database whose
Document.Content blobs are zlib-compressed, then AES-128-CBC encrypted.

Needs the `cryptography` package. Run: python3 test/jwpub/make_fixture.py
"""

import hashlib
import io
import json
import os
import random
import sqlite3
import tempfile
import zipfile
import zlib

from cryptography.hazmat.primitives import padding
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

HERE = os.path.dirname(os.path.abspath(__file__))
MASTER_XOR = bytes.fromhex("11cbb5587e32846d4c26790c633da289f66fe5842a3a585ce1bc3a294af5ada7")
NOTICE = "[unreadable]"  # must match kNotice in JwpubTest.cpp

# Dated issues carry their tag only as issueId; the key material still includes it.
PUBLICATION = {"title": "Synthetic Test Publication", "symbol": "tst27", "year": 2027, "language": 0,
               "issueId": 20270100}
KEY_MATERIAL = "0_tst27_2027_20270100"


def encrypt(plain):
    h = bytes(a ^ b for a, b in zip(hashlib.sha256(KEY_MATERIAL.encode()).digest(), MASTER_XOR))
    padder = padding.PKCS7(128).padder()
    padded = padder.update(plain) + padder.finalize()
    enc = Cipher(algorithms.AES(h[:16]), modes.CBC(h[16:])).encryptor()
    return enc.update(padded) + enc.finalize()


def write_jwpub(path, db_bytes, contents_method=zipfile.ZIP_STORED):
    """Wraps a database in the inner `contents` ZIP and the outer .jwpub ZIP."""
    inner = io.BytesIO()
    with zipfile.ZipFile(inner, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(zipfile.ZipInfo("tst27_E.db", (2026, 12, 13, 0, 0, 0)), db_bytes, zipfile.ZIP_DEFLATED)
    manifest = {"name": "tst27_E.jwpub", "hash": "0", "contentFormat": "z-a", "publication": PUBLICATION}
    outer = io.BytesIO()
    with zipfile.ZipFile(outer, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(zipfile.ZipInfo("manifest.json", (2026, 12, 13, 0, 0, 0)), json.dumps(manifest),
                   zipfile.ZIP_DEFLATED)
        z.writestr(zipfile.ZipInfo("contents", (2026, 12, 13, 0, 0, 0)), inner.getvalue(), contents_method)
    with open(path, "wb") as f:
        f.write(outer.getvalue())


def big_paragraphs():
    # Random words compress poorly, so the ciphertext spans many overflow pages.
    rng = random.Random(27)
    letters = "abcdefghijklmnopqrstuvwxyz"
    paragraphs = []
    for _ in range(300):
        words = ["".join(rng.choice(letters) for _ in range(rng.randint(2, 9))) for _ in range(12)]
        paragraphs.append(" ".join(words))
    return paragraphs


def main():
    big = big_paragraphs()
    broken = bytearray(encrypt(zlib.compress(b"<p>never shown</p>")))
    broken[-1] ^= 0xFF  # corrupts the PKCS#7 padding
    docs = [
        ("Intro", encrypt(zlib.compress(b"<p>Hello &amp; welcome</p>\n<p>Second&#8212;line</p>"))),
        ("Long chapter", encrypt(zlib.compress("".join(f"<p>{p}</p>" for p in big).encode()))),
        ("Broken", bytes(broken)),
        ("No content", None),
    ]
    # A NULL Content row is skipped entirely, title included.
    expected = (
        "Intro\nHello & welcome\nSecond\u2014line\n\n\n"
        + "Long chapter\n" + "\n".join(big) + "\n\n\n"
        + "Broken\n\n" + NOTICE + "\n\n"
    )

    with tempfile.TemporaryDirectory() as tmp:
        db_path = os.path.join(tmp, "tst27_E.db")
        db = sqlite3.connect(db_path)
        db.execute("PRAGMA page_size = 1024")
        db.execute("CREATE TABLE Document (DocumentId INTEGER PRIMARY KEY, Class TEXT, Title TEXT, Content BLOB)")
        for i, (title, content) in enumerate(docs, start=1):
            db.execute("INSERT INTO Document VALUES (?, '13', ?, ?)", (i, title, content))
        db.commit()
        db.execute("VACUUM")
        db.close()
        db_bytes = open(db_path, "rb").read()

    write_jwpub(os.path.join(HERE, "fixtures", "synthetic.jwpub"), db_bytes)
    fixtures = os.path.join(HERE, "fixtures")
    with open(os.path.join(fixtures, "synthetic.expected.txt"), "w", encoding="utf-8", newline="") as f:
        f.write(expected)
    print(f"long chapter ciphertext: {len(docs[1][1])} bytes")


if __name__ == "__main__":
    main()
