# Development settings as JSON (sidecar files and presets).
find_package(nlohmann_json CONFIG REQUIRED)

add_library(rawdev_settings STATIC)
add_library(rawdev::settings ALIAS rawdev_settings)
target_sources(
  rawdev_settings
  PUBLIC FILE_SET HEADERS BASE_DIRS include FILES include/rawdev/settings/settings_file.hpp
        include/rawdev/settings/settings_data.hpp
  PRIVATE settings_file.cpp settings_json.cpp)
target_compile_features(rawdev_settings PUBLIC cxx_std_23)
target_link_libraries(
  rawdev_settings
  PUBLIC rawdev::pipeline
  PRIVATE nlohmann_json::nlohmann_json rawdev::options)
