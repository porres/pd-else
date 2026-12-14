file(GLOB SOURCES
     ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/*.c
     ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/libsamplerate/*.c
     ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/fftease/*.c)

add_subdirectory(Source/Shared/ffmpeg)

add_library(else_shared SHARED ${SOURCES})

target_include_directories(else_shared PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared)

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

target_link_libraries(else_shared PUBLIC ffmpeg)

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
  add_library(else_ogg OBJECT
      "${ELSE_OGG_SOURCE_DIR}/src/bitwise.c"
      "${ELSE_OGG_SOURCE_DIR}/src/framing.c")
  target_include_directories(else_ogg PUBLIC "${ELSE_OGG_SOURCE_DIR}/include")
endif()
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/vorbis EXCLUDE_FROM_ALL)
if(APPLE)
  target_sources(vorbis PRIVATE $<TARGET_OBJECTS:else_ogg>)
  target_include_directories(vorbis PRIVATE "${ELSE_OGG_SOURCE_DIR}/include")
  target_include_directories(vorbisfile PRIVATE "${ELSE_OGG_SOURCE_DIR}/include")
endif()
set(MESSAGE_QUIET OFF)
