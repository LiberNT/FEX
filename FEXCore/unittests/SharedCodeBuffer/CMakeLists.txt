# Builds the real SharedCodeBufferManager.cpp against stand-ins for the memory calls,
# so that the test decides what happens while a commit is in progress.
add_executable(SharedCodeBuffer SharedCodeBuffer.cpp)
target_include_directories(SharedCodeBuffer BEFORE PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/shim"
  "${PROJECT_SOURCE_DIR}/Source"
  "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(SharedCodeBuffer PRIVATE fmt::fmt)
add_test(NAME SharedCodeBuffer.APITest COMMAND SharedCodeBuffer)
