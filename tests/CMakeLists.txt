find_package(GTest REQUIRED)

add_executable(parking_tests
  test_zones.cpp
  test_occupancy.cpp
  test_tracking.cpp
  ../src/ZoneManager.cpp
  ../src/Config.cpp
  ../src/OccupancyAnalyzer.cpp
  ../src/TrackTracker.cpp
  ../src/Visualizer.cpp
  ../src/VehicleDetector.cpp
)

target_include_directories(parking_tests PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../include"
  ${OpenCV_INCLUDE_DIRS}
  "${ONNXRUNTIME_INCLUDE_DIR}"
)

target_link_libraries(parking_tests PRIVATE
  GTest::gtest_main
  ${OpenCV_LIBS}
  yaml-cpp
)

add_test(NAME parking_tests COMMAND parking_tests)
