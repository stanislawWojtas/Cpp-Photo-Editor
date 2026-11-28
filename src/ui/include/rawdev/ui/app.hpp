#pragma once

// Entry point of the RawDev window (GLFW + OpenGL 3.3 + Dear ImGui).

namespace rawdev::ui {

/// Opens the window and runs until it is closed. Returns the process exit code.
int run_gui();

}  // namespace rawdev::ui
