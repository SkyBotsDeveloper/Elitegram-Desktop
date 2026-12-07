"""Save and verify an authenticated, encrypted profile snapshot."""

from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tarfile
from tempfile import NamedTemporaryFile


SEGMENT_SIZE = 128 * 1024 * 1024


def inventory(root):
    entries = {}
    pending = [root]
    while pending:
        directory = pending.pop()
        with os.scandir(directory) as iterator:
            for item in iterator:
                info = item.stat(follow_symlinks=False)
                if info.st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                    raise ValueError("The profile contains a reparse point.")
                path = Path(item.path)
                name = path.relative_to(root).as_posix()
                is_directory = item.is_dir(follow_symlinks=False)
                if is_directory:
                    pending.append(path)
                elif not item.is_file(follow_symlinks=False):
                    raise ValueError("The profile contains an unsupported entry.")
                entries[name] = (
                    is_directory,
                    0 if is_directory else info.st_size,
                    0 if is_directory else info.st_mtime_ns,
                )
    return entries


def copy_verified(source, destination, entries, resume):
    copied = inventory(destination) if resume and destination.is_dir() else {}
    if any(name not in entries or entries[name][0] != item[0] for name, item in copied.items()):
        raise ValueError("The partial acceptance copy contains unexpected entries.")
    destination.mkdir(exist_ok=resume)
    ordered = sorted(entries.items())
    for name, (directory, _, _) in ordered:
        if directory:
            (destination / name).mkdir(exist_ok=resume)

    def copy_entry(item):
        name, (directory, size, modified) = item
        path = destination / name
        entry = {"Path": name, "Directory": directory, "Length": size}
        if not directory:
            digest = hashlib.sha256()
            with (source / name).open("rb") as original:
                if name in copied and copied[name][1] == size:
                    digest = hashlib.file_digest(original, "sha256")
                    with path.open("rb") as existing:
                        same = hashlib.file_digest(existing, "sha256").digest() == digest.digest()
                    if same:
                        entry["SHA256"] = digest.hexdigest().upper()
                        return entry
                    original.seek(0)
                    digest = hashlib.sha256()
                with NamedTemporaryFile(dir=path.parent, prefix=".elitegram-copy-", delete=False) as copy:
                    temporary = Path(copy.name)
                    while data := original.read(1024 * 1024):
                        digest.update(data)
                        copy.write(data)
                try:
                    if temporary.stat().st_size != size:
                        raise ValueError("Profile file length changed during copying.")
                    os.utime(temporary, ns=(modified, modified))
                    temporary.replace(path)
                finally:
                    temporary.unlink(missing_ok=True)
            entry["SHA256"] = digest.hexdigest().upper()
        return entry

    with ThreadPoolExecutor(max_workers=8) as pool:
        manifest = list(pool.map(copy_entry, ordered, buffersize=128))
    if inventory(source) != entries:
        raise ValueError("Profile inventory changed during copying.")
    return manifest


