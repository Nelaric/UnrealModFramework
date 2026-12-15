# Copyright (c) 2026 Nelaric Contributors
"""Keep the existing native test and fixture imports working after the CI split."""

if __package__:
    from .common import is_digest, json_object, require, sha256, write_json
else:
    from common import is_digest, json_object, require, sha256, write_json

__all__ = ["is_digest", "json_object", "require", "sha256", "write_json"]
