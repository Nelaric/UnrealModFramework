# Copyright (c) 2026 Nelaric Contributors
"""Read and write UMFMOD v0 test archives and import the pinned v5 test release."""

import hashlib
import json
import struct
from dataclasses import dataclass
from pathlib import Path

from .TestContext import expect_equal, require


@dataclass(frozen=True)
class Target:
    platform: str
    architecture: str
    cook: str
    library: str

    @property
    def name(self):
        return f"{self.platform}-{self.architecture}"


TARGETS = (
    Target("Win64", "x64", "Windows", ".dll"),
    Target("Win64", "arm64", "Windows", ".dll"),
    Target("Linux", "x64", "Linux", ".so"),
    Target("LinuxArm64", "arm64", "LinuxArm64", ".so"),
    Target("Mac", "x64", "Mac", ".dylib"),
    Target("Mac", "arm64", "Mac", ".dylib"),
)
TARGET_NAMES = tuple(target.name for target in TARGETS)
PUBLISHED_TARGETS = {0: TARGETS, 1: TARGETS[4:], 2: TARGETS[:4]}
MAGIC = b"UMFMOD\0\0"
HEADER = struct.Struct("<8sHHI6Q")
CHUNK = 1024 * 1024
LEGACY_SIGNATURE_SIZE = 64


def encode(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False).encode("ascii")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def profile(group, *, release=None, manifest=None):
    value = json.loads(group["profile"])
    if release is not None:
        value["release"].update(release)
    if manifest is not None:
        value["manifestSha256"] = digest(manifest)
    set_profile(group, value)


def set_profile(group, value):
    encoded = encode(value)
    group.update(profile=encoded.decode("ascii"), cookProfileId=digest(encoded))


@dataclass(frozen=True)
class ByteRange:
    file: Path
    offset: int
    size: int
    flip_first_byte: bool = False

    def chunks(self):
        with self.file.open("rb") as source:
            source.seek(self.offset)
            remaining = self.size
            while remaining:
                data = source.read(min(remaining, CHUNK))
                require(data, f"Incomplete fixture payload in {self.file}")
                if self.flip_first_byte and remaining == self.size:
                    data = bytes([data[0] ^ 1]) + data[1:]
                yield data
                remaining -= len(data)

    def write(self, output):
        for data in self.chunks():
            output.write(data)

    def sha256(self):
        sha = hashlib.sha256()
        for data in self.chunks():
            sha.update(data)
        return sha.hexdigest()


@dataclass
class Archive:
    manifest: bytes
    groups: list
    payloads: list
    kind: int = 0

    @classmethod
    def read(cls, source, *, pinned=False):
        expected_major = 5 if pinned else 0
        with source.open("rb") as stream:
            header = stream.read(HEADER.size)
            (magic, major, minor, size, start, logical, index, index_size, total, flags) = HEADER.unpack(header)
            expect_equal(
                (magic, major, minor, size, start, total),
                (MAGIC, expected_major, 0, HEADER.size, HEADER.size, source.stat().st_size),
                f"UMFMOD v{expected_major} header",
            )
            require(flags in PUBLISHED_TARGETS, f"Unsupported package kind {flags}")
            trailer_size = total - index - index_size
            require(
                0 < logical <= CHUNK
                and 0 < index_size <= 64 * CHUNK
                and start + logical < index
                and (trailer_size == 0 or (pinned and trailer_size == LEGACY_SIGNATURE_SIZE)),
                "Invalid fixture archive layout",
            )
            manifest = stream.read(logical)
            stream.seek(index)
            return cls.from_index(source, manifest, json.loads(stream.read(index_size))["targets"], index, flags)

    @classmethod
    def from_index(cls, source, manifest, groups, index, kind=0):
        offset = HEADER.size + len(manifest)
        payloads = []
        for group in groups:
            ranges = []
            for entry in group["entries"]:
                size = entry["size"]
                require(type(size) is int and 0 < size <= index - offset, "Fixture payload extends beyond its index")
                ranges.append(ByteRange(source, offset, size))
                offset += size
            payloads.append(ranges)
        expect_equal(offset, index, "Fixture index accounts for all payload bytes")
        return cls(manifest, groups, payloads, kind)

    def target_index(self, platform, architecture):
        for index, target in enumerate(PUBLISHED_TARGETS[self.kind]):
            if (target.platform, target.architecture) == (platform, architecture):
                return index
        raise AssertionError(f"No fixture target for {platform}/{architecture}")

    def verify_targets(self):
        targets = PUBLISHED_TARGETS[self.kind]
        releases = [json.loads(group["profile"])["release"] for group in self.groups]
        actual = [(row["targetPlatform"], row["targetArchitecture"], row["cookPlatform"]) for row in releases]
        expect_equal(
            actual,
            [(target.platform, target.architecture, target.cook) for target in targets],
            "The published archive includes every target in the order required by its package kind",
        )
        for group, target in zip(self.groups, targets, strict=True):
            require(group["entries"], f"No payload for {target.name}")
            value = group["profile"].encode("utf-8")
            expect_equal(group["cookProfileId"], digest(value), f"Cook profile digest for {target.name}")
            expect_equal(json.loads(value)["manifestSha256"], digest(self.manifest), f"Mod identity for {target.name}")
        return dict(zip((target.name for target in targets), releases, strict=True))

    def verify_payloads(self):
        for target, group, ranges in zip(PUBLISHED_TARGETS[self.kind], self.groups, self.payloads, strict=True):
            for entry, payload in zip(group["entries"], ranges, strict=True):
                expect_equal(payload.sha256(), entry["sha256"], f"{target.name} indexed payload {entry['path']}")

    def write(self, dest, *, major=0, magic=MAGIC, index_bytes=None):
        index = encode({"targets": self.groups}) if index_bytes is None else index_bytes
        payload_size = sum(
            part.size if isinstance(part, ByteRange) else len(part) for group in self.payloads for part in group
        )
        offset = HEADER.size + len(self.manifest) + payload_size
        total = offset + len(index)
        header = HEADER.pack(
            magic, major, 0, HEADER.size, HEADER.size, len(self.manifest), offset, len(index), total, self.kind
        )
        with dest.open("xb") as output:
            output.write(header)
            output.write(self.manifest)
            for group in self.payloads:
                for part in group:
                    if isinstance(part, ByteRange):
                        part.write(output)
                    else:
                        output.write(part)
            output.write(index)
