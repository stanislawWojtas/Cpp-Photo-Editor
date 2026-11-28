add_subdirectory(core)
add_subdirectory(engine)
add_subdirectory(io)
add_subdirectory(pipeline)
add_subdirectory(cli)
add_subdirectory(ui)

add_executable(rawdev main.cpp)
target_link_libraries(rawdev PRIVATE rawdev::core rawdev::engine rawdev::io rawdev::pipeline rawdev::cli rawdev::gui rawdev::options)
