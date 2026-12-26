cmake_minimum_required(VERSION 3.20)

project(SQLlib_4D VERSION 2.0.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(FOURD_BUILD_SHARED "Build the shared library" ON)
option(FOURD_BUILD_STATIC "Build the static library" ON)
option(FOURD_BUILD_TESTS "Build the unit tests" ${PROJECT_IS_TOP_LEVEL})
option(FOURD_BUILD_EXAMPLES "Build the examples" ${PROJECT_IS_TOP_LEVEL})
option(FOURD_ENABLE_LIVE_TESTS "Register tests that need a running 4D SQL server" OFF)
set(FOURD_LIVE_TEST_TLS "" CACHE STRING
  "TLS mode for the live test: required, preferred or disabled")
option(FOURD_WITH_TLS "Compile optional TLS support (needs OpenSSL)" ON)

if(NOT FOURD_BUILD_SHARED AND NOT FOURD_BUILD_STATIC)
  message(FATAL_ERROR "At least one of FOURD_BUILD_SHARED and FOURD_BUILD_STATIC must be ON")
endif()

set(FOURD_SOURCES
  lib4d_sql/base64.c
  lib4d_sql/communication.c
  lib4d_sql/fourd.c
  lib4d_sql/fourd_interne.c
  lib4d_sql/fourd_type.c
  lib4d_sql/sqlstate.c
  lib4d_sql/utils.c
)

set(FOURD_PUBLIC_HEADER lib4d_sql/fourd.h)

set(FOURD_INSTALL_TARGETS)

function(fourd_configure_target target)
  target_compile_features(${target} PUBLIC c_std_99)
  target_include_directories(${target}
    PUBLIC
      $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/lib4d_sql>
      $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/lib4d_sql
  )
  target_compile_definitions(${target} PRIVATE FOURD_BUILDING_LIBRARY)
  if(FOURD_WITH_TLS)
    target_compile_definitions(${target} PRIVATE FOURD_WITH_TLS)
  endif()
  if(MSVC)
    target_compile_options(${target} PRIVATE /W3)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
  if(WIN32)
    target_link_libraries(${target} PUBLIC ws2_32)
  endif()
endfunction()

if(FOURD_WITH_TLS)
  find_package(OpenSSL REQUIRED)
endif()

if(FOURD_BUILD_SHARED)
  add_library(fourd SHARED ${FOURD_SOURCES})
  add_library(fourd::fourd ALIAS fourd)
  set_target_properties(fourd PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
  )
  if(WIN32)
    target_compile_definitions(fourd PRIVATE FOURD_SHARED)
  endif()
  fourd_configure_target(fourd)
  if(FOURD_WITH_TLS)
    target_link_libraries(fourd PRIVATE OpenSSL::SSL OpenSSL::Crypto)
  endif()
  list(APPEND FOURD_INSTALL_TARGETS fourd)
endif()

if(FOURD_BUILD_STATIC)
  add_library(fourd_static STATIC ${FOURD_SOURCES})
  add_library(fourd::fourd_static ALIAS fourd_static)
  set_target_properties(fourd_static PROPERTIES
    OUTPUT_NAME fourd
    POSITION_INDEPENDENT_CODE ON
  )
  if(WIN32)
    set_target_properties(fourd_static PROPERTIES OUTPUT_NAME fourd_static)
  endif()
  fourd_configure_target(fourd_static)
  if(FOURD_WITH_TLS)
    target_link_libraries(fourd_static PUBLIC OpenSSL::SSL OpenSSL::Crypto)
  endif()
  list(APPEND FOURD_INSTALL_TARGETS fourd_static)
endif()

# Consumers of the shared library need the import/export decoration on Windows.
if(FOURD_BUILD_SHARED AND WIN32)
  target_compile_definitions(fourd INTERFACE FOURD_SHARED)
endif()

if(FOURD_BUILD_TESTS)
  include(CTest)
  if(BUILD_TESTING)
    add_executable(fourd_test_units tests/test_units.c)
    target_include_directories(fourd_test_units PRIVATE lib4d_sql)
    if(FOURD_BUILD_STATIC)
      target_link_libraries(fourd_test_units PRIVATE fourd_static)
    else()
      target_link_libraries(fourd_test_units PRIVATE fourd)
    endif()
    add_test(NAME units COMMAND fourd_test_units)

    if(FOURD_ENABLE_LIVE_TESTS)
      add_executable(fourd_test_live tests/test_live.c)
      target_include_directories(fourd_test_live PRIVATE lib4d_sql)
      if(FOURD_BUILD_STATIC)
        target_link_libraries(fourd_test_live PRIVATE fourd_static)
      else()
        target_link_libraries(fourd_test_live PRIVATE fourd)
      endif()
      add_test(NAME live COMMAND fourd_test_live)
      set(FOURD_LIVE_TEST_ENV
        "FOURD_TEST_HOST=127.0.0.1;FOURD_TEST_PORT=19612")
      if(FOURD_LIVE_TEST_TLS)
        list(APPEND FOURD_LIVE_TEST_ENV
          "FOURD_TEST_TLS=${FOURD_LIVE_TEST_TLS}")
      endif()
      set_tests_properties(live PROPERTIES
        LABELS live
        ENVIRONMENT "${FOURD_LIVE_TEST_ENV}"
      )
    endif()
  endif()
endif()

if(FOURD_BUILD_EXAMPLES)
  add_executable(fourd_example_query examples/query.c)
  target_link_libraries(fourd_example_query PRIVATE
    $<IF:$<BOOL:${FOURD_BUILD_STATIC}>,fourd_static,fourd>)
  target_include_directories(fourd_example_query PRIVATE lib4d_sql)

  add_executable(fourd_example_params examples/params.c)
  target_link_libraries(fourd_example_params PRIVATE
    $<IF:$<BOOL:${FOURD_BUILD_STATIC}>,fourd_static,fourd>)
  target_include_directories(fourd_example_params PRIVATE lib4d_sql)
endif()

install(FILES ${FOURD_PUBLIC_HEADER}
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(TARGETS ${FOURD_INSTALL_TARGETS}
  EXPORT fourd-targets
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

install(EXPORT fourd-targets
  NAMESPACE fourd::
  FILE fourd-targets.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fourd
)

configure_package_config_file(
  cmake/fourd-config.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/fourd-config.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fourd
)
write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/fourd-config-version.cmake
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion
)
install(FILES
  ${CMAKE_CURRENT_BINARY_DIR}/fourd-config.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/fourd-config-version.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fourd
)

set(FOURD_PC_LIBS "")
if(FOURD_WITH_TLS)
  set(FOURD_PC_LIBS "-lssl -lcrypto")
endif()
if(WIN32)
  string(APPEND FOURD_PC_LIBS " -lws2_32")
endif()
configure_file(cmake/fourd.pc.in ${CMAKE_CURRENT_BINARY_DIR}/fourd.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/fourd.pc
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)

install(FILES README.md CHANGELOG.md LICENSE THIRD_PARTY_NOTICES.md
  DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES lib4d_sql/LICENSE lib4d_sql/CREDITS
  DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(DIRECTORY lib4d_sql/licenses/
  DESTINATION ${CMAKE_INSTALL_DOCDIR}/licenses)
