#!/usr/bin/env bash

# Pinned direct-audio Hamlib dependency embedded in the Jammy CI image.
# shellcheck disable=SC2034

HAMLIB_STREAM_REPOSITORY=https://github.com/dchristle/Hamlib.git
HAMLIB_STREAM_COMMIT=acb4d34b8fb7cb1f5eec29a0a9c1b0e12ce53511
HAMLIB_STREAM_PREFIX=/opt/wsjtx/hamlib-stream
