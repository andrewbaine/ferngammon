# The aoe sandbox image for agents on ferngammon: aoe's dev sandbox with
# newer Claude Code and Codex, Pi 1.10.0 (no Radius splash), the build tools,
# bd, SkyPilot, the AWS CLI and gnubg.
# Build it from the tree:
#
#     docker build -t ferngammon-agent:latest docker/agent
#
# aoe takes the image from [sandbox] default_image in its global or a
# profile's config.toml; a repo's own config may not set it.
#
# Every download is pinned, and checked by digest or checksum where its
# publisher gives one; only the apt packages come from the base image's
# Ubuntu as they are on the day of the build. To upgrade something, change
# its ARG (and checksum) and rebuild. Leave USER, WORKDIR, ENTRYPOINT, CMD,
# PATH and upstream ENV alone: aoe relies on them.
#
# The steps run from the least to the most likely to change, since Docker
# rebuilds every layer after the first that changed. Keep each ARG beside
# its own step: an ARG counts as part of every RUN below it.

# Upstream, pinned by tag and multi-arch index digest (amd64 + arm64). The
# two move together, and the tag follows the host's aoe (aoe --version). For
# a new tag's digest:
#   docker buildx imagetools inspect ghcr.io/agent-of-empires/aoe-dev-sandbox:<ver>
ARG AOE_VERSION=1.28.0
ARG AOE_DIGEST=sha256:2ca4ac60a13c4ca92283d808008516bf6f1386b57cbc7cd4469eb05afa28b4cd
FROM ghcr.io/agent-of-empires/aoe-dev-sandbox:${AOE_VERSION}@${AOE_DIGEST}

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

