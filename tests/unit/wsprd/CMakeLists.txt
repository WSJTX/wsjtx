add_executable (test_wsprd_utils
  test_wsprd_utils.c
  ${CMAKE_SOURCE_DIR}/lib/lookup3.c
  ${CMAKE_SOURCE_DIR}/lib/wsprd/wsprd_utils.c
  ${CMAKE_SOURCE_DIR}/lib/wsprd/nhash.c)

add_test (NAME test_wsprd_utils COMMAND test_wsprd_utils)

add_executable (test_wav_metadata
  test_wav_metadata.c
  ${CMAKE_SOURCE_DIR}/lib/wsprd/wav_metadata.c)
target_include_directories (test_wav_metadata PRIVATE ${CMAKE_SOURCE_DIR})
add_test (NAME test_wav_metadata COMMAND test_wav_metadata)
set_tests_properties (test_wav_metadata PROPERTIES LABELS "decoder;wsprd" TIMEOUT 60)

# wsprd_decode.h's calls over the decoder, in one process. Three rows decode
# the in-tree sample, which source archives omit.
add_executable (test_wsprd_decode test_wsprd_decode.c
  $<TARGET_OBJECTS:wsprd_decode>
  $<TARGET_OBJECTS:wsjt_wspr>
  ${CMAKE_SOURCE_DIR}/lib/lookup3.c
  ${CMAKE_SOURCE_DIR}/lib/wsprd/nhash.c
  ${CMAKE_SOURCE_DIR}/lib/indexx.f90
  ${CMAKE_SOURCE_DIR}/lib/wsprd/osdwspr.f90
  ${CMAKE_SOURCE_DIR}/lib/wsprd/wspr_parallel.f90)
target_include_directories (test_wsprd_decode PRIVATE ${CMAKE_SOURCE_DIR} ${FFTW3_INCLUDE_DIRS})
target_link_libraries (test_wsprd_decode ${FFTW3_LIBRARIES} ${LIBM_LIBRARIES})
# With OpenMP where the build has it, so that the threads rows compare
# thread counts (wsjt-codec's build of the decoder).
if (TARGET wsjt_fortran_openmp)
  target_link_libraries (test_wsprd_decode wsjt_fortran_openmp)
endif ()
set (wsprd_decode_sample "${CMAKE_SOURCE_DIR}/samples/WSPR/150426_0918.wav")
set (wsprd_decode_scratch "${CMAKE_CURRENT_BINARY_DIR}/test_wsprd_decode_hash")
file (MAKE_DIRECTORY "${wsprd_decode_scratch}")
add_test (NAME test_wsprd_decode_hash_roundtrip
  COMMAND test_wsprd_decode hash_roundtrip "${wsprd_decode_sample}" "${wsprd_decode_scratch}")
add_test (NAME test_wsprd_decode_run_file
  COMMAND test_wsprd_decode run_file "${wsprd_decode_sample}" "${wsprd_decode_scratch}")
add_test (NAME test_wsprd_decode_short_name
  COMMAND test_wsprd_decode short_name "${wsprd_decode_sample}" "${wsprd_decode_scratch}")
set (wsprd_decode_tests
  test_wsprd_decode_hash_roundtrip test_wsprd_decode_run_file test_wsprd_decode_short_name)
if (NOT EXISTS "${wsprd_decode_sample}")
  set_tests_properties (${wsprd_decode_tests} PROPERTIES DISABLED TRUE)
endif ()
add_test (NAME test_wsprd_decode_unresolved_type3 COMMAND test_wsprd_decode unresolved_type3)
add_test (NAME test_wsprd_decode_type2_grid
  COMMAND test_wsprd_decode type2_grid "${wsprd_decode_scratch}")
