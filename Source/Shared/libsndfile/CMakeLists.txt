# Vendored static libsndfile 1.2.2.
#
# Built identically on all platforms with external codecs disabled; ELSE only
# needs libsndfile's built-in formats (WAV, AIFF, AU, CAF, raw, etc.) and
# compressed formats are handled by FFmpeg. The public API declarations in
# sndfile.h get default visibility so libsndfile can be linked into
# else_shared; internal libsndfile symbols stay hidden.

set(LIBSNDFILE_VERSION 1.2.2)
set(LIBSNDFILE_SRC "${CMAKE_CURRENT_BINARY_DIR}/libsndfile-${LIBSNDFILE_VERSION}")
set(LIBSNDFILE_BUILD "${LIBSNDFILE_SRC}/build")
set(LIBSNDFILE_LIB "${LIBSNDFILE_BUILD}/libsndfile.a")
set(LIBSNDFILE_ARCHIVE "${CMAKE_CURRENT_SOURCE_DIR}/libsndfile-${LIBSNDFILE_VERSION}.tar.xz")

file(MAKE_DIRECTORY "${LIBSNDFILE_SRC}" "${LIBSNDFILE_BUILD}")
if(NOT EXISTS "${LIBSNDFILE_SRC}/CMakeLists.txt")
  execute_process(
    COMMAND tar xJf "${LIBSNDFILE_ARCHIVE}" -C "${CMAKE_CURRENT_BINARY_DIR}"
    RESULT_VARIABLE LIBSNDFILE_EXTRACT_RESULT)
  if(NOT LIBSNDFILE_EXTRACT_RESULT EQUAL 0)
    message(FATAL_ERROR "Failed to extract ${LIBSNDFILE_ARCHIVE}")
  endif()
endif()

# Export only the public API from else_shared: keep -fvisibility=hidden for the
# rest of libsndfile while marking sndfile.h declarations as default visibility.
set(LIBSNDFILE_HEADER "${LIBSNDFILE_SRC}/include/sndfile.h")
file(READ "${LIBSNDFILE_HEADER}" _sndfile_header)
if(NOT _sndfile_header MATCHES "ELSE_SNDFILE_VISIBILITY")
  string(REPLACE
    "#define SNDFILE_H\n"
    "#define SNDFILE_H\n\n/* ELSE_SNDFILE_VISIBILITY */\n#if defined(__GNUC__) || defined(__clang__)\n#pragma GCC visibility push(default)\n#endif\n"
    _sndfile_header "${_sndfile_header}")
  string(REPLACE
    "#endif\t/* SNDFILE_H */"
    "#if defined(__GNUC__) || defined(__clang__)\n#pragma GCC visibility pop\n#endif\n\n#endif\t/* SNDFILE_H */"
    _sndfile_header "${_sndfile_header}")
  file(WRITE "${LIBSNDFILE_HEADER}" "${_sndfile_header}")
endif()

set(LIBSNDFILE_C_FLAGS "-fvisibility=hidden")
if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
  string(APPEND LIBSNDFILE_C_FLAGS " -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
endif()

set(LIBSNDFILE_CONFIGURE_ARGS
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  -DCMAKE_BUILD_TYPE=Release
  -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  -DCMAKE_FIND_LIBRARY_SUFFIXES=.a
  -DCMAKE_C_FLAGS=${LIBSNDFILE_C_FLAGS}
  -DBUILD_SHARED_LIBS=OFF
  -DBUILD_PROGRAMS=OFF
  -DBUILD_EXAMPLES=OFF
  -DBUILD_TESTING=OFF
  -DBUILD_REGTEST=OFF
  -DENABLE_CPACK=OFF
  -DENABLE_PACKAGE_CONFIG=OFF
  -DINSTALL_PKGCONFIG_MODULE=OFF
  -DENABLE_EXTERNAL_LIBS=OFF
  -DENABLE_MPEG=OFF
)
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
  string(REPLACE ";" "\\;" LIBSNDFILE_ARCHS "${CMAKE_OSX_ARCHITECTURES}")
  list(APPEND LIBSNDFILE_CONFIGURE_ARGS
    "-DCMAKE_OSX_ARCHITECTURES=${LIBSNDFILE_ARCHS}")
endif()
find_program(LIBSNDFILE_CCACHE ccache)
if(LIBSNDFILE_CCACHE)
  list(APPEND LIBSNDFILE_CONFIGURE_ARGS
    "-DCMAKE_C_COMPILER_LAUNCHER=${LIBSNDFILE_CCACHE}")
endif()

execute_process(
  COMMAND ${CMAKE_COMMAND} -S "${LIBSNDFILE_SRC}" -B "${LIBSNDFILE_BUILD}"
    ${LIBSNDFILE_CONFIGURE_ARGS}
  RESULT_VARIABLE LIBSNDFILE_CONFIGURE_RESULT)
if(NOT LIBSNDFILE_CONFIGURE_RESULT EQUAL 0)
  message(FATAL_ERROR "Failed to configure libsndfile")
endif()

add_custom_command(
  OUTPUT "${LIBSNDFILE_LIB}"
  COMMAND ${CMAKE_COMMAND} --build "${LIBSNDFILE_BUILD}" --target sndfile --parallel
  COMMENT "Building static libsndfile ${LIBSNDFILE_VERSION}..."
  VERBATIM)

add_custom_target(libsndfile_deps ALL DEPENDS "${LIBSNDFILE_LIB}")

add_library(sndfile INTERFACE)
target_include_directories(sndfile INTERFACE "${LIBSNDFILE_SRC}/include")
target_link_libraries(sndfile INTERFACE "${LIBSNDFILE_LIB}")
add_dependencies(sndfile libsndfile_deps)

set(LIBSNDFILE_LIB "${LIBSNDFILE_LIB}" PARENT_SCOPE)
set(LIBSNDFILE_INCLUDE_DIR "${LIBSNDFILE_SRC}/include" PARENT_SCOPE)
