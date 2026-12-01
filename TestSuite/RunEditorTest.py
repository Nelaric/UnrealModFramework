# Copyright (c) 2026 Nelaric Contributors
"""Run the TestSuite scripts that apply to the Editor target."""

from pathlib import Path

from Source.Infrastructure.Python.TestRunner import main


if __name__ == "__main__":
    raise SystemExit(main(Path(__file__).resolve().parent, "Editor"))
