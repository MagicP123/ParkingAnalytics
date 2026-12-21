find_package(GTest REQUIRED)

add_executable(parking_tests
  test_zones.cpp
  test_occupancy.cpp
  test_tracking.cpp
  test_time.cpp
  test_storage.cpp
  test_analytics.cpp
)

target_link_libraries(parking_tests PRIVATE
  parking_core
  GTest::gtest_main
)

if(WIN32)
  foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(parking_tests PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin")
  endforeach()
endif()

add_test(NAME parking_tests COMMAND parking_tests)

add_executable(parking_ui_tests
  test_ui.cpp
)
target_link_libraries(parking_ui_tests PRIVATE
  parking_ui
  Qt6::Widgets
)
if(WIN32)
  foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(parking_ui_tests PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin")
  endforeach()
endif()
add_test(NAME parking_ui_tests COMMAND parking_ui_tests)
set_tests_properties(parking_ui_tests PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
