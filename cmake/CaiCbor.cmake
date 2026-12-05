# The released c89.systems codec owns CBOR grammar and UTF-8 validation.
# CAI uses its public types and operations directly.
set(CAI_CBOR_VERSION "0.4.0")
set(CAI_MINIMUM_CBOR_VERSION "0.2.0")
if(CAI_RESOLVED_DEPENDENCY_MODE STREQUAL "cpkt")
  set(_cai_cbor_targets
    x86_64-linux-gnu x86_64-linux-musl aarch64-linux-gnu aarch64-linux-musl
    armhf-linux-gnu armhf-linux-musl arm64-apple-darwin)
  set(_cai_cbor_checksums
    5bc94a0800f6ab7e771e4b669dd9cf207d6daa845671fabed3362a021184a88c
    919d1a6a75dc6a02ea2d4cd95b543b62189c3d8f6ca497ddef326e25600654e3
    c991ac5f05a5bee8ebdf460fcc95ed483f6974d17d7984541af8bc356ea30be2
    d146739a9296f8a8aaca5a0babc4c3fb2fcafa014db5929cd02cca6a3dab8e27
    5362fb6366ab8dad7765074869fdbf316e761ddc32319253ea43192b77a4d0f9
    973b8ad26b964797cab3d422b432fbb416cb7825d93180446b7f31228ff8ba46
    4f80cc287fa83d021270811bca2f1cf143ce9a1014e23db8cc85c9cc05d5b8db)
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
