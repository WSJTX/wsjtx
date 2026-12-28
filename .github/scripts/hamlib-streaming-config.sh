#!/usr/bin/env bash

# Pinned direct-audio Hamlib dependency embedded in the Jammy CI image.
# shellcheck disable=SC2034

HAMLIB_STREAM_REPOSITORY=https://github.com/dchristle/Hamlib.git
HAMLIB_STREAM_COMMIT=6fdda30b5c685db81c0043cda5f5e4f57cc5624c
HAMLIB_STREAM_PREFIX=/opt/wsjtx/hamlib-stream
