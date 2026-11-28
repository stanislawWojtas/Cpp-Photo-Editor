# GUI logic without ImGui/OpenGL (unit tested): slider mapping, preview
# downscaling, histogram.
add_library(rawdev_ui STATIC)
add_library(rawdev::ui ALIAS rawdev_ui)
target_sources(
  rawdev_ui
  PUBLIC FILE_SET CXX_MODULES FILES ui.cppm
  PRIVATE ui.cpp)
target_compile_features(rawdev_ui PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_ui
  PUBLIC rawdev::core rawdev::io rawdev::pipeline
  PRIVATE rawdev::options)

# The window: GLFW + OpenGL 3.3 + Dear ImGui.
find_package(glfw3 CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(OpenGL REQUIRED)

add_library(rawdev_gui STATIC)
add_library(rawdev::gui ALIAS rawdev_gui)
target_sources(
  rawdev_gui
  PUBLIC FILE_SET HEADERS BASE_DIRS include FILES include/rawdev/ui/app.hpp
  PRIVATE app.cpp)
target_compile_features(rawdev_gui PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_gui
  PRIVATE rawdev::ui rawdev::engine rawdev::settings imgui::imgui glfw OpenGL::GL rawdev::options)

# macOS marks the OpenGL API as deprecated (warnings become errors with
# RAWDEV_WARNINGS_AS_ERRORS); it still works, see docs/OGRANICZENIA.md #17.
if(APPLE)
  target_compile_definitions(rawdev_gui PRIVATE GL_SILENCE_DEPRECATION)
endif()
