if (NOT DEFINED MODE)
  set (MODE JT9)
endif ()
if (NOT MODE STREQUAL "JT4" AND NOT MODE STREQUAL "JT9" AND NOT MODE STREQUAL "JT65"
    AND NOT MODE STREQUAL "Q65"
    AND NOT MODE STREQUAL "FST4" AND NOT MODE STREQUAL "FST4W")
  message (FATAL_ERROR "MODE must be JT4, JT9, JT65, Q65, FST4, or FST4W")
endif ()
string (TOLOWER "${MODE}" mode_option)

foreach (required_variable WSJTX SAMPLE EXPECTED_MESSAGE WORK_DIR)
  if (NOT DEFINED ${required_variable} OR "${${required_variable}}" STREQUAL "")
    message (FATAL_ERROR "${required_variable} is required")
  endif ()
endforeach ()

string (RANDOM LENGTH 12 ALPHABET 0123456789abcdef run_id)
set (rig_name "CTEST-${MODE}-WAV-${run_id}")
include ("${CMAKE_CURRENT_LIST_DIR}/../gui_driver.cmake")

if (MODE STREQUAL "FST4" OR MODE STREQUAL "FST4W")
  set (timestamped_sample "${WORK_DIR}/261003_001500.wav")
  configure_file ("${SAMPLE}" "${timestamped_sample}" COPYONLY)
  set (SAMPLE "${timestamped_sample}")
endif ()

set (wav_timeout 80)
if (MODE MATCHES "^FST4")
  set (wav_timeout 375)
endif ()
execute_process (
  COMMAND "${WSJTX}"
    --test-mode
    --${mode_option}-wav-test "${SAMPLE}"
    --${mode_option}-wav-expected "${EXPECTED_MESSAGE}"
    --rig-name "${rig_name}"
  WORKING_DIRECTORY "${WORK_DIR}"
  TIMEOUT ${wav_timeout}
  RESULT_VARIABLE wsjtx_result
  OUTPUT_VARIABLE wsjtx_stdout
  ERROR_VARIABLE wsjtx_stderr)
file (WRITE "${artifact_dir}/stdout.log" "${wsjtx_stdout}")
file (WRITE "${artifact_dir}/stderr.log" "${wsjtx_stderr}")
if (NOT wsjtx_result STREQUAL "0")
  message (FATAL_ERROR
    "WSJT-X ${MODE} WAV test failed with exit code ${wsjtx_result}\n"
    "stdout:\n${wsjtx_stdout}\n"
    "stderr:\n${wsjtx_stderr}")
endif ()

message (STATUS "WSJT-X ${MODE} WAV decode and repeat passed")
