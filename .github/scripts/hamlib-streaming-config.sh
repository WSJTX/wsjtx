#!/usr/bin/env bash

# Pinned direct-audio Hamlib dependency embedded in the Jammy CI image.
# shellcheck disable=SC2034

HAMLIB_STREAM_REPOSITORY=https://github.com/dchristle/Hamlib.git
HAMLIB_STREAM_COMMIT=aef21baf1cefb22f5aa1db8693c547b4c8dd1fa4
HAMLIB_STREAM_PREFIX=/opt/wsjtx/hamlib-stream
