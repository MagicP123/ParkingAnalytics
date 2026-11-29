cmake_minimum_required(VERSION 3.20)
project(ParkingAnalytics LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_INCLUDES OFF)

if(MSVC)
  add_compile_options(/W4 /utf-8)
else()
  add_compile_options(-Wall -Wextra -pedantic)
endif()

find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs highgui)
find_package(yaml-cpp REQUIRED)

set(ONNXRUNTIME_ROOT "" CACHE PATH
  "Extracted Microsoft.ML.OnnxRuntime package; alternatively set the ONNXRUNTIME_ROOT environment variable")
if(WIN32)
  find_path(ONNXRUNTIME_INCLUDE_DIR
    NAMES onnxruntime_c_api.h
    HINTS
      "${ONNXRUNTIME_ROOT}/build/native/include"
      "$ENV{ONNXRUNTIME_ROOT}/build/native/include"
      "${ONNXRUNTIME_ROOT}/include"
      "$ENV{ONNXRUNTIME_ROOT}/include"
    NO_DEFAULT_PATH
  )
  find_file(ONNXRUNTIME_DLL
    NAMES onnxruntime.dll
    HINTS
      "${ONNXRUNTIME_ROOT}/runtimes/win-x64/native"
      "$ENV{ONNXRUNTIME_ROOT}/runtimes/win-x64/native"
      "${ONNXRUNTIME_ROOT}/lib"
      "$ENV{ONNXRUNTIME_ROOT}/lib"
    NO_DEFAULT_PATH
  )
  if(NOT ONNXRUNTIME_INCLUDE_DIR OR NOT ONNXRUNTIME_DLL)
    message(FATAL_ERROR
      "ONNX Runtime not found. Set -DONNXRUNTIME_ROOT=<extracted package directory> "
      "or the ONNXRUNTIME_ROOT environment variable. Expected "
      "<root>/build/native/include/onnxruntime_c_api.h and "
      "<root>/runtimes/win-x64/native/onnxruntime.dll. "
      "Current root: '${ONNXRUNTIME_ROOT}'.")
  endif()
  message(STATUS "ONNX Runtime headers: ${ONNXRUNTIME_INCLUDE_DIR}")
  message(STATUS "ONNX Runtime DLL: ${ONNXRUNTIME_DLL}")
else()
  message(FATAL_ERROR "This project currently targets Windows with ONNX Runtime CPU x64.")
endif()

set(PARKING_SOURCES
  src/main.cpp
  src/Config.cpp
  src/ImageLoader.cpp
  src/VehicleDetector.cpp
  src/ZoneManager.cpp
  src/OccupancyAnalyzer.cpp
  src/TrackTracker.cpp
  src/Visualizer.cpp
  src/Pipeline.cpp
)

add_executable(parking_analytics ${PARKING_SOURCES})

target_include_directories(parking_analytics PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  ${OpenCV_INCLUDE_DIRS}
  "${ONNXRUNTIME_INCLUDE_DIR}"
)

target_link_libraries(parking_analytics PRIVATE ${OpenCV_LIBS} yaml-cpp)

if(WIN32)
  foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(parking_analytics PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin")
  endforeach()
  add_custom_command(TARGET parking_analytics POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${ONNXRUNTIME_DLL}"
            "$<TARGET_FILE_DIR:parking_analytics>/onnxruntime.dll"
    COMMENT "Copying onnxruntime.dll next to the executable"
  )
endif()

enable_testing()
add_subdirectory(tests)
