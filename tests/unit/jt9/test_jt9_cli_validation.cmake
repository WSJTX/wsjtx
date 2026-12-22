# End-to-end CLI wiring and WAV error-path checks for jt9 and wsjt-codec.
# Exhaustive CLI option/range/submode matrices live in test_jt9_cli_parse.

function (require_rejection option value)
  execute_process (
    COMMAND "${program}" "${option}" "${value}"
    RESULT_VARIABLE result
    ERROR_VARIABLE stderr)
  if (NOT "${result}" STREQUAL "2")
    message (FATAL_ERROR "${program_name} ${option}=${value} exited with ${result}, expected 2")
  endif ()
  if (NOT stderr MATCHES "${program_name}: invalid value")
    message (FATAL_ERROR "${option}=${value} did not report a validation error: ${stderr}")
  endif ()
endfunction ()

function (require_text_acceptance option value)
  execute_process (
    COMMAND "${program}" "${option}" "${value}" --version
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr)
  if (NOT "${result}" STREQUAL "0" OR NOT stdout MATCHES "^${program_name} [0-9]" OR
      NOT stderr STREQUAL "")
    message (FATAL_ERROR "${program_name} ${option}=${value} did not accept its argument: ${stdout}${stderr}")
  endif ()
endfunction ()

function (require_mode_result expected_stderr)
  execute_process (
    COMMAND "${program}" ${ARGN} "${missing_wav}"
    RESULT_VARIABLE result
    ERROR_VARIABLE stderr
    TIMEOUT 10)
  if (NOT "${result}" STREQUAL "2" OR NOT stderr MATCHES "${expected_stderr}")
    message (FATAL_ERROR "${program_name} ${ARGN} produced an unexpected result (${result}): ${stderr}")
  endif ()
endfunction ()

set (decode_timeout 60)
if (WSJT_ENABLE_TSAN)
  set (decode_timeout 180)
endif ()