def hash_file(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def snapshot_manifest(source, destination, entries):
    copied = inventory(destination)
    if {name: data[:2] for name, data in copied.items()} != {
        name: data[:2] for name, data in entries.items()
    }:
        raise ValueError("The acceptance copy is incomplete.")

    def source_entry(item):
        name, (directory, size, _) = item
        entry = {"Path": name, "Directory": directory, "Length": size}
        if not directory:
            source_hash = hash_file(source / name)
            if hash_file(destination / name) != source_hash:
                raise ValueError("The acceptance copy differs from the approved source.")
            entry["SHA256"] = source_hash.upper()
        return entry

    with ThreadPoolExecutor(max_workers=8) as pool:
        manifest = list(pool.map(source_entry, sorted(entries.items()), buffersize=128))
    if inventory(source) != entries:
        raise ValueError("Source changed while verifying a resumed backup.")
    return manifest


class EncryptedSegments:
    def __init__(self, output, certificate, key):
        self.output = output
        self.certificate = str(certificate)
        self.key = str(key)
        self.parts = []
        self.buffer = bytearray()
        self.index = 0

    def write(self, data):
        self.buffer.extend(data)
        if len(self.buffer) >= SEGMENT_SIZE:
            self.flush()
        return len(data)

    def flush(self):
        if not self.buffer:
            return
        part = self.output / f"profile-{len(self.parts) + 1:04d}.cms"
        temporary = part.with_suffix(".partial")
        if part.exists() or temporary.exists():
            raise ValueError("A profile part destination already exists.")
        subprocess.run([
            "openssl", "cms", "-encrypt", "-binary", "-aes-256-gcm", "-outform",
            "DER", "-out", str(temporary), self.certificate,
        ], input=self.buffer, stderr=subprocess.DEVNULL, check=True)
        with temporary.open("rb+") as file:
            os.fsync(file.fileno())
        temporary.rename(part)
        self.parts.append(part)
        self.buffer.clear()

    def read(self, size):
        while len(self.buffer) < size and self.index < len(self.parts):
            self.buffer.extend(self.decrypt(self.parts[self.index]))
            self.index += 1
        data = bytes(self.buffer[:size])
        del self.buffer[:size]
        return data

    def decrypt(self, part):
        return subprocess.check_output([
            "openssl", "cms", "-decrypt", "-binary", "-inform", "DER",
            "-in", str(part), "-recip", self.certificate,
            "-inkey", self.key, "-passin", "env:ELITEGRAM_PROFILE_BACKUP_PASSWORD",
        ], stderr=subprocess.DEVNULL)


def write_suffix(segments, root, expected, manifest, boundary):
    position = 0

    def write(data):
        omitted = min(len(data), max(0, boundary - position))
        if omitted < len(data):
            segments.write(data[omitted:])
        return len(data)

    with tarfile.open(fileobj=io.BytesIO(), mode="w|") as template:
        for name in sorted(expected):
            path = root / name.removeprefix("tdata/")
            info = template.gettarinfo(str(path), name)
            position += write(info.tobuf(template.format, template.encoding, template.errors))
            omitted = min(info.size, max(0, boundary - position))
            position += omitted
            if info.isreg() and omitted < info.size:
                with path.open("rb") as file:
                    file.seek(omitted)
                    remaining = info.size - omitted
                    while remaining:
                        data = file.read(min(1024 * 1024, remaining))
                        if not data:
                            raise ValueError("The acceptance copy changed.")
                        position += write(data)
                        remaining -= len(data)
            position += write(bytes(-info.size % tarfile.BLOCKSIZE))
        index = tarfile.TarInfo("tdata-sha256.json")
        index.size = len(manifest)
        position += write(index.tobuf(template.format, template.encoding, template.errors))
        position += write(manifest)
        position += write(bytes(-len(manifest) % tarfile.BLOCKSIZE))
        position += write(bytes(2 * tarfile.BLOCKSIZE))
        position += write(bytes(-position % tarfile.RECORDSIZE))
    if position < boundary:
        raise ValueError("The resumed backup prefix exceeds the archive.")


def existing_segments(destination, certificate, key):
    parts_dir = destination.with_name(destination.name + ".incomplete")
    segments = EncryptedSegments(parts_dir, certificate, key)
    segments.parts = sorted(parts_dir.iterdir())
    if any(part.name != f"profile-{index:04d}.cms" for index, part in enumerate(segments.parts, 1)):
        raise ValueError("The encrypted backup prefix is incomplete.")
    boundary = 0
    for part in segments.parts:
        try:
            boundary += len(segments.decrypt(part))
        except subprocess.CalledProcessError as error:
            raise ValueError(f"Encrypted backup part {part.name} failed authentication.") from error
    return segments, boundary


def seal(root, entries, certificate, key, destination, resume=None):
    expected_manifest = json.dumps(entries, separators=(",", ":")).encode("utf-8")
    expected = {
        "tdata/" + item["Path"].replace("\\", "/"): (
            item["Directory"], item.get("SHA256"), item["Length"]
        )
        for item in entries
    }
    incomplete = destination.with_name(destination.name + ".incomplete")
    if destination.exists() or (incomplete.exists() and resume is None):
        raise ValueError("The encrypted backup destination already exists.")
    if resume is None:
        incomplete.mkdir()
        resume = EncryptedSegments(incomplete, certificate, key), 0
    segments, boundary = resume
    write_suffix(segments, root, expected, expected_manifest, boundary)
    segments.flush()
    segments.index = 0
    seen = set()
    with tarfile.open(fileobj=segments, mode="r|") as archive:
        for record in archive:
            if record.name in seen:
                raise ValueError("Duplicate profile backup entry.")
            seen.add(record.name)
            if record.name == "tdata-sha256.json":
                if not record.isfile() or archive.extractfile(record).read() != expected_manifest:
                    raise ValueError("Encrypted manifest verification failed.")
                continue
            directory, digest, length = expected[record.name]
            if directory:
                if not record.isdir():
                    raise ValueError("Encrypted directory verification failed.")
            elif (not record.isfile() or record.size != length
                    or hashlib.file_digest(archive.extractfile(record), "sha256").hexdigest().upper() != digest):
                raise ValueError("Encrypted file verification failed.")
    while segments.read(1024 * 1024):
        pass
    if seen != expected.keys() | {"tdata-sha256.json"}:
        raise ValueError("Encrypted backup inventory failed.")
    (incomplete / "SHA256SUMS.txt").write_text(
        "".join(f"{hash_file(part)}  {part.name}\n" for part in segments.parts), encoding="ascii"
    )
    incomplete.rename(destination)


def main():
    command, source, *paths = sys.argv[1:]
    source = Path(source)
    entries = inventory(source)
    files = [size for directory, size, _ in entries.values() if not directory]
    if not files:
        raise ValueError("The profile is empty.")
    if command == "stats":
        print(json.dumps({"Files": len(files), "Bytes": sum(files)}))
    elif command in {"snapshot", "resume"}:
        copy, certificate, key, destination = map(Path, paths)
        manifest = copy_verified(source, copy, entries, resume=(command == "resume"))
        seal(copy, manifest, certificate, key, destination)
    elif command == "resume-seal":
        copy, certificate, key, destination = map(Path, paths)
        resume = existing_segments(destination, certificate, key)
        manifest = snapshot_manifest(source, copy, entries)
        seal(copy, manifest, certificate, key, destination, resume=resume)
    else:
        raise ValueError("Unknown profile snapshot operation.")


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        if str(error).startswith(("Encrypted backup part ", "The acceptance copy", "Source changed")):
            print(str(error), file=sys.stderr)
        sys.exit("Encrypted profile backup verification failed. No verified backup was created.")
    except (OSError, tarfile.TarError, KeyError, subprocess.CalledProcessError):
        sys.exit("Encrypted profile backup verification failed. No verified backup was created.")
