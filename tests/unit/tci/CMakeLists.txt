add_executable (test_tci_stream
  test_tci_stream.cpp
)
target_link_libraries (test_tci_stream ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tci_stream test_tci_stream)

add_executable (test_tci_protocol
  test_tci_protocol.cpp
)
target_link_libraries (test_tci_protocol ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tci_protocol test_tci_protocol)

add_library (tci_simulator STATIC
  TciSimScript.cpp
  TciSimScript.hpp
  TciSimServer.cpp
  TciSimServer.hpp
)
wsjt_enable_qt_automoc (tci_simulator)
target_include_directories (tci_simulator PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries (tci_simulator PUBLIC ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::WebSockets)

add_executable (test_tci_sim_smoke test_tci_sim_smoke.cpp)
target_link_libraries (test_tci_sim_smoke PRIVATE tci_simulator ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tci_sim_smoke test_tci_sim_smoke)
set_tests_properties (test_tci_sim_smoke PROPERTIES TIMEOUT 30)

add_executable (test_tci_transceiver_characterization
  test_tci_transceiver_characterization.cpp
)
target_link_libraries (test_tci_transceiver_characterization PRIVATE
  tci_simulator wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tci_transceiver_characterization
  test_tci_transceiver_characterization)
set_tests_properties (test_tci_transceiver_characterization PROPERTIES
  COST 32
  TIMEOUT 240)

add_executable (test_transceiver_base_period test_transceiver_base_period.cpp)
target_include_directories (test_transceiver_base_period PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_transceiver_base_period PRIVATE wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_transceiver_base_period test_transceiver_base_period)

add_executable (test_transceiver_base_lifecycle test_transceiver_base_lifecycle.cpp)
target_link_libraries (test_transceiver_base_lifecycle PRIVATE wsjt_qt ${WSJT_QT_PACKAGE}::Test)
add_test (NAME test_transceiver_base_lifecycle COMMAND test_transceiver_base_lifecycle)
wsjt_enable_qt_automoc (test_transceiver_base_lifecycle)

add_executable (test_tci_receive_ownership
  test_tci_receive_ownership.cpp
  ${CMAKE_SOURCE_DIR}/FastDecode.cpp)
target_include_directories (test_tci_receive_ownership PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_tci_receive_ownership PRIVATE
  tci_simulator wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tci_receive_ownership test_tci_receive_ownership)
set_tests_properties (test_tci_receive_ownership PROPERTIES
  TIMEOUT 120 LABELS "receive-handoff;tci-receive")
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_tci_receive_ownership PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:exitcode=66")
endif ()
