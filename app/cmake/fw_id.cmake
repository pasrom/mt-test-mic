# SPDX-License-Identifier: Apache-2.0
#
# Writes the firmware's identity into a header, for the status line:
#   cmake -DSRC=<app dir> -DOUT=<header> [-DGIT=<git>] -P fw_id.cmake
# FW_ID is the first 12 hex digits of the commit SRC was built from, with
# "-dirty" when a tracked file of the repository differs from it, or
# "unknown" when SRC is not tracked in the git repository it sits in (an
# archive, or an untracked copy inside some other repository), there is no
# commit, or git fails.
# FW_VER is the version of a tag v<semver> on that commit, without the "v"
# (0.1.0, or 0.2.0-rc.1), for a build without changes; a release tag wins
# over a pre-release, a higher version over a lower one. Any other build has
# "dev", never a bare version.
# The header is only rewritten when it changes, so that an unchanged build
# compiles nothing.

set(id unknown)
set(ver dev)
set(semver "^v(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)(-[0-9A-Za-z.-]+)?$")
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
    else()
      git_out(tags tag --points-at HEAD --list "v*" --sort=-v:refname)
      string(REPLACE "\n" ";" tags "${tags}")
      foreach(tag IN LISTS tags)
        if(tag MATCHES "${semver}")
          string(SUBSTRING "${tag}" 1 -1 v)
          if(NOT DEFINED CMAKE_MATCH_4 OR "${CMAKE_MATCH_4}" STREQUAL "")
            set(ver "${v}")
            break()
          elseif(NOT DEFINED pre)
            set(pre "${v}")
          endif()
        endif()
      endforeach()
      if("${ver}" STREQUAL "dev" AND DEFINED pre)
        set(ver "${pre}")
      endif()
    endif()
  endif()
endif()

file(CONFIGURE OUTPUT "${OUT}"
  CONTENT "#define FW_ID \"${id}\"\n#define FW_VER \"${ver}\"\n" @ONLY)
