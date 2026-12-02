# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts, sha256
from Source.Infrastructure.Python.TestContext import expect_equal, read_json, require


def linker_input(path, name):
    data = path.read_bytes()
    encoding = "utf-16" if data.startswith(b"\xff\xfe") else "utf-8-sig"
    return name in data.decode(encoding, errors="replace")


def main():
    host = HostArtifacts()
    replacement, _ = host.hook_sources()
    image = next(entry for entry in host.link_receipt()["binaries"] if entry["ownerModule"] == "Common")
    require(image["kind"] == "Executable", "Expected the monolithic Game executable")
    path = host.project / "Intermediate/ModTools/HookBuild" / host.context.variant / "objects.json"
    objects = read_json(path)
    require(len(objects) == 1, "MBT did not record the linked Hook object")
    entry = next(iter(objects.values()))
    expect_equal(entry["generatedHash"], sha256(replacement), "Compiled replacement input")
    obj = Path(entry["object"])
    expect_equal(entry["objectHash"], sha256(obj), "Linked Hook object")
    directory = host.project / "Intermediate/Build" / host.context.platform
    image_name = Path(image["path"]).name
    responses = [path for suffix in (".rsp", ".response") for path in directory.rglob(f"{image_name}{suffix}")]
    require(responses, f"Cannot find the actual Game linker response for {image_name} under {directory}")
    require(any(linker_input(response, obj.name) for response in responses),
            f"The Game link action did not include the verified replacement object {obj}")


if __name__ == "__main__":
    main()
