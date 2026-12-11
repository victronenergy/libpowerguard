cmake_minimum_required(VERSION 3.14)
project(libpowerguard LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)

option(ENABLE_COVERAGE "Enable coverage reporting" OFF)

if(ENABLE_COVERAGE)
	message(STATUS "Building with code coverage enabled")

	if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
		set(COVERAGE_FLAGS
			-O0
			--coverage
			-g
		)

		# Add coverage flags to all targets
		add_compile_options(${COVERAGE_FLAGS})
		add_link_options(${COVERAGE_FLAGS})
	else()
		message(FATAL_ERROR "Coverage is only supported with GCC or Clang")
	endif()
endif()

include(FetchContent)

FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/heads/main.zip
  DOWNLOAD_EXTRACT_TIMESTAMP true
)

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest)

enable_testing()

add_library(powerguard-lib
	../src/powerguard.c
	../src/powerguard_external_limit.c

	# velib
	../../ext/velib/src/types/ve_item.c
	../../ext/velib/src/types/ve_str.c
	../../ext/velib/src/types/ve_variant.c
	../../ext/velib/src/types/ve_variant_print.c
	../../ext/velib/src/utils/ve_item_utils.c
)

target_include_directories(powerguard-lib
	PUBLIC
		${PROJECT_SOURCE_DIR}
	PUBLIC
		${PROJECT_SOURCE_DIR}/../inc
	PUBLIC
		${PROJECT_SOURCE_DIR}/../../ext/velib/inc
	PUBLIC
		${PROJECT_SOURCE_DIR}/../../ext/velib/src/types
)

target_compile_options(powerguard-lib PRIVATE $<$<COMPILE_LANGUAGE:C>:-Wall -Wextra>)

add_executable(powerguard-tests
	test_powerguard.cpp
	test_powerguard_external_limit.cpp
)

target_link_libraries(
	powerguard-tests
	powerguard-lib
	GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(powerguard-tests)
