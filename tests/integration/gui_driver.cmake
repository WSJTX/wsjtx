# SPDX-License-Identifier: GPL-3.0-or-later
if (NOT DEFINED ENV{WSJT_TEST_ROOT} OR NOT "$ENV{WSJT_TEST_ID}" MATCHES "^[0-9a-f]+$")
  message (FATAL_ERROR "Run the GUI driver through wsjtx_gui_test_launcher")
endif ()
set (artifact_dir "${WORK_DIR}/$ENV{WSJT_TEST_ID}")
set (WORK_DIR "$ENV{WSJT_TEST_ROOT}/work")
file (MAKE_DIRECTORY "${WORK_DIR}" "${artifact_dir}")

if (CMAKE_SCRIPT_MODE_FILE MATCHES "run_tx_loopback")
  set (role "$ENV{WSJT_TEST_ROOT}/replay")
  file (MAKE_DIRECTORY "${role}/tmp" "${role}/config" "${role}/data" "${role}/cache" "${role}/runtime")
  set (replay_environment
    "WSJT_TEST_ROLE=replay"
    "WSJT_QMAP_SHARED_MEMORY_KEY=wj-$ENV{WSJT_TEST_ID}-replay"
    "TMPDIR=${role}/tmp" "TEMP=${role}/tmp" "TMP=${role}/tmp")
  if (CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    execute_process (COMMAND chmod 700 "${role}/runtime" RESULT_VARIABLE chmod_result)
    if (NOT chmod_result STREQUAL "0")
      message (FATAL_ERROR "Cannot secure replay runtime directory")
    endif ()
    list (APPEND replay_environment
      "HOME=${role}" "XDG_RUNTIME_DIR=${role}/runtime"
      "XDG_CONFIG_HOME=${role}/.qttest/config"
      "XDG_DATA_HOME=${role}/.qttest/share"
      "XDG_CACHE_HOME=${role}/.qttest/cache")
  endif ()
endif ()
