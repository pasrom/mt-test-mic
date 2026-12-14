# SPDX-License-Identifier: Apache-2.0
#
# Writes the firmware's identity into a header, for the status line:
#   cmake -DSRC=<app dir> -DOUT=<header> [-DGIT=<git>] -P fw_id.cmake
# FW_ID is the first 12 hex digits of the commit SRC was built from, with
# "-dirty" when a tracked file of the repository differs from it, or
# "unknown" when SRC is not tracked in the git repository it sits in (an
# archive, or an untracked copy inside some other repository), there is no
# commit, or git fails. The header is only
# rewritten when FW_ID changes, so that an unchanged build compiles nothing.

set(id unknown)
# Keeps a GIT given on the command line.
find_program(GIT git)

function(git_out out)
  # Without optional locks, so that "status" does not rewrite the index.
  execute_process(COMMAND ${GIT} --no-optional-locks ${ARGN} WORKING_DIRECTORY ${SRC}
    OUTPUT_VARIABLE text OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET
    RESULT_VARIABLE rc)
  if(rc EQUAL 0)
    set(${out} "${text}" PARENT_SCOPE)
  else()
    unset(${out} PARENT_SCOPE)
  endif()
endfunction()

if(GIT)
  # The app's own CMakeLists.txt must be tracked, or the commit is not ours.
  git_out(tracked ls-files --error-unmatch CMakeLists.txt)
  git_out(sha rev-parse --verify HEAD)
  git_out(changes status --porcelain --untracked-files=no)
  if(DEFINED tracked AND DEFINED sha AND DEFINED changes)
    string(SUBSTRING "${sha}" 0 12 id)
    if(NOT "${changes}" STREQUAL "")
      string(APPEND id -dirty)
    endif()
  endif()
endif()

file(CONFIGURE OUTPUT "${OUT}" CONTENT "#define FW_ID \"${id}\"\n" @ONLY)
