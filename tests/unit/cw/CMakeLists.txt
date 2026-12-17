add_executable (test_cw_generator test_cw_generator.cpp)
target_include_directories (test_cw_generator PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_cw_generator ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_cw_generator test_cw_generator)

add_executable (test_cw_transmit test_cw_transmit.cpp)
target_include_directories (test_cw_transmit PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_cw_transmit ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_cw_transmit test_cw_transmit)

add_executable (test_cw_mode_traits test_cw_mode_traits.cpp)
target_include_directories (test_cw_mode_traits PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_cw_mode_traits ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_cw_mode_traits test_cw_mode_traits)
