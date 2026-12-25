cmake_minimum_required(VERSION 3.15)

# Add Linux-specific configurations
if(UNIX
   AND NOT APPLE
   AND NOT EMSCRIPTEN)
    # Set proper flags for forward compatibility
    add_compile_definitions(_GLIBCXX_USE_CXX11_ABI=0)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -D_FORTIFY_SOURCE=2 -O2")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -D_FORTIFY_SOURCE=2 -O2")

    # OpenSSL 3.x configuration
    set(OPENSSL_USE_STATIC_LIBS TRUE)
    find_package(OpenSSL 3.0.0 REQUIRED)
    if(NOT OPENSSL_FOUND)
        message(FATAL_ERROR "OpenSSL 3.0.0 or higher is required")
    endif()
    message(STATUS "Found OpenSSL ${OPENSSL_VERSION}")
    add_definitions(-DHAVE_OPENSSL_3_0)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
set(CMAKE_MACOSX_RPATH ON)

# pd.cmake
cmake_policy(SET CMP0135 NEW)
set(PDCMAKE_FILE ${CMAKE_BINARY_DIR}/pd.cmake)
if(NOT EXISTS ${PDCMAKE_FILE})
    message(STATUS "Downloading pd.cmake")
    file(
        DOWNLOAD https://raw.githubusercontent.com/pure-data/pd.cmake/refs/tags/v2.0.10/pd.cmake ${PDCMAKE_FILE}
        SHOW_PROGRESS
        STATUS DOWNLOAD_STATUS)
endif()

set(PD_OUTPUT_PATH "${CMAKE_CURRENT_BINARY_DIR}/else" CACHE STRING "Externals binary path")
include(${PDCMAKE_FILE})

# Add static linking on Windows
if(WIN32)
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -static-libgcc -static-libstdc++")
endif()

option(ENABLE_OPUS "Enable opus for pdlink~ stream compression" ON)
if(NOT ENABLE_OPUS)
    add_compile_definitions(ENABLE_OPUS=0)
endif()

if(UNIX AND NOT APPLE)
    set(CMAKE_BUILD_RPATH "$ORIGIN")
    set(CMAKE_INSTALL_RPATH "$ORIGIN")
endif()
if(APPLE)
    set(CMAKE_BUILD_RPATH "@loader_path")
    set(CMAKE_INSTALL_RPATH "@loader_path")
endif()

set(CMAKE_OSX_DEPLOYMENT_TARGET
    "10.9"
    CACHE STRING "Minimum OS X deployment version")
set(CMAKE_OSX_ARCHITECTURES
    "arm64;x86_64"
    CACHE STRING "" FORCE)

project(ELSE LANGUAGES C CXX)

# include(${CMAKE_CURRENT_SOURCE_DIR}/pd.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/shared.cmake)
add_subdirectory(Source/Shared/libsndfile)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE
        "Release"
        CACHE STRING "Default build type: Release" FORCE)
endif()

