# Copyright (c) 2026 Nelaric Contributors
"""Refresh the editor translations with a matching, already built repository editor.

Run python Scripts/localize_editor.py <path-to-UnrealEditor-Cmd> from a source checkout.
UE imports the checked-in translations, writes the runtime resources next to them and
exports updated PO catalogs to TestSuite/Intermediate/Localization. Translate new entries
in the corresponding plugin's zh-Hans PO file, then run the same command again.
"""

import argparse
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "TestSuite" / "TestSuite.uproject"
PLUGINS = ROOT / "UnrealPlugins"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path, help="UnrealEditor-Cmd executable for the repository editor project")
    args = parser.parse_args()
    targets = sorted(PLUGINS.glob("*/Config/Localization/*.ini"))
    author = PLUGINS / "ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor"
    targets.extend(sorted(author.glob("Config/Localization/*.ini")))
    subprocess.run(
        [
            args.editor,
            PROJECT,
            "-run=GatherText",
            "-config=" + ";".join(path.as_posix() for path in targets),
            "-unattended",
            "-nop4",
            "-nullrhi",
            "-SkipNestedMacroPrepass",
        ],
        check=True,
    )


if __name__ == "__main__":
    main()
