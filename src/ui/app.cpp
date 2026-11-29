// The RawDev window: GLFW + OpenGL 3.3 + Dear ImGui.
//
// Threads: the GUI thread draws and owns all state. The preview is rendered
// by a DevelopSession on a CancellableTask; a new slider value stops the
// running render (checked between tiles) and starts a new one. The session
// is only touched by the render task while it runs and by the GUI thread
// after that task has been joined, never by both at once (DevelopSession is
// not thread-safe). Full-resolution export runs on its own task.

#include "rawdev/ui/app.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "rawdev/engine/cancellable_task.hpp"
#include "rawdev/engine/clock.hpp"
#include "rawdev/engine/thread_pool.hpp"

#include "file_dialog.hpp"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

// engine.hpp imports the pipeline modules: it comes after every other
// #include (GCC 14 cannot merge headers included after an import).
#include "rawdev/engine/engine.hpp"
#include "rawdev/settings/settings_file.hpp"

import rawdev.core;
import rawdev.io;
import rawdev.pipeline;
import rawdev.ui;

namespace rawdev::ui {

namespace {

constexpr std::size_t preview_max_side = 1600;
constexpr float panel_width_unscaled = 380.0F;

/// Left panel width in pixels; follows the display scale (125 %, 150 %...)
/// like the fonts, so the slider labels are not cut off.
[[nodiscard]] float panel_width() {
  return panel_width_unscaled * ImGui::GetStyle().FontScaleDpi;
}

// ---------------------------------------------------------------------------
// Preview rendering on a background task
// ---------------------------------------------------------------------------

struct PreviewResult {
  std::shared_ptr<const pipeline::RgbImage> image;
  Histogram histogram{};
  double milliseconds = 0.0;
  std::string error;
};

class PreviewRenderer {
 public:
  void open(io::RawImage preview) {
    stop();
    session_ = std::make_unique<engine::DevelopSession>(std::move(preview));
  }

  /// Drops the session and its cached stages (memory of a full photo).
  void close() {
    stop();
    session_.reset();
    const std::scoped_lock lock{mutex_};
    latest_.reset();
  }

  [[nodiscard]] bool is_open() const noexcept { return session_ != nullptr; }

  /// Cancels the running render (if any) and starts one with `settings`.
  void request(const pipeline::DevelopSettings& settings) {
    if (session_ == nullptr) {
      return;
    }
    stop();
    task_ = std::make_unique<engine::CancellableTask>([this, settings](std::stop_token token) {
      // Only this task touches the session while it runs.
      session_->set_settings(settings);
      const std::int64_t start = engine::steady_now_ns();
      auto rendered = session_->render(token);
      PreviewResult result;
      result.milliseconds = static_cast<double>(engine::steady_now_ns() - start) / 1.0e6;
      if (rendered) {
        result.image = *rendered;
        result.histogram = histogram(**rendered);
      } else if (rendered.error().code == engine::RenderErrorCode::Cancelled) {
        return;  // a newer request replaces this one
      } else {
        result.error = rendered.error().message;
      }
      const std::scoped_lock lock{mutex_};
      latest_ = std::move(result);
    });
  }

  /// The newest finished render, once.
  [[nodiscard]] std::optional<PreviewResult> take() {
    const std::scoped_lock lock{mutex_};
    return std::exchange(latest_, std::nullopt);
  }

  [[nodiscard]] bool busy() const { return task_ != nullptr && !task_->finished(); }

  void stop() {
    if (task_ != nullptr) {
      task_->request_stop();
      task_.reset();  // joins
    }
  }

  ~PreviewRenderer() { stop(); }

