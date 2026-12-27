# Vendored static libsndfile 1.2.2 (same codec stack used by csound~).
#
# Builds a PIC static archive with -fvisibility=hidden against static codec
# archives. The public API declarations in sndfile.h get default visibility so
# libsndfile can be linked into else_shared and used by all ELSE externals;
# internal libsndfile symbols stay hidden.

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

# Resolve static codec archives. On macOS use Homebrew's static libs to match
# csound~ exactly (and avoid any Homebrew dylib dependency). Elsewhere look for
# the platform's static .a archives; missing codecs are disabled by libsndfile.
set(LIBSNDFILE_CODEC_LIBS)
set(LIBSNDFILE_CODEC_ARGS)
if(APPLE)
  execute_process(COMMAND brew --prefix OUTPUT_VARIABLE HOMEBREW_PREFIX
    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(NOT HOMEBREW_PREFIX)
    set(HOMEBREW_PREFIX "/opt/homebrew")
  endif()
  set(_prefix "${HOMEBREW_PREFIX}/opt")
  set(FLAC_LIBRARY "${_prefix}/flac/lib/libFLAC.a")
  set(VORBIS_LIBRARY "${_prefix}/libvorbis/lib/libvorbis.a")
  set(VORBISENC_LIBRARY "${_prefix}/libvorbis/lib/libvorbisenc.a")
  set(OGG_LIBRARY "${_prefix}/libogg/lib/libogg.a")
  set(OPUS_LIBRARY "${_prefix}/opus/lib/libopus.a")
  set(MPG123_LIBRARY "${_prefix}/mpg123/lib/libmpg123.a")
  set(MP3LAME_LIBRARY "${_prefix}/lame/lib/libmp3lame.a")
  set(LIBSNDFILE_CODEC_VARS
    FLAC_LIBRARY VORBIS_LIBRARY VORBISENC_LIBRARY OGG_LIBRARY
    OPUS_LIBRARY MPG123_LIBRARY MP3LAME_LIBRARY)
else()
  set(_saved_suffixes "${CMAKE_FIND_LIBRARY_SUFFIXES}")
  set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
  find_library(FLAC_LIBRARY NAMES FLAC)
  find_library(VORBIS_LIBRARY NAMES vorbis)
  find_library(VORBISENC_LIBRARY NAMES vorbisenc)
  find_library(OGG_LIBRARY NAMES ogg)
  find_library(OPUS_LIBRARY NAMES opus)
  find_library(MPG123_LIBRARY NAMES mpg123)
  find_library(MP3LAME_LIBRARY NAMES mp3lame)
  set(CMAKE_FIND_LIBRARY_SUFFIXES "${_saved_suffixes}")
  set(LIBSNDFILE_CODEC_VARS
    FLAC_LIBRARY VORBIS_LIBRARY VORBISENC_LIBRARY OGG_LIBRARY
    OPUS_LIBRARY MPG123_LIBRARY MP3LAME_LIBRARY)
endif()

set(LIBSNDFILE_HAS_CODECS ON)
foreach(_var IN LISTS LIBSNDFILE_CODEC_VARS)
  if(NOT EXISTS "${${_var}}")
    if(APPLE)
      message(FATAL_ERROR "Static codec archive not found: ${${_var}}")
    endif()
    set(${_var} "")
    continue()
  endif()
  if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    execute_process(COMMAND lipo -archs "${${_var}}"
      OUTPUT_VARIABLE _codec_archs OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    string(REPLACE " " ";" _codec_archs "${_codec_archs}")
    foreach(_arch IN LISTS CMAKE_OSX_ARCHITECTURES)
      if(NOT _arch IN_LIST _codec_archs)
        set(LIBSNDFILE_HAS_CODECS OFF)
      endif()
    endforeach()
  endif()
  list(APPEND LIBSNDFILE_CODEC_LIBS "${${_var}}")
  if(_var STREQUAL "VORBIS_LIBRARY")
    list(APPEND LIBSNDFILE_CODEC_ARGS "-DVorbis_Vorbis_LIBRARY=${${_var}}")
  elseif(_var STREQUAL "VORBISENC_LIBRARY")
    list(APPEND LIBSNDFILE_CODEC_ARGS "-DVorbis_Enc_LIBRARY=${${_var}}")
  elseif(_var STREQUAL "MPG123_LIBRARY")
    list(APPEND LIBSNDFILE_CODEC_ARGS "-Dmpg123_LIBRARY=${${_var}}")
  else()
    list(APPEND LIBSNDFILE_CODEC_ARGS "-D${_var}=${${_var}}")
  endif()
endforeach()

# Homebrew static codec archives are single-architecture, so a universal
# (arm64 + x86_64) ELSE build cannot link them. In that case build libsndfile
# with its built-in formats only; FFmpeg still covers compressed formats.
if(NOT LIBSNDFILE_HAS_CODECS)
  set(LIBSNDFILE_CODEC_LIBS)
  set(LIBSNDFILE_CODEC_ARGS)
  message(STATUS "libsndfile: static codec archives lack some target architectures; using built-in formats only")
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
  -DENABLE_EXTERNAL_LIBS=${LIBSNDFILE_HAS_CODECS}
  -DENABLE_MPEG=${LIBSNDFILE_HAS_CODECS}
  ${LIBSNDFILE_CODEC_ARGS}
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
target_link_libraries(sndfile INTERFACE "${LIBSNDFILE_LIB}" ${LIBSNDFILE_CODEC_LIBS})
add_dependencies(sndfile libsndfile_deps)

set(LIBSNDFILE_LIB "${LIBSNDFILE_LIB}" PARENT_SCOPE)
set(LIBSNDFILE_CODEC_LIBS "${LIBSNDFILE_CODEC_LIBS}" PARENT_SCOPE)
set(LIBSNDFILE_INCLUDE_DIR "${LIBSNDFILE_SRC}/include" PARENT_SCOPE)
