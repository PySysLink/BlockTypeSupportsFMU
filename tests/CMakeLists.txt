include(FetchContent)
include(ExternalProject)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/release-1.12.1.zip
)
# For Windows: prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

# The reference FMUs of the Modelica Association. The first ones are from the last release with FMI 1.0.
# They are only downloaded here, and built once for each FMI version below.
FetchContent_Declare(
    reference_fmus_with_fmi1
    URL https://github.com/modelica/Reference-FMUs/archive/refs/tags/v0.0.39.zip
    SOURCE_SUBDIR not_a_cmake_project
)
FetchContent_Declare(
    reference_fmus
    URL https://github.com/modelica/Reference-FMUs/archive/refs/tags/v0.0.41.zip
    SOURCE_SUBDIR not_a_cmake_project
)
FetchContent_MakeAvailable(googletest reference_fmus_with_fmi1 reference_fmus)

set(REFERENCE_FMUS_DIR ${CMAKE_CURRENT_BINARY_DIR}/reference_fmus)

function(add_reference_fmus NAME)
    cmake_parse_arguments(ARG "" "SOURCE_DIR" "MODELS;OPTIONS" ${ARGN})
    ExternalProject_Add(reference_fmus_${NAME}
        SOURCE_DIR ${ARG_SOURCE_DIR}
        BINARY_DIR ${REFERENCE_FMUS_DIR}/${NAME}
        # The new compilers have warnings that are errors in this project
        CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS=-w ${ARG_OPTIONS}
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target ${ARG_MODELS}
        INSTALL_COMMAND ""
    )
    add_dependencies(FMUTests reference_fmus_${NAME})
endfunction()

find_package(Eigen3 REQUIRED NO_MODULE)
find_package(fmt REQUIRED)
# Needed by the simulation manager, but the static library of PySysLinkBase does not export it
find_package(HDF5 REQUIRED COMPONENTS C CXX)
find_package(spdlog REQUIRED)

add_executable(FMUTests
    FMU_test.cpp
    ${PROJECT_SOURCE_DIR}/src/LoggerInstance.cpp
)
target_include_directories(FMUTests PRIVATE ${PROJECT_SOURCE_DIR}/src ${PySysLinkBase_INCLUDE_DIRS})
target_compile_definitions(FMUTests PRIVATE REFERENCE_FMUS_DIR="${REFERENCE_FMUS_DIR}")
target_link_libraries(FMUTests PRIVATE
    PySysLinkBase::PySysLinkBase gtest_main spdlog::spdlog_header_only Eigen3::Eigen yaml-cpp fmt::fmt fmilib ${HDF5_LIBRARIES} ${CMAKE_DL_LIBS})

set(COMMON_MODELS BouncingBall Dahlquist Feedthrough Stair VanDerPol)
add_reference_fmus(fmi1_me SOURCE_DIR ${reference_fmus_with_fmi1_SOURCE_DIR} MODELS ${COMMON_MODELS} OPTIONS -DFMI_VERSION=1 -DFMI_TYPE=ME)
add_reference_fmus(fmi1_cs SOURCE_DIR ${reference_fmus_with_fmi1_SOURCE_DIR} MODELS ${COMMON_MODELS} Resource OPTIONS -DFMI_VERSION=1 -DFMI_TYPE=CS)
add_reference_fmus(fmi2 SOURCE_DIR ${reference_fmus_SOURCE_DIR} MODELS ${COMMON_MODELS} Resource OPTIONS -DFMI_VERSION=2)
add_reference_fmus(fmi3 SOURCE_DIR ${reference_fmus_SOURCE_DIR} MODELS ${COMMON_MODELS} Resource StateSpace OPTIONS -DFMI_VERSION=3)

include(GoogleTest)
gtest_discover_tests(FMUTests)

find_package(Python3 COMPONENTS Interpreter)
execute_process(COMMAND ${Python3_EXECUTABLE} -c "import pytest, pysyslink_toolkit, fmpy" RESULT_VARIABLE PYTHON_TESTS_ERROR ERROR_QUIET)
if(PYTHON_TESTS_ERROR EQUAL 0)
    add_test(NAME toolkit_plugin COMMAND ${Python3_EXECUTABLE} -m pytest -q -p no:cacheprovider ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(toolkit_plugin PROPERTIES ENVIRONMENT "REFERENCE_FMUS_DIR=${REFERENCE_FMUS_DIR};PYTHONDONTWRITEBYTECODE=1")
else()
    message(STATUS "The tests of the toolkit plugin will not run, they need the Python packages pytest, pysyslink_toolkit and fmpy")
endif()
