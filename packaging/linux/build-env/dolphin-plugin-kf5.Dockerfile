# Build and test environment for the Dolphin overlay-icon plugin's Plasma 5 build (linux/dolphin/overlay, #617).
# Ubuntu 22.04 ships KDE Frameworks 5.92 and Qt 5.15.3, the oldest the plugin supports, and glibc 2.35, the release's limit.
FROM ubuntu:22.04@sha256:b000e69a50ff940390233025e7a337fb8469b509e2334fa4d018ac30f3e18cdb

RUN apt-get update -qq \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
      cmake make g++ extra-cmake-modules qtbase5-dev libkf5kio-dev libkf5coreaddons-dev \
 && rm -rf /var/lib/apt/lists/*
