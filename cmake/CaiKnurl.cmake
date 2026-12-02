# The standalone web gateway owns HTTP. Core and the application SDKs do not
# link libknurl.
set(CAI_KNURL_VERSION "0.2.0")
set(CAI_MINIMUM_KNURL_VERSION "0.2.0")
set(_cai_knurl_targets
  x86_64-linux-gnu x86_64-linux-musl aarch64-linux-gnu aarch64-linux-musl
  armhf-linux-gnu armhf-linux-musl)
set(_cai_knurl_checksums
  d9595c59327769ebfb4fe4bdbc8a46ae03c39f0ce86e07bb3687ed8de7e95575
  472b6a5bbf34dbb5965d4d29d035c275b9537ffdbb35197de53b6efbfb888ce2
  fe99f205cdfc335a01316f4db44ba33997eeb4f18041f19cd491a64eec51531a
  92a42a32419aa47f1c41b96e3b427fd73428a53f26be99a39a167620e8607ffb
  191f75ee271e11ac5892b73b674c369f346374c8d197b3cdef94446f125d5ab9
  eb3b6f0fd36481f2c3034eba08debe788ae3a04d9f8a767aa05a6f1eaa52551f)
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
