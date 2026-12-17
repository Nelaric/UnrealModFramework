# Copyright (c) 2026 Nelaric Contributors
set -euo pipefail

install_archive() {
  local name=$1 digest=$2
  shift 2
  local archive="$RUNNER_TEMP/$name.tar.gz"
  local directory="$RUNNER_TEMP/$name"
  local retries=3 timeout=180
  # With mirrored releases, change sources instead of retrying a stalled download.
  if (( $# > 1 )); then
    retries=0
    timeout=60
  fi
  mkdir -p "$directory"
  for url in "$@"; do
    if ! curl -fsSL --retry "$retries" --retry-delay 2 --retry-all-errors \
      --connect-timeout 15 --max-time "$timeout" "$url" -o "$archive"; then
      continue
    fi
    if ! printf '%s  %s\n' "$digest" "$archive" | sha256sum --check --status; then
      printf 'Unexpected SHA-256 for %s from %s\n' "$name" "$url" >&2
      continue
    fi
    tar -xzf "$archive" -C "$directory"
    return
  done
  printf 'Could not obtain a verified %s archive\n' "$name" >&2
  return 1
}

case "$1" in
  doxygen)
    install_archive doxygen 14fa81bdc34171edb5f1f02b1d60e74802f0439b77fa44e592565d517d72df90 \
      https://github.com/doxygen/doxygen/releases/download/Release_1_18_0/doxygen-1.18.0.linux.bin.tar.gz \
      https://www.doxygen.nl/files/doxygen-1.18.0.linux.bin.tar.gz
    doxygen_bin=$(find "$RUNNER_TEMP/doxygen" -type f -name doxygen -print -quit)
    test -n "$doxygen_bin"
    dirname "$doxygen_bin" >> "$GITHUB_PATH"
    ;;
  actionlint)
    install_archive actionlint 8aca8db96f1b94770f1b0d72b6dddcb1ebb8123cb3712530b08cc387b349a3d8 \
      https://github.com/rhysd/actionlint/releases/download/v1.7.12/actionlint_1.7.12_linux_amd64.tar.gz
    echo "$RUNNER_TEMP/actionlint" >> "$GITHUB_PATH"
    ;;
  *) exit 1 ;;
esac
