add_executable (test_fst4_generator
  test_fst4_generator.f90)
target_include_directories (test_fst4_generator PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_fst4_generator)

add_test (NAME test_fst4_generator COMMAND test_fst4_generator)

add_executable (test_fst4_osd_depth
  test_fst4_osd_depth.f90)
target_include_directories (test_fst4_osd_depth PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_fst4_osd_depth)

add_test (NAME test_fst4_osd_depth COMMAND test_fst4_osd_depth)

add_executable (test_fst4_osd_distance test_fst4_osd_distance.f90)
wsjt_link_common_fortran (test_fst4_osd_distance)
add_test (NAME test_fst4_osd_distance COMMAND test_fst4_osd_distance)

add_executable (test_osd240_101_packed test_osd240_101_packed.f90)
wsjt_link_common_fortran (test_osd240_101_packed)
add_test (NAME test_osd240_101_packed COMMAND test_osd240_101_packed)
