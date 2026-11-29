#pragma once

// The system "open file" window (portable-file-dialogs). Only file_dialog.cpp
// includes the library: on Windows it brings in <windows.h> and its macros.

#include <filesystem>
#include <optional>

namespace rawdev::ui {

/// Shows the system window for choosing a RAW photo, starting in start_dir
/// (empty: the system default). Blocks until it is closed. nullopt when it
/// was cancelled or returned no existing file (on Linux it needs zenity,
/// kdialog, matedialog or qarma).
[[nodiscard]] std::optional<std::filesystem::path> choose_raw_file(const std::filesystem::path& start_dir);

}  // namespace rawdev::ui
