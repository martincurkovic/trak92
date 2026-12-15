#!/bin/bash
# Build and test Miditrak on Linux, in a container (Docker must be running):
#   tools/linux/run.sh                 the build and all the tests
#   tools/linux/run.sh make build/linux/test_mixer && build/linux/test_mixer     anything else, in the container
# The repository is mounted, so the objects go to build/linux/ (ignored by git, and apart from macOS's build/).
set -e
cd "$(dirname "$0")/../.."
docker build -q -t miditrak-linux tools/linux >/dev/null
if [ $# -eq 0 ]; then set -- bash -c 'make -j4 && make -j4 test'; fi
docker run --rm -v "$PWD":/src -w /src -e SDL_VIDEODRIVER=dummy -e SDL_AUDIODRIVER=dummy miditrak-linux "$@"
