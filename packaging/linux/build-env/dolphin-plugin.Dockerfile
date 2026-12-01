# Build and test environment for the Dolphin overlay-icon plugin (linux/dolphin/overlay, #593).
# Debian 13 ships KDE Frameworks 6.13 and Qt 6.8, the oldest the plugin supports.
FROM debian:13@sha256:3cda3ca472ce45507a5109c6a3907093e24d9ae67d55954c9a07a45665dafba2

RUN apt-get update -qq \
 && apt-get install -y -qq --no-install-recommends \
      cmake make g++ extra-cmake-modules qt6-base-dev libkf6kio-dev libkf6coreaddons-dev \
 && rm -rf /var/lib/apt/lists/*
