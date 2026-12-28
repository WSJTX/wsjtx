add_executable (test_ft8_mtd_decode_scheduler
  test_ft8_mtd_decode_scheduler.cpp
  ${CMAKE_SOURCE_DIR}/Ft8MtdDecodeScheduler.cpp
)
target_include_directories (test_ft8_mtd_decode_scheduler PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_ft8_mtd_decode_scheduler ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_ft8_mtd_decode_scheduler test_ft8_mtd_decode_scheduler)

add_executable (test_ft8_mtd_decode_coordinator
  test_ft8_mtd_decode_coordinator.cpp
  ${CMAKE_SOURCE_DIR}/Ft8MtdDecodeCoordinator.cpp
  ${CMAKE_SOURCE_DIR}/Ft8MtdDecodeScheduler.cpp
  ${CMAKE_SOURCE_DIR}/DecoderIpc.cpp
)
target_include_directories (test_ft8_mtd_decode_coordinator PRIVATE
  ${CMAKE_SOURCE_DIR}
  ${CMAKE_SOURCE_DIR}/lib
)
target_link_libraries (test_ft8_mtd_decode_coordinator wsjt_cxx ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_ft8_mtd_decode_coordinator test_ft8_mtd_decode_coordinator)

add_executable (test_ft8_decode_ranges
  test_ft8_decode_ranges.f90)
target_include_directories (test_ft8_decode_ranges PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_ft8_decode_ranges)

add_test (NAME test_ft8_decode_ranges COMMAND test_ft8_decode_ranges)

add_executable (test_ft8_mtd_residual
  test_ft8_mtd_residual.f90)
target_include_directories (test_ft8_mtd_residual PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_ft8_mtd_residual)

add_test (NAME test_ft8_mtd_residual COMMAND test_ft8_mtd_residual)

add_executable (test_ft8_qso_candidates test_ft8_qso_candidates.f90)
target_include_directories (test_ft8_qso_candidates PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_ft8_qso_candidates)
add_test (NAME test_ft8_qso_candidates COMMAND test_ft8_qso_candidates)

add_executable (test_ft8_rr73_hints
  test_ft8_rr73_hints.f90)
wsjt_link_common_fortran (test_ft8_rr73_hints)
add_test (NAME test_ft8_rr73_hints COMMAND test_ft8_rr73_hints)

add_executable (test_ft8_symbol_spectrum
  test_ft8_symbol_spectrum.f90)
wsjt_link_common_fortran (test_ft8_symbol_spectrum)
add_test (NAME test_ft8_symbol_spectrum COMMAND test_ft8_symbol_spectrum)

add_executable (test_ft8_fft32
  test_ft8_fft32.f90)
wsjt_link_common_fortran (test_ft8_fft32)
add_test (NAME test_ft8_fft32 COMMAND test_ft8_fft32)

add_executable (test_ft8_subtract_lowpass
  test_ft8_subtract_lowpass.f90)
wsjt_link_common_fortran (test_ft8_subtract_lowpass)

add_executable (test_ft8var_subtract_lowpass
  test_ft8var_subtract_lowpass.f90)
target_include_directories (test_ft8var_subtract_lowpass PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_ft8var_subtract_lowpass)

# Both comparisons run on one thread. The separate FT8var concurrency test
# exercises simultaneous calls to the subtraction routine.
if (NOT WSJT_ENABLE_TSAN OR WSJT_ENABLE_EXTENDED_TSAN_TESTS)
  add_test (NAME test_ft8_subtract_lowpass COMMAND test_ft8_subtract_lowpass)
  add_test (NAME test_ft8var_subtract_lowpass COMMAND test_ft8var_subtract_lowpass)
  set_tests_properties (test_ft8_subtract_lowpass test_ft8var_subtract_lowpass PROPERTIES TIMEOUT 120)
endif ()

add_executable (test_osd174_91_distance test_osd174_91_distance.f90)
wsjt_link_common_fortran (test_osd174_91_distance)
add_test (NAME test_osd174_91_distance COMMAND test_osd174_91_distance)

add_executable (test_osd174_91_fast
  test_osd174_91_fast.f90)
wsjt_link_common_fortran (test_osd174_91_fast)
foreach (k 91 85 77)
  add_test (NAME test_osd174_91_fast_k${k} COMMAND test_osd174_91_fast curated ${k})
  set_tests_properties (test_osd174_91_fast_k${k} PROPERTIES TIMEOUT 120)
endforeach ()
add_test (NAME test_osd174_91_fast_ties COMMAND test_osd174_91_fast curated 91 ties)
set_tests_properties (test_osd174_91_fast_ties PROPERTIES TIMEOUT 120)

