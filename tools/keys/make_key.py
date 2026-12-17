#!/usr/bin/env python3
"""Make a PES 2018 launcher key file (JPCPhone.key) signed with the owner's private key.

    python3 tools/keys/make_key.py --init signing-private.pem     # once: a new key pair
    python3 tools/keys/make_key.py signing-private.pem "ToTo" [--expires 2027-12-31] [-o JPCPhone.key]

The private key never goes in this repository. The app holds only the public key
(runtime/ios/license.h) and refuses PLAY without a key file whose signature checks out.
The signature is ECDSA P-256 over SHA-256 of the first three lines, as iOS's
Security framework verifies it.
"""
import argparse, base64, datetime, sys
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("private")
    ap.add_argument("name", nargs="?")
    ap.add_argument("--init", action="store_true")
    ap.add_argument("--expires", default="never")
    ap.add_argument("-o", "--out", default="JPCPhone.key")
    a = ap.parse_args()
    if a.init:
        key = ec.generate_private_key(ec.SECP256R1())
        open(a.private, "wb").write(key.private_bytes(serialization.Encoding.PEM,
            serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
        point = key.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
        print("public key for runtime/ios/license.h:", base64.b64encode(point).decode())
        return
    if not a.name or "\n" in a.name:
        sys.exit("give the holder's name (one line)")
    if a.expires != "never":
        datetime.date.fromisoformat(a.expires)
    key = serialization.load_pem_private_key(open(a.private, "rb").read(), None)
    body = f"PES2018 key v1\nname: {a.name}\nexpires: {a.expires}"
    sig = key.sign(body.encode(), ec.ECDSA(hashes.SHA256()))
    open(a.out, "w").write(body + "\nsig: " + base64.b64encode(sig).decode() + "\n")
    print("wrote", a.out)

if __name__ == "__main__":
    main()
