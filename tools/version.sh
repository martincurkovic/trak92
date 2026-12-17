#!/bin/bash
# Prints the program's version, without the v: the nearest tag of the form v1.2.3 (`git tag v1.2.3 && git push --tags` is how a release is made: the CI builds it, see
# .github/workflows/build.yml), or, with no tag to be had (a copy without git history, or before the first release), the default in src/app.h. The program shows it as "v1.2.3".
cd "$(dirname "$0")/.."
tag=$(git describe --tags --abbrev=0 --match 'v[0-9]*' 2>/dev/null || true)
if [ -n "$tag" ]; then
    echo "${tag#v}"
else
    sed -n 's/^#define TRAK92_VERSION "\(.*\)".*/\1/p' src/app.h
fi
