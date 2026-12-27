file(GLOB SOURCES
     ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/*.c
     ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/libsamplerate/*.c
     ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/fftease/*.c)

add_subdirectory(Source/Shared/ffmpeg)

add_library(else_shared SHARED ${SOURCES})

if(UNIX
   AND NOT APPLE
   AND NOT EMSCRIPTEN)
  string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" ELSE_LINUX_PROCESSOR)
  if(ELSE_LINUX_PROCESSOR MATCHES "^(x86_64|amd64)$")
    set(ELSE_LINUX_ARCH "amd64")
  elseif(ELSE_LINUX_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(ELSE_LINUX_ARCH "arm64")
  else()
    set(ELSE_LINUX_ARCH "${ELSE_LINUX_PROCESSOR}")
  endif()
  set_target_properties(else_shared PROPERTIES
                        OUTPUT_NAME "else_shared-${ELSE_LINUX_ARCH}")
endif()

target_include_directories(else_shared PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared
    ${LIBSNDFILE_INCLUDE_DIR})

set_target_properties(else_shared PROPERTIES LIBRARY_OUTPUT_DIRECTORY
                                             ${PD_OUTPUT_PATH})
set_target_properties(else_shared PROPERTIES RUNTIME_OUTPUT_DIRECTORY
                                             ${PD_OUTPUT_PATH})
set_target_properties(else_shared PROPERTIES ARCHIVE_OUTPUT_DIRECTORY
                                             ${PD_OUTPUT_PATH})
foreach(OUTPUTCONFIG ${CMAKE_CONFIGURATION_TYPES})
  string(TOUPPER ${OUTPUTCONFIG} OUTPUTCONFIG)
  set_target_properties(
    else_shared PROPERTIES LIBRARY_OUTPUT_DIRECTORY_${OUTPUTCONFIG}
                           ${PD_OUTPUT_PATH})
  set_target_properties(
    else_shared PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${OUTPUTCONFIG}
                           ${PD_OUTPUT_PATH})
  set_target_properties(
    else_shared PROPERTIES ARCHIVE_OUTPUT_DIRECTORY_${OUTPUTCONFIG}
                           ${PD_OUTPUT_PATH})
endforeach(OUTPUTCONFIG CMAKE_CONFIGURATION_TYPES)

if(APPLE)
  target_link_options(else_shared PRIVATE -undefined dynamic_lookup)
elseif(WIN32)
  find_library(
    PD_LIBRARY
    NAMES pd
    HINTS ${PD_LIB_PATH})
  target_link_libraries(else_shared PRIVATE ws2_32 "${PDBINDIR}/pd.dll")
  if(MINGW)
    # Explicit exports (e.g. cJSON) disable MinGW auto-export unless forced.
    target_link_options(else_shared PRIVATE -Wl,--export-all-symbols)
  endif()
endif()

if(PD_FLOATSIZE64)
  target_compile_definitions(else_shared PRIVATE PD_FLOATSIZE=64)
endif()

add_dependencies(else_shared libsndfile_deps)
if(APPLE)
  target_link_libraries(else_shared PRIVATE "-Wl,-force_load,${LIBSNDFILE_LIB}" ${LIBSNDFILE_CODEC_LIBS})
elseif(WIN32)
  target_link_libraries(else_shared PRIVATE "LINKER:--whole-archive" "${LIBSNDFILE_LIB}" "LINKER:--no-whole-archive" ${LIBSNDFILE_CODEC_LIBS})
else()
  target_link_libraries(else_shared PRIVATE "LINKER:--whole-archive" "${LIBSNDFILE_LIB}" "LINKER:--no-whole-archive" ${LIBSNDFILE_CODEC_LIBS})
endif()

target_link_libraries(else_shared PUBLIC ffmpeg_headers)
if(APPLE)
  target_link_libraries(else_shared PRIVATE ${FFMPEG_LIBS})
  foreach(_ff IN LISTS FFMPEG_LIBS)
    target_link_options(else_shared PRIVATE "-Wl,-force_load,${_ff}")
  endforeach()
elseif(WIN32)
  target_link_libraries(else_shared PRIVATE "LINKER:--whole-archive" ${FFMPEG_LIBS} "LINKER:--no-whole-archive")
else()
  target_link_libraries(else_shared PRIVATE "LINKER:--whole-archive" ${FFMPEG_LIBS} "LINKER:--no-whole-archive")
endif()

function(message)
  if(NOT MESSAGE_QUIET)
    _message(${ARGN})
  endif()
endfunction()


message(STATUS "Configuring Opus")
set(MESSAGE_QUIET ON)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/opus EXCLUDE_FROM_ALL)
set(MESSAGE_QUIET OFF)

message(STATUS "Configuring Vorbis")
set(MESSAGE_QUIET ON)
if(APPLE)
  set(ELSE_OGG_SOURCE_DIR "${CMAKE_SOURCE_DIR}/Source/Audio/sfont~/FluidLite/libogg-1.3.2")
  add_library(else_ogg STATIC
      "${ELSE_OGG_SOURCE_DIR}/src/bitwise.c"
      "${ELSE_OGG_SOURCE_DIR}/src/framing.c")
  target_include_directories(else_ogg PUBLIC "${ELSE_OGG_SOURCE_DIR}/include")
  add_library(Ogg::ogg INTERFACE IMPORTED)
  target_link_libraries(Ogg::ogg INTERFACE else_ogg)
endif()
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/vorbis EXCLUDE_FROM_ALL)
set(MESSAGE_QUIET OFF)
