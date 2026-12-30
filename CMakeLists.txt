cmake_minimum_required(VERSION 3.20)
project(monsterhouse C CXX)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The toolkit is a submodule at a fixed commit; this game's changes to it are a patch, put on
# at the first configure.
set(TOOLKIT ${CMAKE_SOURCE_DIR}/gcn-recomp)
set(TOOLKIT_PATCH ${CMAKE_SOURCE_DIR}/patches/gcn-recomp.patch)
if(NOT EXISTS ${TOOLKIT}/CMakeLists.txt)
  message(FATAL_ERROR "gcn-recomp is missing. Get it with: git submodule update --init")
endif()
find_package(Git REQUIRED)
execute_process(COMMAND ${GIT_EXECUTABLE} apply --check --reverse --ignore-whitespace ${TOOLKIT_PATCH}
                WORKING_DIRECTORY ${TOOLKIT} RESULT_VARIABLE _unpatched OUTPUT_QUIET ERROR_QUIET)
if(_unpatched)
  message(STATUS "Patching gcn-recomp")
  execute_process(COMMAND ${GIT_EXECUTABLE} apply --ignore-whitespace --whitespace=nowarn ${TOOLKIT_PATCH}
                  WORKING_DIRECTORY ${TOOLKIT} RESULT_VARIABLE _failed)
  if(_failed)
    message(FATAL_ERROR "The patch does not fit gcn-recomp as it is. To start it over:\n"
      "  git -C gcn-recomp reset --hard\n  git -C gcn-recomp clean -fd\n  git submodule update --init --force")
  endif()
endif()

add_subdirectory(gcn-recomp)
gcn_add_game(
  NAME monsterhouse
  TITLE "Monster House"
  LABEL "Monster House Recomp"
  DISC_ID GK5E78
  DOL_SHA1 e797db48d2e76550029a855d2bf4e5ae70c61b52
  SYMBOLS ${CMAKE_SOURCE_DIR}/analysis/symbols.txt
  TABLES ${CMAKE_SOURCE_DIR}/recomp
  FPS 60
  SOURCES ${CMAKE_SOURCE_DIR}/src/monsterhouse.cpp ${CMAKE_SOURCE_DIR}/src/prompts.cpp ${CMAKE_SOURCE_DIR}/src/texts.cpp ${CMAKE_SOURCE_DIR}/src/controllers.cpp)
