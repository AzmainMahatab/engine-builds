# What both processors share. Everything goes into the one library of the core, also the C++ library.
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)
set(VCPKG_CMAKE_SYSTEM_NAME Android)
# The oldest Android that the app runs on.
set(VCPKG_CMAKE_SYSTEM_VERSION 26)
