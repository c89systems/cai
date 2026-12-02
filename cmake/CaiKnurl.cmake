# The standalone web gateway owns HTTP. Core and the application SDKs do not
# link libknurl.
set(CAI_KNURL_VERSION "0.6.0")
set(CAI_MINIMUM_KNURL_VERSION "0.6.0")
set(_cai_knurl_targets
  x86_64-linux-gnu x86_64-linux-musl aarch64-linux-gnu aarch64-linux-musl
  armhf-linux-gnu armhf-linux-musl)
set(_cai_knurl_checksums
  a364984cbedffd7da15ecaaead9b96cb414037b18489b1ed3a5cea0d9bb530a5
  29538aac2c44eeadbcd3a5f188322c47698b21d88c7e339bbd156e551fcda2a1
  ed60220e8b278f8a6cbdaedfd40fa461ea5c1878030eea6203f6d74020efd93a
  d1a3437211d7998b3d4ef06fcbeff3373612a16e69c8b8a0d3cc790319be2d44
  86ee7a399b22ed905cad182709ffa2c159aa8aeac4bdf86010d7ac1b48149407
  4faf0526f833c891147a47e6a6a2bf938e7c8f7f0ab405478985c0b17776f4d2)
list(FIND _cai_knurl_targets "${CAI_TARGET_ID}" _cai_knurl_index)
if(_cai_knurl_index LESS 0)
  message(FATAL_ERROR "No pinned libknurl SDK for ${CAI_TARGET_ID}")
endif()
list(GET _cai_knurl_checksums ${_cai_knurl_index} CAI_KNURL_SHA256)
set(CAI_KNURL_NAME "libknurl-${CAI_KNURL_VERSION}-${CAI_TARGET_ID}")
set(CAI_KNURL_PREFIX "${CAI_DEPS_DIR}/${CAI_KNURL_NAME}")
set(CAI_KNURL_URL "https://github.com/c89systems/libknurl/releases/download/v${CAI_KNURL_VERSION}/${CAI_KNURL_NAME}.tar.gz")
cai_dependency_archive_path("${CAI_KNURL_NAME}.tar.gz" "${CAI_KNURL_SHA256}" CAI_KNURL_ARCHIVE)
cai_download_tarball("libknurl ${CAI_KNURL_VERSION} ${CAI_TARGET_ID}"
  "${CAI_KNURL_URL}" "${CAI_KNURL_ARCHIVE}" "${CAI_KNURL_PREFIX}"
  "${CAI_KNURL_SHA256}" "${CAI_KNURL_PREFIX}/include/knurl/server.h")
list(PREPEND CMAKE_PREFIX_PATH "${CAI_KNURL_PREFIX}")
list(APPEND CMAKE_FIND_ROOT_PATH "${CAI_KNURL_PREFIX}")
set(knurl_DIR "${CAI_KNURL_PREFIX}/lib/cmake/knurl"
  CACHE PATH "libknurl package directory" FORCE)
find_package(knurl ${CAI_MINIMUM_KNURL_VERSION} CONFIG REQUIRED)
