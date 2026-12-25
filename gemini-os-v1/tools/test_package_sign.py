#!/usr/bin/env python3
"""Exercise signing and the kernel's BearSSL verifier with temporary keys."""
import os
from pathlib import Path
import subprocess
import tempfile

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa
import package_sign

ROOT = Path(__file__).resolve().parent.parent


def main():
    with tempfile.TemporaryDirectory() as temp:
        d = Path(temp)
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        private = d / "private.pem"
        private.write_bytes(key.private_bytes(serialization.Encoding.PEM,
                            serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
        public = d / "public.pem"
        public.write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,
                           serialization.PublicFormat.SubjectPublicKeyInfo))
        package_sign.provision([public], d / "keys.h")
        app = d / "HELLO.ELF"
        app.write_bytes(b"test payload")
        package_sign.pack(private, "HELLO", "1.0", [], [app], d / "good.gpk")
        bad = bytearray((d / "good.gpk").read_bytes())
        bad[-1] ^= 1
        (d / "bad.gpk").write_bytes(bad)
        (d / "verify.c").write_text("""
#include <stdio.h>
#define PACKAGE_KEYS_HEADER "keys.h"
#include "package_verify.h"
int main(int argc, char **argv) {
    static unsigned char bytes[65536];
    const unsigned char *payload;
    uint32_t length;
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    unsigned n = (unsigned)fread(bytes, 1, sizeof(bytes), f);
    fclose(f);
    return package_verify(bytes, n, &payload, &length) ? 0 : 1;
}
""", encoding="ascii")
        exe = d / ("verify.exe" if os.name == "nt" else "verify")
        bear = ROOT / "vendor/bearssl-0.6"
        sources = list((bear / "src/int").glob("i31_*.c"))
        sources += [bear / "src/rsa/rsa_i31_pub.c", bear / "src/rsa/rsa_i31_pkcs1_vrfy.c",
                    bear / "src/rsa/rsa_pkcs1_sig_unpad.c",
                    bear / "src/int/i32_div32.c", bear / "src/codec/ccopy.c",
                    bear / "src/codec/dec32be.c", bear / "src/codec/enc32be.c",
                    bear / "src/hash/sha2small.c"]
        subprocess.run(["gcc", "-I" + str(ROOT), "-I" + str(d), "-I" + str(bear / "inc"),
                        "-I" + str(bear / "src"), str(d / "verify.c"), *map(str, sources),
                        "-o", str(exe)], check=True)
        assert subprocess.run([exe, d / "good.gpk"]).returncode == 0
        assert subprocess.run([exe, d / "bad.gpk"]).returncode == 1
        print("Signed package accepted; tampered package rejected.")


if __name__ == "__main__":
    main()
