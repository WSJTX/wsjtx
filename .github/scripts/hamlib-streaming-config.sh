#!/usr/bin/env bash

# Pinned direct-audio Hamlib dependency embedded in the Jammy CI image.
# shellcheck disable=SC2034

HAMLIB_STREAM_REPOSITORY=https://github.com/dchristle/Hamlib.git
HAMLIB_STREAM_COMMIT=e71e4ed2d293cc26861fa43f3e26531793fb8691
HAMLIB_STREAM_PREFIX=/opt/wsjtx/hamlib-stream
