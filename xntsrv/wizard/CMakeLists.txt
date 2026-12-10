# xntsrvbwiz.exe, the Bridge Service Setup Wizard: a Windows program (no
# console), with its pages and strings in xntsrvbwiz.rc.
xntsrv_program(xntsrvbwiz xntsrvbwiz.cpp WIN32 xntsrvbwiz.rc)
target_link_libraries(xntsrvbwiz PRIVATE comctl32)

# Builds every page and closes again: the dialogs and strings load.
add_test(NAME wizard-pages COMMAND xntsrvbwiz --self-test)
