# Pinned toolchain for Lichess-Tab5.
# IDF v5.5.1: supported by espressif/m5stack_tab5 BSP (>=5.4), matches the plan's pin.
ARG IDF_VERSION=v5.5.1
FROM espressif/idf:${IDF_VERSION}

# Simulator (SDL2 + libcurl), debugging and language server.
RUN apt-get update && apt-get install -y --no-install-recommends \
      libsdl2-dev libcurl4-openssl-dev \
      cmake ninja-build gdb clangd pkg-config \
      libwayland-client0 libwayland-cursor0 libwayland-egl1 libxkbcommon0 \
    && rm -rf /var/lib/apt/lists/*

# Make `idf.py` available in every interactive shell (the image's entrypoint
# already does this for non-interactive commands).
RUN echo 'source /opt/esp/idf/export.sh > /dev/null 2>&1' >> /root/.bashrc