 private:
  std::unique_ptr<engine::DevelopSession> session_;
  std::unique_ptr<engine::CancellableTask> task_;
  std::mutex mutex_;
  std::optional<PreviewResult> latest_;
};

// ---------------------------------------------------------------------------
// Application state
// ---------------------------------------------------------------------------

struct ExportStatus {
  std::mutex mutex;
  std::string message;
};

struct App {
  std::array<char, 1024> path{};
  std::array<char, 1024> preset_path{};  // a preset file anywhere (also for the command line)
  std::filesystem::path preset_dir = settings::default_preset_dir();
  std::vector<std::string> presets;  // names in preset_dir
  std::string selected_preset;
  std::array<char, 256> preset_name{};  // name for "Save" (UTF-8)
  std::filesystem::path raw_path;       // the open photo (its sidecar is raw_path + .rawdev.json)
  SliderState committed;                // last state recorded in the history and the sidecar
  History history;
  std::string settings_message;
  std::array<char, 1024> export_path{};
  std::string load_error;
  std::string camera;
  std::shared_ptr<const io::RawImage> raw;                 // full resolution, shared with export
  double preview_scale = 1.0;                              // preview width / full width (filter radii)
  std::shared_ptr<const pipeline::RgbImage> last_preview;  // for Auto exposure
  SliderState sliders;
  SliderState rendered_sliders;
  bool render_pending = false;
  PreviewRenderer preview;
  GLuint texture = 0;
  int texture_width = 0;
  int texture_height = 0;
  // Full-resolution render for zooming past the preview's own pixels. The
  // session is opened at the first such zoom (it holds a full photo).
  PreviewRenderer detail;
  bool preview_magnified = false;  // last frame showed a preview pixel larger than a screen pixel
  bool detail_requested = false;
  SliderState detail_sliders;  // settings of the last detail request
  std::shared_ptr<const pipeline::RgbImage> last_detail;
  SliderState last_detail_sliders;  // settings last_detail was rendered with
  GLuint detail_texture = 0;
  int detail_width = 0;
  int detail_height = 0;
  double detail_ms = 0.0;
  Histogram histogram{};
  double render_ms = 0.0;
  std::string render_error;
  std::unique_ptr<engine::CancellableTask> export_task;
  std::shared_ptr<ExportStatus> export_status = std::make_shared<ExportStatus>();
  bool show_help = false;      // opened from the Help menu
  bool show_original = false;  // preview with the default settings (before/after)
  bool show_clipping = false;  // clipped highlights red, clipped shadows blue
  // Crop tool: while it is open the preview shows the uncropped image.
  bool cropping = false;
  pipeline::CropRect crop_before_tool{};  // restored by Esc
  CropHandle crop_drag = CropHandle::None;
  pipeline::CropRect crop_drag_start{};
  std::array<double, 2> crop_drag_mouse{};  // fractions of the image
  std::size_t crop_aspect = 0;              // index into crop_aspects
  // Zoom and pan of the preview; zoom_100 is the zoom of "100 %" (one photo
  // pixel per screen pixel), worked out from the last drawn frame.
  PreviewView view{};
  double zoom_100 = 1.0;
};

/// UTF-8 text of a path. path::string() converts to the ANSI code page on
/// Windows and throws for characters outside it (e.g. Polish letters).
[[nodiscard]] std::string utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return {text.begin(), text.end()};
}

void copy_to(std::array<char, 1024>& target, const std::string& text) {
  std::snprintf(target.data(), target.size(), "%s", text.c_str());
}

void open_file(App& app) {
  const std::filesystem::path path{std::u8string{reinterpret_cast<const char8_t*>(app.path.data())}};
  auto loaded = io::load_raw(path);
  if (!loaded) {
    app.load_error = loaded.error().message;
    return;
  }
  app.load_error.clear();
  app.render_error.clear();
  app.raw_path = path;
  app.history.clear();
  app.cropping = false;
  app.view = {};
  app.detail.close();  // the full-resolution session belongs to the old photo
  app.detail_requested = false;
  app.last_detail.reset();
  // Settings saved next to the photo come back when it is opened again.
  app.sliders = SliderState{};
  app.settings_message.clear();
  if (const auto sidecar = settings::sidecar_path(path); std::filesystem::exists(sidecar)) {
    if (auto saved = settings::load(sidecar)) {
      app.sliders = from_settings(*saved);
      app.settings_message = "Settings restored from " + utf8(sidecar.filename());
    } else {
      app.settings_message = "Ignored settings file: " + saved.error().message;
    }
  }
  app.committed = app.sliders;
  app.camera = loaded->metadata.camera.normalized_make + " " + loaded->metadata.camera.normalized_model + ", " +
               std::to_string(loaded->metadata.size.width) + " x " + std::to_string(loaded->metadata.size.height);
  auto preview = make_preview(*loaded, preview_max_side);
  const auto& preview_pixels = std::get<io::LinearRgbData>(preview.data).pixels;
  app.preview_scale = loaded->metadata.size.width == 0 ? 1.0
                                                       : static_cast<double>(preview_pixels.width()) /
                                                             static_cast<double>(loaded->metadata.size.width);
  app.preview.open(std::move(preview));
  app.raw = std::make_shared<const io::RawImage>(std::move(*loaded));
  auto output = path;
  output.replace_extension(".jpg");
  copy_to(app.export_path, utf8(output));
  app.render_pending = true;
}

/// Opens a photo chosen in the system window, which starts in the folder of
/// the open photo. Cancelling changes nothing.
void browse_for_raw(App& app) {
  const std::filesystem::path start = app.raw_path.empty() ? std::filesystem::path{} : app.raw_path.parent_path();
  if (const auto chosen = choose_raw_file(start)) {
    copy_to(app.path, utf8(*chosen));
    open_file(app);
  }
}

/// Writes the committed sliders next to the photo.
void save_sidecar(App& app) {
  if (app.raw == nullptr) {
    return;
  }
  if (const auto saved = settings::save(settings::sidecar_path(app.raw_path), to_settings(app.committed)); !saved) {
    app.settings_message = saved.error().message;
  }
}

/// Records slider changes once no slider is being dragged: one history step
/// per release, and the sidecar is updated.
void commit_sliders(App& app) {
  if (ImGui::IsAnyItemActive() || app.sliders == app.committed) {
    return;
  }
  app.history.record(app.committed, app.sliders);
  app.committed = app.sliders;
  save_sidecar(app);
}

void undo(App& app) {
  if (app.history.undo(app.sliders)) {
    app.committed = app.sliders;
    save_sidecar(app);
  }
}

void redo(App& app) {
  if (app.history.redo(app.sliders)) {
    app.committed = app.sliders;
    save_sidecar(app);
  }
}

/// The settings go to the system clipboard as the preset JSON, so they can be
/// pasted on another photo, in another RawDev window or sent as text.
void copy_settings(App& app) {
  ImGui::SetClipboardText(settings::to_json(to_settings(app.sliders)).c_str());
  app.settings_message = "Settings copied";
}

/// Sets the sliders from settings JSON in the clipboard (one undo step).
void paste_settings(App& app) {
  const char* text = ImGui::GetClipboardText();
  if (text == nullptr || *text == '\0') {
    app.settings_message = "The clipboard is empty";
    return;
  }
  if (auto pasted = settings::from_json(text)) {
    app.sliders = with_look(app.sliders, from_settings(*pasted));
    app.settings_message = "Settings pasted";
  } else {
    app.settings_message = "No RawDev settings in the clipboard: " + pasted.error().message;
  }
}

/// Uploads an image into texture `id` (created if 0). False, and nothing
/// uploaded, when the GPU cannot hold a texture that large.
bool upload_rgb(GLuint& id, int& width, int& height, const pipeline::RgbImage& image, bool show_clipping) {
  GLint max_side = 0;
  glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_side);
  if (std::cmp_greater(image.width(), max_side) || std::cmp_greater(image.height(), max_side)) {
    return false;
  }
  const std::vector<std::uint8_t> rgba = to_rgba8(image, show_clipping);
  if (id == 0) {
    glGenTextures(1, &id);
  }
  glBindTexture(GL_TEXTURE_2D, id);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, static_cast<GLsizei>(image.width()), static_cast<GLsizei>(image.height()), 0,
               GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  width = static_cast<int>(image.width());
  height = static_cast<int>(image.height());
  return true;
}

void upload_texture(App& app, const pipeline::RgbImage& image) {
  upload_rgb(app.texture, app.texture_width, app.texture_height, image, app.show_clipping);
}

/// The full-resolution image, unless the GPU cannot take it (then the
/// preview stays on screen).
void upload_detail(App& app) {
  if (app.last_detail != nullptr &&
      !upload_rgb(app.detail_texture, app.detail_width, app.detail_height, *app.last_detail, app.show_clipping)) {
    app.last_detail.reset();
  }
}

