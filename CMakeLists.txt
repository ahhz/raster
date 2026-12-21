cmake_minimum_required(VERSION 3.20)

option(CREATE_PRONTO_RASTER_EXAMPLE  "Create project for Example 1 of  Pronto Raster" ON)
option(CREATE_PRONTO_RASTER_TEST  "Create project for testing Pronto Raster" ON)
option(CREATE_PRONTO_RASTER_BENCHMARK  "Create project for benchmarking Pronto Raster" ON)
option(CREATE_PRONTO_RASTER_PYTHON "Build the pronto_raster Python package" ON)

set(_vcpkg_manifest_features)
if(CREATE_PRONTO_RASTER_TEST)
	list(APPEND _vcpkg_manifest_features tests)
endif()
if(CREATE_PRONTO_RASTER_BENCHMARK)
	list(APPEND _vcpkg_manifest_features benchmarks)
endif()
set(VCPKG_MANIFEST_FEATURES "${_vcpkg_manifest_features}" CACHE STRING "vcpkg features selected by CMake options" FORCE)

if(DEFINED ENV{VCPKG_ROOT} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
	set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "vcpkg toolchain file")
endif()

if(DEFINED ENV{VCPKG_DEFAULT_TRIPLET} AND NOT DEFINED VCPKG_TARGET_TRIPLET)
	set(VCPKG_TARGET_TRIPLET "$ENV{VCPKG_DEFAULT_TRIPLET}" CACHE STRING "vcpkg target triplet")
endif()

project(pronto VERSION 0.4.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

################################################################
# Avoid the compile error: "Error C1128	number of sections 
# exceeded object file format limit: compile with /bigobj"
#
if(WIN32)
	add_definitions(/bigobj)
	set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /bigobj")
	set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} /bigobj")
	set(CMAKE_CXX_FLAGS_MINSIZEREL "${CMAKE_CXX_FLAGS_MINSIZEREL} /bigobj")
	set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /bigobj")
	set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO} /bigobj")
endif(WIN32)

################################################################
# Creating the main library: Pronto Raster
#

