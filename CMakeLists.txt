cmake_minimum_required(VERSION 3.16)
project(VisaExtension VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  # Static runtime: the DLL must not need a Visual C++ redistributable on the bench PC.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/W4 /permissive-)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(vxcore STATIC
  src/core/options.cpp
  src/core/fields.cpp
  src/core/visa_loader.cpp
  src/core/engine.cpp
)
target_include_directories(vxcore PUBLIC src)
set_target_properties(vxcore PROPERTIES POSITION_INDEPENDENT_CODE ON)
find_package(Threads REQUIRED)
target_link_libraries(vxcore PUBLIC Threads::Threads ${CMAKE_DL_LIBS})

enable_testing()
add_executable(vxtests
  tests/test_main.cpp
  tests/test_options.cpp
  tests/test_loader.cpp
  tests/test_engine.cpp
  tests/test_capl.cpp
  tests/fake_visa.cpp
  src/capl/capl_dll.cpp
)
target_link_libraries(vxtests PRIVATE vxcore)
add_test(NAME vxtests COMMAND vxtests)

if(WIN32)
  # The DLL that CANoe and CANalyzer load (see capl/VisaExtension.cin).
  add_library(VisaExtension SHARED src/capl/capl_dll.cpp)
  target_link_libraries(VisaExtension PRIVATE vxcore)
  set_target_properties(VisaExtension PROPERTIES PREFIX "")
endif()
