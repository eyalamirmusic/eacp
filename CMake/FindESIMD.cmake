include(CPM)

CPMAddPackage(
        NAME ESIMD
        GITHUB_REPOSITORY eyalamirmusic/ESIMD
        GIT_TAG main)

# ESIMD is force-optimized the same way eacp_force_optimization does it, so
# under MSVC it skips module scanning for the same reason: see there.
if (MSVC AND TARGET ESIMD)
    set_target_properties(ESIMD PROPERTIES CXX_SCAN_FOR_MODULES OFF)
endif ()