add_test (NAME test_wsprd_decode_unencodable_text COMMAND test_wsprd_decode unencodable_text)
add_test (NAME test_wsprd_decode_calibration_passes COMMAND test_wsprd_decode calibration_passes)
add_test (NAME test_wsprd_decode_osd_distance COMMAND test_wsprd_decode osd_distance)
add_test (NAME test_wsprd_decode_osd_pairs COMMAND test_wsprd_decode osd_pairs)
add_test (NAME test_wsprd_decode_decoder_api COMMAND test_wsprd_decode decoder_api)
add_test (NAME test_wsprd_decode_thread_rule COMMAND test_wsprd_decode thread_rule)
list (APPEND wsprd_decode_tests test_wsprd_decode_unresolved_type3 test_wsprd_decode_type2_grid
  test_wsprd_decode_unencodable_text test_wsprd_decode_calibration_passes
  test_wsprd_decode_osd_distance test_wsprd_decode_osd_pairs test_wsprd_decode_decoder_api
  test_wsprd_decode_thread_rule)
set_tests_properties (${wsprd_decode_tests} PROPERTIES LABELS "decoder;wsprd" TIMEOUT 120)
add_test (NAME test_wsprd_decode_threads COMMAND test_wsprd_decode threads)
set_tests_properties (test_wsprd_decode_threads PROPERTIES SKIP_RETURN_CODE 77)
# The OSD row verifies that the shim overrides dynamic teams.
add_test (NAME test_wsprd_decode_osd_threads COMMAND test_wsprd_decode osd_threads)
set (wsprd_decode_thread_timeout 600)
if (WSJT_ENABLE_ASAN_UBSAN)
  set (wsprd_decode_thread_timeout 1800)
endif ()
if (WSJT_ENABLE_TSAN)
  set (wsprd_decode_thread_timeout 3600)
endif ()
set_tests_properties (test_wsprd_decode_threads test_wsprd_decode_osd_threads PROPERTIES
  LABELS "decoder;wsprd" TIMEOUT ${wsprd_decode_thread_timeout})
set_tests_properties (test_wsprd_decode_osd_threads PROPERTIES ENVIRONMENT "OMP_DYNAMIC=true;OMP_NUM_THREADS=1")

# The decoder without the memory a decode needs: it includes wspr_decoder.c,
# with its allocations counted and refused, in place of wsjt_wspr's object,
# and builds the rest of wsjt_wspr's sources (wspr_decoder_CSRCS in
# CMake/Sources.cmake) as they are.
if (NOT "lib/wsprd/wspr_decoder.c" IN_LIST wspr_decoder_CSRCS)
  message (FATAL_ERROR "test_wsprd_memory: wspr_decoder_CSRCS (CMake/Sources.cmake) does not list lib/wsprd/wspr_decoder.c")
endif ()
set (wsprd_memory_decoder_sources ${wspr_decoder_CSRCS})
list (REMOVE_ITEM wsprd_memory_decoder_sources lib/wsprd/wspr_decoder.c)
list (TRANSFORM wsprd_memory_decoder_sources PREPEND "${CMAKE_SOURCE_DIR}/")
add_executable (test_wsprd_memory test_wsprd_memory.c
  $<TARGET_OBJECTS:wsprd_decode>
  ${wsprd_memory_decoder_sources}
  ${CMAKE_SOURCE_DIR}/lib/lookup3.c
  ${CMAKE_SOURCE_DIR}/lib/wsprd/nhash.c
  ${CMAKE_SOURCE_DIR}/lib/indexx.f90
  ${CMAKE_SOURCE_DIR}/lib/wsprd/osdwspr.f90
  ${CMAKE_SOURCE_DIR}/lib/wsprd/wspr_parallel.f90)
target_include_directories (test_wsprd_memory PRIVATE ${CMAKE_SOURCE_DIR} ${FFTW3_INCLUDE_DIRS})
target_link_libraries (test_wsprd_memory ${FFTW3_LIBRARIES} ${LIBM_LIBRARIES})
if (TARGET wsjt_fortran_openmp)
  target_link_libraries (test_wsprd_memory wsjt_fortran_openmp)