set(pronto_raster_files
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/access_type.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/assign.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/buffered_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/circular_edge_window_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/circular_window_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/distance_transform.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/distance_weighted_window_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/edge_raster.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/exceptions.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/fuzzy_kappa.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/gdal_block.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/gdal_data_type.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/gdal_includes.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/gdal_raster_iterator.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/gdal_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator_functions.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/io.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/iterator_facade.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/moving_window_indicator.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/nodata_transform.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/offset_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/optional.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/optional_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/padded_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/pair_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/patch_raster_transform.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/plot_raster.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/random_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/raster.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/raster_allocator.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/raster_variant.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/rectangle_edge_window_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/rectangle_window_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/reference_proxy.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/reference_proxy_vector.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/square_window_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/subraster_window_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/traits.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/transform_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/tuple_raster_view.h
    ${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/type_erased_raster.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/uniform_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/uncasted_gdal_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/vector_of_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/weighted_raster_view.h
	${CMAKE_CURRENT_SOURCE_DIR}/src/pronto/raster/io.cpp
)
set(pronto_raster_indicator_files 
    ${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/area_weighted_patch_size.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/count.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/edge_density.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/interspersion.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/map_window.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/mean.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/mean_patch_size.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/most_common_class.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/patch_weighted_shape_index.h
	${CMAKE_CURRENT_SOURCE_DIR}/include/pronto/raster/indicator/shannon_diversity.h)

add_library(pronto_raster STATIC ${pronto_raster_files} ${pronto_raster_indicator_files})
source_group(indicator FILES ${pronto_raster_indicator_files})

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/include/ )
set_target_properties(pronto_raster PROPERTIES
	CXX_STANDARD 20
	POSITION_INDEPENDENT_CODE ON
)

# Set include directory, 
target_include_directories(pronto_raster INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include/ )

# take care of GDAL dependency
find_package(GDAL CONFIG REQUIRED)
target_link_libraries(pronto_raster PUBLIC GDAL::GDAL)

################################################################
# Creating a simple executable: Example 1
#
if(CREATE_PRONTO_RASTER_EXAMPLE)
	add_executable(pronto_example ${CMAKE_CURRENT_SOURCE_DIR}//examples/example_1.cpp)
	target_link_libraries (pronto_example PRIVATE pronto_raster)
	set_target_properties(pronto_example PROPERTIES CXX_STANDARD 20)
endif()

################################################################
# Creating the testing executable
#
if(CREATE_PRONTO_RASTER_TEST)

	find_package(GTest CONFIG REQUIRED)

	set(test_files
		${CMAKE_CURRENT_SOURCE_DIR}/tests/any_blind_raster_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/buffered_io_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/dependencies_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/edge_view_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/gdal_raster_view_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/io_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/main.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/moving_window_indicator_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/padded_raster_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/raster_algebra_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/transform_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/tuple_raster_tests.cpp
	)

	add_executable(pronto_test ${test_files} )
	set_target_properties(pronto_test PROPERTIES CXX_STANDARD 20)
	
	target_link_libraries(pronto_test PRIVATE pronto_raster)
	target_link_libraries(pronto_test PRIVATE GTest::gtest_main)
	enable_testing()
	add_test(NAME pronto_test COMMAND pronto_test)

	add_executable(pronto_indicator_test
		${CMAKE_CURRENT_SOURCE_DIR}/tests/buffered_io_tests.cpp
		${CMAKE_CURRENT_SOURCE_DIR}/tests/moving_window_indicator_tests.cpp
	)
	target_link_libraries(pronto_indicator_test PRIVATE pronto_raster GTest::gtest_main)
	add_test(NAME pronto_indicator_test COMMAND pronto_indicator_test)
endif()

################################################################
# Creating the benchmarking executable
#
if(CREATE_PRONTO_RASTER_BENCHMARK)

	find_package(benchmark CONFIG REQUIRED)
	set(benchmark_files
		${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/benchmark.cpp
	)
	
	add_executable(pronto_benchmark ${benchmark_files})
	set_target_properties(pronto_benchmark PROPERTIES CXX_STANDARD 20)
	target_link_libraries(pronto_benchmark PRIVATE pronto_raster)
	target_link_libraries(pronto_benchmark PRIVATE benchmark::benchmark)
endif()

################################################################
# Creating the Python package
#
if(CREATE_PRONTO_RASTER_PYTHON)
	if(CMAKE_VERSION VERSION_LESS 3.26)
		message(FATAL_ERROR "Python stable-ABI builds require CMake 3.26 or newer.")
	endif()
	find_package(Python 3.12 COMPONENTS Interpreter Development.Module Development.SABIModule REQUIRED)
	find_package(nanobind CONFIG REQUIRED)
	find_package(PROJ CONFIG REQUIRED)

	nanobind_add_module(_pronto_core STABLE_ABI
		${CMAKE_CURRENT_SOURCE_DIR}/src/pronto_raster/_pronto_core.cpp
	)
	set_target_properties(_pronto_core PROPERTIES CXX_STANDARD 20)
	target_link_libraries(_pronto_core PRIVATE pronto_raster PROJ::proj)

	if(NOT VCPKG_INSTALLED_DIR OR NOT VCPKG_TARGET_TRIPLET)
		message(FATAL_ERROR "The Python package requires vcpkg; set VCPKG_ROOT and configure with the vcpkg toolchain.")
	endif()
	find_file(PROJ_DATABASE proj.db
		PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/proj"
		NO_DEFAULT_PATH
	)
	if(NOT PROJ_DATABASE)
		message(FATAL_ERROR "Could not find proj.db in the vcpkg installation.")
	endif()

	install(TARGETS _pronto_core
		LIBRARY DESTINATION pronto_raster
		RUNTIME DESTINATION pronto_raster
	)
	install(FILES "${PROJ_DATABASE}" DESTINATION pronto_raster/share/proj)
endif()