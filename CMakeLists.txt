cmake_minimum_required(VERSION 3.20)
project(order_matching_engine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- core matching-engine library -----------------------------------------
add_library(ome
    src/order_book.cpp
    src/itch/parser.cpp
    src/itch/book_reconstructor.cpp
    src/mold/mold.cpp
    src/mold/sequencer.cpp
    src/net/udp_multicast.cpp
)
target_include_directories(ome PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(ome PUBLIC cxx_std_17)

# The real UDP multicast transport needs Winsock on Windows.
if(WIN32)
    target_link_libraries(ome PUBLIC ws2_32)
endif()

# --- unit tests -------------------------------------------------------------
enable_testing()

add_executable(test_order_book tests/test_order_book.cpp)
target_link_libraries(test_order_book PRIVATE ome)
add_test(NAME order_book_tests COMMAND test_order_book)

add_executable(test_itch_parser tests/test_itch_parser.cpp)
target_link_libraries(test_itch_parser PRIVATE ome)
add_test(NAME itch_parser_tests COMMAND test_itch_parser)

add_executable(test_book_reconstructor tests/test_book_reconstructor.cpp)
target_link_libraries(test_book_reconstructor PRIVATE ome)
add_test(NAME book_reconstructor_tests COMMAND test_book_reconstructor)

add_executable(test_mold tests/test_mold.cpp)
target_link_libraries(test_mold PRIVATE ome)
add_test(NAME mold_tests COMMAND test_mold)

# --- demo app: end-to-end over real localhost UDP multicast -----------------
find_package(Threads REQUIRED)
add_executable(mcast_demo apps/mcast_demo.cpp)
target_include_directories(mcast_demo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)  # reuse itch_builder.hpp
target_link_libraries(mcast_demo PRIVATE ome Threads::Threads)

# Use the Boost.Asio transport for the demo when Boost is available; otherwise
# fall back to the raw-socket transport so the project always builds.
find_package(Boost QUIET)
if(Boost_FOUND)
    target_sources(mcast_demo PRIVATE src/net/asio_udp_multicast.cpp)
    target_compile_definitions(mcast_demo PRIVATE OME_USE_ASIO)
    if(TARGET Boost::boost)
        target_link_libraries(mcast_demo PRIVATE Boost::boost)
    else()
        target_include_directories(mcast_demo PRIVATE ${Boost_INCLUDE_DIRS})
    endif()
    message(STATUS "mcast_demo: using Boost.Asio transport")
else()
    message(STATUS "mcast_demo: Boost not found -- using raw-socket transport")
endif()
