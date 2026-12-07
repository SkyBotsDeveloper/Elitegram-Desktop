"""Prepare and verify an offline-signed Elitegram Desktop update offer."""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import time


MAX_IMAGE = 320 * 1024 * 1024
MAX_MANIFEST = 64 * 1024
ED25519_SPKI_PREFIX = bytes.fromhex("302a300506032b6570032100")


def version(text):
    if not re.fullmatch(r"(0|[1-9][0-9]{0,9})(\.(0|[1-9][0-9]{0,9})){2}", text):
        raise ValueError("Product version must be three canonical decimal components.")
    value = tuple(int(part) for part in text.split("."))
    if any(part > 2_147_483_647 for part in value):
        raise ValueError("Product version component is out of range.")
    return value


def image(path):
    with path.open("rb") as file:
        header = file.read(64)
        if len(header) != 64 or header[:2] != b"MZ":
            raise ValueError("Input is not a Windows executable.")
        offset = struct.unpack_from("<I", header, 60)[0]
        file.seek(offset)
        pe = file.read(26)
        if offset < 64 or len(pe) != 26 or pe[:6] != b"PE\0\0\x64\x86" or pe[24:26] != b"\x0b\x02":
            raise ValueError("Input requires a Windows x64 PE32+ image.")
        file.seek(0)
        sha = hashlib.sha256()
        size = 0
        while chunk := file.read(1024 * 1024):
            size += len(chunk)
            if size > MAX_IMAGE:
                raise ValueError("Executable exceeds the update size limit.")
            sha.update(chunk)
    return sha.hexdigest(), size


def manifest(args):
    if version(args.version) <= version(args.previous_version):
        raise ValueError("Update version must increase.")
    if args.issued <= 0 or args.expires <= args.issued:
        raise ValueError("Invalid release lifetime.")
    previous_sha, _ = image(args.previous_exe)
    sha, size = image(args.next_exe)
    if sha == previous_sha:
        raise ValueError("The update executable must differ from the previous one.")
    body = json.dumps({
        "format": 2,
        "project": "SkyBotsDeveloper/Elitegram-Desktop",
        "channel": "stable",
        "target": "windows-x64",
        "from": args.previous_version,
        "version": args.version,
        "issued": args.issued,
        "expires": args.expires,
        "size": size,
        "sha256": sha,
        "previous_sha256": previous_sha,
        "notes": args.notes.read_text(encoding="utf-8"),
    }, ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode("utf-8")
    if len(body) > MAX_MANIFEST:
        raise ValueError("Manifest is too large.")
    with args.output.open("xb") as output:
        output.write(body)


def seal(args):
    if not re.fullmatch(r"[0-9a-f]{64}", args.public_key) or set(args.public_key) == {"0"}:
        raise ValueError("Expected the approved raw Ed25519 public key in lowercase hex.")
    with args.manifest.open("rb") as file:
        body = file.read(MAX_MANIFEST + 1)
    with args.signature.open("rb") as file:
        signature = file.read(65)
    if not body or len(body) > MAX_MANIFEST or len(signature) != 64:
        raise ValueError("Manifest or detached signature length is invalid.")
    with tempfile.TemporaryDirectory(prefix="elitegram-manifest-") as temp:
        directory = Path(temp)
        public_key = directory / "release-public.der"
        signed_body = directory / "manifest"
        detached = directory / "signature"
        public_key.write_bytes(ED25519_SPKI_PREFIX + bytes.fromhex(args.public_key))
        signed_body.write_bytes(body)
        detached.write_bytes(signature)
        verified = subprocess.run([
            args.openssl, "pkeyutl", "-verify", "-rawin", "-pubin", "-keyform", "DER",
            "-inkey", str(public_key), "-in", str(signed_body), "-sigfile", str(detached),
        ], capture_output=True)
        if verified.returncode:
            raise ValueError("Manifest signature does not match the approved public pin.")
    metadata = json.loads(body)
    expected = {
        "format": 2, "project": "SkyBotsDeveloper/Elitegram-Desktop",
        "channel": "stable", "target": "windows-x64",
    }
    if (any(metadata.get(key) != value for key, value in expected.items())
        or version(metadata["version"]) <= version(metadata["from"])
        or not 0 < metadata["issued"] <= int(time.time()) < metadata["expires"]
        or (metadata["sha256"], metadata["size"]) != image(args.next_exe)
        or metadata["previous_sha256"] != image(args.previous_exe)[0]
        or metadata["sha256"] == metadata["previous_sha256"]):
        raise ValueError("Signed metadata does not match the authorized release images.")
    with args.output.open("x", encoding="utf-8", newline="\n") as output:
        json.dump({
            "manifest": base64.b64encode(body).decode("ascii"),
            "signature": base64.b64encode(signature).decode("ascii"),
        }, output, separators=(",", ":"))
        output.write("\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    inspect = commands.add_parser("check-image")
    inspect.add_argument("executable", type=Path)
    inspect.set_defaults(run=lambda args: image(args.executable))
    prepare = commands.add_parser("prepare")
    prepare.add_argument("--previous-version", required=True)
    prepare.add_argument("--version", required=True)
    prepare.add_argument("--issued", type=int, required=True)
    prepare.add_argument("--expires", type=int, required=True)
    prepare.add_argument("--notes", type=Path, required=True)
    prepare.set_defaults(run=manifest)
    finish = commands.add_parser("seal")
    finish.add_argument("--manifest", type=Path, required=True)
    finish.add_argument("--signature", type=Path, required=True)
    finish.add_argument("--public-key", required=True)
    finish.add_argument("--openssl", default="openssl")
    finish.set_defaults(run=seal)
    for command in (prepare, finish):
        command.add_argument("--previous-exe", type=Path, required=True)
        command.add_argument("--next-exe", type=Path, required=True)
        command.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        args.run(args)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
