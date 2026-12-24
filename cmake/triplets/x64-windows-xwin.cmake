# vcpkg triplet for the Linux cross build (docs/LINUX_CROSS_BUILD.md): x64 Windows DLLs built with clang-cl + xwin.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_CMAKE_SYSTEM_NAME Windows)
set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/../toolchains/clang-cl-xwin.cmake")
set(VCPKG_ENV_PASSTHROUGH HOME XWIN_DIR)
set(VCPKG_BUILD_TYPE release)	# xwin has no debug CRT
