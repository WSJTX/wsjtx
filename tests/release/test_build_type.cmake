cmake_minimum_required (VERSION 3.25)

if (NOT SOURCE_DIR)
  message (FATAL_ERROR "SOURCE_DIR is required")
endif ()

include ("${SOURCE_DIR}/CMake/Modules/set_build_type.cmake")
set (PROJECT_NAME wsjtx)
set (PROJECT_VERSION_MAJOR 3)
set (PROJECT_VERSION_MINOR 3)
set (PROJECT_VERSION_PATCH 0)

if (DEFINED CHECK_CHANNEL)
  set (WSJT_RELEASE_CHANNEL "${CHECK_CHANNEL}" CACHE STRING "" FORCE)
  set (WSJT_PRERELEASE_NUMBER "${CHECK_PRERELEASE}" CACHE STRING "" FORCE)
  set_build_type ()
  return ()
endif ()

function (assert_equal actual expected description)
  if (NOT "${actual}" STREQUAL "${expected}")
    message (FATAL_ERROR "${description}: expected '${expected}', got '${actual}'")
  endif ()
endfunction ()

function (expect_build_type channel prerelease revision package_revision)
  set (WSJT_RELEASE_CHANNEL "${channel}" CACHE STRING "" FORCE)
  set (WSJT_PRERELEASE_NUMBER "${prerelease}" CACHE STRING "" FORCE)
  set_build_type ()
  assert_equal ("${BUILD_TYPE_REVISION}" "${revision}" "${channel} ${prerelease} version suffix")
  assert_equal ("${BUILD_TYPE_PACKAGE_REVISION}" "${package_revision}" "${channel} ${prerelease} package suffix")
endfunction ()

function (expect_rejected description)
  execute_process (
    COMMAND "${CMAKE_COMMAND}" -D SOURCE_DIR=${SOURCE_DIR} ${ARGN} -P "${CMAKE_CURRENT_LIST_FILE}"
    RESULT_VARIABLE rejected_result
    OUTPUT_QUIET
    ERROR_QUIET)
  if (rejected_result EQUAL 0)
    message (FATAL_ERROR "Invalid input was accepted: ${description}")
  endif ()
endfunction ()

expect_build_type (DEVEL "" "-devel" "-devel")
expect_build_type (BETA 1 "-beta1" "~beta1")
expect_build_type (beta 10 "-beta10" "~beta10")
expect_build_type (RC 2 "-rc2" "~rc2")
expect_build_type (GA "" "" "")

expect_rejected ("BETA without a number" -D CHECK_CHANNEL=BETA -D CHECK_PRERELEASE=)
expect_rejected ("BETA 0" -D CHECK_CHANNEL=BETA -D CHECK_PRERELEASE=0)
expect_rejected ("RC without a number" -D CHECK_CHANNEL=RC -D CHECK_PRERELEASE=)
expect_rejected ("DEVEL with a number" -D CHECK_CHANNEL=DEVEL -D CHECK_PRERELEASE=1)
expect_rejected ("GA with a number" -D CHECK_CHANNEL=GA -D CHECK_PRERELEASE=1)
expect_rejected ("unknown channel" -D CHECK_CHANNEL=ALPHA -D CHECK_PRERELEASE=1)