# Not registered under TSan: this test calls the decoder from one thread and
# checks that two pair tables give identical output, so there is no concurrency
# for TSan to examine; test_osd174_91var_pairs_concurrent covers that.
# Under ASan+UBSan, which look for out-of-bounds access and undefined behaviour
# in the table indexing, the test runs the numbered cases below instead of
# hundreds of random ones. The case numbers name the inputs the generator in the
# test produces. Cases 10, 30, 40 and 50 are ndeep 2, 4, 5 and 1; 1, 3 and 11 are
# ndeep 3, and the pair pass improves the result in 3 and 11. Case 1 catches a
# pair pass that ignores the a-priori mask and case 3 one that skips the chain
# walk. The ties list is all-hard-decision inputs with many exact ties: 35
# catches a chain built in the other order, 80 a chain cut short, and 77
# (ndeep 5) a walk that takes pairs with other keys from a shared chain. The lists
# are passed as "curated", so the test also checks that the normal list reaches
# every ndeep and that the pair pass improves at least one result. Plain builds
# run every case.
if (NOT WSJT_ENABLE_TSAN)
  add_executable (test_osd174_91var_pairs
    test_osd174_91var_pairs.f90)
  wsjt_link_common_fortran (test_osd174_91var_pairs)
  if (WSJT_ENABLE_ASAN_UBSAN)
    set (osd_pairs_args 50 normal curated 1 3 10 11 30 40 50)
    set (osd_pairs_ties_args 80 ties curated 3 35 77 80)
    set (osd_pairs_timeout 20)
  else ()
    set (osd_pairs_args 3000)
    set (osd_pairs_ties_args 1500 ties)
    set (osd_pairs_timeout 120)
  endif ()
  add_test (NAME test_osd174_91var_pairs
    COMMAND test_osd174_91var_pairs ${osd_pairs_args})
  add_test (NAME test_osd174_91var_pairs_ties
    COMMAND test_osd174_91var_pairs ${osd_pairs_ties_args})
  set_tests_properties (test_osd174_91var_pairs test_osd174_91var_pairs_ties
    PROPERTIES TIMEOUT ${osd_pairs_timeout})
endif ()

