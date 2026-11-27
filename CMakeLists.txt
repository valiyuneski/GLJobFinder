cmake_minimum_required(VERSION 3.16)
project(JobAgent LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(wxWidgets 3.1.5 REQUIRED COMPONENTS core base gl webview)
find_package(OpenGL REQUIRED)
find_package(CURL REQUIRED)
find_package(Threads REQUIRED)
include(${wxWidgets_USE_FILE})

# header-only JSON (used to read schema.org/JobPosting blocks)
include(FetchContent)
FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(json)

add_executable(JobAgent WIN32 MACOSX_BUNDLE main.cpp)
target_include_directories(JobAgent PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(JobAgent PRIVATE
  ${wxWidgets_LIBRARIES} OpenGL::GL CURL::libcurl
  nlohmann_json::nlohmann_json Threads::Threads)
