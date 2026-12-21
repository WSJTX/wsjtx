#!/usr/bin/env bash
set -euo pipefail

VERSION="${VERSION:?missing}"
ARCH="${ARCH:?missing}"
HAMLIB_BRANCH="${HAMLIB_BRANCH:?missing}"
if [ "$ARCH" != armhf ]; then
  echo "validate-linux-armhf-runtime.sh supports only arch=armhf" >&2
  exit 2
fi
case "${ARMHF_TESTS:?missing}" in
  skip) ;;
  standard) filters=(-LE '^(decode-thread-long|runtime)$') ;;
  all) filters=() ;;
  *) echo "Unsupported ARMHF test profile: $ARMHF_TESTS" >&2; exit 2 ;;
esac

github_api_token="${GITHUB_TOKEN:-}"
unset GITHUB_TOKEN
cd /work
# shellcheck source=.github/scripts/armhf-ci-image-config.sh
source .github/scripts/armhf-ci-image-config.sh
.github/scripts/verify-armhf-ci-image.sh runtime "$ARCH" "$HAMLIB_BRANCH"

export LD_LIBRARY_PATH="$ARMHF_RUNTIME_PREFIX"
if [ "${WSJTX_BUILD_QT_MAJOR:-5}" = 6 ]; then
  export LD_LIBRARY_PATH="$ARMHF_QT6_PREFIX/lib:$LD_LIBRARY_PATH"
  export QT_PLUGIN_PATH="$ARMHF_QT6_PREFIX/plugins"
fi

if [ "$ARMHF_TESTS" != skip ]; then
  echo "::group::ARMHF CTest"
  started="$(date +%s)"
  set +e
  (
    cd wsjtx-build
    QT_QPA_PLATFORM=xcb \
      xvfb-run -a -s "-screen 0 1280x1024x24" \
      ctest --parallel 3 "${filters[@]}" --output-on-failure --output-junit ctest-results.xml
  ) 2>&1 | tee wsjtx-build/ctest-armhf.log
  status=${PIPESTATUS[0]}
  set -e
  ended="$(date +%s)"
  {
    printf 'started_epoch=%s\n' "$started"
    printf 'ended_epoch=%s\n' "$ended"
    printf 'duration_seconds=%s\n' "$((ended - started))"
    printf 'status=%s\n' "$status"
  } > wsjtx-build/armhf-ctest-timing.env
  echo "::endgroup::"
  if [ "$status" -ne 0 ]; then
    exit "$status"
  fi
fi

if [ "${BUILD_PACKAGES:?missing}" = true ]; then
  started="$(date +%s)"
  set +e
  GITHUB_TOKEN="$github_api_token" .github/scripts/package-linux-armhf.sh
  status=$?
  set -e
  ended="$(date +%s)"
  {
    printf 'started_epoch=%s\n' "$started"
    printf 'ended_epoch=%s\n' "$ended"
    printf 'duration_seconds=%s\n' "$((ended - started))"
    printf 'status=%s\n' "$status"
  } > wsjtx-build/armhf-package-timing.env
  if [ "$status" -ne 0 ]; then
    exit "$status"
  fi
fi
