# The standalone web gateway owns HTTP. Core and the application SDKs do not
# link libknurl.
set(CAI_KNURL_VERSION "0.7.0")
set(CAI_MINIMUM_KNURL_VERSION "0.6.0")
set(_cai_knurl_targets
  x86_64-linux-gnu x86_64-linux-musl aarch64-linux-gnu aarch64-linux-musl
  armhf-linux-gnu armhf-linux-musl)
set(_cai_knurl_checksums
  66b6538445401d792f2be32389170e6bd8acdc0891cef6123c6b4197a0324f4e
  e11546cf2c80ef678d23a39f97c356b9d3c8abcf398a01f43c4547c176dab4ed
  766789b17860234d951ae0198d108e7070d675790c670fdfa28c9ada9b61be6f
  d8e6c166383e744a839f1f2df36c0e9bca6066e668a0e2e2384d193cc3ca7a29
  46717b552db7e2cb087dac1c8651d5ded9c3d9a516722b414852fff8fa0b632f
  c52670906d7d41954e6d07f61b7ddb73d0a3c77065738154e641c11475fc6551)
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