# gnubg, for `match` against it, tools/gnubg and checking the prompt against
# the real thing. The last step checks its version, because that decides the
# play: gnubg's kept benchmark scores are all of this version, and another
# has other nets (docs/rollouts.md, "Scoring gnubg"). To change it, rescore
# them and change tools/gnubg/run.sh's too. A base image whose Ubuntu
# has another version fails there rather than change it unseen. The package
# puts gnubg in /usr/games, which is not on the PATH, so it is linked. Only
# its recommended packages, themes and sounds for its window, are left out.
ARG GNUBG_VERSION=1.08.003
RUN apt-get update && apt-get install -y --no-install-recommends gnubg \
    && ln -s /usr/games/gnubg /usr/local/bin/gnubg \
    && rm -rf /var/lib/apt/lists/*

# GitHub's host keys, so that an agent can push main when it lands. They are
# system-wide because ~/.ssh is mounted from the host and may hold only a
# key, and ssh without a terminal refuses a host it does not know. If GitHub
# changes its keys, take the new ones from https://api.github.com/meta.
COPY ssh_known_hosts /etc/ssh/ssh_known_hosts

# AWS CLI v2, pinned by version and by the SHA-256 of each architecture's
# zip. To upgrade: pick a version from
# https://github.com/aws/aws-cli/blob/v2/CHANGELOG.rst, then
#   curl -fsSL https://awscli.amazonaws.com/awscli-exe-linux-<arch>-<ver>.zip | sha256sum
# for x86_64 and aarch64.
ARG AWS_CLI_VERSION=2.44.1
ARG AWS_CLI_SHA256_X86_64=d0117b7eb21882a67ff52e43dcf0a3c8f15153a1142a8b9756219501ec9be702
ARG AWS_CLI_SHA256_AARCH64=a2ab353d6ce5db0eb89d5d79f01da5858f049074d9a8a79ebf0c6e070832c20c
RUN /bin/bash -euo pipefail -c ' \
      case "$(uname -m)" in \
        x86_64)  arch=x86_64;  sha="${AWS_CLI_SHA256_X86_64}" ;; \
        aarch64) arch=aarch64; sha="${AWS_CLI_SHA256_AARCH64}" ;; \
        *) echo "unsupported architecture $(uname -m)" >&2; exit 1 ;; \
      esac; \
      curl -fsSL --proto "=https" -o /tmp/awscli.zip \
        "https://awscli.amazonaws.com/awscli-exe-linux-${arch}-${AWS_CLI_VERSION}.zip"; \
      echo "${sha}  /tmp/awscli.zip" | sha256sum -c -; \
      unzip -q /tmp/awscli.zip -d /tmp; \
      /tmp/aws/install; \
      rm -rf /tmp/aws /tmp/awscli.zip'

# SkyPilot client, pinned: a client newer than the API server it talks
# to may send requests the server does not know, so this follows the
# server's image tag in docker/sky-server/compose.yaml and moves with it.
# Its many dependencies are pinned by date: uv takes only what PyPI had
# then, so a rebuild resolves the same versions. Move the date with the
# version, to a day the new version was already out.
ARG SKY_VERSION=0.14.3
ARG SKY_DEPS_DATE=2026-12-15T00:00:00Z
RUN UV_TOOL_BIN_DIR=/usr/local/bin uv tool install --no-cache \
      --exclude-newer "${SKY_DEPS_DATE}" "skypilot==${SKY_VERSION}"

# Beads, pinned: every bd on the shared Dolt server must expect the same
# schema, so this follows the host's bd (bd --version) and moves with it.
# Taken straight from the GitHub release and checked against the release's
# checksums.txt. (The @beads/bd npm package only downloads the same file in a
# postinstall script, without a checksum.)
ARG BD_VERSION=1.3.4
ARG BD_SHA256_AMD64=175c26904bde3ff9168d2282ff6b56f17b17f60c22fa5acb3dacc9fb3465303a
ARG BD_SHA256_ARM64=f4ee6eb3ec79bb2d7eb9d717c73efbcb6fa763cc70f726b4d055b72afdd68ad5
RUN /bin/bash -euo pipefail -c ' \
      arch="$(dpkg --print-architecture)"; \
      case "${arch}" in \
        amd64) sha="${BD_SHA256_AMD64}" ;; \
        arm64) sha="${BD_SHA256_ARM64}" ;; \
        *) echo "unsupported architecture ${arch}" >&2; exit 1 ;; \
      esac; \
      asset="beads_${BD_VERSION}_linux_${arch}.tar.gz"; \
      cd /tmp; \
      curl -fsSL --proto "=https" -o "${asset}" \
        "https://github.com/gastownhall/beads/releases/download/v${BD_VERSION}/${asset}"; \
      echo "${sha}  ${asset}" | sha256sum -c -; \
      tar -xzf "${asset}" bd; \
      install -m 0755 bd /usr/local/bin/bd; \
      rm -f "${asset}" bd'

# Pi, pinned: 1.10.0 drops the one-time "Pi to Radius" intro that the
# upstream 1.9.1 plays. Replace the upstream install in /usr (where
# /usr/bin/pi points) rather than adding a second copy under nvm. Bash is
# explicit so the image's BASH_ENV puts nvm's node/npm on PATH.
ARG PI_VERSION=1.10.0
RUN /bin/bash -euo pipefail -c ' \
      npm install -g --prefix /usr --cache /tmp/npm-cache --no-fund --no-audit \
        "@earendil-works/pi-coding-agent@${PI_VERSION}"; \
      rm -rf /tmp/npm-cache; \
      test "$(command -v pi)" = /usr/bin/pi; \
      test "$(pi --version)" = "${PI_VERSION}"'

# Codex, pinned: like Claude Code, it releases faster than the base image
# does. It replaces the base's npm install in /usr, as Pi does. npm checks
# each package against the registry's integrity hash, and a published version
# cannot change, so no hash is kept here. codex-acp runs its own nested copy
# unless CODEX_PATH is set, not this one.
#
# Each start of codex leaves a directory in ~/.codex/tmp for a later one to
# clean up. One left in an image layer cannot be: overlayfs will not rename
# it, and codex would warn of that at every start in a sandbox. So a RUN
# that runs codex, here or below, ends by removing them.
ARG CODEX_VERSION=0.178.0
RUN /bin/bash -euo pipefail -c ' \
      npm install -g --prefix /usr --cache /tmp/npm-cache --no-fund --no-audit \
        "@openai/codex@${CODEX_VERSION}"; \
      rm -rf /tmp/npm-cache; \
      test "$(command -v codex)" = /usr/bin/codex; \
      test "$(codex --version)" = "codex-cli ${CODEX_VERSION}"; \
      rm -rf "${HOME}/.codex/tmp"'

# Claude Code, pinned: it releases faster than the base image does. This
# replaces the base's native install, in the same layout, rather than adding
# a second copy. To upgrade, take the linux-x64 and linux-arm64 checksums from
#   https://downloads.claude.ai/claude-code-releases/<ver>/manifest.json
# (.../latest names the newest version; manifest.json.sig signs the manifest).
#
# Its background updater is off, or each new sandbox would fetch the latest
# version, some 300 MB, as it started, and the pin would not hold. It is
# turned off here and not in settings.json because ~/.claude is mounted from
# the host, whose own Claude Code should go on updating. `claude update`
# still works by hand. claude-agent-acp runs the CLI bundled with its SDK,
# not this one.
ARG CLAUDE_VERSION=2.1.348
ARG CLAUDE_SHA256_AMD64=4b9d91c439fe61367d06c797a894a59838b82b8b381425660361cf04cfcc5257
ARG CLAUDE_SHA256_ARM64=e39ac5dcb574a0bb2055c2e1b192f9ec81e4a2b9d42fd07e7fa119d04f06f8ee
ENV DISABLE_AUTOUPDATER=1
RUN /bin/bash -euo pipefail -c ' \
      case "$(dpkg --print-architecture)" in \
        amd64) platform=linux-x64;   sha="${CLAUDE_SHA256_AMD64}" ;; \
        arm64) platform=linux-arm64; sha="${CLAUDE_SHA256_ARM64}" ;; \
        *) echo "unsupported architecture $(uname -m)" >&2; exit 1 ;; \
      esac; \
      versions="${HOME}/.local/share/claude/versions"; \
      curl -fsSL --proto "=https" -o /tmp/claude \
        "https://downloads.claude.ai/claude-code-releases/${CLAUDE_VERSION}/${platform}/claude"; \
      echo "${sha}  /tmp/claude" | sha256sum -c -; \
      rm -rf "${versions}"; \
      install -D -m 0755 /tmp/claude "${versions}/${CLAUDE_VERSION}"; \
      ln -sfn "${versions}/${CLAUDE_VERSION}" "${HOME}/.local/bin/claude"; \
      rm -f /tmp/claude; \
      test "$(command -v claude)" = "${HOME}/.local/bin/claude"'

# Claude Code would fetch its official plugin marketplace, about a thousand
# files, into each new sandbox, where no plugin is enabled. The host's copy
# of ~/.claude that aoe seeds sandboxes from should be without it too: aoe
# flushes each file it copies to disk, which took most of a minute a session.
ENV CLAUDE_CODE_DISABLE_OFFICIAL_MARKETPLACE_AUTOINSTALL=1

RUN /bin/bash -euo pipefail -c ' \
      claude --version; codex --version; pi --version; bd --version; aws --version; sky --version; \
      ssh-keygen -F github.com -f /etc/ssh/ssh_known_hosts > /dev/null; \
      test "$(claude --version)" = "${CLAUDE_VERSION} (Claude Code)"; \
      test "$(codex --version)" = "codex-cli ${CODEX_VERSION}"; \
      bd --version | grep -qF "${BD_VERSION}"; \
      gnubg --version < /dev/null | grep -F "GNU Backgammon ${GNUBG_VERSION} " > /dev/null; \
      aws --version | grep -qF "aws-cli/${AWS_CLI_VERSION} "; \
      sky --version | grep -qxF "skypilot, version ${SKY_VERSION}"; \
      rm -rf "${HOME}/.codex/tmp"'
