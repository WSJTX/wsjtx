#!/usr/bin/env bash

# Shared dependency tuple embedded in the normal and ARM Linux CI images.
# shellcheck disable=SC2034

LINUX_CI_IMAGE_SCHEMA=1
JAMMY_CMAKE_VERSION=3.25.3
JAMMY_CMAKE_SHA256=d4d2ba83301b215857d3b6590cd4434a414fa151c5807693abe587bd6c03581e


LINUX_HAMLIB_REF=4.7.2
LINUX_HAMLIB_COMMIT=40f63488fe0bd751b147f48d62fd217bf53713a0

LINUX_CI_PREFIX=/opt/wsjtx
LINUX_HAMLIB_PREFIX=${LINUX_CI_PREFIX}/hamlib
LINUX_FFTW_PREFIX=${LINUX_CI_PREFIX}/fftw
LINUX_QT_ADS_PREFIX=${LINUX_CI_PREFIX}/qt-ads

# shellcheck source=.github/scripts/fftw-version.sh
. "$(dirname "${BASH_SOURCE[0]}")/fftw-version.sh"
