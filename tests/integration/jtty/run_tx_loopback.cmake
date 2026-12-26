foreach (required_variable WSJTX WORK_DIR EXPECTED)
  if (NOT DEFINED ${required_variable} OR "${${required_variable}}" STREQUAL "")
    message (FATAL_ERROR "${required_variable} is required")
  endif ()
endforeach ()

if (NOT DEFINED AUDIO_SPEED)
  set (AUDIO_SPEED 4)
endif ()
if (NOT AUDIO_SPEED MATCHES "^[1-4]$")
  message (FATAL_ERROR "AUDIO_SPEED must be an integer from 1 through 4")
endif ()
if (NOT DEFINED TEST_ID)
  set (TEST_ID "test_wsjtx_jtty_tx_loopback")
endif ()
if (NOT TEST_ID MATCHES "^[A-Za-z0-9_-]+$")
  message (FATAL_ERROR "TEST_ID must contain only letters, digits, underscores, or hyphens")
endif ()

string (RANDOM LENGTH 12 ALPHABET 0123456789abcdef run_id)
set (rig_name "CTEST-JTTY-${run_id}")

include ("${CMAKE_CURRENT_LIST_DIR}/../gui_driver.cmake")
set (capture "${WORK_DIR}/jtty-tx-loopback.wav")

execute_process (
  COMMAND "${WSJTX}"
    --jtty-tx-loopback-test "${capture}"
    --test-audio-speed "${AUDIO_SPEED}"
    --rig-name "${rig_name}-CAPTURE"
  WORKING_DIRECTORY "${WORK_DIR}"
  TIMEOUT 210
  RESULT_VARIABLE capture_result
  OUTPUT_VARIABLE capture_stdout
  ERROR_VARIABLE capture_stderr)
file (WRITE "${artifact_dir}/capture.stdout.log" "${capture_stdout}")
file (WRITE "${artifact_dir}/capture.stderr.log" "${capture_stderr}")
if (NOT capture_result STREQUAL "0")
  message (FATAL_ERROR
    "WSJT-X JTTY transmit capture failed with exit code ${capture_result}\n"
    "stdout:\n${capture_stdout}\n"
    "stderr:\n${capture_stderr}")
endif ()

if (NOT EXISTS "${capture}")
  message (FATAL_ERROR "WSJT-X did not create ${capture}")
endif ()
file (COPY "${capture}" DESTINATION "${artifact_dir}")
file (SIZE "${capture}" capture_size)
if (capture_size LESS 45)
  message (FATAL_ERROR "WSJT-X created a malformed ${capture_size}-byte WAV")
endif ()
file (READ "${capture}" capture_header OFFSET 0 LIMIT 28 HEX)
if (NOT capture_header MATCHES
    "^52494646........57415645666d7420100000000100010080bb0000$")
  message (FATAL_ERROR
    "WSJT-X capture is not a 48 kHz mono PCM RIFF/WAVE file: ${capture_header}")
endif ()

execute_process (
  COMMAND "${CMAKE_COMMAND}" -E env
    ${replay_environment}
    "${WSJTX}"
    --jtty-live-audio-test "${capture}"
    --jtty-live-audio-expected "${EXPECTED}"
    --test-audio-speed "${AUDIO_SPEED}"
    --rig-name "${rig_name}-REPLAY"
  WORKING_DIRECTORY "${WORK_DIR}"
  TIMEOUT 375
  RESULT_VARIABLE replay_result
  OUTPUT_VARIABLE replay_stdout
  ERROR_VARIABLE replay_stderr)
file (WRITE "${artifact_dir}/replay.stdout.log" "${replay_stdout}")
file (WRITE "${artifact_dir}/replay.stderr.log" "${replay_stderr}")
if (NOT replay_result STREQUAL "0")
  message (FATAL_ERROR
    "WSJT-X JTTY transmit replay failed with exit code ${replay_result}\n"
    "stdout:\n${replay_stdout}\n"
    "stderr:\n${replay_stderr}")
endif ()

message (STATUS "WSJT-X JTTY transmit loopback smoke test passed")
