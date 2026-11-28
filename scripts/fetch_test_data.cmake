# Downloads RAW sample files from raw.pixls.us (CC0 samples) for the test suite.
#
# Usage (from the repository root, works on Windows, Linux and macOS):
#   cmake -P scripts/fetch_test_data.cmake                 # CI set
#   cmake -DRAWDEV_SAMPLE_SET=full -P scripts/fetch_test_data.cmake
#   cmake -DRAWDEV_TEST_DATA_DIR=/some/dir -P scripts/fetch_test_data.cmake
#
# Files land in testdata/raw/ (ignored by git). Every file is verified with
# SHA-256; a file that is already present with the right hash is not downloaded
# again, so the script is cheap to run before every test session.

cmake_minimum_required(VERSION 3.28)

if(NOT DEFINED RAWDEV_SAMPLE_SET)
  set(RAWDEV_SAMPLE_SET "ci")
endif()
if(NOT RAWDEV_SAMPLE_SET MATCHES "^(ci|full)$")
  message(FATAL_ERROR "RAWDEV_SAMPLE_SET must be 'ci' or 'full', got '${RAWDEV_SAMPLE_SET}'")
endif()

if(NOT DEFINED RAWDEV_TEST_DATA_DIR)
  get_filename_component(RAWDEV_TEST_DATA_DIR "${CMAKE_CURRENT_LIST_DIR}/../testdata/raw" ABSOLUTE)
endif()

set(_base_url "https://raw.pixls.us/getfile.php")

# Each entry: <set>|<local file name>|<raw.pixls.us file id>|<sha256>
# "ci" files are used by CI and by the default local run; "full" adds more makes.
set(_samples
    # Bayer, Panasonic RW2
    "ci|panasonic_dmc-lx7.rw2|7010|18dfc3877e944020299635a8c2fad61fca2485b1c9b67645a495ee870a86e599"
    # Bayer, Canon CR3
    "ci|canon_eos_r6.cr3|4659|74abb0a113d075ad9887a058082f40dd2a938c4813a08474d82356f11a027778"
    # Bayer, Sony ARW
    "ci|sony_ilce-7s.arw|1582|a35ebb2fbec929daa5beb20d1ce5c15a8aac7b1a7a231455387f3df8a7442e07"
    # Bayer DNG from an iPhone (non-Pro capture)
    "ci|apple_iphone_xs_bayer.dng|3372|50bc64ee8cfbbfb6c0531e29ab428ff985506a16fe2d1d2e74656f21b54505f6"
    # Apple ProRAW (linear RGB DNG)
    "ci|apple_iphone_12_pro_proraw.dng|4264|e91e77a4533ed7cce551d83330676ea5c47dd5e55fb38adda7819366afdbdfc2"
    # Fujifilm X-Trans (reported as unsupported sensor)
    "ci|fujifilm_x-s10_xtrans.raf|4190|9419d1408ebf850395e5dd563beb96309466546252caf541466034c9cb7e9724"
    # Bayer, Nikon NEF
    "ci|nikon_d3000.nef|2161|a07ee8a0b1ff7a1ad06085306ef8f9a197d95fec639994467317c56108eeb435"
    # Extra makes for local runs
    "full|canon_eos_20d.cr2|1018|db78660d48589130d99e0bc621424851eb0f84df052634fb5bc89c7a02fe7033"
    "full|olympus_e-10.orf|5424|2bfdade72439017a60a47aad1e5bbcb1aca36f2be7a21e94a4257a678fb6f4da")

file(MAKE_DIRECTORY "${RAWDEV_TEST_DATA_DIR}")

set(_failed 0)
foreach(_entry IN LISTS _samples)
  string(REPLACE "|" ";" _fields "${_entry}")
  list(GET _fields 0 _set)
  list(GET _fields 1 _name)
  list(GET _fields 2 _id)
  list(GET _fields 3 _sha256)

  if(_set STREQUAL "full" AND NOT RAWDEV_SAMPLE_SET STREQUAL "full")
    continue()
  endif()

  set(_target "${RAWDEV_TEST_DATA_DIR}/${_name}")
  if(EXISTS "${_target}")
    file(SHA256 "${_target}" _actual)
    if(_actual STREQUAL _sha256)
      message(STATUS "ok         ${_name}")
      continue()
    endif()
    message(STATUS "hash mismatch, downloading again: ${_name}")
    file(REMOVE "${_target}")
  endif()

  message(STATUS "downloading ${_name}")
  file(
    DOWNLOAD "${_base_url}/${_id}/nice/${_name}" "${_target}.part"
    EXPECTED_HASH SHA256=${_sha256}
    TLS_VERIFY ON
    STATUS _status)
  list(GET _status 0 _code)
  if(_code EQUAL 0)
    file(RENAME "${_target}.part" "${_target}")
  else()
    list(GET _status 1 _reason)
    message(WARNING "failed to download ${_name}: ${_reason}")
    file(REMOVE "${_target}.part")
    math(EXPR _failed "${_failed} + 1")
  endif()
endforeach()

if(_failed GREATER 0)
  message(FATAL_ERROR "${_failed} sample file(s) could not be downloaded")
endif()
message(STATUS "Test data ready in ${RAWDEV_TEST_DATA_DIR}")
