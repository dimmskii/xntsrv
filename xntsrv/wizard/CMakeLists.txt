# xntsrvbwiz.exe, the Bridge Service Setup Wizard: a Windows program (no
# console), with its pages and strings in xntsrvbwiz.rc.
xntsrv_program(xntsrvbwiz xntsrvbwiz.cpp WIN32 xntsrvbwiz.rc)
target_link_libraries(xntsrvbwiz PRIVATE comctl32)
if(MSVC)
  # The linker embeds a manifest anyway; give it ours to merge.
  target_sources(xntsrvbwiz PRIVATE xntsrvbwiz.manifest)
  target_compile_definitions(xntsrvbwiz PRIVATE $<$<COMPILE_LANGUAGE:RC>:XNTSRV_MANIFEST_BY_LINKER>)
endif()

# Builds every page and closes again: the dialogs and strings load.
add_test(NAME wizard-pages COMMAND xntsrvbwiz --self-test)
