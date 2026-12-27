set(CSOUND_STATIC_LIB "${CMAKE_CURRENT_SOURCE_DIR}/../../Shared/csound/lib/libCsoundLib64.a")
set(CSOUND_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Shared/csound/include")

set(CSOUND_SOURCES csound~.c)
if(APPLE)
    list(APPEND CSOUND_SOURCES gettext_shim.c)
endif()

pd_add_external(csound~ "${CSOUND_SOURCES}" TARGET csound_tilde)
target_include_directories(csound_tilde PRIVATE ${CSOUND_INCLUDE_DIR})
target_link_libraries(csound_tilde PRIVATE else_shared)

if(APPLE)
    # The bundled Csound archive is arm64-only.
    set_target_properties(csound_tilde PROPERTIES
        OSX_ARCHITECTURES "arm64"
        ELSE_SINGLE_ARCH_SUFFIX TRUE)
    target_link_options(csound_tilde PRIVATE
        "-Wl,-force_load,${CSOUND_STATIC_LIB}"
        "-Wl,-flat_namespace"
        "-Wl,-undefined,dynamic_lookup")
    target_link_libraries(csound_tilde PRIVATE
        "-framework CoreFoundation"
        "-framework CoreAudio"
        "-framework AudioUnit"
        "-framework CoreMIDI"
        "-framework Accelerate")
endif()
