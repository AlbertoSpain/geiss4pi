#!/bin/bash -e
# Builds the geiss4pi appliance image via pi-gen + Docker. Internal
# proof-of-concept tool -- not part of the appliance itself.
#
# pi-gen's Docker wrapper (build-docker.sh) uses pi-gen's OWN directory as
# the entire Docker build context and only bind-mounts the config file at
# runtime; there's no way to bind-mount an external stage directory into
# the container. So this script copies stage-geiss4pi/ into the pi-gen
# checkout before invoking it, rather than referencing it by host path.
#
# Requires Docker running locally (`docker info` must succeed) -- this is
# what actually drives the QEMU-emulated arm64 build, not a Pi.

cd "$(dirname "$0")/.."
REPO_ROOT="$PWD"
PI_GEN_DIR="$REPO_ROOT/image/.pi-gen"
CONFIG_FILE="$REPO_ROOT/image/pi-gen-config"

if [ ! -f "$CONFIG_FILE" ]; then
    echo "build-image.sh: $CONFIG_FILE not found." >&2
    echo "Copy image/pi-gen-config.example to image/pi-gen-config and set a real FIRST_USER_PASS first." >&2
    exit 1
fi

if [ ! -d "$PI_GEN_DIR" ]; then
    git clone --depth 1 --branch bookworm-arm64 \
        https://github.com/RPi-Distro/pi-gen.git "$PI_GEN_DIR"
else
    git -C "$PI_GEN_DIR" fetch --depth 1 origin bookworm-arm64
    git -C "$PI_GEN_DIR" reset --hard origin/bookworm-arm64
fi

rm -rf "$PI_GEN_DIR/stage-geiss4pi"
cp -r "$REPO_ROOT/image/stage-geiss4pi" "$PI_GEN_DIR/stage-geiss4pi"

cd "$PI_GEN_DIR"
./build-docker.sh -c "$CONFIG_FILE"

DEPLOY_DIR=$(find "$PI_GEN_DIR/deploy" -maxdepth 1 -name '*-geiss4pi*' | head -n1)
echo "Image ready: $DEPLOY_DIR"
