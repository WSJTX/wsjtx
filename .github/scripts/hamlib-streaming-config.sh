#!/usr/bin/env bash

# Pinned direct-audio Hamlib dependency embedded in the Jammy CI image.
# shellcheck disable=SC2034

HAMLIB_STREAM_REPOSITORY=https://github.com/dchristle/Hamlib.git
HAMLIB_STREAM_COMMIT=f8a546b94ba5f8735b29aea7551a635a7925b0ed
HAMLIB_STREAM_PREFIX=/opt/wsjtx/hamlib-stream
