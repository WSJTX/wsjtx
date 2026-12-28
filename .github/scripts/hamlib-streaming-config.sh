#!/usr/bin/env bash

# Pinned direct-audio Hamlib dependency embedded in the Jammy CI image.
# shellcheck disable=SC2034

HAMLIB_STREAM_REPOSITORY=https://github.com/dchristle/Hamlib.git
HAMLIB_STREAM_COMMIT=685e57a1403af5d029462bc8198656fab473f4aa
HAMLIB_STREAM_PREFIX=/opt/wsjtx/hamlib-stream
