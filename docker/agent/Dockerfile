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

# Beads
RUN npm install -g @beads/bd

# SkyPilot client
ENV UV_TOOL_BIN_DIR=/usr/local/bin
RUN uv tool install skypilot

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