/// Turns the clipping warning on or off; the last images are uploaded again,
/// no new render is needed.
void set_show_clipping(App& app, bool show) {
  app.show_clipping = show;
  if (app.last_preview != nullptr) {
    upload_texture(app, *app.last_preview);
  }
  upload_detail(app);
}

void start_export(App& app) {
  if (app.raw == nullptr || (app.export_task != nullptr && !app.export_task->finished())) {
    return;
  }
  const std::filesystem::path output{std::u8string{reinterpret_cast<const char8_t*>(app.export_path.data())}};
  const auto format = io::format_from_extension(output);
  if (!format) {
    const std::scoped_lock lock{app.export_status->mutex};
    app.export_status->message = "Unknown format: use .jpg, .png or .tif";
    return;
  }
  {
    const std::scoped_lock lock{app.export_status->mutex};
    app.export_status->message = "Exporting...";
  }
  app.export_task = std::make_unique<engine::CancellableTask>([raw = app.raw, settings = to_settings(app.sliders),
                                                               status = app.export_status, output,
                                                               format = *format](std::stop_token token) {
    engine::ThreadPool pool;
    const auto image = engine::develop_tiled(*raw, settings, pool, {}, token);
    std::string message;
    if (!image) {
      message = "Export failed: " + image.error().message;
    } else if (const auto written = io::export_image(*image, output, {.format = format}); !written) {
      message = "Export failed: " + written.error().message;
    } else {
      message = "Saved " + utf8(output);
    }
    const std::scoped_lock lock{status->mutex};
    status->message = std::move(message);
  });
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void draw_help(App& app) {
  if (!app.show_help) {
    return;
  }
  ImGui::SetNextWindowSize(ImVec2(520, 0), ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Help", &app.show_help)) {
    ImGui::TextWrapped(
        "RawDev develops RAW photos (CR2, CR3, NEF, ARW, RW2, ORF, RAF incl. Fujifilm X-Trans, DNG incl. Apple "
        "ProRAW).");
    ImGui::Separator();
    ImGui::TextWrapped(
        "Open: Browse..., File > Open or Ctrl+O shows the system file window; you can also type the path "
        "of a RAW file and press Open, or drop the file on the window.");
    ImGui::BulletText("Exposure: brightness in stops (EV); +1 doubles the light.");
    ImGui::BulletText("White balance: 'As shot' uses the camera setting; otherwise Temperature (K) sets");
    ImGui::TextWrapped("    the light colour (lower = warmer light corrected, image gets bluer) and Tint");
    ImGui::TextWrapped("    shifts green (-) or magenta (+).");
    ImGui::BulletText("Contrast: steeper or flatter tones around mid grey.");
    ImGui::BulletText("Highlight recovery: rebuilds blown sky from the channels that are not clipped.");
    ImGui::BulletText("Shadows / Highlights: lift or lower dark and bright tones (tone curve).");
    ImGui::BulletText("Saturation: colour strength; Auto: exposure from the histogram.");
    ImGui::BulletText("Noise reduction (bilateral filter) and Sharpen (unsharp mask); the preview uses");
    ImGui::TextWrapped("    smaller filter windows, the export the full ones.");
    ImGui::BulletText("Export: full resolution; .jpg (8 bit), .png or .tif (16 bit), sRGB.");
    ImGui::Separator();
    ImGui::TextWrapped(
        "Sliders: type an exact value in the field next to a slider; double-click its name to reset it. "
        "Sliders and checkboxes that differ from the default have orange names.");
    ImGui::TextWrapped(
        "Show original (\\ key) shows the photo without your edits. Show clipping (J key) marks highlights "
        "without detail red and pure black shadows blue.");
    ImGui::TextWrapped(
        "Presets: choose one from the list to apply it (Ctrl+Z undoes it), type a name and press Save to "
        "store the current sliders, Delete removes the chosen one. Edit > Copy/Paste settings "
        "(Ctrl+Shift+C / Ctrl+Shift+V) moves the settings to another photo through the clipboard.");
    ImGui::TextWrapped(
        "Crop & rotate: Rotate left/right turns by 90 degrees, Straighten by up to 45. Crop... shows the whole "
        "photo with a frame: drag its corners, edges or inside; Ratio keeps a shape; Enter applies, Esc cancels. "
        "The crop and rotation stay with the photo, not in presets or pasted settings.");
    ImGui::TextWrapped(
        "Zoom: mouse wheel at the pointer (up to 400 %%), drag to move, double-click or Ctrl+0 / Ctrl+1 for Fit / "
        "100 %%. Past the preview's size the photo is rendered at full resolution.");
    ImGui::Separator();
    ImGui::TextWrapped(
        "The preview is a reduced copy rendered on all CPU cores; the time of the last render "
        "and the RGB histogram are shown on the left.");
    ImGui::TextWrapped("Sample RAW files (CC0): https://raw.pixls.us");
    ImGui::TextWrapped(
        "Settings are saved next to the photo (photo.ext.rawdev.json) and restored when it is "
        "opened again. Edit > Undo/Redo or Ctrl+Z / Ctrl+Y step through slider changes. A preset is the "
        "same JSON saved to any file; load it for another photo or pass it to the command line.");
    ImGui::TextWrapped("Command line: rawdev --preset look.json --out ./jpg ./photos/*.dng (see rawdev --help)");
  }
  ImGui::End();
}

void draw_histogram(const App& app) {
  const float scale = ImGui::GetStyle().FontScaleDpi;
  const ImVec2 size{panel_width() - (20.0F * scale), 90.0F * scale};
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(20, 20, 20, 255));
  const std::array<ImU32, 3> colors{IM_COL32(255, 60, 60, 140), IM_COL32(60, 255, 60, 140),
                                    IM_COL32(80, 120, 255, 140)};
  const float bin_width = size.x / 256.0F;
  for (std::size_t c = 0; c < 3; ++c) {
    for (std::size_t i = 0; i < 256; ++i) {
      const float x = origin.x + (static_cast<float>(i) * bin_width);
      const float height = app.histogram[c][i] * size.y;
      draw->AddRectFilled(ImVec2(x, origin.y + size.y - height), ImVec2(x + bin_width, origin.y + size.y), colors[c]);
    }
  }
  ImGui::Dummy(size);
}

