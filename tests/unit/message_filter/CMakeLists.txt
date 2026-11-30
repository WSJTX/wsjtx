add_executable (test_message_filter
  test_message_filter.cpp
  ${CMAKE_SOURCE_DIR}/MessageFilter.cpp
)
target_link_libraries (test_message_filter ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_message_filter test_message_filter)

add_executable (test_msk144_filter_rules
  test_msk144_filter_rules.cpp
  ${CMAKE_SOURCE_DIR}/MessageFilter.cpp
  ${CMAKE_SOURCE_DIR}/MessageFilterRules.cpp
  ${CMAKE_SOURCE_DIR}/DecodeRules.cpp
)
target_link_libraries (test_msk144_filter_rules ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Gui)
wsjt_add_qt_test (test_msk144_filter_rules test_msk144_filter_rules)

add_executable (test_country_filters test_country_filters.cpp)
target_link_libraries (test_country_filters wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_country_filters test_country_filters)
set_tests_properties (test_country_filters PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)
add_executable (test_msk144_filter_logic
  test_msk144_filter_logic.cpp
)
target_link_libraries (test_msk144_filter_logic wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_msk144_filter_logic test_msk144_filter_logic)
