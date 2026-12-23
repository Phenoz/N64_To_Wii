# Everything needed to build the ports, so that building is one command on
# Windows, macOS or Linux (README.md, "Building with Docker"). It holds no
# game material: your ROMs are mounted when it runs, and what it builds stays
# on your computer.
#
#   docker run --rm -it --pull always -v n64towii:/work -v "<your ROM folder>":/roms ghcr.io/phenoz/n64towii
#
# devkitPPC and libogc come from devkitPro's own image; setup.sh fetches each
# game's decompilation and compilers into /work on first use. Debian 13 for
# Python 3.12 or newer (Goemon's tools) and clang 18 or newer (Snowboard Kids).
FROM devkitpro/devkitppc:20261102 AS devkitpro

FROM debian:trixie-slim
COPY --from=devkitpro /opt/devkitpro /opt/devkitpro
ENV DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC

RUN apt-get update && apt-get install -y --no-install-recommends \
        git make patch gcc g++ cpp python3 python3-venv python3-pip wget curl \
        ca-certificates xz-utils bzip2 file binutils-mips-linux-gnu \
        gcc-mips-linux-gnu clang libpcre2-dev pkg-config xxd \
    && rm -rf /var/lib/apt/lists/*

# Rust, for Banjo-Kazooie's ROM tools.
ENV RUSTUP_HOME=/opt/rust CARGO_HOME=/opt/rust PATH=/opt/rust/bin:$PATH
RUN curl -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal --no-modify-path

# The Python packages the decompilations' builds use.
COPY wii/hm64/requirements-decomp.txt /tmp/requirements-decomp.txt
RUN python3 -m venv /opt/venv && /opt/venv/bin/pip install -q -r /tmp/requirements-decomp.txt

COPY . /opt/n64toWii
ENTRYPOINT ["/opt/n64toWii/docker/entry.sh"]
