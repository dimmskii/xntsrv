# xntsrvbwiz.exe, the Bridge Service Setup Wizard: a Windows program (no
# console), with its pages and strings in xntsrvbwiz.rc.
xntsrv_program(xntsrvbwiz xntsrvbwiz.cpp WIN32 xntsrvbwiz.rc)
target_link_libraries(xntsrvbwiz PRIVATE comctl32)
if(MSVC)
  # The linker makes a manifest anyway; give it ours to merge.
  target_sources(xntsrvbwiz PRIVATE xntsrvbwiz.manifest)
else()
  target_sources(xntsrvbwiz PRIVATE manifest.rc)
endif()

# Builds every page and closes again: the dialogs and strings load.
add_test(NAME wizard-pages COMMAND xntsrvbwiz --self-test)

# Reading wsl.exe's list of distributions, from samples (one captured).
add_executable(wsl-list-test test/wsl-list-test.cpp)
if(NOT MSVC)
  # One file, with no MinGW runtime DLLs to find.
  target_link_options(wsl-list-test PRIVATE -static)
else()
  set_property(TARGET wsl-list-test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME wsl-list COMMAND wsl-list-test)
