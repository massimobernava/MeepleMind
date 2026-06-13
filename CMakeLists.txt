cmake_minimum_required(VERSION 3.16)
project(meeple LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_LIST_DIR}/cmake)

# ===========================================================================
# Required: LuaJIT
# ===========================================================================
find_package(LuaJIT REQUIRED)

# ===========================================================================
# Required: libcurl
# ===========================================================================
find_package(CURL REQUIRED)

# ===========================================================================
# Required: Asio (standalone, not Boost)
#   macOS:  brew install asio
#   Ubuntu: sudo apt install libasio-dev
# ===========================================================================
find_path(ASIO_INCLUDE_DIR asio.hpp
    PATHS /usr/include /usr/local/include /opt/homebrew/include /opt/local/include
    PATH_SUFFIXES asio)
if(NOT ASIO_INCLUDE_DIR)
    message(FATAL_ERROR "Asio not found.\n  macOS:  brew install asio\n  Ubuntu: sudo apt install libasio-dev")
endif()
message(STATUS "Asio: ${ASIO_INCLUDE_DIR}")

# ===========================================================================
# Header-only vendor deps (in vendor/)
# ===========================================================================
set(VENDOR_DIR ${CMAKE_CURRENT_SOURCE_DIR}/vendor)

foreach(HEADER "nlohmann/json.hpp" "sol/sol.hpp" "crow/crow_all.h" "ollama/ollama.hpp")
    if(NOT EXISTS "${VENDOR_DIR}/${HEADER}")
        message(FATAL_ERROR "Missing vendor header: vendor/${HEADER}")
    endif()
endforeach()

# ===========================================================================
# Build
# ===========================================================================
add_executable(meeple src/main.cpp)

target_include_directories(meeple PRIVATE
    ${VENDOR_DIR}
    ${LUAJIT_INCLUDE_DIR}
    ${CURL_INCLUDE_DIRS}
    ${ASIO_INCLUDE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)

find_package(ZLIB REQUIRED)

target_link_libraries(meeple PRIVATE
    ${LUAJIT_LIBRARIES}
    ${CURL_LIBRARIES}
    ZLIB::ZLIB
)

if(APPLE)
    target_link_libraries(meeple PRIVATE
        "-framework IOKit"
        "-framework Cocoa"
        "-framework OpenGL"
    )
endif()

if(UNIX AND NOT APPLE)
    find_package(Threads REQUIRED)
    target_link_libraries(meeple PRIVATE Threads::Threads)
endif()

if(WIN32)
    target_compile_definitions(meeple PRIVATE _WIN32_WINNT=0x0602)
    target_link_libraries(meeple PRIVATE ws2_32 mswsock)
endif()

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

target_compile_options(meeple PRIVATE
    $<$<CONFIG:Release>:-O2>
    $<$<CONFIG:Debug>:-g -O0>
)

install(TARGETS meeple RUNTIME DESTINATION bin)
