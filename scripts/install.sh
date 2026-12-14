#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
if [[ $(uname -sm) != 'Linux x86_64' ]]; then
  echo 'make install requires an x86_64 Linux host for the CAI CLI and SDK.' >&2
  exit 2
fi
if [[ ${CAI_INSTALL_PREFIX:-} != /* ]]; then
  echo 'make install requires an absolute PREFIX.' >&2
  exit 2
fi

# Stage only the final products. Dependency builds have their own prefixes.
stage=${DESTDIR:-}
if [[ -n "$stage" && "$stage" != /* ]]; then
  stage="$PWD/$stage"
fi
unset DESTDIR
sdk=x86_64-linux-gnu-release
cli=x86_64-linux-musl-release
if [[ -e /lib/ld-musl-x86_64.so.1 ]] && ! getconf GNU_LIBC_VERSION >/dev/null 2>&1; then
  sdk=$cli
fi
bash scripts/build.sh "$sdk" cai_sdk
bash scripts/build.sh "$cli" cai_cli
DESTDIR="$stage" cmake --install "build/$sdk" --prefix "$CAI_INSTALL_PREFIX"
DESTDIR="$stage" cmake --install "build/$cli" --prefix "$CAI_INSTALL_PREFIX" --component cai-cli
