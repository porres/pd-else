set(SC_STATIC_LIB "${CMAKE_CURRENT_SOURCE_DIR}/../../Shared/supercollider/libscsynth.a")
set(SC_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Shared/supercollider")

pd_add_external(sc~ sc~.cpp TARGET sc_tilde)
target_include_directories(sc_tilde PRIVATE ${SC_INCLUDE_DIR})
target_link_libraries(sc_tilde PRIVATE else_shared)

if(APPLE)
    # The bundled SuperCollider archive is arm64-only.
    set_target_properties(sc_tilde PROPERTIES
        OSX_ARCHITECTURES "arm64"
        ELSE_SINGLE_ARCH_SUFFIX TRUE)
    target_link_options(sc_tilde PRIVATE
        "-Wl,-force_load,${SC_STATIC_LIB}"
        "-Wl,-flat_namespace"
        "-Wl,-undefined,dynamic_lookup")
    target_link_libraries(sc_tilde PRIVATE
        "-framework CoreFoundation"
        "-framework CoreAudio"
        "-framework AudioToolbox"
        "-framework AudioUnit"
        "-framework CoreServices"
        "-framework Foundation"
        "-framework AppKit"
        "-framework Accelerate")
endif()