function (require_wav_rejection name timeout expected_stderr)
  set (directory "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/jt9-wav-error-${program_name}-${name}")
  file (REMOVE_RECURSE "${directory}")
  file (MAKE_DIRECTORY "${directory}")
  execute_process (
    COMMAND "${program}" -a "${directory}" -t "${directory}" -r "${source_dir}" ${ARGN}
    WORKING_DIRECTORY "${directory}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT ${timeout})
  if (NOT "${result}" STREQUAL "2" OR NOT stderr MATCHES "${expected_stderr}" OR
      stderr MATCHES "Sanitizer|runtime error:")
    message (FATAL_ERROR "${program_name} ${name} produced an unexpected result (${result}): ${stdout}${stderr}")
  endif ()
  set (wav_stdout "${stdout}" PARENT_SCOPE)
endfunction ()

set (missing_wav "${CMAKE_CURRENT_BINARY_DIR}/jt9-cli-validation-missing.wav")
if (EXISTS "${missing_wav}")
  message (FATAL_ERROR "CLI validation requires an absent WAV path: ${missing_wav}")
endif ()
get_filename_component (source_dir "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set (valid_wav "${source_dir}/samples/FT8/210703_133430.wav")
set (wrong_rate_wav "${source_dir}/samples/JT4/JT4F/OK1KIR_141105_175700.WAV")

foreach (program "${JT9}" "${WSJT_CODEC}")
  get_filename_component (program_name "${program}" NAME_WE)

  # Help and version precedence over WAV and out-of-range WAV scheduling options,
  # plus help text wiring for both binaries.
  execute_process (
    COMMAND "${program}" -D 5 -E 4 --help "${missing_wav}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE help
    ERROR_VARIABLE stderr
    TIMEOUT 10)
  if (NOT "${result}" STREQUAL "0" OR NOT stderr STREQUAL "" OR
      NOT help MATCHES "Usage: ${program_name}" OR
      NOT help MATCHES "select a mode" OR
      NOT help MATCHES "-W[\r\n ]+--fst4w[\r\n]" OR
      NOT help MATCHES "-Y[\r\n ]+--fst4w-hash[\r\n]" OR
      NOT help MATCHES "QSO progress \\(0-5\\), default PROGRESS=0")
    message (FATAL_ERROR "${program_name} --help failed: ${help}${stderr}")
  endif ()

  execute_process (
    COMMAND "${program}" -D 5 -E 4 --version "${missing_wav}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 10)
  if (NOT "${result}" STREQUAL "0" OR NOT stdout MATCHES "^${program_name} [0-9]" OR
      NOT stderr STREQUAL "")
    message (FATAL_ERROR "${program_name} --version with a WAV argument failed: ${stdout}${stderr}")
  endif ()

  # Missing mode must exit 2 before creating any files in the working directory.
  string (RANDOM LENGTH 12 ALPHABET 0123456789abcdef run_id)
  set (empty_dir "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/jt9-missing-mode-${program_name}-${run_id}")
  file (MAKE_DIRECTORY "${empty_dir}")
  execute_process (
    COMMAND "${program}" "${missing_wav}"
    WORKING_DIRECTORY "${empty_dir}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 10)
  file (GLOB written LIST_DIRECTORIES true "${empty_dir}/*")
  if (NOT "${result}" STREQUAL "2" OR NOT stderr MATCHES "WAV decoding requires a mode" OR written)
    message (FATAL_ERROR "${program_name} missing-mode check failed (${result}, files: ${written}): ${stdout}${stderr}")
  endif ()
  file (REMOVE_RECURSE "${empty_dir}")

  # Representative CLI diagnostic / exit-2 / retired-option wiring on both binaries.
  require_rejection (-Q 6)
  require_mode_result ("invalid value for -b: D.*A-C for JT65" -b D --jt65)
  require_mode_result ("invalid value for -b: E.*A-D for Q65 at 15 s" -b E -p 15 --q65)
  execute_process (
    COMMAND "${program}" --tx-jt9 --ft8 "${missing_wav}"
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
    TIMEOUT 10)
  if (NOT stderr MATCHES "error: unrecognised option: --tx-jt9([\r\n]|$)" OR
      NOT stdout MATCHES "Usage: ${program_name}" OR stdout MATCHES "--tx-jt9")
    message (FATAL_ERROR "${program_name} did not reject retired --tx-jt9: ${stdout}${stderr}")
  endif ()

  # WAV error paths and post-decode cleanup for standard and multithreaded FT8.
  require_mode_result ("cannot read WAV file" --ft8)
  require_mode_result ("cannot read WAV file" --ft8 -M)
  if (EXISTS "${valid_wav}" AND EXISTS "${wrong_rate_wav}")
    foreach (mtd IN ITEMS "" "-M")
      string (REPLACE "-" "" profile "standard${mtd}")
      set (decode_bounds -w 0 -L 1100 -H 1300)
      if (mtd STREQUAL "-M")
        list (APPEND decode_bounds -C 1 -E 1 -R 1 -Z -N 1)
      endif ()
      require_wav_rejection ("${profile}-wrong-rate" 60 "unsupported 11025 Hz WAV sample rate" --ft8 ${mtd} "${wrong_rate_wav}")
      if (wav_stdout MATCHES "<DecodeFinished>")
        message (FATAL_ERROR "${program_name} decoded an unsupported-rate WAV: ${wav_stdout}")
      endif ()
      require_wav_rejection ("${profile}-valid-then-missing" ${decode_timeout} "cannot read WAV file" --ft8 ${mtd} ${decode_bounds} "${valid_wav}" "${missing_wav}")
      if (NOT wav_stdout MATCHES "CQ F5RXL IN94" OR NOT wav_stdout MATCHES "<DecodeFinished>")
        message (FATAL_ERROR "${program_name} did not decode the valid WAV before rejecting missing input: ${wav_stdout}")
      endif ()
    endforeach ()
  else ()
    message (STATUS "Skipping ${program_name} sample-dependent WAV error checks: FT8 or JT4 sample is unavailable")
  endif ()
endforeach ()

# OS argv transport checks (empty, whitespace, tab-padded, and >500-char untruncated length).
set (program "${JT9}")
set (program_name "jt9")
require_text_acceptance (-c "")
require_text_acceptance (-c " \t ")
require_text_acceptance (-c "\tPJ4/K1ABC\t")
string (REPEAT " " 500 oversized_pad)
set (oversized_call "${oversized_pad}K")
require_rejection (-c "${oversized_call}")

# wsjt-codec stream startup wiring (stdin EOF must not run before CLI validation).
set (program "${WSJT_CODEC}")
set (program_name "wsjt-codec")
require_mode_result ("WAV decoding requires a mode" --stream)
set (empty_stdin "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary/jt9-cli-empty-stdin")
file (MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Testing/Temporary")
file (WRITE "${empty_stdin}" "")
execute_process (
  COMMAND "${program}" -b D --jt65
  INPUT_FILE "${empty_stdin}"
  RESULT_VARIABLE result
  ERROR_VARIABLE stderr
  TIMEOUT 10)
if (NOT "${result}" STREQUAL "2" OR NOT stderr MATCHES "invalid value for -b: D.*A-C for JT65")
  message (FATAL_ERROR "wsjt-codec did not reject its invalid startup submode: ${stderr}")
endif ()
execute_process (
  COMMAND "${program}" -b E -p 15 --q65
  INPUT_FILE "${empty_stdin}"
  RESULT_VARIABLE result
  ERROR_VARIABLE stderr
  TIMEOUT 10)
if (NOT "${result}" STREQUAL "2" OR NOT stderr MATCHES "invalid value for -b: E.*A-D for Q65 at 15 s")
  message (FATAL_ERROR "wsjt-codec did not reject its invalid Q65-15 startup submode: ${stderr}")
endif ()
execute_process (
  COMMAND "${program}" -6 -9
  INPUT_FILE "${empty_stdin}"
  RESULT_VARIABLE result
  OUTPUT_VARIABLE stdout
  ERROR_VARIABLE stderr
  TIMEOUT 10)
if (NOT "${result}" STREQUAL "2" OR NOT stderr MATCHES "-6 and -9 cannot be combined" OR
    NOT stdout STREQUAL "")
  message (FATAL_ERROR "wsjt-codec accepted combined-mode startup for -6 -9: ${stderr}")
endif ()
