add_executable (test_msk_spectrum_edges test_msk_spectrum_edges.f90)
wsjt_link_common_fortran (test_msk_spectrum_edges)
add_test (NAME test_msk_spectrum_edges COMMAND test_msk_spectrum_edges)

if (TARGET wsjt_fort_omp)
  set (msk_omp_test test_msk_spectrum_edges)
  if (TARGET wsjt_fort)
    set (msk_omp_test test_msk_spectrum_edges_omp)
    add_executable (${msk_omp_test} test_msk_spectrum_edges.f90)
    target_link_libraries (${msk_omp_test} PRIVATE wsjt_fort_omp)
    add_test (NAME ${msk_omp_test} COMMAND ${msk_omp_test})
  endif ()
  set_tests_properties (${msk_omp_test} PROPERTIES
    ENVIRONMENT "OMP_DYNAMIC=FALSE;OMP_NUM_THREADS=4;OMP_THREAD_LIMIT=1")
endif ()

add_executable (test_hspec_committed_boundary test_hspec_committed_boundary.f90)
set_source_files_properties (test_hspec_committed_boundary.f90 PROPERTIES
  COMPILE_FLAGS "-Wno-unused-dummy-argument")
wsjt_link_common_fortran (test_hspec_committed_boundary)
add_test (NAME test_hspec_committed_boundary COMMAND test_hspec_committed_boundary)
set_tests_properties (test_hspec_committed_boundary PROPERTIES
  TIMEOUT 30 LABELS "receive-handoff")
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_hspec_committed_boundary PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:exitcode=66")
endif ()

add_executable (test_msk144_stream_window test_msk144_stream_window.f90)
set_source_files_properties (test_msk144_stream_window.f90 PROPERTIES
  COMPILE_FLAGS "-Wno-unused-dummy-argument")
wsjt_link_common_fortran (test_msk144_stream_window)
add_test (NAME test_msk144_stream_window COMMAND test_msk144_stream_window)
set_tests_properties (test_msk144_stream_window PROPERTIES TIMEOUT 30 LABELS "streaming")
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_msk144_stream_window PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
endif ()

add_executable (test_msk144_single_tone test_msk144_single_tone.f90)
wsjt_link_common_fortran (test_msk144_single_tone)
add_test (NAME test_msk144_single_tone COMMAND test_msk144_single_tone)

add_executable (test_msk144_training_file test_msk144_training_file.f90)
wsjt_link_common_fortran (test_msk144_training_file)
file (MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/msk144_training")
add_test (NAME test_msk144_training_file
  COMMAND test_msk144_training_file "${CMAKE_CURRENT_BINARY_DIR}/msk144_training")
set_tests_properties (test_msk144_training_file PROPERTIES TIMEOUT 30 LABELS "streaming")
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_msk144_training_file PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
endif ()

add_executable (test_osd128_90_distance test_osd128_90_distance.f90)
wsjt_link_common_fortran (test_osd128_90_distance)
add_test (NAME test_osd128_90_distance COMMAND test_osd128_90_distance)

add_executable (test_analytic
  test_analytic.f90
  ${CMAKE_SOURCE_DIR}/lib/analytic.f90)
target_compile_options (test_analytic PRIVATE
  $<$<COMPILE_LANG_AND_ID:Fortran,GNU>:-fcheck=bounds>)
wsjt_link_common_fortran (test_analytic)
add_test (NAME test_analytic COMMAND test_analytic)
set_tests_properties (test_analytic PROPERTIES TIMEOUT 30)
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_analytic PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
endif ()
