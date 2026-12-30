# Hermetic Windows Qt 6 SDK configuration.
# Qt 6.12 otherwise forces the deprecated OLD link policy for each SDK target.
set (QT_FORCE_CMP0156_TO_VALUE NEW CACHE STRING "Use linker-aware library deduplication")

# Use Windows' Schannel TLS backend and Qt's bundled third-party libraries
# instead of auto-detecting rolling MSYS2 DLLs (zlib, pcre2, libb2, zstd,
# brotli, png, jpeg, freetype, harfbuzz, double-conversion, icu, openssl).
set (FEATURE_pkg_config OFF CACHE BOOL "Qt pkg-config support")
set (FEATURE_system_zlib OFF CACHE BOOL "Qt system zlib support")
set (INPUT_libpng qt CACHE STRING "Qt libpng support")
set (INPUT_libjpeg qt CACHE STRING "Qt libjpeg support")
set (FEATURE_system_jpeg OFF CACHE BOOL "Qt system libjpeg support")
set (INPUT_freetype qt CACHE STRING "Qt FreeType support")
set (INPUT_harfbuzz qt CACHE STRING "Qt HarfBuzz support")
set (INPUT_pcre qt CACHE STRING "Qt PCRE2 support")
set (INPUT_doubleconversion qt CACHE STRING "Qt double-conversion support")
set (INPUT_libb2 qt CACHE STRING "Qt libb2 support")
set (FEATURE_icu OFF CACHE BOOL "Qt ICU support")
set (FEATURE_zstd OFF CACHE BOOL "Qt Zstandard support")
set (FEATURE_brotli OFF CACHE BOOL "Qt Brotli support")
set (FEATURE_glib OFF CACHE BOOL "Qt GLib support")
set (FEATURE_libproxy OFF CACHE BOOL "Qt libproxy support")
set (FEATURE_sql_odbc OFF CACHE BOOL "Qt ODBC SQL driver support")
set (INPUT_openssl no CACHE STRING "Qt OpenSSL support")
set (FEATURE_openssl OFF CACHE BOOL "Qt OpenSSL feature")
set (FEATURE_openssl_linked OFF CACHE BOOL "Qt linked OpenSSL support")
set (FEATURE_openssl_hash OFF CACHE BOOL "Qt OpenSSL hash support")
set (FEATURE_schannel ON CACHE BOOL "Qt Schannel TLS backend")
set (FEATURE_ssl ON CACHE BOOL "Qt SSL/TLS support")

# WSJT-X stages Windows runtime dependencies with CMake BundleUtilities.
set (FEATURE_androiddeployqt OFF CACHE BOOL "Qt Android deployment tools")
set (FEATURE_wasmdeployqt OFF CACHE BOOL "Qt WebAssembly deployment tool")
set (FEATURE_harmonydeployqt OFF CACHE BOOL "Qt HarmonyOS deployment tools")
set (FEATURE_windeployqt OFF CACHE BOOL "Qt Windows deployment tool")

set (FEATURE_direct2d1_1 OFF CACHE BOOL "Qt Direct2D platform plugin")
set (FEATURE_dbus OFF CACHE BOOL "Qt D-Bus support")
set (FEATURE_qmake OFF CACHE BOOL "Qt qmake build tool")
