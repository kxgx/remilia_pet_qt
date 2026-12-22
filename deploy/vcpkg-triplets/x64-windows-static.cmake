# Overlay triplet for the single-file static Windows build.
# Keeps vcpkg's built-in x64-windows-static settings (static CRT + static libs)
# but builds Release only, skipping the unused Debug configuration of Qt/ports.
# This roughly halves buildtrees/packages size and compile time.
#
# Used by:
#   - .github/workflows/build.yml static job via -DVCPKG_OVERLAY_TRIPLETS=...
#   - README / docs local static build commands via --overlay-triplets=...
#
# Note: changing this file changes the port ABI hash, so the first build after
# enabling it is a full Release-only rebuild (binary cache misses once).
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_PROVIDED_FORTRAN ON)
set(VCPKG_BUILD_TYPE release)