endif ()
set (wsprd_memory_scratch "${CMAKE_CURRENT_BINARY_DIR}/test_wsprd_memory_scratch")
file (MAKE_DIRECTORY "${wsprd_memory_scratch}")
add_test (NAME test_wsprd_memory_osd
  COMMAND test_wsprd_memory osd "${wsprd_decode_sample}" "${wsprd_memory_scratch}")
add_test (NAME test_wsprd_memory_each_allocation
  COMMAND test_wsprd_memory each_allocation "${wsprd_decode_sample}")
add_test (NAME test_wsprd_memory_depth3
  COMMAND test_wsprd_memory depth3 "${wsprd_decode_sample}")
add_test (NAME test_wsprd_memory_wsprd_file
  COMMAND test_wsprd_memory wsprd_file "${wsprd_decode_sample}" "${wsprd_memory_scratch}")
set (wsprd_memory_tests
  test_wsprd_memory_osd test_wsprd_memory_each_allocation test_wsprd_memory_depth3
  test_wsprd_memory_wsprd_file)
# Two-thread decodes of the sample: a few seconds a row on an arm64 Mac.
set_tests_properties (${wsprd_memory_tests} PROPERTIES LABELS "decoder;wsprd"
  TIMEOUT ${wsprd_decode_thread_timeout})
if (NOT EXISTS "${wsprd_decode_sample}")
  set_tests_properties (${wsprd_memory_tests} PROPERTIES DISABLED TRUE)
endif ()

add_executable (test_wspr_fano
  test_wspr_fano.c
  ${CMAKE_SOURCE_DIR}/lib/wsprd/fano.c
  ${CMAKE_SOURCE_DIR}/lib/wsprd/tab.c)
target_include_directories (test_wspr_fano PRIVATE ${CMAKE_SOURCE_DIR})
add_test (NAME test_wspr_fano COMMAND test_wspr_fano)
set_tests_properties (test_wspr_fano PROPERTIES LABELS "decoder;wspr" TIMEOUT 10)

foreach (component noncoherent demodulation)
  add_executable (test_wspr_${component}
    test_wspr_${component}.c
    ${CMAKE_SOURCE_DIR}/lib/wsprd/wspr_noncoherent.c)
  target_include_directories (test_wspr_${component} PRIVATE ${CMAKE_SOURCE_DIR})
  target_link_libraries (test_wspr_${component} PRIVATE ${LIBM_LIBRARIES})
  add_test (NAME test_wspr_${component} COMMAND test_wspr_${component})
  set_tests_properties (test_wspr_${component} PROPERTIES LABELS "decoder;wspr" TIMEOUT 60)
endforeach ()

add_executable (test_wspr_packing test_wspr_packing.f90)
wsjt_link_common_fortran (test_wspr_packing)
add_test (NAME test_wspr_packing COMMAND test_wspr_packing)
set_tests_properties (test_wspr_packing PROPERTIES LABELS "wspr;encoder" TIMEOUT 30)

add_executable (test_osdwspr_packed
  test_osdwspr_packed.f90
  ${CMAKE_SOURCE_DIR}/lib/wsprd/osdwspr.f90
  ${CMAKE_SOURCE_DIR}/lib/indexx.f90)
add_test (NAME test_osdwspr_packed COMMAND test_osdwspr_packed)
set_tests_properties (test_osdwspr_packed PROPERTIES LABELS "decoder;wsprd" TIMEOUT 30)

if (WSJT_BUILD_UTILS)
  add_test (NAME test_wsprcode_packing
    COMMAND ${CMAKE_COMMAND} -DWSPRCODE=$<TARGET_FILE:wsprcode>
      -P ${CMAKE_CURRENT_SOURCE_DIR}/test_wsprcode_packing.cmake)
  add_test (NAME test_wsprsim_packing
    COMMAND ${CMAKE_COMMAND} -DWSPRSIM=$<TARGET_FILE:wsprsim>
      -P ${CMAKE_CURRENT_SOURCE_DIR}/test_wsprsim_packing.cmake)
  set_tests_properties (test_wsprcode_packing test_wsprsim_packing PROPERTIES LABELS "wspr;encoder" TIMEOUT 30)
endif ()
