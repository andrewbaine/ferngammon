# The aoe sandbox image for agents on ferngammon: aoe's dev sandbox with
# the build tools, bd, SkyPilot and the AWS CLI. Build it from the tree:
#
#     docker build -t ferngammon-agent:latest docker/agent
#
# aoe takes the image from [sandbox] default_image in its global or a
# profile's config.toml; a repo's own config may not set it.
ARG AOE_VERSION=latest
FROM ghcr.io/agent-of-empires/aoe-dev-sandbox:${AOE_VERSION}

RUN apt-get update && apt-get install -y \
    python3 \
    python3-venv \
    build-essential \
    openssh-client \
    curl \
    unzip \
    jq \
    rsync \
    && rm -rf /var/lib/apt/lists/*

# Beads, pinned: every bd on the shared Dolt server must expect the same
# schema, so this follows the host's bd (bd --version) and moves with it.
# npm puts its link in nvm's bin, which is not on PATH; the package
# ships the native binary, so link that into /usr/local/bin.
ARG BD_VERSION=1.3.4
RUN npm install -g "@beads/bd@${BD_VERSION}" && \
    ln -sf "$(npm root -g)/@beads/bd/bin/bd" /usr/local/bin/bd

# SkyPilot client, pinned: a client newer than the API server it talks
# to may send requests the server does not know, so this follows the
# server's image tag in docker/sky-server/compose.yaml and moves with it.
ARG SKY_VERSION=0.13.0
ENV UV_TOOL_BIN_DIR=/usr/local/bin
RUN uv tool install "skypilot==${SKY_VERSION}"

# AWS CLI v2 (ARM64 or AMD64)
RUN case "$(uname -m)" in \
      aarch64) ARCH=aarch64 ;; \
      x86_64) ARCH=x86_64 ;; \
      *) exit 1 ;; \
    esac && \
    curl -fsSL \
      "https://awscli.amazonaws.com/awscli-exe-linux-${ARCH}.zip" \
      -o /tmp/awscli.zip && \
    unzip -q /tmp/awscli.zip -d /tmp && \
    /tmp/aws/install && \
    rm -rf /tmp/aws /tmp/awscli.zip

RUN bd --version && aws --version && sky --version