/// Label colour of a setting that differs from its default.
constexpr ImU32 changed_color = IM_COL32(255, 196, 80, 255);

// ---------------------------------------------------------------------------
// Crop tool
// ---------------------------------------------------------------------------

struct CropAspect {
  const char* name;
  double ratio;  // width / height in pixels; 0 = free, -1 = the uncropped image
};

constexpr std::array<CropAspect, 9> crop_aspects{{{.name = "Free", .ratio = 0.0},
                                                  {.name = "Original", .ratio = -1.0},
                                                  {.name = "1:1", .ratio = 1.0},
                                                  {.name = "4:3", .ratio = 4.0 / 3.0},
                                                  {.name = "3:4", .ratio = 3.0 / 4.0},
                                                  {.name = "3:2", .ratio = 3.0 / 2.0},
                                                  {.name = "2:3", .ratio = 2.0 / 3.0},
                                                  {.name = "16:9", .ratio = 16.0 / 9.0},
                                                  {.name = "9:16", .ratio = 9.0 / 16.0}}};

/// Width / height of the shown image (the uncropped one while cropping).
[[nodiscard]] double image_aspect(const App& app) {
  return app.texture_height == 0 ? 1.0
                                 : static_cast<double>(app.texture_width) / static_cast<double>(app.texture_height);
}

/// The chosen crop ratio in pixels, 0 for free.
[[nodiscard]] double crop_ratio(const App& app) {
  const double ratio = crop_aspects[app.crop_aspect].ratio;
  return ratio < 0.0 ? image_aspect(app) : ratio;
}

void open_crop_tool(App& app) {
  app.cropping = true;
  app.crop_before_tool = app.sliders.crop;
}

/// Closes the tool; cancel puts back the crop it was opened with.
void close_crop_tool(App& app, bool cancel) {
  if (cancel) {
    app.sliders.crop = app.crop_before_tool;
  }
  app.cropping = false;
  app.crop_drag = CropHandle::None;
}

[[nodiscard]] ImGuiMouseCursor cursor_for(CropHandle handle) {
  switch (handle) {
    case CropHandle::Move:
      return ImGuiMouseCursor_ResizeAll;
    case CropHandle::Left:
    case CropHandle::Right:
      return ImGuiMouseCursor_ResizeEW;
    case CropHandle::Top:
    case CropHandle::Bottom:
      return ImGuiMouseCursor_ResizeNS;
    case CropHandle::TopLeft:
    case CropHandle::BottomRight:
      return ImGuiMouseCursor_ResizeNWSE;
    case CropHandle::TopRight:
    case CropHandle::BottomLeft:
      return ImGuiMouseCursor_ResizeNESW;
    case CropHandle::None:
      break;
  }
  return ImGuiMouseCursor_Arrow;
}

/// Mouse handling and drawing of the crop over the image at p0 (size on
/// screen). Must follow the canvas item, whose clicks it uses.
void draw_crop_tool(App& app, ImVec2 p0, ImVec2 size) {
  pipeline::CropRect& crop = app.sliders.crop;
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const double mx = (mouse.x - p0.x) / size.x;
  const double my = (mouse.y - p0.y) / size.y;
  const float grab = ImGui::GetFontSize() * 0.6F;  // handle reach in pixels
  const double tolerance_x = grab / size.x;
  const double tolerance_y = grab / size.y;

  if (ImGui::IsItemActivated()) {
    app.crop_drag = crop_handle_at(crop, mx, my, tolerance_x, tolerance_y);
    app.crop_drag_start = crop;
    app.crop_drag_mouse = {mx, my};
  }
  if (ImGui::IsItemActive() && app.crop_drag != CropHandle::None) {
    crop = drag_crop(app.crop_drag_start, app.crop_drag, mx - app.crop_drag_mouse[0], my - app.crop_drag_mouse[1],
                     crop_ratio(app), image_aspect(app));
  } else {
    app.crop_drag = CropHandle::None;
  }
  const CropHandle under_mouse = app.crop_drag != CropHandle::None ? app.crop_drag
                                 : ImGui::IsItemHovered() ? crop_handle_at(crop, mx, my, tolerance_x, tolerance_y)
                                                          : CropHandle::None;
  if (under_mouse != CropHandle::None) {
    ImGui::SetMouseCursor(cursor_for(under_mouse));
  }

  // Outside the crop darker, the crop framed with thirds and handles.
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const ImVec2 p1{p0.x + size.x, p0.y + size.y};
  const ImVec2 c0{p0.x + static_cast<float>(crop.left) * size.x, p0.y + static_cast<float>(crop.top) * size.y};
  const ImVec2 c1{p0.x + static_cast<float>(crop.right) * size.x, p0.y + static_cast<float>(crop.bottom) * size.y};
  const ImU32 shade = IM_COL32(0, 0, 0, 150);
  draw->AddRectFilled(p0, ImVec2(p1.x, c0.y), shade);
  draw->AddRectFilled(ImVec2(p0.x, c1.y), p1, shade);
  draw->AddRectFilled(ImVec2(p0.x, c0.y), ImVec2(c0.x, c1.y), shade);
  draw->AddRectFilled(ImVec2(c1.x, c0.y), ImVec2(p1.x, c1.y), shade);
  const ImU32 line = IM_COL32(255, 255, 255, 110);
  for (int i = 1; i < 3; ++i) {
    const float t = static_cast<float>(i) / 3.0F;
    const float x = c0.x + ((c1.x - c0.x) * t);
    const float y = c0.y + ((c1.y - c0.y) * t);
    draw->AddLine(ImVec2(x, c0.y), ImVec2(x, c1.y), line);
    draw->AddLine(ImVec2(c0.x, y), ImVec2(c1.x, y), line);
  }
  draw->AddRect(c0, c1, IM_COL32(255, 255, 255, 230), 0.0F, 0, 1.5F);
  const float half = grab * 0.5F;
  for (const ImVec2 corner : {c0, ImVec2(c1.x, c0.y), ImVec2(c0.x, c1.y), c1}) {
    draw->AddRectFilled(ImVec2(corner.x - half, corner.y - half), ImVec2(corner.x + half, corner.y + half),
                        IM_COL32(255, 255, 255, 255));
  }
}

