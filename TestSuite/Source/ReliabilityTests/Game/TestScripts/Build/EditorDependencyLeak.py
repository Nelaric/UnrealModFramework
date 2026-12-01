# Copyright (c) 2026 Nelaric Contributors
from pathlib import Path

from Source.Infrastructure.Python.TestContext import TestContext, require


def main():
    context = TestContext()
    project = context.stage_host(Path.cwd() / "EditorLeak", exports=False)
    rules = project.parent / "Source/Common/Common.Build.cs"
    source = rules.read_text(encoding="utf-8-sig")
    rules.write_text(source.replace('PrivateDependencyModuleNames.Add("ModLoader");',
                                   'PrivateDependencyModuleNames.AddRange(new[] { "ModLoader", "UnrealEd" });'),
                     encoding="utf-8-sig")
    output = project.parent / "Graph.json"
    process = context.ubt(project, "-Mode=JsonExport", f"-OutputFile={output}", f"-Log={project.parent / 'UBT.log'}")
    require(process.returncode != 0 and "Unable to instantiate UnrealEd module for non-editor targets" in process.stdout,
            f"Expected: Game target rejects explicit UnrealEd dependency\nActual: {process.stdout[-4000:]}")
    require(not output.exists(), "UBT produced a module graph for an invalid Game target")


if __name__ == "__main__":
    main()
