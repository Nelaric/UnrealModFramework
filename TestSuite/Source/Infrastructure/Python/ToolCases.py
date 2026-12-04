# Copyright (c) 2026 Nelaric Contributors
"""Independent consumers of the current target's real generation and native build evidence."""

import json
import shutil
import statistics
import subprocess
import time
from pathlib import Path

from .Automation import expect_automation
from .BuildEvidence import HostArtifacts
from .GenerationCases import GenerationInputs, rejected, write
from .TestContext import TestContext, expect_equal, output_of, read_json, require, run


def json_result(command, label, cwd=None):
    process = subprocess.run(command, cwd=cwd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    require(
        process.returncode == 0,
        f"{label} exited with {process.returncode}\n{process.stderr[-5000:]}\n{process.stdout[-1000:]}",
    )
    return json.loads(process.stdout)


def compile_probe(host, source, public_only=False, include=None, c=False):
    generation = read_json(host.host_target / "GenerationRequest.json")
    build = read_json(Path(generation["buildInput"]))
    rows = read_json(Path(build["compilationDatabase"]))
    entry = next(e for e in rows if Path(e["file"]).name == "ModTestActor.cpp")
    argv = entry["arguments"]
    msvc = Path(argv[0]).name.lower() in {"cl", "cl.exe", "clang-cl", "clang-cl.exe"}
    root = include or host.output / "SDK/Public"
    args = []
    if public_only:
        # A standalone C client still needs its compiler's CRT and platform SDK when UBT ran outside a developer shell.
        if msvc:
            args.append("/external:W0")
        system_roots = [
            Path(v).resolve()
            for k, v in build["pathRoots"].items()
            if any(s in k.lower() for s in ("msvc", "windowssdk", "sysroot", "toolchain", "llvmresource"))
        ]
        flags = ("/external:I", "/I", "-isystem", "-imsvc", "--sysroot=")
        it = iter(argv[1:])
        for arg in it:
            flag = next((f for f in flags if arg.startswith(f)), None)
            if flag:
                candidate = arg[len(flag) :] or next(it, "")
                path = (Path(entry["directory"]) / candidate).resolve()
                if any(path.is_relative_to(r) for r in system_roots):
                    option = "/I" if flag == "/external:I" else flag
                    args.extend([option, str(path)] if option in {"-isystem", "-imsvc"} else [option + str(path)])
    else:
        output_flags = ("-o", "-MF", "-MT", "-MQ", "/Fo", "/Fd", "/sourceDependencies", "/experimental:log")
        skip = False
        for x in argv[1:]:
            if skip:
                skip = False
                continue
            if x in output_flags:
                skip = True
            elif x in ("-c", "/c", "-MD", "-MMD") or x.startswith(("-MF", "-MT", "-MQ", "/Fo", "/Fd", "/Yu", "/Fp")):
                continue
            elif (
                Path(x).as_posix().replace("\\", "/").lower()
                != Path(entry["file"]).as_posix().replace("\\", "/").lower()
            ):
                args.append(x)
    args += (
        ["/nologo", "/Zs", "/TC" if c else "/TP", "/I" + str(root)]
        if msvc
        else ["-fsyntax-only", "-x", "c" if c else "c++", "-I", str(root)]
    )
    args.append(str(source))
    if msvc:
        response = source.with_suffix(".rsp")
        # MSVC requires a split flag such as /I and its value to share a response-file line.
        response.write_text(subprocess.list2cmdline(args) + "\n", encoding="utf-8")
        args = ["@" + str(response)]
    return run([argv[0], *args], cwd=entry["directory"])


def private_member():
    host = HostArtifacts()
    tu = Path.cwd() / "consumer.cpp"

    def compile_member(name):
        tu.write_text(
            '#include "UnitTests.modviews.h"\nvoid Consume(FModRuntimeObject<AModTestActor>& V) { (void)V.'
            + name
            + "(); }\n",
            encoding="utf-8",
        )
        return compile_probe(host, tu)

    output_of(compile_member("GetValue"), "Compile public view use")
    for name in ("GetChangeCalls", "ChangedEndpoint"):
        rejected(compile_member(name), rf"(?=.*{name})(?=.*(?:no member|not a member|C2039|has no member))")


def full_view(script):
    expect_automation(script)
    f = GenerationInputs()
    from .GenerationCases import replace_once

    output_of(f.generate(), "Ordinary explicit Actor projection is supported")
    replace_once(
        f.header,
        "MOD_EXPORT_API()\n\tint32 ReadOther",
        'MOD_EXPORT_API(FullView = ("AModTestActor"), Permissions = (TestWrite))\n\tint32 ReadOther',
    )
    # The complete Actor hierarchy includes UE methods with unsupported projections.
    # The documented all-public-members contract rejects that specific member instead of silently dropping it.
    rejected(f.generate(), r"cannot generate complete FullView for 'AModTestActor'.*::[^\n]+:")


def source_timing():
    host = HostArtifacts()
    generation = read_json(host.host_target / "GenerationRequest.json")
    build = read_json(Path(generation["buildInput"]))
    args = list(build["analysisArguments"])
    resource = next((x.partition("=")[2] for x in args if x.startswith("-resource-dir=")), None)
    if resource is None:
        i = args.index("-resource-dir")
        resource = args[i + 1]
        del args[i : i + 2]
    else:
        args.remove("-resource-dir=" + resource)
    unit = host.project / "Source/Common/Private/ModTestActor.cpp"
    key = "api/ue.common.modtestactor/applypositive"
    sr = next(r for r in read_json(host.output / "Diagnostics/TestSuite.sources.json") if r["exportId"] == key)
    fn, sig = sr["sourceSignature"].split(" : ", 1)
    request = Path.cwd() / "Analysis.json"
    write(
        request,
        dict(
            format="UMF.SourceAnalysisRequest",
            schemaVersion=2,
            compilationDatabase=build["compilationDatabase"],
            projectRoot=str(host.project),
            target=host.context.target,
            libclang=generation["libclang"],
            resourceDirectory=resource,
            analysisArguments=args,
            members=[
                dict(id=key, module="Common", source=str(unit), translationUnit=str(unit), function=fn, signature=sig)
            ],
        ),
    )
    times = []
    for i in range(4):
        start = time.perf_counter()
        report = json_result(
            [host.context.tool("ModSourceTool"), "analyze-errors", request], "Analyze real Actor source"
        )
        duration = time.perf_counter() - start
        expect_equal(report["format"], "UMF.SourceAnalysisReport", "MST report")
        (entry,) = report["members"]
        expect_equal(entry["definition"]["function"], fn, "Resolved source definition")
        require("MOD_ERROR_TEST_NONPOSITIVE" in json.dumps(entry["failures"]), "MST lost the authored business failure")
        if i:
            times.append(duration)
    print(f"Measurement MST source analysis median {statistics.median(times):.6f}s samples {times}")


def measure_build(ctx):
    project = ctx.stage_host(ctx.run_dir / "IncrementalHost")
    metadata = ctx.import_game_metadata(project)
    log = f"-Log={ctx.run_dir / 'incremental-build.ubt.log'}"
    output_of(ctx.ubt(project, log, metadata=metadata), "Build isolated incremental benchmark host")
    out = project.parent / "Intermediate/ModTools/ModHeaderTool/Generated" / ctx.variant
    manifest = read_json(out / "TestSuite.generated-artifacts.json")
    _, receipt = ctx.target_receipt(project.parent)
    products = [
        ctx.product(project.parent, p["Path"])
        for p in receipt["BuildProducts"]
        if p["Type"] in {"DynamicLibrary", "Executable"} and p["Path"].startswith("$(ProjectDir)/")
    ]
    require(products, "No linked project product to observe")
    files = products + [out / f["path"] for f in manifest["generatedFiles"]]

    def evidence():
        return {str(f): (f.stat().st_mtime_ns, f.stat().st_size) for f in files}

    timings = []
    before = evidence()
    result = ctx.run_dir / "incremental-timing.json"
    try:
        for i in range(4):
            start = time.perf_counter()
            output_of(ctx.ubt(project, log, metadata=metadata), "Repeat identical native UBT build")
            elapsed = time.perf_counter() - start
            current = evidence()
            changed = [p for p in before if before[p] != current[p]]
            require(not changed, f"Unchanged host rewrote or relinked {changed}")
            if i:
                timings.append(elapsed)
    except (OSError, AssertionError) as e:
        write(result, {"error": str(e), "samples": timings})
        return
    write(result, {"samples": timings})


def incremental_timing():
    ctx = TestContext()
    ctx.require_stage("IncrementalHost")
    result = read_json(ctx.run_dir / "incremental-timing.json")
    require("error" not in result, result.get("error", "Unexpected benchmark failure"))
    samples = result["samples"]
    require(len(samples) == 3 and min(samples) > 0, "Missing UBT samples")
    print(f"Measurement unchanged native UBT host build median {statistics.median(samples):.6f}s samples {samples}")


def active_editor(script):
    expect_automation(script, generated=True)
    host = HostArtifacts()
    report = host.context.run_dir / "Automation-Host/ActiveModules.txt"
    rows = dict(line.split("\t", 1) for line in report.read_text(encoding="utf-8-sig").splitlines())
    engine_build = read_json(host.context.engine() / "Binaries" / host.context.platform / "UnrealEditor.modules")[
        "BuildId"
    ]
    _, receipt = host.context.target_receipt(host.project)
    products = {
        host.context.product(host.project, p["Path"]).resolve()
        for p in receipt["BuildProducts"]
        if p["Type"] == "DynamicLibrary" and p["Path"].startswith("$(ProjectDir)/")
    }
    for name in ("Common", "BlueprintIntegration", "ModAPI"):
        image = Path(rows[name]).resolve(strict=True)
        owners = [m for m in image.parent.glob("*.modules") if read_json(m)["Modules"].get(name) == image.name]
        require(
            image in products and len(owners) == 1, f"Running {name} differs from this Editor target receipt: {image}"
        )
        expect_equal(read_json(owners[0])["BuildId"], engine_build, f"Active {name} belongs to this installed Editor")


def sdk_private_dependency():
    host = HostArtifacts()
    pub = Path.cwd() / "Public"
    shutil.copytree(host.output / "SDK/Public", pub)
    name = Path(host.abi()["header"]).name
    probe = Path.cwd() / "independent.c"
    probe.write_text(f'#include "{name}"\nint main(void) {{return 0;}}\n', encoding="utf-8")
    output_of(
        compile_probe(host, probe, True, pub, True), "Independent native SDK consumer without game private headers"
    )
    with (pub / name).open("a", encoding="utf-8") as f:
        f.write('\n#include "ModExtensionWorld.h"\n')
    rejected(
        compile_probe(host, probe, True, pub, True),
        r"(?=.*ModExtensionWorld.h)(?=.*(?:C1083|not found|No such file))",
    )
