# Copyright (c) 2026 Nelaric Contributors
"""Create plugin archives with sibling plugin roots and native executable permissions."""

import tarfile
from pathlib import Path, PurePosixPath
from zipfile import ZIP_DEFLATED, ZipFile


def write_archive(output: Path, files: dict[PurePosixPath, Path]) -> None:
    """Archive the explicit file manifest, never the build directory itself."""
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.suffix == ".zip":
        with ZipFile(output, "w", compression=ZIP_DEFLATED) as archive:
            for name, source in sorted(files.items()):
                archive.write(source, name.as_posix())
    else:
        with tarfile.open(output, "w:gz", compresslevel=6) as archive:
            for name, source in sorted(files.items()):
                archive.add(source, name.as_posix(), recursive=False)
    print(f"Packaged {len(files)} files in {output.name}")
