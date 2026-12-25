#!/usr/bin/env python3
"""Create signed Gemini packages and provision publisher keys.

Requires the Python cryptography package. Keep private keys outside the repo.
"""
import argparse
import hashlib
import io
from pathlib import Path
import re
import struct
import tarfile

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa


def public_parts(key):
    if not isinstance(key, rsa.RSAPublicKey):
        raise ValueError("RSA key required")
    n = key.public_numbers()
    if n.e != 65537 or not 2048 <= key.key_size <= 4096:
        raise ValueError("Use RSA 2048-4096 with exponent 65537")
    modulus = n.n.to_bytes((n.n.bit_length() + 7) // 8, "big")
    return hashlib.sha256(modulus).digest()[:8], modulus


def provision(paths, output):
    lines, entries, seen = [], [], set()
    for i, path in enumerate(paths):
        key = serialization.load_pem_public_key(path.read_bytes())
        ident, modulus = public_parts(key)
        if ident in seen:
            raise ValueError("Duplicate publisher")
        seen.add(ident)
        def array(data):
            return ", ".join("0x%02x" % b for b in data)
        lines.append("static const unsigned char package_mod_%d[] = {%s};" % (i, array(modulus)))
        entries.append("{{%s}, package_mod_%d, sizeof(package_mod_%d)}" % (array(ident), i, i))
    lines.append("static const struct package_key package_keys[] = {%s};" % ", ".join(entries))
    lines.append("#define PACKAGE_KEY_COUNT %d" % len(entries))
    output.write_text("\n".join(lines) + "\n", encoding="ascii")


def pack(key_path, name, version, requires, files, output):
    if not re.fullmatch(r"[A-Z0-9_]{1,8}", name) or not re.fullmatch(r"[A-Za-z0-9_.-]{1,24}", version):
        raise ValueError("Use an uppercase package name up to 8 characters and a short version")
    key = serialization.load_pem_private_key(key_path.read_bytes(), password=None)
    ident, modulus = public_parts(key.public_key())
    valid = r"[A-Z0-9_-]{1,10}\.[A-Z0-9]{1,4}"
    for dep in requires:
        if not re.fullmatch(valid, dep):
            raise ValueError("Invalid dependency filename: " + dep)
    manifest_name = name + ".PKG"
    manifest = ("NAME %s\nVERSION %s\n" % (name, version) +
                "".join("REQUIRES %s\n" % dep for dep in requires)).encode("ascii")
    members = [(manifest_name, manifest)]
    used = {manifest_name}
    for path in files:
        filename = path.name.upper()
        if not re.fullmatch(valid, filename) or filename in used or len(filename) > 15:
            raise ValueError("Invalid or duplicate filename: " + filename)
        used.add(filename)
        members.append((filename, path.read_bytes()))
    if len(members) > 64:
        raise ValueError("Too many package members")
    stream = io.BytesIO()
    with tarfile.open(fileobj=stream, mode="w", format=tarfile.USTAR_FORMAT) as archive:
        for filename, data in members:
            info = tarfile.TarInfo(filename)
            info.size = len(data)
            info.mode = 0o644
            archive.addfile(info, io.BytesIO(data))
    body = stream.getvalue()
    header = b"GPK1" + ident + struct.pack(">IH", len(body), len(modulus))
    signature = key.sign(header + body, padding.PKCS1v15(), hashes.SHA256())
    output.write_bytes(header + signature + body)


def main():
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="command", required=True)
    trust = commands.add_parser("trust")
    trust.add_argument("--public-key", type=Path, action="append", required=True)
    trust.add_argument("--output", type=Path, required=True)
    build = commands.add_parser("pack")
    build.add_argument("--key", type=Path, required=True)
    build.add_argument("--name", required=True)
    build.add_argument("--version", required=True)
    build.add_argument("--requires", action="append", default=[])
    build.add_argument("--output", type=Path, required=True)
    build.add_argument("files", nargs="+", type=Path)
    args = parser.parse_args()
    if args.command == "trust":
        provision(args.public_key, args.output)
    else:
        pack(args.key, args.name, args.version, args.requires, args.files, args.output)


if __name__ == "__main__":
    main()
