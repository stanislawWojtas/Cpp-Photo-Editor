#pragma once

// Entry point of the RawDev window (GLFW + OpenGL 3.3 + Dear ImGui).

#include <string>

namespace rawdev::ui {

/// Opens the window and runs until it is closed. A non-empty initial_file
/// (UTF-8 path) is opened right away. Returns the process exit code.
int run_gui(const std::string& initial_file = {});

}  // namespace rawdev::ui
