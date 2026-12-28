# The released c89.systems codec owns CBOR grammar and UTF-8 validation.
# CAI uses its public types and operations directly.
set(CAI_CBOR_VERSION "0.5.0")
set(CAI_MINIMUM_CBOR_VERSION "0.2.0")
if(CAI_RESOLVED_DEPENDENCY_MODE STREQUAL "cpkt")
  set(_cai_cbor_targets
    x86_64-linux-gnu x86_64-linux-musl aarch64-linux-gnu aarch64-linux-musl
    armhf-linux-gnu armhf-linux-musl arm64-apple-darwin)
  set(_cai_cbor_checksums
    b27477a0e9d415c3e10b08336890c5004f1cbbee5e52300d13904f046a4925f3
    899c30656aae37ceafa2d829d1c32f42fdb858ee18d9f9a8dec50df623cd57bf
    12bd996c71f9ee42ff99966e0479199cc241f821b6173563117a7a7ff04505db
    cc759b25ef71bf1206e00cbd2838294d8902a91efaa30c774f9b063bb8b02e0d
    73d81e2521aa665a237d975912720ae445b7e83812266146a2db6b78e4059c1c
    4e798687b6fe87f67b25dc384d0185d3367d594bf867c4450de6eba94c224cfc
    89e9b776abf4e4807d9233b51b311ec9e9b8f2de852e26147fbbeba6c1199d2d)
  list(FIND _cai_cbor_targets "${CAI_TARGET_ID}" _cai_cbor_index)
  if(_cai_cbor_index LESS 0)
    message(FATAL_ERROR "No pinned libcbor SDK for ${CAI_TARGET_ID}")
  endif()
  list(GET _cai_cbor_checksums ${_cai_cbor_index} CAI_CBOR_SHA256)
  set(CAI_CBOR_ARCHIVE_NAME "libcbor-${CAI_CBOR_VERSION}-${CAI_TARGET_ID}.tar.gz")
  set(CAI_CBOR_URL "https://github.com/c89systems/libcbor/releases/download/v${CAI_CBOR_VERSION}/${CAI_CBOR_ARCHIVE_NAME}")
  set(CAI_CBOR_PREFIX "${CAI_DEPS_DIR}/libcbor-${CAI_CBOR_VERSION}-${CAI_TARGET_ID}")
  cai_dependency_archive_path("${CAI_CBOR_ARCHIVE_NAME}" "${CAI_CBOR_SHA256}" CAI_CBOR_ARCHIVE)
  cai_download_tarball("libcbor ${CAI_CBOR_VERSION} ${CAI_TARGET_ID}"
    "${CAI_CBOR_URL}" "${CAI_CBOR_ARCHIVE}" "${CAI_CBOR_PREFIX}"
    "${CAI_CBOR_SHA256}" "${CAI_CBOR_PREFIX}/include/c89cbor/cbor.h")
  list(PREPEND CMAKE_PREFIX_PATH "${CAI_CBOR_PREFIX}")
  list(APPEND CMAKE_FIND_ROOT_PATH "${CAI_CBOR_PREFIX}")
  set(C89Cbor_DIR "${CAI_CBOR_PREFIX}/lib/cmake/C89Cbor"
    CACHE PATH "c89.systems libcbor package directory" FORCE)
else()
  set(CAI_CBOR_URL "host")
  set(CAI_CBOR_SHA256 "host")
  set(CAI_CBOR_ARCHIVE_NAME "host")
endif()
find_package(C89Cbor ${CAI_MINIMUM_CBOR_VERSION} CONFIG REQUIRED)
if(CAI_RESOLVED_DEPENDENCY_MODE STREQUAL "cpkt" AND
   NOT C89Cbor_VERSION VERSION_EQUAL CAI_CBOR_VERSION)
  message(FATAL_ERROR "Expected pinned libcbor ${CAI_CBOR_VERSION}, found ${C89Cbor_VERSION}")
endif()
set(CAI_CBOR_VERSION "${C89Cbor_VERSION}")
