# Etapa 1: Compilar GourceTrace (C++ / OpenGL / SDL2) para Linux
FROM ubuntu:24.04 AS builder

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update && apt-get install -y --no-install-recommends \
    autoconf automake libtool pkg-config g++ make \
    libsdl2-dev libsdl2-image-dev \
    libfreetype6-dev libpcre2-dev libglew-dev libpng-dev \
    libglm-dev libboost-filesystem-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src/gource
COPY GourceTrace/Gource/ .

RUN ./autogen.sh && ./configure && make -j"$(nproc)" && make install

# Etapa 2: Imagen ligera con Xvfb + x11vnc + noVNC para verlo en la web
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive \
    DISPLAY=:99 \
    LIBGL_ALWAYS_SOFTWARE=1 \
    RESOLUTION=1280x720 \
    REPO=jetuml \
    TITLE="JetUML - Trazabilidad de Issues" \
    PORT=6080

RUN apt-get update && apt-get install -y --no-install-recommends \
    xvfb x11vnc novnc websockify fluxbox nginx \
    libgl1 libgl1-mesa-dri libglu1-mesa \
    libsdl2-2.0-0 libsdl2-image-2.0-0 \
    libfreetype6 libpcre2-8-0 libglew2.2 libpng16-16 \
    libboost-filesystem1.83.0 \
    && rm -rf /var/lib/apt/lists/*

# Copiar binario y recursos (fuentes, shaders) compilados en la etapa anterior
COPY --from=builder /usr/local/bin/gource /usr/local/bin/gource
COPY --from=builder /usr/local/share/gource /usr/local/share/gource

WORKDIR /app
COPY gource/out /app/repos
COPY gource/docker/session_manager.py /app/session_manager.py
COPY gource/docker/entrypoint.sh /app/entrypoint.sh
RUN chmod +x /app/entrypoint.sh /app/session_manager.py

EXPOSE 6080

CMD ["/app/entrypoint.sh"]
