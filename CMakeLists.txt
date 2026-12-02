cmake_minimum_required(VERSION 3.20)

project(fix-semantics-final)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_library(GMP_LIBRARY gmp REQUIRED)
find_library(GMPXX_LIBRARY gmpxx REQUIRED)

add_executable(fix-semantics-final
    src/main.cpp
)

target_link_libraries(fix-semantics-final PRIVATE
    ${GMPXX_LIBRARY}
    ${GMP_LIBRARY}
)
