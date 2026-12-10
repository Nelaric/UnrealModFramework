# Copyright (c) 2026 Nelaric Contributors
"""Install the current ModRuntime distribution in TestSuite's project Plugins directory."""

import argparse
import os
import shutil
import subprocess
import tempfile
from pathlib import Path


def configure(root):
    """Install a local TestSuite distribution, replacing only a marked copy.

    Staging and the previous copy stay outside Plugins until publication.
    If the final rename fails, attempt to restore the previous copy.
    """
    project = root / "TestSuite"
    destination = project / "Plugins/ModRuntime"
    marker = ".umf-testsuite-install"
    if destination.is_symlink() or (destination.exists() and not (destination / marker).is_file()):
        raise ValueError(f"Move the existing plugin installation at {destination} before staging TestSuite.")

    script = root / "Scripts" / ("GetDevelopmentPlugin.bat" if os.name == "nt" else "GetDevelopmentPlugin.sh")
    command = [str(script)] if os.name == "nt" else ["sh", str(script)]
    subprocess.run(command, cwd=root, check=True)
    distribution = root / "ModRuntime/Intermediate/Dist/ModRuntime"

    destination.parent.mkdir(parents=True, exist_ok=True)
    intermediate = project / "Intermediate"
    intermediate.mkdir(exist_ok=True)
    # Keep staging outside Plugins so UBT only sees the installed descriptor.
    with tempfile.TemporaryDirectory(prefix="install-modruntime-", dir=intermediate) as directory:
        stage = Path(directory) / "ModRuntime"
        previous = Path(directory) / "previous"
        shutil.copytree(distribution, stage, symlinks=True)
        (stage / marker).touch()
        if destination.exists():
            destination.rename(previous)
        try:
            stage.rename(destination)
        except OSError:
            if previous.is_dir() and not destination.exists():
                previous.rename(destination)
            raise

    print(f"Installed {destination}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    try:
        configure(Path(__file__).resolve().parents[1])
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"TestSuite configuration failed: {error}\n")


if __name__ == "__main__":
    main()
