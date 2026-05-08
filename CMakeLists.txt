cmake_minimum_required(VERSION 3.12)
project(options_backtester_ingestion CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_library(backtester_ingestion
  src/NdjsonReader.cpp
  src/ZipExtractor.cpp
  src/MarketDataEvent.cpp
  src/Merger.cpp
)

target_include_directories(backtester_ingestion PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(backtester_ingestion PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(backtester_ingestion PUBLIC pthread)

add_executable(backtester app/backtester.cpp)
target_link_libraries(backtester PRIVATE backtester_ingestion)

add_executable(backtester_mt app/backtester_mt.cpp)
target_link_libraries(backtester_mt PRIVATE backtester_ingestion)
