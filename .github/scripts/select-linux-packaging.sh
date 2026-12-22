#!/usr/bin/env bash
# Decide whether a Linux CI build should create and upload packages.

set -euo pipefail

packaging_changed() {
  # Only skip on a clean diff against the tested merge's first parent.
  # A missing merge or shallow history must keep package validation enabled.
  if ! git rev-parse --quiet --verify HEAD^2 >/dev/null; then
    echo "::warning::PR merge parents unavailable, enabling Linux packaging"
    return 0
  fi
  local status=0
  git diff --quiet --no-renames HEAD^1 HEAD -- \
    CMakeLists.txt CMakeCPackOptions.cmake.in CMake/CPackRemoveNativeRpaths.cmake \
    CMake/Install.cmake CMake/VerifyQtRuntime.cmake.in CMake/release-tarballs.txt \
    CMake/Modules/read_release_tarballs.cmake debian/ package_description.txt \
    wsjtx.desktop message_aggregator.desktop icons/Unix/ \
    .github/actions/build-linux-payload/ .github/actions/upload-release-tarballs/ \
    .github/workflows/{ci,build-linux,build-selected-artifacts}.yml \
    .github/scripts/{select-linux-packaging,linux-artifact-validation,package-cli-tools,smoke-release-tarballs}.sh \
    .github/scripts/{linuxdeploy-excludelist.txt,package-linux-qt6-native.py,package-qt6-release-source.py} \
    .github/scripts/{qt6-source-modules,qt6-security-patches}.tsv \
    '.github/scripts/validate-linux-*.sh' \
    '.github/scripts/tests/test_package_*.py' .github/scripts/tests/test_linux_artifact_validation.py \
    || status=$?
  if (( status > 1 )); then
    echo "::warning::Cannot compare PR packaging paths, enabling Linux packaging"
  fi
  (( status != 0 ))
}

should_build_linux_packages() {
  local event_name=$1
  local ref=$2
  local full_ci=$3
  local packaging_changed=${4:-false}

  case "$event_name" in
    pull_request)
      [ "$full_ci" = true ] || [ "$packaging_changed" = true ]
      ;;
    push)
      [ "$ref" != "refs/heads/develop" ]
      ;;
    *)
      return 0
      ;;
  esac
}

expect_policy() {
  local expected=$1
  shift
  local actual=false
  if should_build_linux_packages "$@"; then
    actual=true
  fi
  if [ "$actual" != "$expected" ]; then
    echo "self-test failed: expected packaging=$expected for $*, got $actual" >&2
    exit 1
  fi
}

if [ "${1:-}" = "--self-test" ]; then
  expect_policy false pull_request refs/pull/581/merge false false
  expect_policy true pull_request refs/pull/581/merge false true
  expect_policy true pull_request refs/pull/581/merge true
  expect_policy false push refs/heads/develop false
  expect_policy false push refs/heads/develop true
  expect_policy true push refs/heads/release/3.2 false
  expect_policy true workflow_dispatch refs/heads/develop false
  expect_policy true workflow_dispatch refs/heads/topic false
  expect_policy true schedule refs/heads/develop false

  echo "select-linux-packaging.sh self-test passed"
  exit 0
fi

changed=false
if [[ ${EVENT_NAME:-} == pull_request && ${FULL_CI:-false} != true ]] && packaging_changed; then
  changed=true
fi
build_packages=false
if should_build_linux_packages \
    "${EVENT_NAME:-}" "${GITHUB_REF:-}" "${FULL_CI:-false}" "$changed"; then
  build_packages=true
fi

echo "Build Linux packages: $build_packages"
echo "Packaging policy: event=${EVENT_NAME:-unknown}, ref=${GITHUB_REF:-unknown}, full-ci=${FULL_CI:-false}, packaging-changed=$changed"
if [ -n "${GITHUB_OUTPUT:-}" ]; then
  echo "build_packages=$build_packages" >> "$GITHUB_OUTPUT"
fi