file(GLOB else_sources ${CMAKE_CURRENT_SOURCE_DIR}/Source/Control/*.c ${CMAKE_CURRENT_SOURCE_DIR}/Source/Audio/*.c ${CMAKE_CURRENT_SOURCE_DIR}/Source/Extra/Aliases/*.c)

file(GLOB aubio_sources ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/aubio/src/**/*.c ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/aubio/src/*.c)

include_directories(${PD_SOURCES_PATH} ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/aubio/src)

foreach(file ${else_sources})
    get_filename_component(name ${file} NAME)
    string(REGEX REPLACE "\\.[^.]*$" "" name_we ${name})
    string(REGEX REPLACE "~" "_tilde" target_name ${name_we})
    pd_add_external(${name_we} ${file})
    target_link_libraries(${target_name} PRIVATE else_shared)

# aliases
    if(${target_name} STREQUAL "sig2float_tilde")
        pd_add_external(s2f~ ${file})
    elseif(${target_name} STREQUAL "car2pol_tilde")
        pd_add_external(cartopol~ ${file})
    elseif(${target_name} STREQUAL "pol2car_tilde")
        pd_add_external(poltocar~ ${file})
    elseif(${target_name} STREQUAL "car2pol")
        pd_add_external(cartopol ${file})
    elseif(${target_name} STREQUAL "pol2car")
        pd_add_external(poltocar ${file})
    elseif(${target_name} STREQUAL "nlist.define")
        pd_add_external(nlist ${file})
        target_link_libraries(nlist PRIVATE else_shared)
    elseif(${target_name} STREQUAL "dict.define")
        pd_add_external(dict ${file})
        target_link_libraries(dict PRIVATE else_shared)
    elseif(${target_name} STREQUAL "bassdrum_tilde")
        pd_add_external(bd~ ${file})
        target_link_libraries(bd_tilde PRIVATE else_shared)
    endif()
endforeach()

target_sources(beat_tilde PRIVATE ${aubio_sources})

add_subdirectory(Source/Audio/circuit~)
add_subdirectory(Source/Audio/plaits~)
add_subdirectory(Source/Audio/sfont~)
add_subdirectory(Source/Audio/sfz~)
add_subdirectory(Source/Shared/link)

# ╭──────────────────────────────────────╮
# │            pdlua library             │
# ╰──────────────────────────────────────╯
include(FetchContent)
FetchContent_Declare(
    pd_lua
    GIT_REPOSITORY https://github.com/EL-LOCUS-SOLUS/pd-lua.git
    GIT_TAG main)
FetchContent_MakeAvailable(pd_lua)
target_link_libraries(else PUBLIC lua)
if(MINGW)
    target_link_options(else PRIVATE -Wl,--export-all-symbols)
endif()

# ╭──────────────────────────────────────╮
# │          Ambisonics library          │
# ╰──────────────────────────────────────╯
if(ELSE_WITH_SAF)
    # set(FETCHCONTENT_SOURCE_DIR_PDSAF "${CMAKE_CURRENT_SOURCE_DIR}/../pd-saf")
    FetchContent_Declare(
        pdsaf
        GIT_REPOSITORY https://github.com/EL-LOCUS-SOLUS/pd-saf.git
        GIT_TAG main)
    FetchContent_MakeAvailable(pdsaf)
    file(GLOB pdsaf_lua ${pdsaf_SOURCE_DIR}/Sources/*.pd_lua)
    file(COPY ${pdsaf_lua} DESTINATION ${PD_OUTPUT_PATH})
endif()

if(WIN32)
    target_link_libraries(osc.format PRIVATE ws2_32)
    target_link_libraries(osc.parse PRIVATE ws2_32)
endif()

# Add OpenSSL linking for Linux builds
if(UNIX
   AND NOT APPLE
   AND NOT EMSCRIPTEN)
    foreach(target streamin_tilde streamout_tilde sfload play.file_tilde sfinfo)
        target_link_libraries(${target} PRIVATE "-Wl,--whole-archive" OpenSSL::SSL OpenSSL::Crypto "-Wl,--no-whole-archive" pthread dl)
        target_compile_definitions(${target} PRIVATE OPENSSL_NO_KRB5 OPENSSL_NO_ENGINE OPENSSL_API_3_0)
    endforeach()
endif()
# Keep libsndfile and its codecs local to sfinfo so they cannot collide with
# ELSE's vendored opus/vorbis/ogg/ffmpeg or with other externals.
foreach(target streamin_tilde streamout_tilde sfload play.file_tilde sfinfo)
    target_link_libraries(${target} PRIVATE else_shared)
endforeach()
target_link_libraries(sfinfo PRIVATE sndfile)
add_dependencies(sfinfo libsndfile_deps)
if(APPLE)
  target_link_options(sfinfo PRIVATE "-Wl,-exported_symbol,_sfinfo_setup")
elseif(UNIX)
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/sfinfo.map"
    "{\n  global: sfinfo_setup;\n  local: *;\n};\n")
  target_link_options(sfinfo PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_BINARY_DIR}/sfinfo.map")
elseif(MINGW)
  target_link_options(sfinfo PRIVATE "-Wl,--exclude-libs,ALL")
endif()
target_link_libraries(streamout_tilde PUBLIC link opus vorbis vorbisenc)

target_link_libraries(pdlink PUBLIC link)
target_link_libraries(pdlink_tilde PUBLIC link opus)
target_include_directories(pdlink_tilde PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/libsamplerate ${CMAKE_CURRENT_SOURCE_DIR}/Source/Shared/opus)

set(pdf_help "${CMAKE_CURRENT_SOURCE_DIR}/Documentation/README.pdf")
file(GLOB help_files "${CMAKE_CURRENT_SOURCE_DIR}/Documentation/Help-files/*")
file(GLOB extra_files ${CMAKE_CURRENT_SOURCE_DIR}/Documentation/Extra-files/* ${CMAKE_CURRENT_SOURCE_DIR}/Documentation/Extra-files/audio/*)

file(GLOB merda_files "${CMAKE_CURRENT_SOURCE_DIR}/Abstractions/Merda/Modules/*")
file(GLOB tcl_files ${CMAKE_CURRENT_SOURCE_DIR}/Source/Extra/*.tcl)
file(GLOB pdlua_files ${CMAKE_CURRENT_SOURCE_DIR}/Source/Audio/*.pd_lua* ${CMAKE_CURRENT_SOURCE_DIR}/Source/Control/*.pd_lua*)
file(GLOB abstractions ${CMAKE_CURRENT_SOURCE_DIR}/Abstractions/Audio/*.pd ${CMAKE_CURRENT_SOURCE_DIR}/Abstractions/Control/*.pd ${CMAKE_CURRENT_SOURCE_DIR}/Abstractions/Extra/*)
file(COPY ${pdf_help} ${extra_files} ${help_files} ${abstractions} ${tcl_files} ${pdlua_files} DESTINATION ${PD_OUTPUT_PATH})
file(COPY ${merda_files} DESTINATION ${PD_OUTPUT_PATH})
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/Source/Audio/sfz~/sfz" DESTINATION ${PD_OUTPUT_PATH})
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/Documentation/Live-Electronics-Tutorial" DESTINATION ${PD_OUTPUT_PATH})
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" DESTINATION ${PD_OUTPUT_PATH}/LICENSE)
file(COPY "${pd_lua_SOURCE_DIR}/pd.lua" DESTINATION ${PD_OUTPUT_PATH}/)
file(COPY "${pd_lua_SOURCE_DIR}/lua.pd_luajit" DESTINATION ${PD_OUTPUT_PATH}/)
file(COPY "${pd_lua_SOURCE_DIR}/pdlua/hello.pd_lua" DESTINATION ${PD_OUTPUT_PATH}/)
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/Source/Extra/luadeps/" DESTINATION "${PD_OUTPUT_PATH}/luadeps")
file(REMOVE_RECURSE ${PD_OUTPUT_PATH}/audio)

# Log the object count
function(count_files_and_directories dir extension file_count count_dirs)
    file(GLOB files "${dir}/*")
    foreach(file ${files})
        get_filename_component(file_name "${file}" NAME)
        if(NOT file_name MATCHES "^\\."
           AND NOT file_name MATCHES "-help\\.pd$"
           AND NOT file_name MATCHES ".unit\\.pd$"
           AND NOT file_name MATCHES "about.MERDA.pd"
           AND NOT (IS_DIRECTORY ${file} AND NOT count_dirs)) # Exclude hidden files and help files
            math(EXPR ${file_count} "${${file_count}} + 1")
        endif()
    endforeach()
    set(${file_count}
        ${${file_count}}
        PARENT_SCOPE)
endfunction()

count_files_and_directories("${CMAKE_CURRENT_SOURCE_DIR}/Source/Control" "c" control_c_file_count YES)
count_files_and_directories("${CMAKE_CURRENT_SOURCE_DIR}/Source/Audio" "c" signal_c_file_count YES)
count_files_and_directories("${CMAKE_CURRENT_SOURCE_DIR}/Abstractions/Control" "pd" control_pd_file_count YES)
count_files_and_directories("${CMAKE_CURRENT_SOURCE_DIR}/Abstractions/Audio" "pd" signal_pd_file_count YES)
count_files_and_directories("${CMAKE_CURRENT_SOURCE_DIR}/Abstractions/Merda/Modules" "pd" modules_pd_file_count NO)
math(EXPR total_compiled "${control_c_file_count} + ${signal_c_file_count}")
math(EXPR total_abstractions "${control_pd_file_count} + ${signal_pd_file_count}")

message(STATUS "${total_compiled} coded objects (${signal_c_file_count} signal objects / ${control_c_file_count} control objects)")
message(STATUS "${total_abstractions} abstractions (${signal_pd_file_count} signal objects / ${control_pd_file_count} control objects)")
message(STATUS "Merda modules: ${modules_pd_file_count}")

if(APPLE
   AND CMAKE_OSX_ARCHITECTURES MATCHES "arm64"
   AND CMAKE_OSX_ARCHITECTURES MATCHES "x86_64")
    function(set_universal_macos_external_suffix dir)
        get_property(targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(target IN LISTS targets)
            get_target_property(target_type "${target}" TYPE)
            if(target_type STREQUAL "SHARED_LIBRARY" OR target_type STREQUAL "MODULE_LIBRARY")
                get_target_property(target_suffix "${target}" SUFFIX)
                if(target_suffix MATCHES "^\\.darwin-(arm64|amd64)-${PD_FLOATSIZE}\\.so$")
                    set_target_properties("${target}" PROPERTIES SUFFIX ".darwin-fat-${PD_FLOATSIZE}.so")
                endif()
            endif()
        endforeach()

        get_property(subdirectories DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
        foreach(subdirectory IN LISTS subdirectories)
            set_universal_macos_external_suffix("${subdirectory}")
        endforeach()
    endfunction()

    set_universal_macos_external_suffix("${CMAKE_CURRENT_SOURCE_DIR}")
endif()
