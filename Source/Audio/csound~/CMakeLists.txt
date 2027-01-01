list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Modules")
find_package(CSOUND QUIET)

if(NOT CSOUND_FOUND)
    message(STATUS "Csound not found - skipping csound~")
    return()
endif()

pd_add_external(csound~ csound~.c TARGET csound_tilde)
target_include_directories(csound_tilde PRIVATE ${CSOUND_INCLUDE_DIRS})
target_link_libraries(csound_tilde PRIVATE else_shared)

if(APPLE)
    target_link_options(csound_tilde PRIVATE
        "-Wl,-flat_namespace"
        "-Wl,-undefined,dynamic_lookup")
elseif(WIN32)
    target_link_options(csound_tilde PRIVATE -Wl,--allow-multiple-definition)
else()
    target_link_libraries(csound_tilde PRIVATE pthread m ${CMAKE_DL_LIBS})
endif()
