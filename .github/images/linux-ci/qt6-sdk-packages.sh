#!/usr/bin/env bash

# Build dependencies for the native and ARMHF Qt 6 SDKs.
QT6_SDK_PACKAGES=(
  libasound2-dev libatspi2.0-dev libcups2-dev libdbus-1-dev libegl1-mesa-dev
  libfontconfig1-dev libfreetype-dev libgl1-mesa-dev libopengl-dev
  libpipewire-0.3-dev libpulse-dev libspa-0.2-dev libssl-dev
  libx11-dev libx11-xcb-dev libxcb1-dev libxcb-cursor-dev libxcb-glx0-dev
  libxcb-icccm4-dev libxcb-image0-dev libxcb-keysyms1-dev libxcb-randr0-dev
  libxcb-render-util0-dev libxcb-shape0-dev libxcb-shm0-dev libxcb-sync-dev
  libxcb-util-dev libxcb-xfixes0-dev libxcb-xinerama0-dev libxcb-xkb-dev
  libxext-dev libxfixes-dev libxi-dev libxrender-dev libxkbcommon-dev libxkbcommon-x11-dev
)
