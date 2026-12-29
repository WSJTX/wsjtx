add_executable (test_logbook_adif
  test_logbook_adif.cpp
  ${CMAKE_SOURCE_DIR}/logbook/AdifQso.cpp
)
target_link_libraries (test_logbook_adif ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_logbook_adif test_logbook_adif)

add_executable (test_worked_before_load_state test_worked_before_load_state.cpp)
target_link_libraries (test_worked_before_load_state ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_worked_before_load_state test_worked_before_load_state)

add_executable (test_worked_before_adif test_worked_before_adif.cpp)
add_dependencies (test_worked_before_adif wsjt_qt_autogen)
target_include_directories (test_worked_before_adif PRIVATE
  ${CMAKE_BINARY_DIR}
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include_$<CONFIG>)
target_link_libraries (test_worked_before_adif wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_worked_before_adif test_worked_before_adif)
set_tests_properties (test_worked_before_adif PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)

add_executable (test_ad1c_cty test_ad1c_cty.cpp)
add_dependencies (test_ad1c_cty wsjt_qt_autogen)
target_include_directories (test_ad1c_cty PRIVATE
  ${CMAKE_BINARY_DIR}
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include_$<CONFIG>)
target_link_libraries (test_ad1c_cty wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_ad1c_cty test_ad1c_cty)
set_tests_properties (test_ad1c_cty PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)

add_executable (test_cabrillo_log test_cabrillo_log.cpp)
add_dependencies (test_cabrillo_log wsjt_qt_autogen)
target_include_directories (test_cabrillo_log PRIVATE
  ${CMAKE_BINARY_DIR}
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include_$<CONFIG>)
target_link_libraries (test_cabrillo_log wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Sql)
wsjt_add_qt_test (test_cabrillo_log test_cabrillo_log)
set_tests_properties (test_cabrillo_log PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)

add_executable (test_eme_cabrillo test_eme_cabrillo.cpp)
add_dependencies (test_eme_cabrillo wsjt_qt_autogen)
target_include_directories (test_eme_cabrillo PRIVATE
  ${CMAKE_BINARY_DIR}
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include_$<CONFIG>)
target_link_libraries (test_eme_cabrillo wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_eme_cabrillo test_eme_cabrillo)
set_tests_properties (test_eme_cabrillo PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)

# a stand-in for wsjt-codec, so that a whole run can be tested quickly
add_executable (fake_margin_decoder fake_margin_decoder.cpp)
target_link_libraries (fake_margin_decoder ${WSJT_QT_PACKAGE}::Core)
add_executable (test_decode_margin test_decode_margin.cpp)
add_dependencies (test_decode_margin fake_margin_decoder)
target_compile_definitions (test_decode_margin PRIVATE
  FAKE_DECODER="$<TARGET_FILE:fake_margin_decoder>")
add_dependencies (test_decode_margin wsjt_qt_autogen)
target_include_directories (test_decode_margin PRIVATE
  ${CMAKE_BINARY_DIR}
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include_$<CONFIG>)
target_link_libraries (test_decode_margin wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_decode_margin test_decode_margin)
set_tests_properties (test_decode_margin PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 120)

add_executable (test_sun_noise test_sun_noise.cpp)
add_dependencies (test_sun_noise wsjt_qt_autogen)
target_include_directories (test_sun_noise PRIVATE
  ${CMAKE_BINARY_DIR}
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include_$<CONFIG>)
target_link_libraries (test_sun_noise wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_sun_noise test_sun_noise)
set_tests_properties (test_sun_noise PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)
