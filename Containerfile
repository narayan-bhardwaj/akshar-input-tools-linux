FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive \
    PYTHONUNBUFFERED=1 \
    PIP_NO_CACHE_DIR=1

RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential \
    g++ \
    make \
    pkg-config \
    libcurl4-openssl-dev \
    libsqlite3-dev \
    libmarisa-dev \
    fcitx5 \
    fcitx5-frontend-gtk4 \
    fcitx5-frontend-gtk3 \
    fcitx5-frontend-qt5 \
    libfcitx5core-dev \
    libfcitx5utils-dev \
    libfcitx5config-dev \
    python3 \
    python3-gi \
    python3-gi-cairo \
    gir1.2-gtk-4.0 \
    gir1.2-adw-1 \
    sudo \
    git \
    curl \
    ca-certificates \
    && rm -rf /var/lib/apt/lists/*

ARG USERNAME=narayan
ARG USER_UID=1000
ARG USER_GID=1000

RUN if id ubuntu >/dev/null 2>&1; then userdel -r ubuntu || true; fi \
    && if getent group "${USER_GID}" >/dev/null 2>&1; then groupdel "$(getent group "${USER_GID}" | cut -d: -f1)" || true; fi \
    && groupadd --gid ${USER_GID} ${USERNAME} \
    && useradd --uid ${USER_UID} --gid ${USER_GID} -m -s /bin/bash ${USERNAME} \
    && echo "${USERNAME} ALL=(ALL) NOPASSWD:ALL" > /etc/sudoers.d/${USERNAME} \
    && chmod 0440 /etc/sudoers.d/${USERNAME}

USER ${USERNAME}
WORKDIR /workspace

CMD ["/bin/bash"]
