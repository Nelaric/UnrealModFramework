# Copyright (c) 2026 Nelaric Contributors
"""Replay the actual UHT input on an isolated source tree; engine and generated includes stay read-only."""

import json
import re
import shutil
import subprocess
from pathlib import Path

from .Automation import editor_command, headless_editor_args
from .BuildEvidence import HostArtifacts, sha256
from .TestContext import expect_equal, output_of, read_json, require, run


def write(path, value):
    path.write_text(json.dumps(value), encoding="utf-8")


def replace_once(path, old, new):
    text = path.read_text(encoding="utf-8-sig")
    require(text.count(old) == 1, f"Expected one fixture declaration {old!r} in {path}")
    path.write_text(text.replace(old, new), encoding="utf-8")


def metadata_fingerprint(path):
    # Metadata inputs use the FNV-1a wire fingerprint, over the exact saved bytes.
    value = 14695981039346656037
    for byte in path.read_bytes():
        value = ((value ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return f"{value:016x}"


class GenerationInputs:
    def __init__(self):
        self.host = HostArtifacts()
        src = self.host.project
        self.root = Path.cwd().resolve() / "Project"
        self.root.mkdir()
        for name in ("Source", "Config"):
            shutil.copytree(src / name, self.root / name)
        project = self.root / self.host.context.project.name
        shutil.copy2(src / project.name, project)
        self.project = project
        self.output = self.root / "Generated"
        self.request = read_json(self.host.host_target / "GenerationRequest.json")
        build = read_json(Path(self.request["buildInput"]))
        db = read_json(Path(build["compilationDatabase"]))

        def relocate(value):
            if isinstance(value, dict):
                return {relocate(k): relocate(v) for k, v in value.items()}
            if isinstance(value, list):
                return [relocate(v) for v in value]
            if not isinstance(value, str):
                return value
            for suffix in ("Source", "Config", project.name):
                original, local = src / suffix, self.root / suffix
                value = value.replace(str(original), str(local)).replace(original.as_posix(), local.as_posix())
            return value

        build = relocate(build)
        dbpath = self.root / "compile_commands.json"
        write(dbpath, relocate(db))
        build["compilationDatabase"] = str(dbpath)
        if "Project" in build.get("pathRoots", {}):
            build["pathRoots"]["Project"] = str(self.root)
        buildpath = self.root / "BuildInput.json"
        write(buildpath, build)
        options = self.root / "MetadataOptions.json"
        # Use the same catalog and fingerprints for the copied project and its copied configuration.
        write(options, relocate(read_json(Path(self.request["metadataOptions"]))))
        self.request.update(buildInput=str(buildpath), metadataOptions=str(options), outputDirectory=str(self.output))
        self.input = self.root / "GenerationRequest.json"
        write(self.input, self.request)
        self.header = self.root / "Source/Common/Public/ModTestActor.h"
        self.source = self.root / "Source/Common/Private/ModTestActor.cpp"
        self.metadata_inputs = (sha256(self.header), sha256(self.source))

    def refresh_options(self):
        options = Path(self.request["metadataOptions"])
        previous = read_json(options)
        edited = {self.header.resolve(), self.source.resolve()}
        inputs = {
            path: metadata_fingerprint(Path(path)) if Path(path).resolve() in edited else fingerprint
            for path, fingerprint in previous["Inputs"].items()
        }
        if self.host.context.target_type == "Game":
            # The Game runner replays the Editor catalog against its private copy of the edited C++ sources.
            previous["Inputs"] = inputs
            write(options, previous)
            return
        # Run the real metadata exporter against the edited fixture using the already linked Editor modules.
        parent = self.host.project
        if not (self.root / "Binaries").exists():
            excluded = shutil.ignore_patterns("*.exe", "*.pdb", "*.lib", "*.exp", "Intermediate", "Tools")

            def copy_editor_input(source, destination):
                if self.host.context.platform in {"Linux", "LinuxArm64"} and Path(source).suffix == ".so":
                    # The linked host's ELF dependencies can resolve to the original module paths.
                    Path(destination).symlink_to(Path(source).resolve(strict=True))
                    return destination
                return shutil.copy2(source, destination)

            for directory in ("Binaries", "Plugins"):
                shutil.copytree(
                    parent / directory,
                    self.root / directory,
                    ignore=excluded,
                    symlinks=True,
                    copy_function=copy_editor_input,
                )
        args = [
            editor_command(self.host.context),
            self.project,
            "-run=ModExportOptions",
            "-Unattended",
            "-NullRHI",
            "-NoSound",
            "-NoSplash",
            "-NoP4",
            "-SkipCompile",
            "-NoLiveCoding",
            "-stdout",
            "-FullStdOutLogOutput",
            "-ddc=InstalledNoZenLocalFallback",
            f"-Output={self.request['metadataOptions']}",
            f"-abslog={self.root / 'MetadataExport.log'}",
            f"-UserDir={self.root / 'User'}",
        ]
        args.extend(headless_editor_args(self.host.context))
        options.unlink()
        # An Editor helper can inherit stdout on Linux and keep a pipe open after the commandlet exits.
        transcript = self.root / "MetadataProcess.log"
        with transcript.open("wb") as stream:
            result = subprocess.run(args, cwd=self.root, stdout=stream, stderr=subprocess.STDOUT, check=False)
        if result.returncode:
            diagnostic = transcript.read_text(encoding="utf-8", errors="replace")[-6000:]
            raise AssertionError(
                f"Refresh metadata for the edited source fixture exited with {result.returncode}\n{diagnostic}"
            )
        catalog = read_json(options)
        expect_equal(Path(catalog["Project"]).resolve(), self.project.resolve(), "Refreshed catalog project")
        # The commandlet exports the choices. Keep the imported replay inventory and rebind the edited test files.
        catalog["ConfigRoots"] = previous["ConfigRoots"]
        catalog["InputFiles"] = previous["InputFiles"]
        catalog["Inputs"] = inputs
        write(options, catalog)

    def generate(self):
        inputs = (sha256(self.header), sha256(self.source))
        if inputs != self.metadata_inputs:
            self.refresh_options()
            self.metadata_inputs = inputs
        return run(self.host.context.tool_command("header", "generate", "--request", self.input), cwd=self.root)

    def contract(self):
        return read_json(self.output / "Contract/TestSuite.modcontract.json")

    def exports(self):
        return {e["exportId"]: e for e in self.contract()["exports"]}


def changed_generation(removed=False):
    fixture = GenerationInputs()
    old = 'CompatibleNames = ("AddValue")'
    new = 'CompatibleNames = ("AddValue", "IncrementProbe")'
    key = "api/ue.common.modtestactor/incrementprobe"
    if removed:
        replace_once(fixture.header, old, new)
    output_of(fixture.generate(), "Generate the original declarations")
    manifest = fixture.output / "TestSuite.generated-artifacts.json"
    initial = read_json(manifest)
    before = fixture.exports()
    expect_equal(key in before, removed, "Original public alias")
    if not removed:
        # The first pass already populated an empty directory with these inputs.
        files = [fixture.output / entry["path"] for entry in initial["generatedFiles"]]
        times = [path.stat().st_mtime_ns for path in files]
        output_of(fixture.generate(), "Repeat generation without changing its inputs")
        expect_equal(read_json(manifest), initial, "Up-to-date generation preserves the manifest")
        expect_equal([path.stat().st_mtime_ns for path in files], times, "Unchanged files were rewritten")
    replace_once(fixture.header, new if removed else old, old if removed else new)
    output_of(fixture.generate(), "Regenerate into the same directory after editing the declaration")
    after = fixture.exports()
    expect_equal(key in after, not removed, "New declarations take effect")
    final = read_json(manifest)
    require(initial["contractHash"] != final["contractHash"], "Changed declarations kept the old fingerprint")
    stable = "api/ue.common.modtestactor/getvalue"
    expect_equal(before[stable]["signatureHash"], after[stable]["signatureHash"], "Unrelated API signature")
    symbols = [s for s in final["requiredSymbols"] if s.get("exportId") == key]
    expect_equal(len(symbols), 0 if removed else 2, "Changed host and client symbol set")
    if removed:
        names = {item["symbol"] for item in initial["requiredSymbols"] if item.get("exportId") == key}
        require(names, "Positive control did not emit alias symbols")
        for file in fixture.output.rglob("*"):
            if file.suffix in {".h", ".cpp", ".json"}:
                content = file.read_text(encoding="utf-8-sig")
                require(all(name not in content for name in names), f"Removed symbol survives in {file}")


def source_locations():
    host = HostArtifacts()
    entry = host.exports()["api/ue.common.modtestactor/applypositive"]
    rows = read_json(host.output / "Diagnostics/TestSuite.sources.json")
    site = next(row for row in rows if row["exportId"] == entry["exportId"])
    require(
        site["module"] == "Common" and "ApplyPositive" in site["sourceSignature"] and site["line"] > 0,
        f"Missing analyzed declaration location: {site}",
    )


def required_symbols():
    host = HostArtifacts()
    link = host.link_receipt()
    image = next(item for item in link["binaries"] if item["ownerModule"] == "Common")
    expected = {
        s["symbol"]
        for s in host.manifest["requiredSymbols"]
        if s["ownerModule"] == "Common"
        and "client" not in s.get("role", "").lower()
        and "client" not in s["symbol"].lower()
    }
    require(expected and image["kind"] == "Executable", "Missing monolithic symbol requirements")
    expected.add(image["linkWitness"])
    expected.add(next(c["querySymbol"] for c in host.abi()["connections"] if c["ownerModule"] == "Common"))
    args = host.context.tool_command(
        "build",
        "inspect-binary",
        "--file",
        image["path"],
        "--platform",
        host.context.platform,
        "--architecture",
        host.context.architecture,
        "--kind",
        "executable",
    )
    from .TestContext import output_of

    inspection = json.loads(output_of(run(args), "Inspect linked candidate image"))
    expect_equal(inspection["contentHash"], sha256(Path(image["path"])), "Inspected candidate")
    # Each symbol must appear in the real finalizer's evidence, not just the generation manifest.
    candidates = (
        (("llvm-readobj", "--coff-exports"), ("dumpbin", "/exports"))
        if host.context.platform == "Win64"
        else (("llvm-nm", "-g"), ("nm", "-g"))
    )
    tool, option = next(((shutil.which(t), o) for t, o in candidates if shutil.which(t)), (None, None))
    if not tool and host.context.platform == "Win64":
        req = read_json(host.host_target / "GenerationRequest.json")
        database = read_json(Path(read_json(Path(req["buildInput"]))["compilationDatabase"]))
        compiler = Path(next(e["arguments"][0] for e in database if Path(e["file"]).name == "ModTestActor.cpp"))
        reader = compiler.with_name("dumpbin.exe")
        if reader.is_file():
            tool, option = reader, "/exports"
    if not tool:
        from .TestContext import not_run

        not_run(f"No symbol reader available for {host.context.platform}")
    binary = Path(image["path"])
    symbol_image = binary
    linux = host.context.platform in {"Linux", "LinuxArm64"}
    if linux and (debug := binary.with_suffix(".debug")).is_file():
        reader = shutil.which("llvm-readelf") or shutil.which("readelf")
        require(reader, "A symbol reader is required to match the Linux Game's debug companion to its executable")
        build_ids = []
        for file in (binary, debug):
            notes = output_of(run([reader, "--notes", file]), "Read the linked image build ID")
            match = re.search(r"Build ID:\s*([a-fA-F0-9]+)", notes)
            require(match, f"Missing ELF build ID in {file}")
            build_ids.append(match[1].lower())
        expect_equal(build_ids[1], build_ids[0], "The separate symbols belong to the linked Linux Game")
        symbol_image = debug
    options = [option, "--defined-only"] if linux else [option]
    evidence = output_of(run([tool, *options, symbol_image]), "Read linked host symbol table")
    names = set(re.findall(r"[A-Za-z_][A-Za-z_0-9]*", evidence))
    if host.context.platform == "Mac":
        names |= {word[1:] for word in names if word.startswith("_")}
    for symbol in expected:
        require(symbol in names, f"Missing link evidence for {symbol}")


def rejected(process, pattern):
    require(
        process.returncode != 0 and re.search(pattern, process.stdout, re.I | re.S),
        f"Expected rejection matching {pattern!r}, exit {process.returncode}\n{process.stdout[-5000:]}",
    )


def negative_source(case):
    f = GenerationInputs()
    # CleanGeneration checks the unmodified input once. Only the overload
    # case needs a distinct valid declaration before the rejection.
    if case == "DuplicateExportID":
        replace_once(f.header, '("AddValue")', '("AddValue", "GetValue")')
        diagnostic = r"duplicate|collid|conflict"
    elif case == "AmbiguousDeclaration":
        replace_once(
            f.header,
            "int32 ApplyPositive(int32 Delta);\n\n",
            "int32 ApplyPositive(int32 Delta);\n\tMOD_EXPORT_API() int32 ApplyPositive(double Other);\n",
        )
        output_of(f.generate(), "Distinct scalar overloads must produce separate SDK calls")
        # Reuse a blank line to preserve UHT's line-numbered macros for the next reflected class.
        # The two native string forms both project to const FString& in the SDK.
        replace_once(
            f.header,
            "void ResetValue(int32 Value);\n\n",
            "void ResetValue(int32 Value);\n\tMOD_EXPORT_API() int32 ApplyPositive(FString Text);\n",
        )
        replace_once(f.header, "int32 ApplyPositive(double Other);", "int32 ApplyPositive(const FString& Text);")
        diagnostic = r"(ambiguous|overload|duplicate|conflict).*applypositive|applypositive.*(ambiguous|overload|duplicate|conflict)"
    elif case == "UnsupportedType":
        replace_once(f.header, "int32 ApplyPositive(int32 Delta);", "int32 ApplyPositive(TArray<int32> Delta);")
        replace_once(
            f.source, "AModTestActor::ApplyPositive(int32 Delta)", "AModTestActor::ApplyPositive(TArray<int32> Values)"
        )
        replace_once(f.source, "if (Delta <= 0)", "int32 Delta = Values.Num();\n if (Delta <= 0)")
        diagnostic = r"no calling projection for type[^\r\n]*\bTArray\s*<"
    elif case == "InvalidProjection":
        replace_once(f.header, "PayloadType = FModTestPayload", "PayloadType = FVector")
        diagnostic = r"payload|projection|struct.*match"
    else:
        raise ValueError(case)
    rejected(f.generate(), diagnostic)


def event_identity():
    f = GenerationInputs()
    replace_once(
        f.header,
        "HostEndpoint = ChangedEndpoint",
        'HostEndpoint = ChangedEndpoint, ExportId = "event/testsuite/published"',
    )
    output_of(f.generate(), "Generate stable Event ID")
    key = "event/testsuite/published"

    def extension():
        return next(e for e in f.contract()["extensions"] if e["id"] == key)

    before = extension()
    replace_once(f.header, "void ValueChanged(int32 Value);", "void RenamedFact(int32 Value);")
    output_of(f.generate(), "Regenerate renamed Event with its published ID")
    expect_equal(extension()["signatureHash"], before["signatureHash"], "Explicit Event identity survives rename")
