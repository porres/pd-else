# Try to find the Csound library.
# Once done this will define:
#  CSOUND_FOUND - System has the Csound library
#  CSOUND_INCLUDE_DIRS - The Csound include directories.
#  CSOUND_LIBRARIES - The libraries needed to use the Csound library.

if(APPLE)
  find_path(CSOUND_INCLUDE_DIR csound.h
    HINTS
      /Applications/Csound/CsoundLib64.framework/Headers
      /Library/Frameworks/CsoundLib64.framework/Headers
      "$ENV{HOME}/Library/Frameworks/CsoundLib64.framework/Headers")
  find_library(CSOUND_LIBRARY NAMES CsoundLib64
    HINTS
      /Applications/Csound
      /Applications/Csound/CsoundLib64.framework
      /Library/Frameworks/CsoundLib64.framework
      "$ENV{HOME}/Library/Frameworks/CsoundLib64.framework")
else()
  find_path(CSOUND_INCLUDE_DIR csound.h PATH_SUFFIXES csound)
  find_library(CSOUND_LIBRARY NAMES csound64 csound)
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(CSOUND
                                  REQUIRED_VARS CSOUND_LIBRARY CSOUND_INCLUDE_DIR)
mark_as_advanced(CSOUND_INCLUDE_DIR CSOUND_LIBRARY)

set(CSOUND_INCLUDE_DIRS ${CSOUND_INCLUDE_DIR})
set(CSOUND_LIBRARIES ${CSOUND_LIBRARY})