if (TARGET wsjt_fort_omp)
  add_executable (test_ft8_sync_fft_concurrent
    test_ft8_sync_fft_concurrent.f90)
  target_include_directories (test_ft8_sync_fft_concurrent PRIVATE
    ${WSJT_FORTRAN_OPENMP_MODULE_DIR})
  target_link_libraries (test_ft8_sync_fft_concurrent PRIVATE
    wsjt_fort_omp wsjt_fortran_openmp)

  add_test (NAME test_ft8_sync_fft_concurrent
    COMMAND test_ft8_sync_fft_concurrent)
  set_tests_properties (test_ft8_sync_fft_concurrent PROPERTIES
    ENVIRONMENT "OMP_DYNAMIC=FALSE;OMP_NUM_THREADS=4;OMP_THREAD_LIMIT=4"
    PROCESSORS 4
    TIMEOUT 30)

  add_executable (test_ft8_cq_sync test_ft8_cq_sync.f90)
  target_include_directories (test_ft8_cq_sync PRIVATE
    ${WSJT_FORTRAN_OPENMP_MODULE_DIR})
  target_link_libraries (test_ft8_cq_sync PRIVATE
    wsjt_fort_omp wsjt_fortran_openmp)
  add_test (NAME test_ft8_cq_sync COMMAND test_ft8_cq_sync)
  set_tests_properties (test_ft8_cq_sync PROPERTIES
    ENVIRONMENT "OMP_DYNAMIC=FALSE;OMP_NUM_THREADS=2;OMP_THREAD_LIMIT=2"
    PROCESSORS 2
    TIMEOUT 30)

  add_executable (test_ft8var_subtract_concurrent
    test_ft8var_subtract_concurrent.f90)
  target_include_directories (test_ft8var_subtract_concurrent PRIVATE
    ${WSJT_FORTRAN_OPENMP_MODULE_DIR})
  target_link_libraries (test_ft8var_subtract_concurrent PRIVATE
    wsjt_fort_omp wsjt_fortran_openmp)
  add_test (NAME test_ft8var_subtract_concurrent
    COMMAND test_ft8var_subtract_concurrent)
  set_tests_properties (test_ft8var_subtract_concurrent PROPERTIES
    ENVIRONMENT "OMP_DYNAMIC=FALSE;OMP_NUM_THREADS=4;OMP_THREAD_LIMIT=4"
    PROCESSORS 4
    TIMEOUT 60)

  add_executable (test_osd174_91var_pairs_concurrent
    test_osd174_91var_pairs_concurrent.f90)
  target_include_directories (test_osd174_91var_pairs_concurrent PRIVATE
    ${WSJT_FORTRAN_OPENMP_MODULE_DIR})
  target_link_libraries (test_osd174_91var_pairs_concurrent PRIVATE
    wsjt_fort_omp wsjt_fortran_openmp)
  add_test (NAME test_osd174_91var_pairs_concurrent
    COMMAND test_osd174_91var_pairs_concurrent)
  set_tests_properties (test_osd174_91var_pairs_concurrent PROPERTIES
    ENVIRONMENT "OMP_DYNAMIC=FALSE;OMP_NUM_THREADS=2;OMP_THREAD_LIMIT=2"
    PROCESSORS 2
    TIMEOUT 30)
  if (WSJT_ENABLE_TSAN)
    set_property (TEST test_osd174_91var_pairs_concurrent APPEND PROPERTY
      ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
  endif ()

  add_executable (test_ft8_mtd_transaction_concurrent
    test_ft8_mtd_transaction_concurrent.f90)
  target_include_directories (test_ft8_mtd_transaction_concurrent PRIVATE
    ${WSJT_FORTRAN_OPENMP_MODULE_DIR})
  target_link_libraries (test_ft8_mtd_transaction_concurrent PRIVATE
    wsjt_fort_omp wsjt_fortran_openmp)

  add_test (NAME test_ft8_mtd_transaction_concurrent
    COMMAND test_ft8_mtd_transaction_concurrent)
  set_tests_properties (test_ft8_mtd_transaction_concurrent PROPERTIES
    ENVIRONMENT "OMP_DYNAMIC=FALSE;OMP_NUM_THREADS=4;OMP_THREAD_LIMIT=4"
    PROCESSORS 4
    TIMEOUT 30)

  add_executable (test_ft8_mtd_decode_state_concurrent
    test_ft8_mtd_decode_state_concurrent.f90)
  target_include_directories (test_ft8_mtd_decode_state_concurrent PRIVATE
    ${WSJT_FORTRAN_OPENMP_MODULE_DIR})
  target_link_libraries (test_ft8_mtd_decode_state_concurrent PRIVATE
    wsjt_fort_omp wsjt_fortran_openmp)

  add_test (NAME test_ft8_mtd_decode_state_concurrent
    COMMAND test_ft8_mtd_decode_state_concurrent)
  set_tests_properties (test_ft8_mtd_decode_state_concurrent PROPERTIES
    ENVIRONMENT "OMP_DYNAMIC=FALSE;OMP_NUM_THREADS=2;OMP_THREAD_LIMIT=2"
    PROCESSORS 2
    TIMEOUT 30)
  add_test (NAME test_ft8_mtd_result_warning
    COMMAND ${CMAKE_COMMAND}
      "-DTEST_EXECUTABLE=$<TARGET_FILE:test_ft8_mtd_decode_state_concurrent>"
      -P ${CMAKE_CURRENT_SOURCE_DIR}/check_ft8_result_warning.cmake)
  set_tests_properties (test_ft8_mtd_result_warning PROPERTIES
    ENVIRONMENT "OMP_DYNAMIC=FALSE;OMP_NUM_THREADS=2;OMP_THREAD_LIMIT=2"
    PROCESSORS 1
    TIMEOUT 30)
  if (WSJT_ENABLE_TSAN)
    set_property (TEST test_ft8_mtd_decode_state_concurrent test_ft8_mtd_result_warning APPEND PROPERTY
      ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
  endif ()
endif ()

add_executable (test_ft8_a7_suffix_calls test_ft8_a7_suffix_calls.f90)
target_include_directories (test_ft8_a7_suffix_calls PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_ft8_a7_suffix_calls)
add_test (NAME test_ft8_a7_suffix_calls COMMAND test_ft8_a7_suffix_calls)

add_executable (test_ft8_callsign_database
  test_ft8_callsign_database.f90
  ${CMAKE_SOURCE_DIR}/lib/ft8var/jt65_mod9.f90
  ${CMAKE_SOURCE_DIR}/lib/ft8var/searchcallsvar.f90)
set (callsign_database_module_dir "${CMAKE_CURRENT_BINARY_DIR}/callsign-database-modules")
file (MAKE_DIRECTORY "${callsign_database_module_dir}")
set_target_properties (test_ft8_callsign_database PROPERTIES
  Fortran_MODULE_DIRECTORY "${callsign_database_module_dir}")
target_include_directories (test_ft8_callsign_database BEFORE PRIVATE "${callsign_database_module_dir}")
target_compile_options (test_ft8_callsign_database PRIVATE
  $<$<COMPILE_LANG_AND_ID:Fortran,GNU>:-fcheck=bounds>)
add_test (NAME test_ft8_callsign_database
  COMMAND test_ft8_callsign_database "${CMAKE_SOURCE_DIR}/ALLCALL7.TXT")
set_tests_properties (test_ft8_callsign_database PROPERTIES TIMEOUT 30)
if (WSJT_ENABLE_TSAN)
  set_property (TEST test_ft8_callsign_database APPEND PROPERTY ENVIRONMENT
    "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
endif ()
