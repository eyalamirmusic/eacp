include(CPM)

# vo-aacenc (Apache-2.0): the AAC-LC encoder behind Video on desktop Linux.
# Its own build scripts never run: the portable C sources are listed here and
# compiled into a static library, without the ARM assembly.
CPMAddPackage(
        NAME vo-aacenc
        GITHUB_REPOSITORY mstorsjo/vo-aacenc
        GIT_TAG v0.1.3
        GIT_SHALLOW YES
        DOWNLOAD_ONLY YES
        SYSTEM YES
        ${EACP_FETCH_QUIET})

if (NOT TARGET eacp-vo-aacenc)
    set(vo_aacenc_common "${vo-aacenc_SOURCE_DIR}/common")
    set(vo_aacenc_basic_op "${vo-aacenc_SOURCE_DIR}/aacenc/basic_op")
    set(vo_aacenc_src "${vo-aacenc_SOURCE_DIR}/aacenc/src")

    add_library(eacp-vo-aacenc STATIC
            "${vo_aacenc_common}/cmnMemory.c"
            "${vo_aacenc_basic_op}/basicop2.c"
            "${vo_aacenc_basic_op}/oper_32b.c"
            "${vo_aacenc_src}/aac_rom.c"
            "${vo_aacenc_src}/aacenc.c"
            "${vo_aacenc_src}/aacenc_core.c"
            "${vo_aacenc_src}/adj_thr.c"
            "${vo_aacenc_src}/band_nrg.c"
            "${vo_aacenc_src}/bit_cnt.c"
            "${vo_aacenc_src}/bitbuffer.c"
            "${vo_aacenc_src}/bitenc.c"
            "${vo_aacenc_src}/block_switch.c"
            "${vo_aacenc_src}/channel_map.c"
            "${vo_aacenc_src}/dyn_bits.c"
            "${vo_aacenc_src}/grp_data.c"
            "${vo_aacenc_src}/interface.c"
            "${vo_aacenc_src}/line_pe.c"
            "${vo_aacenc_src}/memalign.c"
            "${vo_aacenc_src}/ms_stereo.c"
            "${vo_aacenc_src}/pre_echo_control.c"
            "${vo_aacenc_src}/psy_configuration.c"
            "${vo_aacenc_src}/psy_main.c"
            "${vo_aacenc_src}/qc_main.c"
            "${vo_aacenc_src}/quantize.c"
            "${vo_aacenc_src}/sf_estim.c"
            "${vo_aacenc_src}/spreading.c"
            "${vo_aacenc_src}/stat_bits.c"
            "${vo_aacenc_src}/tns.c"
            "${vo_aacenc_src}/transform.c")

    target_include_directories(eacp-vo-aacenc
            SYSTEM PUBLIC "${vo_aacenc_common}/include"
            PRIVATE
            "${vo-aacenc_SOURCE_DIR}/aacenc/inc"
            "${vo_aacenc_basic_op}")

    set_target_properties(eacp-vo-aacenc PROPERTIES
            C_VISIBILITY_PRESET hidden
            POSITION_INDEPENDENT_CODE ON)

    # Its fixed-point code relies on signed overflow wrapping.
    target_compile_options(eacp-vo-aacenc PRIVATE -fwrapv)

    silence_target_warnings(eacp-vo-aacenc)
    eacp_force_optimization(eacp-vo-aacenc)
endif ()
