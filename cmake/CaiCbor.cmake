# The released c89.systems codec owns CBOR grammar and UTF-8 validation.
# CAI uses its public types and operations directly.
set(CAI_CBOR_VERSION "0.3.0")
set(CAI_MINIMUM_CBOR_VERSION "0.2.0")
if(CAI_RESOLVED_DEPENDENCY_MODE STREQUAL "cpkt")
  set(_cai_cbor_targets
    x86_64-linux-gnu x86_64-linux-musl aarch64-linux-gnu aarch64-linux-musl
    armhf-linux-gnu armhf-linux-musl arm64-apple-darwin)
  set(_cai_cbor_checksums
    af4a6f847242798b38267e26b3e884be21282168ec87f5f8f86af27661c36013
    f9cc7eda0245956255753acb138302cbc1a861fc47a05c851e552d9f9bf1ac47
    c3570f71c4df615ffdc800b1a0b74227b2bf7fb7ffdc094b0e3da141688992d3
    9e527b86c1376b1d90f7c57392f91f7abd4ff5e81a7721a3e000db12c61525b9
    1211ac507879cb1e0663cdfb49f28f2aed9e226950de959dc28867f9d97c8544
    b4e906620bddde027d758de9d0a77ae0b7d86d11cc5ae12aeb0473c4259ae0d9
    bd026f2504c367cc3d29829f593897343b210a0674d92fc13b9d5ab564c15cbd)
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
