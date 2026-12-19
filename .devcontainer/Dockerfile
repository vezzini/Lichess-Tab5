# Pinned toolchain for Lichess-Tab5.
# IDF v5.5.7: Tab5 BSP needs >=5.4; esp_lvgl_port 2.x needs >=5.5.5 (DSI on_frame_buf_complete).
ARG IDF_VERSION=v5.5.7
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

# Asset generation (tools/gen_pieces.sh): SVG rasteriser and pypng for LVGL's LVGLImage.py.
RUN apt-get update && apt-get install -y --no-install-recommends \
      librsvg2-bin python3-png python3-lz4 \
    && rm -rf /var/lib/apt/lists/*