/// A slider with a text field next to it for typing an exact value, then the
/// label. Both edit the same value; a typed value is clamped to the range
/// once the field loses focus. Double-clicking the label restores the
/// default (the slider itself cannot do it: while the mouse button is down
/// it keeps setting the value under the cursor).
void slider_row(const char* label, SliderState& sliders, float SliderState::*member, float min, float max,
                const char* format) {
  float& value = sliders.*member;
  const float default_value = SliderState{}.*member;
  const ImGuiStyle& style = ImGui::GetStyle();
  const float input_width = ImGui::GetFontSize() * 4.0F;
  ImGui::PushID(label);
  ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - input_width - style.ItemInnerSpacing.x);
  // The field shows the number; the slider keeps the format only so that it
  // still rounds to it, its own text is hidden.
  ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 0));
  ImGui::SliderFloat("##slider", &value, min, max, format);
  ImGui::PopStyleColor();
  ImGui::SameLine(0.0F, style.ItemInnerSpacing.x);
  ImGui::SetNextItemWidth(input_width);
  ImGui::InputFloat("##value", &value, 0.0F, 0.0F, format);
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    value = std::clamp(value, min, max);
  }
  ImGui::SameLine(0.0F, style.ItemInnerSpacing.x);
  // A changed slider has a coloured label, so the edits are visible at a glance.
  const bool changed = value != default_value;
  if (changed) {
    ImGui::PushStyleColor(ImGuiCol_Text, changed_color);
  }
  ImGui::TextUnformatted(label);
  if (changed) {
    ImGui::PopStyleColor();
  }
  if (ImGui::IsItemHovered()) {
    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      value = default_value;
    }
    if (changed) {
      ImGui::SetTooltip("Changed: the default is %g. Double-click to reset.", static_cast<double>(default_value));
    } else {
      ImGui::SetTooltip("Default value (%g).", static_cast<double>(default_value));
    }
  }
  ImGui::PopID();
}

/// A develop checkbox; its label is orange when it differs from the default,
/// like the sliders, so "all labels white" really means the default look.
void checkbox_row(const char* label, SliderState& sliders, bool SliderState::*member) {
  bool& value = sliders.*member;
  const bool default_value = SliderState{}.*member;
  const bool changed = value != default_value;
  if (changed) {
    ImGui::PushStyleColor(ImGuiCol_Text, changed_color);
  }
  ImGui::Checkbox(label, &value);
  if (changed) {
    ImGui::PopStyleColor();
  }
  ImGui::SetItemTooltip("%s (the default is %s).", changed ? "Changed" : "Default value", default_value ? "on" : "off");
}

// ---------------------------------------------------------------------------
// Presets
// ---------------------------------------------------------------------------

void refresh_presets(App& app) {
  app.presets = settings::list_presets(app.preset_dir);
}

/// Sets the sliders from preset `name`; the change is one undo step.
void apply_preset(App& app, const std::string& name) {
  const auto file = settings::preset_file(app.preset_dir, name);
  if (!file) {
    app.settings_message = file.error().message;
    return;
  }
  if (auto loaded = settings::load(*file)) {
    app.sliders = with_look(app.sliders, from_settings(*loaded));
    app.settings_message = "Preset applied: " + name;
  } else {
    app.settings_message = loaded.error().message;
  }
}

void save_current_as_preset(App& app) {
  const std::string name{app.preset_name.data()};
  if (const auto saved = settings::save_preset(app.preset_dir, name, to_settings(app.sliders)); !saved) {
    app.settings_message = saved.error().message;
    return;
  }
  app.settings_message = "Preset saved: " + name;
  app.selected_preset = name;
  app.preset_name.fill('\0');
  refresh_presets(app);
}

/// Room for a button with this label to the right of a full-width item.
[[nodiscard]] float button_room(const char* label) {
  const ImGuiStyle& style = ImGui::GetStyle();
  return ImGui::CalcTextSize(label).x + (style.FramePadding.x * 2.0F) + style.ItemSpacing.x;
}

