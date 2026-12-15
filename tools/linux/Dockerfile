# A Linux build and test box for Miditrak: `tools/linux/run.sh` builds this image and runs the build and the tests in it, with the repository mounted (so
# nothing is copied in, and the build goes to build-linux/, never into the macOS build/). There is no sound card and no ALSA sequencer in a container:
# the audio and MIDI tests use ALSA's "null" plug-in and skip what needs a real sequencer.
FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential pkg-config libsdl2-dev libasound2-dev libasound2-plugins python3 valgrind gdb ca-certificates \
    && rm -rf /var/lib/apt/lists/*
# no card in a container: ALSA's default is the null plug-in (it takes audio and drops it), which the device code notices is not blocking and paces itself on
RUN printf 'pcm.!default { type plug\nslave.pcm "null" }\n' > /etc/asound.conf
WORKDIR /src
