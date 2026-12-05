# The released c89.systems codec owns CBOR grammar and UTF-8 validation.
# CAI uses its public types and operations directly.
set(CAI_CBOR_VERSION "0.4.1")
set(CAI_MINIMUM_CBOR_VERSION "0.2.0")
if(CAI_RESOLVED_DEPENDENCY_MODE STREQUAL "cpkt")
  set(_cai_cbor_targets
    x86_64-linux-gnu x86_64-linux-musl aarch64-linux-gnu aarch64-linux-musl
    armhf-linux-gnu armhf-linux-musl arm64-apple-darwin)
  set(_cai_cbor_checksums
    a7efd3bf3ec7a97b3e60ff1e562830bfd8171900ebdb627298f21565cf8245c2
    0e3a689b0ff9e323a82f92598aaf13a0acfe9f80fd9cdbb6f747aa5fcf3e2729
    5d599ce889c8f5d688d006e26b1dfc1de869193e238b683b93332ca637f68501
    580f8e60f77d329a5e45905fc6ec9b1d83b9394df48b2924981ea0e9d4f56394
    7cebf3e9fd68c944ee459999de6a75364834993afea74b65950e38fb5b7a3686
    ecf37fa0ad1405d4a4d25c6ef8729846b2d5d02910bb91b9fc22d698f76e9d62
    27f678bf561d7495b0f5524586d2123d49faee83d3c893a80ab34d030a846dd7)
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
