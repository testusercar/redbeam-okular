
function(okular_add_generator _target)
  kcoreaddons_add_plugin(${_target}
    INSTALL_NAMESPACE "okular_generators"
    SOURCES ${ARGN}
  )
  get_property(aux_list GLOBAL PROPERTY okular_generator_list)
  list(APPEND aux_list ${_target})
  set_property(GLOBAL PROPERTY okular_generator_list ${aux_list})
endfunction()

# let's enable the generators properly configured

if(REDBEAM_FOCUSED_BUILD)
  if(NOT Poppler_Qt6_FOUND)
    message(FATAL_ERROR "REDBEAM focused builds require the Poppler PDF generator")
  endif()
  if(NOT TIFF_FOUND)
    message(FATAL_ERROR "REDBEAM focused builds require TIFF support")
  endif()
  add_subdirectory(poppler)
  add_subdirectory(kimgio)
  add_subdirectory(tiff)
  set_property(GLOBAL PROPERTY redbeam_approved_generator_list
    okularGenerator_poppler
    okularGenerator_kimgio
    okularGenerator_tiff)
  return()
endif()

if(Poppler_Qt6_FOUND)
  add_subdirectory(poppler)
endif(Poppler_Qt6_FOUND)

if(LIBSPECTRE_FOUND)
  add_subdirectory(spectre)
endif(LIBSPECTRE_FOUND)

add_subdirectory( kimgio )

if(DJVULIBRE_FOUND)
  add_subdirectory(djvu)
endif(DJVULIBRE_FOUND)

add_subdirectory(dvi)

if(TIFF_FOUND)
  add_subdirectory(tiff)
endif(TIFF_FOUND)

add_subdirectory(xps)

add_subdirectory(fictionbook)

add_subdirectory(comicbook)

add_subdirectory(fax)

if(EPUB_FOUND)
  add_subdirectory(epub)
endif(EPUB_FOUND)

add_subdirectory(txt)

if(QMobipocket6_FOUND)
  add_subdirectory(mobipocket)
endif()

if(Discount_FOUND)
  add_subdirectory(markdown)
endif()
