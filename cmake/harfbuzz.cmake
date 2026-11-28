if(LITO_CMAKE_DEPENDENCY_MODE STREQUAL "source")
  add_subdirectory("${LITO_CMAKE_DEPENDENCY_SOURCE_DIR}" harfbuzz EXCLUDE_FROM_ALL)
  add_library(harfbuzz::harfbuzz ALIAS harfbuzz)
else()
  # The upstream CMake export references Threads::Threads without loading it.
  find_package(Threads REQUIRED)
  find_package(harfbuzz CONFIG REQUIRED)
endif()
