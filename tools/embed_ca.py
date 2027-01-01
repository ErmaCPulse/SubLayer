#!/usr/bin/env python3
"""Gera src/cacert_data.h a partir de third_party/cacert/cacert.pem."""
import hashlib, pathlib
root = pathlib.Path(__file__).resolve().parent.parent
pem = (root / "third_party/cacert/cacert.pem").read_bytes()
want = (root / "third_party/cacert/cacert.pem.sha256").read_text().split()[0]
assert hashlib.sha256(pem).hexdigest() == want, "cacert.pem nao confere"
data = pem + b"\0"
rows = [",".join(map(str, data[i:i+24])) + "," for i in range(0, len(data), 24)]
(root / "src/cacert_data.h").write_text(
    "/* Gerado por tools/embed_ca.py */\nstatic const unsigned char cacert_pem[] = {\n"
    + "\n".join(rows) + "\n};\n")
