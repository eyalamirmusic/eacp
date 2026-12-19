# Moves STAGED to OUTPUT unless OUTPUT already holds the same bytes; safe when
# several build directories publish to one OUTPUT at once.
function(eacp_webview_publish_generated STAGED OUTPUT)
    if (EXISTS "${OUTPUT}")
        file(SHA256 "${STAGED}" stagedHash)
        file(SHA256 "${OUTPUT}" outputHash)
        if (stagedHash STREQUAL outputHash)
            file(REMOVE "${STAGED}")
            return()
        endif ()
    endif ()

    get_filename_component(outDir "${OUTPUT}" DIRECTORY)
    file(MAKE_DIRECTORY "${outDir}")
    file(RENAME "${STAGED}" "${OUTPUT}")
endfunction()
