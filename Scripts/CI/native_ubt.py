# Copyright (c) 2026 Nelaric Contributors
"""Build the UE 5.6 native extension for the installed CI SDK."""

import hashlib
import shutil
import subprocess
import tarfile
import tempfile
from pathlib import Path, PurePosixPath
from xml.etree import ElementTree

from development import ENGINE_VERSION, is_digest, json_object, require

UBT_PATCH = "Setup/UnrealBuildTool/UE5.6-native-build.patch"
UBT_SOURCE_ASSET = f"ue-{ENGINE_VERSION}-umfci-source.tar.zst"
PROGRAMS = PurePosixPath("Engine/Source/Programs")
UBT_PROJECT = PROGRAMS / "UnrealBuildTool/UnrealBuildTool.csproj"
UBT_BINARY = "Engine/Binaries/DotNET/UnrealBuildTool"


def ubt_source_path(member):
    name = PurePosixPath(member)
    if not name.is_relative_to("UE"):
        return None
    path = name.relative_to("UE")
    is_platform_source = (
        path.parts[:2] == ("Engine", "Platforms")
        and path.parts[3:6] == ("Source", "Programs", "UnrealBuildTool")
        and path.suffix == ".cs"
    )
    if (
        path.is_relative_to(PROGRAMS / "UnrealBuildTool")
        or path == PROGRAMS / "Shared/MetaData.cs"
        or is_platform_source
    ):
        require(".." not in path.parts, "Invalid UBT source path in the UMFCI archive")
        return path
    return None


def install_ubt_sources(sdk, source, asset):
    import zstandard

    digest = (asset["digest"] or "").removeprefix("sha256:")
    require(is_digest(digest) and asset["size"] > 0, "The immutable UMFCI source asset has no SHA-256 or size")
    with tempfile.TemporaryFile(dir=sdk.parent) as archive:
        shutil.copyfileobj(source, archive)
        require(archive.tell() == asset["size"], "UMFCI source archive size differs from the published asset")
        archive.seek(0)
        require(hashlib.file_digest(archive, "sha256").hexdigest() == digest, "UMFCI source archive SHA-256 differs")
        archive.seek(0)
        with zstandard.ZstdDecompressor().stream_reader(archive) as data, tarfile.open(fileobj=data, mode="r|") as tar:
            for entry in tar:
                if (path := ubt_source_path(entry.name)) is not None:
                    destination = sdk / path
                    require(entry.isfile() and destination.resolve().is_relative_to(sdk), "Invalid UBT archive entry")
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    with tar.extractfile(entry) as content, destination.open("xb") as output:
                        shutil.copyfileobj(content, output)
    require((sdk / UBT_PROJECT).is_file(), "The UMFCI source archive is missing the UBT project")


def reference_sdk_libraries(project, binaries):
    manifest = json_object(binaries / "UnrealBuildTool.deps.json")
    target = manifest["targets"][manifest["runtimeTarget"]["name"]]
    dependencies = {
        binaries / PurePosixPath(path).name
        for entry in target.values()
        for path in entry.get("runtime", {})
        if path.endswith(".dll") and PurePosixPath(path).name != "UnrealBuildTool.dll"
    }
    document = ElementTree.parse(project)
    root = document.getroot()
    # The installed SDK already contains the matching managed assemblies and their native runtime files.
    for group in root.iter("ItemGroup"):
        for reference in list(group):
            if reference.tag in {"PackageReference", "ProjectReference"}:
                group.remove(reference)
    group = ElementTree.SubElement(root, "ItemGroup")
    for dependency in sorted(dependencies):
        if dependency.is_file():
            reference = ElementTree.SubElement(group, "Reference", Include=dependency.stem)
            ElementTree.SubElement(reference, "HintPath").text = str(dependency)
            ElementTree.SubElement(reference, "Private").text = "false"
    # UE uses MSBuild Locator at runtime and excludes Microsoft.Build from its runtime manifest.
    msbuild = ElementTree.SubElement(group, "Reference", Include="Microsoft.Build")
    ElementTree.SubElement(msbuild, "HintPath").text = "$(MSBuildBinPath)/Microsoft.Build.dll"
    ElementTree.SubElement(msbuild, "Private").text = "false"
    document.write(project, encoding="utf-8")


def build_ubt(source, sdk, installer, dotnet, environment):
    patch = source / UBT_PATCH
    require(patch.is_file(), "The candidate requires the native UE 5.6 UBT extension before running the Hook tests")
    project = sdk / UBT_PROJECT
    require(project.is_file(), "Install the pinned UMFCI UBT sources first")
    binaries = sdk / UBT_BINARY
    ionic = binaries.parent / "Ionic.Zip.Reduced.dll"
    if not ionic.is_file():
        shutil.copy2(binaries / ionic.name, ionic)
    subprocess.run(["git", "apply", "--ignore-space-change", patch], cwd=sdk, env=environment, check=True)
    require(
        (project.parent / "System/PluginBuildAnalysis.cs").is_file(),
        "The native build extension did not apply to the pinned UnrealBuildTool sources",
    )
    reference_sdk_libraries(project, binaries)
    with tempfile.TemporaryDirectory(prefix="ubt-build-", dir=sdk.parent) as output:
        subprocess.run(
            [
                dotnet,
                "build",
                project,
                "--configuration",
                "Development",
                "--output",
                output,
                "--nologo",
            ],
            cwd=installer,
            env=environment,
            check=True,
        )
        shutil.copy2(Path(output) / "UnrealBuildTool.dll", binaries)
