xntsrv_program(xntsrv-service xntsrv-service.cpp)
target_link_libraries(xntsrv-service PRIVATE xntsrv_openssl)
# For the system test only (installer/test.ps1); the installer does not take it.
xntsrv_program(xntsrv-tls-probe xntsrv-tls-probe.cpp)
target_link_libraries(xntsrv-tls-probe PRIVATE xntsrv_openssl)
xntsrv_program(xntsrv-register xntsrv-register.cpp)
xntsrv_program(xntsrv-unregister xntsrv-unregister.cpp)
xntsrv_program(xntsrv-reset xntsrv-reset.cpp)

# Installs a real service and writes to HKLM, so it only runs where that is
# wanted: set XNTSRV_SYSTEM_TESTS=1 (CI does) and use an elevated prompt.
add_test(NAME system COMMAND ${CMAKE_COMMAND}
  -DBIN=$<TARGET_FILE_DIR:xntsrv-register>
  -P ${CMAKE_CURRENT_SOURCE_DIR}/test.cmake)
