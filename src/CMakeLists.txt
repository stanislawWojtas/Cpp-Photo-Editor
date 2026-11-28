add_subdirectory(core)
add_subdirectory(engine)

add_executable(rawdev main.cpp)
target_link_libraries(rawdev PRIVATE rawdev::core rawdev::engine rawdev::options)