void draw_presets(App& app) {
  ImGui::SeparatorText("Presets");
  ImGui::BeginDisabled(app.raw == nullptr);
  if (app.preset_dir.empty()) {
    ImGui::TextDisabled("No folder for presets (HOME / APPDATA not set)");
  } else {
    // Choosing a preset applies it at once; Ctrl+Z goes back.
    ImGui::SetNextItemWidth(-button_room("Delete"));
    if (ImGui::BeginCombo("##presets", app.selected_preset.empty() ? "Choose a preset" : app.selected_preset.c_str())) {
      if (app.presets.empty()) {
        ImGui::TextDisabled("No presets yet: save one below");
      }
      for (const std::string& name : app.presets) {
        if (ImGui::Selectable(name.c_str(), name == app.selected_preset)) {
          app.selected_preset = name;
          apply_preset(app, name);
        }
      }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(app.selected_preset.empty());
    if (ImGui::Button("Delete")) {
      ImGui::OpenPopup("Delete preset?");
    }
    ImGui::EndDisabled();
    if (ImGui::BeginPopupModal("Delete preset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::Text("Delete the preset '%s'?", app.selected_preset.c_str());
      if (ImGui::Button("Delete")) {
        const auto removed = settings::remove_preset(app.preset_dir, app.selected_preset);
        app.settings_message = removed ? "Preset deleted: " + app.selected_preset : removed.error().message;
        app.selected_preset.clear();
        refresh_presets(app);
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }

    ImGui::SetNextItemWidth(-button_room("Save"));
    const bool enter = ImGui::InputTextWithHint("##preset_name", "New preset name", app.preset_name.data(),
                                                app.preset_name.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Save") || enter) {
      save_current_as_preset(app);
    }
    ImGui::SetItemTooltip("Saves the current sliders in %s (a preset of the same name is replaced)",
                          utf8(app.preset_dir).c_str());
  }

  // Any JSON file, e.g. a preset shared with someone or used on the command line.
  if (ImGui::TreeNode("Preset file")) {
    ImGui::SetNextItemWidth(-1.0F);
    ImGui::InputText("##preset", app.preset_path.data(), app.preset_path.size());
    if (ImGui::Button("Load from file")) {
      const std::filesystem::path preset{std::u8string{reinterpret_cast<const char8_t*>(app.preset_path.data())}};
      if (auto loaded = settings::load(preset)) {
        app.sliders = with_look(app.sliders, from_settings(*loaded));
        app.settings_message = "Preset loaded";
      } else {
        app.settings_message = loaded.error().message;
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("Save to file")) {
      const std::filesystem::path preset{std::u8string{reinterpret_cast<const char8_t*>(app.preset_path.data())}};
      const auto saved = settings::save(preset, to_settings(app.sliders));
      app.settings_message = saved ? "Preset saved" : saved.error().message;
    }
    ImGui::TreePop();
  }
  ImGui::EndDisabled();
  if (!app.settings_message.empty()) {
    ImGui::TextWrapped("%s", app.settings_message.c_str());
  }
}

void draw_controls(App& app) {
  ImGui::BeginChild("controls", ImVec2(panel_width(), 0), ImGuiChildFlags_Borders);
  // Sliders leave room for their labels and the Auto button.
  ImGui::PushItemWidth(-ImGui::GetFontSize() * 11.0F);

  ImGui::TextUnformatted("RAW file");
  ImGui::SetNextItemWidth(-(button_room("Open") + button_room("Browse...")));
  const bool enter = ImGui::InputText("##path", app.path.data(), app.path.size(), ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  if (ImGui::Button("Open") || enter) {
    open_file(app);
  }
  ImGui::SameLine();
  if (ImGui::Button("Browse...")) {
    browse_for_raw(app);
  }
  ImGui::SetItemTooltip("Choose a RAW photo in the system window (Ctrl+O)");
  if (!app.load_error.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 90, 90, 255));
    ImGui::TextWrapped("%s", app.load_error.c_str());
    ImGui::PopStyleColor();
  }
  if (!app.camera.empty()) {
    ImGui::TextWrapped("%s", app.camera.c_str());
  }

  ImGui::SeparatorText("Develop");
  ImGui::TextDisabled("Orange = changed. Double-click a name to reset.");
  // The sliders would change nothing visible while the original is shown.
  ImGui::BeginDisabled(app.show_original);
  auto& s = app.sliders;
  slider_row("Exposure (EV)", s, &SliderState::exposure_ev, exposure_min, exposure_max, "%.2f");
  ImGui::SameLine();
  ImGui::BeginDisabled(app.last_preview == nullptr);
  if (ImGui::SmallButton("Auto")) {
    s.exposure_ev = std::clamp(s.exposure_ev + static_cast<float>(pipeline::auto_exposure_delta(*app.last_preview)),
                               exposure_min, exposure_max);
  }
  ImGui::EndDisabled();
  checkbox_row("As shot white balance", s, &SliderState::camera_white_balance);
  ImGui::BeginDisabled(s.camera_white_balance);
  slider_row("Temperature (K)", s, &SliderState::temperature_k, temperature_min, temperature_max, "%.0f");
  slider_row("Tint", s, &SliderState::tint, -tint_limit, tint_limit, "%.0f");
  ImGui::EndDisabled();
  slider_row("Contrast", s, &SliderState::contrast, -contrast_limit, contrast_limit, "%.0f");
  checkbox_row("Highlight recovery", s, &SliderState::highlight_recovery);
  slider_row("Shadows", s, &SliderState::shadows, -tone_limit, tone_limit, "%.0f");
  slider_row("Highlights", s, &SliderState::highlights, -tone_limit, tone_limit, "%.0f");
  slider_row("Saturation", s, &SliderState::saturation, -tone_limit, tone_limit, "%.0f");

  ImGui::SeparatorText("Detail");
  slider_row("Noise reduction", s, &SliderState::denoise, 0.0F, 100.0F, "%.0f");
  slider_row("Sharpen", s, &SliderState::sharpen, 0.0F, 100.0F, "%.0f");
  slider_row("Sharpen radius (px)", s, &SliderState::sharpen_radius, sharpen_radius_min, sharpen_radius_max, "%.1f");
  if (ImGui::Button("Reset")) {
    s = with_look(s, SliderState{});
  }
  ImGui::SetItemTooltip("Resets Develop and Detail; the crop and rotation stay");

  ImGui::SeparatorText("Crop & rotate");
  // A 90-degree turn turns the crop with the photo, so it keeps the same part.
  if (ImGui::Button("Rotate left")) {
    s.quarter_turns = (s.quarter_turns + 3) % 4;
    s.crop = turn_crop(s.crop, -1);
  }
  ImGui::SameLine();
  if (ImGui::Button("Rotate right")) {
    s.quarter_turns = (s.quarter_turns + 1) % 4;
    s.crop = turn_crop(s.crop, 1);
  }
  slider_row("Straighten (deg)", s, &SliderState::straighten, -straighten_limit, straighten_limit, "%.1f");
  ImGui::BeginDisabled(app.raw == nullptr);
  if (!app.cropping && ImGui::Button("Crop...")) {
    open_crop_tool(app);
  } else if (app.cropping && ImGui::Button("Done (Enter)")) {
    close_crop_tool(app, false);
  }
  ImGui::SetItemTooltip("Drag the corners or edges of the frame on the photo; Esc cancels");
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0F);
  if (ImGui::BeginCombo("Ratio", crop_aspects[app.crop_aspect].name)) {
    for (std::size_t i = 0; i < crop_aspects.size(); ++i) {
      if (ImGui::Selectable(crop_aspects[i].name, i == app.crop_aspect)) {
        app.crop_aspect = i;
        // The new ratio fits inside the current crop (the uncropped image
        // is on screen only while cropping, so the ratio is measured there).
        if (app.cropping) {
          s.crop = fit_crop_aspect(s.crop, crop_ratio(app), image_aspect(app));
        }
      }
    }
    ImGui::EndCombo();
  }
  if (ImGui::Button("Reset crop & rotation")) {
    s.quarter_turns = 0;
    s.straighten = 0.0F;
    s.crop = {};
  }
  ImGui::EndDisabled();

  ImGui::SeparatorText("Preview");
  ImGui::Checkbox("Show original (\\)", &app.show_original);
  ImGui::SetItemTooltip("The photo with the default settings, without your edits");
  if (bool show = app.show_clipping; ImGui::Checkbox("Show clipping (J)", &show)) {
    set_show_clipping(app, show);
  }
  ImGui::SetItemTooltip("Red: highlights without detail. Blue: shadows that are pure black.");
  ImGui::Text("Zoom: %.0f %%", app.view.zoom / app.zoom_100 * 100.0);
  ImGui::SetItemTooltip(
      "Mouse wheel zooms at the pointer, dragging moves the photo, double-click switches "
      "between Fit and 100 %%");
  ImGui::SameLine();
  if (ImGui::SmallButton("Fit (Ctrl+0)")) {
    app.view = {};
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("100% (Ctrl+1)")) {
    app.view.zoom = app.zoom_100;  // around the current centre
  }
  ImGui::Text("Render: %.1f ms%s", app.render_ms, app.preview.busy() ? " (rendering...)" : "");
  if (app.preview_magnified) {
    ImGui::Text("Full resolution: %s", app.detail.busy() ? "rendering..." : "shown");
    ImGui::SetItemTooltip("Zoomed past the preview, the whole photo is rendered at full resolution (%.0f ms)",
                          app.detail_ms);
  }
  if (!app.render_error.empty()) {
    ImGui::TextWrapped("Error: %s", app.render_error.c_str());
  }
  draw_histogram(app);

  draw_presets(app);

  ImGui::SeparatorText("Export");
  ImGui::SetNextItemWidth(-1.0F);
  ImGui::InputText("##export", app.export_path.data(), app.export_path.size());
  ImGui::BeginDisabled(app.raw == nullptr || (app.export_task != nullptr && !app.export_task->finished()));
  if (ImGui::Button("Export full resolution")) {
    start_export(app);
  }
  ImGui::EndDisabled();
  {
    const std::scoped_lock lock{app.export_status->mutex};
    if (!app.export_status->message.empty()) {
      ImGui::TextWrapped("%s", app.export_status->message.c_str());
    }
  }
  ImGui::PopItemWidth();
  ImGui::EndChild();
}

void draw_preview(App& app) {
  ImGui::SameLine();
  ImGui::BeginChild("preview", ImVec2(0, 0), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  if (app.texture != 0) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 area = ImGui::GetContentRegionAvail();
    // The canvas takes the mouse (zoom, pan, crop handles); the image is
    // drawn under it and clipped to the area.
    ImGui::InvisibleButton("canvas", ImVec2(std::max(area.x, 1.0F), std::max(area.y, 1.0F)),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    const ViewArea view_area{.image_width = static_cast<double>(app.texture_width),
                             .image_height = static_cast<double>(app.texture_height),
                             .area_width = area.x,
                             .area_height = area.y};
    // The texture is the preview; the photo is 1 / preview_scale times wider.
    app.zoom_100 = actual_pixels_zoom(view_area, static_cast<double>(app.texture_width) / app.preview_scale);
    const double max_zoom = std::max(app.zoom_100 * 4.0, 4.0);  // up to 400 %
    const ImGuiIO& io = ImGui::GetIO();
    const double mouse_x = io.MousePos.x - origin.x;
    const double mouse_y = io.MousePos.y - origin.y;
    if (ImGui::IsItemHovered() && io.MouseWheel != 0.0F) {
      app.view = zoom_view(app.view, view_area, std::pow(1.2, io.MouseWheel), mouse_x, mouse_y, max_zoom);
    }
    // Left drag pans, except in the crop tool, where it moves the frame;
    // the middle button pans always.
    const bool panning = ImGui::IsItemActive() && (ImGui::IsMouseDown(ImGuiMouseButton_Middle) || !app.cropping);
    if (panning && (io.MouseDelta.x != 0.0F || io.MouseDelta.y != 0.0F)) {
      app.view = pan_view(app.view, view_area, io.MouseDelta.x, io.MouseDelta.y, max_zoom);
    }
    if (!app.cropping && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      app.view = app.view.zoom > 1.0 ? PreviewView{}
                                     : zoom_view(app.view, view_area, app.zoom_100, mouse_x, mouse_y, max_zoom);
    }
    app.view = clamp_view(app.view, view_area, max_zoom);  // the window or image may have changed size
    if (!app.cropping && ImGui::IsItemHovered() && app.view.zoom > 1.0) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    const ScreenRect shown = image_rect(app.view, view_area);
    const ImVec2 p0{origin.x + static_cast<float>(shown.x), origin.y + static_cast<float>(shown.y)};
    const ImVec2 size{static_cast<float>(shown.width), static_cast<float>(shown.height)};
    ImDrawList* draw = ImGui::GetWindowDrawList();
    // A preview pixel larger than a screen pixel looks soft: the full-
    // resolution render takes over once it matches what is on screen.
    app.preview_magnified = shown.width > static_cast<double>(app.texture_width) * 1.05;
    const bool use_detail = app.preview_magnified && app.last_detail != nullptr && app.detail_texture != 0 &&
                            app.last_detail_sliders == app.rendered_sliders;
    draw->AddImage(static_cast<ImTextureID>(use_detail ? app.detail_texture : app.texture), p0,
                   ImVec2(p0.x + size.x, p0.y + size.y));
    if (app.cropping && !app.show_original) {
      draw_crop_tool(app, p0, size);
    }
    if (app.show_original) {
      const ImVec2 corner{std::max(p0.x, origin.x), std::max(p0.y, origin.y)};
      const float pad = ImGui::GetFontSize() * 0.5F;
      const ImVec2 text_size = ImGui::CalcTextSize("Original");
      draw->AddRectFilled(corner, ImVec2(corner.x + text_size.x + (2 * pad), corner.y + text_size.y + (2 * pad)),
                          IM_COL32(0, 0, 0, 160));
      draw->AddText(ImVec2(corner.x + pad, corner.y + pad), IM_COL32(255, 255, 255, 255), "Original");
    }
  } else {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped(
        "Open a RAW file: Browse... or File > Open (Ctrl+O), a path on the left, or drop it here. Help: menu Help.");
    ImGui::PopStyleColor();
  }
  ImGui::EndChild();
}

void on_drop(GLFWwindow* window, int count, const char** paths) {
  auto* app = static_cast<App*>(glfwGetWindowUserPointer(window));
  if (app != nullptr && count > 0) {
    copy_to(app->path, paths[0]);
    open_file(*app);
  }
}

}  // namespace

int run_gui(const std::string& initial_file) {
  if (glfwInit() == GLFW_FALSE) {
    std::fprintf(stderr, "rawdev: cannot initialise GLFW (no display?)\n");
    return 1;
  }
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);  // required on macOS
  GLFWwindow* window = glfwCreateWindow(1400, 860, "RawDev", nullptr, nullptr);
  if (window == nullptr) {
    std::fprintf(stderr, "rawdev: cannot create an OpenGL 3.3 window\n");
    glfwTerminate();
    return 1;
  }
  glfwMakeContextCurrent(window);
  glfwSwapInterval(1);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;
  ImGui::StyleColorsDark();
  float x_scale = 1.0F;
  float y_scale = 1.0F;
  glfwGetWindowContentScale(window, &x_scale, &y_scale);
  ImGui::GetStyle().ScaleAllSizes(x_scale);
  ImGui::GetStyle().FontScaleDpi = x_scale;
  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL3_Init("#version 330");

  {
    App app;
    glfwSetWindowUserPointer(window, &app);
    glfwSetDropCallback(window, on_drop);
    refresh_presets(app);
    if (!initial_file.empty()) {
      copy_to(app.path, initial_file);
      open_file(app);
    }

    while (glfwWindowShouldClose(window) == GLFW_FALSE) {
      glfwPollEvents();

      // A slider changed: cancel the outdated render and start a new one.
      SliderState shown = app.show_original ? SliderState{} : app.sliders;
      if (app.cropping) {
        shown.crop = {};  // the crop tool shows the whole image under the frame
      }
      if (app.raw != nullptr && (app.render_pending || shown != app.rendered_sliders)) {
        app.rendered_sliders = shown;
        app.render_pending = false;
        auto settings = to_settings(shown);
        settings.filter_scale = app.preview_scale;  // smaller filter windows on the preview
        app.preview.request(settings);
      }
      if (auto result = app.preview.take()) {
        app.render_ms = result->milliseconds;
        app.render_error = result->error;
        if (result->image != nullptr) {
          upload_texture(app, *result->image);
          app.last_preview = result->image;
          app.histogram = result->histogram;
        }
      }

      // Zoomed past the preview's pixels: render the whole photo at full
      // resolution too, once no slider or drag is in progress (a full render
      // is slow, restarting it every frame would never finish).
      const bool detail_wanted = app.raw != nullptr && app.preview_magnified;
      if (detail_wanted && !ImGui::IsAnyItemActive() && (!app.detail_requested || app.detail_sliders != shown)) {
        if (!app.detail.is_open()) {
          app.detail.open(io::RawImage{*app.raw});
        }
        app.detail.stop();
        (void)app.detail.take();  // a result of the old settings may be waiting
        app.detail_sliders = shown;
        app.detail_requested = true;
        app.detail.request(to_settings(shown));  // filter_scale 1: the real filters
      }
      if (auto result = app.detail.take()) {
        app.detail_ms = result->milliseconds;
        if (result->image != nullptr) {
          app.last_detail = result->image;
          app.last_detail_sliders = app.detail_sliders;
          upload_detail(app);
        }
      }

      ImGui_ImplOpenGL3_NewFrame();
      ImGui_ImplGlfw_NewFrame();
      ImGui::NewFrame();

      const ImGuiViewport* viewport = ImGui::GetMainViewport();
      ImGui::SetNextWindowPos(viewport->WorkPos);
      ImGui::SetNextWindowSize(viewport->WorkSize);
      ImGui::Begin("RawDev", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_MenuBar |
                       ImGuiWindowFlags_NoBringToFrontOnFocus);
      if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("File")) {
          if (ImGui::MenuItem("Open...", "Ctrl+O")) {
            browse_for_raw(app);
          }
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
          if (ImGui::MenuItem("Undo", "Ctrl+Z", false, app.history.can_undo())) {
            undo(app);
          }
          if (ImGui::MenuItem("Redo", "Ctrl+Y", false, app.history.can_redo())) {
            redo(app);
          }
          ImGui::Separator();
          if (ImGui::MenuItem("Copy settings", "Ctrl+Shift+C", false, app.raw != nullptr)) {
            copy_settings(app);
          }
          if (ImGui::MenuItem("Paste settings", "Ctrl+Shift+V", false, app.raw != nullptr)) {
            paste_settings(app);
          }
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Help")) {
          app.show_help = true;
        }
        ImGui::EndMenuBar();
      }
      draw_controls(app);
      draw_preview(app);
      ImGui::End();
      commit_sliders(app);
      if (!ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O)) {
          browse_for_raw(app);
        }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_0)) {
          app.view = {};
        }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_1)) {
          app.view.zoom = app.zoom_100;
        }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) {
          undo(app);
        }
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y)) {
          redo(app);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Backslash, false)) {
          app.show_original = !app.show_original;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_J, false)) {
          set_show_clipping(app, !app.show_clipping);
        }
        if (app.cropping &&
            (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
          close_crop_tool(app, false);
        }
        if (app.cropping && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
          close_crop_tool(app, true);
        }
        if (app.raw != nullptr && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_C)) {
          copy_settings(app);
        }
        if (app.raw != nullptr && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_V)) {
          paste_settings(app);
        }
      }
      draw_help(app);

      ImGui::Render();
      int width = 0;
      int height = 0;
      glfwGetFramebufferSize(window, &width, &height);
      glViewport(0, 0, width, height);
      glClearColor(0.1F, 0.1F, 0.1F, 1.0F);
      glClear(GL_COLOR_BUFFER_BIT);
      ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
      glfwSwapBuffers(window);
    }

    app.preview.stop();
    app.detail.stop();
    if (app.export_task != nullptr) {
      app.export_task->wait();  // finish writing the file
    }
    for (GLuint* id : {&app.texture, &app.detail_texture}) {
      if (*id != 0) {
        glDeleteTextures(1, id);
      }
    }
    glfwSetWindowUserPointer(window, nullptr);
  }

  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  glfwDestroyWindow(window);
  glfwTerminate();
  return 0;
}

}  // namespace rawdev::ui
