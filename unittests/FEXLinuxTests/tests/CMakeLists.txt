cmake_minimum_required(VERSION 3.14)
project(FEXLinuxTests)
set(CMAKE_CXX_STANDARD 20)

set(GENERATE_GUEST_INSTALL_TARGETS TRUE)

# Use intel masm syntax. ATT style asm syntax is archaic and hard to read.
add_compile_options(-masm=intel)
# Override a define so catch2 doesn't use ATT style inline asm
add_definitions(-D"CATCH_BREAK_INTO_DEBUGGER\(\)"="[]{ if\( Catch::isDebuggerActive\(\) \) { __builtin_trap\(\)\; } }\(\)")

file(GLOB_RECURSE TESTS CONFIGURE_DEPENDS *.cpp)
if(BITNESS EQUAL 64)
  file(GLOB_RECURSE TESTS_32_ONLY CONFIGURE_DEPENDS *.32.cpp)
  list(REMOVE_ITEM TESTS ${TESTS_32_ONLY})
else()
  file(GLOB_RECURSE TESTS_64_ONLY CONFIGURE_DEPENDS *.64.cpp)
  list(REMOVE_ITEM TESTS ${TESTS_64_ONLY})
endif()

option(CATCH_BUILD_STATIC_LIBRARY "" ON)
set(CATCH_BUILD_STATIC_LIBRARY ON)
add_subdirectory(../../../External/Catch2/ Catch2)

foreach(TEST ${TESTS})
  get_filename_component(TEST_NAME ${TEST} NAME_WE)

  add_executable(${TEST_NAME}.${BITNESS} ${TEST})
  target_link_libraries(${TEST_NAME}.${BITNESS} PRIVATE Catch2::Catch2WithMain)
  target_include_directories(${TEST_NAME}.${BITNESS} PRIVATE include/)
endforeach()

if (BITNESS EQUAL 32)
  target_compile_options(signal_sra_state.32 PRIVATE -fno-pie -fno-pie)
  target_link_libraries(signal_sra_state.32 PRIVATE -fno-pie -fno-pie -no-pie)
endif()

target_link_libraries(pthread_cancel.${BITNESS} PRIVATE pthread)

target_link_libraries(rlimit_data_pthread.${BITNESS} PRIVATE pthread)

target_link_options(smc-1-dynamic.${BITNESS} PRIVATE -z execstack)

if(BITNESS EQUAL 64)
  target_link_libraries(concurrent_compile.${BITNESS} PRIVATE pthread)
endif()

target_link_libraries(smc-mt-1.${BITNESS} PRIVATE pthread)

target_link_libraries(smc-mt-2.${BITNESS} PRIVATE pthread)

target_link_libraries(smc-shared-1.${BITNESS} PRIVATE rt pthread)

target_link_libraries(smc-shared-2.${BITNESS} PRIVATE rt pthread)

target_link_libraries(thunk_testlib.${BITNESS} PRIVATE ${CMAKE_DL_LIBS})

target_link_libraries(vulkan_procaddr.${BITNESS} PRIVATE ${CMAKE_DL_LIBS})
target_include_directories(vulkan_procaddr.${BITNESS} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../../External/Vulkan-Headers/include")

target_link_libraries(timer-sigev-thread.${BITNESS} PRIVATE rt pthread)

target_link_libraries(smc-unexec-stack.${BITNESS} PRIVATE -Wl,-z,noexecstack)

target_link_options(smc-exec-stack.${BITNESS} PRIVATE -Wl,-z,execstack)

# Must use lld because it has the nognustack option
target_link_options(smc-missing-gnustack.${BITNESS} PRIVATE -fuse-ld=lld -Wl,-z,nognustack)

# Plain executable, outside the Catch2 guest harness. It re-execs itself twice.
add_executable(exec_fd_chain.${BITNESS} exec_fd_chain.c)
