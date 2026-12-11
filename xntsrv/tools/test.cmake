# System test for xntsrv-register, xntsrv-unregister, xntsrv-reset and the
# service.  It changes the machine it runs on, so it is opt-in.

if(NOT "$ENV{XNTSRV_SYSTEM_TESTS}" STREQUAL "1")
  message("skipped: set XNTSRV_SYSTEM_TESTS=1 to run (installs a service, writes to HKLM)")
  return()
endif()

set(failures 0)
set(HV "HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Virtualization\\GuestCommunicationServices\\{00019e10-facb-11e6-bd58-64006a7986d3}")
# Port 104713 (0x19909), audio.
set(HV_AUDIO "HKLM\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Virtualization\\GuestCommunicationServices\\{00019909-facb-11e6-bd58-64006a7986d3}")
set(APP "HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\xntsrv.exe")

# expect(<exit code> <regex the output must match> <command>...)
function(expect code pattern)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  string(REPLACE "\r" "" all "${out}${err}")
  if(NOT rc EQUAL code OR NOT all MATCHES "${pattern}")
    message("FAIL: ${ARGN}\n  exit ${rc} (want ${code})\n  output: ${all}\n  want match: ${pattern}")
    math(EXPR failures "${failures}+1")
    set(failures ${failures} PARENT_SCOPE)
  endif()
endfunction()

# Like expect(), feeding one line to the program's standard input.
function(expect_input line code pattern)
  file(WRITE ${BIN}/answer.txt "${line}\n")
  execute_process(COMMAND ${ARGN} INPUT_FILE ${BIN}/answer.txt
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  string(REPLACE "\r" "" all "${out}${err}")
  if(NOT rc EQUAL code OR NOT all MATCHES "${pattern}")
    message("FAIL: ${ARGN} <<< ${line}\n  exit ${rc} (want ${code})\n  output: ${all}\n  want match: ${pattern}")
    math(EXPR failures "${failures}+1")
    set(failures ${failures} PARENT_SCOPE)
  endif()
endfunction()

set(FW netsh advfirewall firewall show rule "name=XNTsrv server (block inbound)")
set(FW_TCP netsh advfirewall firewall show rule "name=XNTsrv TCP service (local subnet)")
set(TCP powershell -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_LIST_DIR}/tcp-test.ps1 -Expect)
set(TCP_KEY "HKLM\\SOFTWARE\\XNTsrv\\TCP")

# Start from a clean machine.
execute_process(COMMAND ${BIN}/xntsrv-reset.exe --yes OUTPUT_QUIET ERROR_QUIET)
expect(1 "cannot be started directly" ${BIN}/xntsrv-service.exe)
expect(1 "cannot be started directly" ${BIN}/xntsrv-service.exe bogus)
expect(1 "cannot be started directly" ${BIN}/xntsrv-service.exe bogus --console)
expect(1 "" ${FW})

# A service left by an earlier version is cleaned up by register.
execute_process(COMMAND sc create XNTsrv binPath= "${BIN}/xntsrv-service.exe" OUTPUT_QUIET ERROR_QUIET)

# Register.
# Register: services it installs stay disabled unless enabled.
expect(0 "Service XNTsrv WSL: +installed and running" ${BIN}/xntsrv-register.exe --enable=session,wsl)
expect(0 "RUNNING" sc query XNTsrvWSL)
expect(0 "xntsrv-service.exe\" wsl" sc qc XNTsrvWSL)
expect(0 "AUTO_START" sc qc XNTsrvWSL)
expect(0 "RUNNING" sc query XNTsrvSession)
expect(0 "AUTO_START" sc qc XNTsrvSession)
# TCP was not named: installed, disabled.
expect(0 "STOPPED" sc query XNTsrvTCP)
expect(0 "DISABLED" sc qc XNTsrvTCP)
# Bad arguments change nothing.
expect(2 "no service called 'bogus'" ${BIN}/xntsrv-register.exe --enable=bogus)
expect(2 "both enabled and disabled" ${BIN}/xntsrv-register.exe --enable=tcp --disable=tcp)
expect(2 "not a setting" ${BIN}/xntsrv-register.exe --set=tcp.encryption=3)
expect(2 "not a setting" ${BIN}/xntsrv-register.exe --set=vmware.audio=1)
expect(1060 "" sc query XNTsrv)
# Switched off while the VMware route is broken (TODO item 10).
expect(1060 "" sc query XNTsrvVMware)
expect(0 "ElementName +REG_SZ +XNTsrv X" reg query "${HV}")
expect(0 "ElementName +REG_SZ +XNTsrv audio" reg query "${HV_AUDIO}")
expect(0 "xntsrv\\.exe" reg query "${APP}" /ve)
expect(0 "InstallDir" reg query "HKLM\\SOFTWARE\\XNTsrv")
expect(0 "Block.*xntsrv-server.exe|xntsrv-server.exe.*Block" ${FW} verbose)
expect(0 "LocalSubnet.*(6000-6063,4713-4776|4713-4776,6000-6063).*Allow" ${FW_TCP} verbose)

# The VMware service is switched off while the VMware route is broken (TODO
# item 10).  When it returns: on a machine without VMware it starts, idles
# and stops.
# expect(0 "" sc start XNTsrvVMware)
# execute_process(COMMAND ${CMAKE_COMMAND} -E sleep 2)
# expect(0 "RUNNING" sc query XNTsrvVMware)
# expect(0 "" sc stop XNTsrvVMware)

# The TCP route: off, on, limited to an address this machine does not have,
# unlimited again, off.
expect(0 "^direct" ${TCP} direct)
expect(0 "Service XNTsrv TCP: +installed and running" ${BIN}/xntsrv-register.exe --enable=tcp)
expect(0 "AUTO_START" sc qc XNTsrvTCP)
# Encryption is enforced unless the route says otherwise: an unencrypted
# connection is refused.  The checks below are unencrypted, so allow them.
expect(0 "^refused" ${TCP} refused)
expect(0 "TCP, Encryption = 1" ${BIN}/xntsrv-register.exe --set=tcp.encryption=1)
expect(0 "Encryption +REG_DWORD +0x1" reg query "${TCP_KEY}" /v Encryption)
expect(0 "^relayed" ${TCP} relayed)
expect(0 "" reg add "${TCP_KEY}" /v Listen /t REG_MULTI_SZ /d 203.0.113.9 /f)
expect(0 "^direct" ${TCP} direct)
expect(0 "" reg delete "${TCP_KEY}" /v Listen /f)
expect(0 "^relayed" ${TCP} relayed)
# Audio goes over the network only when turned on.
expect(0 "^direct" ${TCP} direct -Port 4713)
expect(0 "" reg add "${TCP_KEY}" /v Audio /t REG_DWORD /d 1 /f)
expect(0 "^relayed" ${TCP} relayed -Port 4713)
expect(0 "" reg delete "${TCP_KEY}" /v Audio /f)
expect(0 "^direct" ${TCP} direct -Port 4713)
# 0, disabled, still lets unencrypted ones through.
expect(0 "" reg add "${TCP_KEY}" /v Encryption /t REG_DWORD /d 0 /f)
expect(0 "^relayed" ${TCP} relayed)
expect(0 "" reg delete "${TCP_KEY}" /v Encryption /f)
expect(0 "^refused" ${TCP} refused)
expect(0 "Service XNTsrv TCP: +installed, disabled" ${BIN}/xntsrv-register.exe --disable=tcp)
expect(0 "STOPPED" sc query XNTsrvTCP)
execute_process(COMMAND ${CMAKE_COMMAND} -E sleep 2)
expect(0 "^direct" ${TCP} direct)
expect(0 "Service XNTsrv WSL: +installed and running.*Service XNTsrv TCP: +installed, disabled" ${BIN}/xntsrv-register.exe)   # repeatable

# A service the administrator disabled stays disabled across a re-register.
execute_process(COMMAND sc stop XNTsrvWSL OUTPUT_QUIET ERROR_QUIET)
execute_process(COMMAND ${CMAKE_COMMAND} -E sleep 3)
execute_process(COMMAND sc config XNTsrvWSL start= disabled OUTPUT_QUIET ERROR_QUIET)
expect(0 "Service XNTsrv WSL: +installed, disabled" ${BIN}/xntsrv-register.exe)
execute_process(COMMAND sc config XNTsrvWSL start= auto OUTPUT_QUIET ERROR_QUIET)
expect(0 "Service XNTsrv WSL: +installed and running" ${BIN}/xntsrv-register.exe)

# An upgrade stops the services and servers, and keeps the rest.
expect(0 "XNTsrv WSL: +stopped.*Stopped for an upgrade" ${BIN}/xntsrv-unregister.exe --keep-settings)
expect(0 "STOPPED" sc query XNTsrvWSL)
expect(0 "AUTO_START" sc qc XNTsrvWSL)
expect(0 "ElementName +REG_SZ +XNTsrv X" reg query "${HV}")
expect(0 "Service XNTsrv WSL: +installed and running" ${BIN}/xntsrv-register.exe)

# PATH: added and removed in full, by register, and removed by unregister.
expect(0 "PATH: +includes" ${BIN}/xntsrv-register.exe --path)
expect(0 "PATH: +includes .*already" ${BIN}/xntsrv-register.exe --path)
expect(0 "PATH: +does not include" ${BIN}/xntsrv-register.exe --no-path)
expect(0 "PATH: +includes" ${BIN}/xntsrv-register.exe --path)

# Unregister keeps user settings.
file(MAKE_DIRECTORY "$ENV{LOCALAPPDATA}/XNTsrv/sub")
file(WRITE "$ENV{LOCALAPPDATA}/XNTsrv/sub/keep.txt" "x")
expect(0 "Service XNTsrv WSL: +removed.*Service XNTsrv Session: +removed.*Running servers: +[0-9]+ closed.*Firewall: +rules removed.*PATH: +install folder removed" ${BIN}/xntsrv-unregister.exe)
expect(1060 "" sc query XNTsrvWSL)
expect(1060 "" sc query XNTsrvTCP)
expect(1 "" ${FW})
expect(1 "" ${FW_TCP})
expect(1 "" reg query "${HV}")
expect(1 "" reg query "${HV_AUDIO}")
expect(1 "" reg query "HKLM\\SOFTWARE\\XNTsrv")
if(NOT EXISTS "$ENV{LOCALAPPDATA}/XNTsrv/sub/keep.txt")
  message("FAIL: xntsrv-unregister deleted user settings")
  math(EXPR failures "${failures}+1")
endif()
expect(0 "Service XNTsrv WSL: +not installed" ${BIN}/xntsrv-unregister.exe)

# Register without services removes them.
expect(0 "installed and running" ${BIN}/xntsrv-register.exe --enable=session,wsl)
expect(0 "Service XNTsrv WSL: +removed" ${BIN}/xntsrv-register.exe --no-services)
expect(1060 "" sc query XNTsrvWSL)

# Reset asks first, and removes everything when told yes.
expect(0 "installed and running" ${BIN}/xntsrv-register.exe --enable=session,wsl)
expect_input("n" 1 "Continue\\? \\[y/N\\] Aborted" ${BIN}/xntsrv-reset.exe)
expect_input("" 1 "Aborted" ${BIN}/xntsrv-reset.exe)
expect(0 "RUNNING" sc query XNTsrvWSL)
expect_input("y" 0 "Service XNTsrv WSL: +removed.*User settings: +1 folder" ${BIN}/xntsrv-reset.exe)
expect(1 "" reg query "${HV}")
expect(1 "" reg query "${APP}")
expect(1 "" ${FW})
if(EXISTS "$ENV{LOCALAPPDATA}/XNTsrv")
  message("FAIL: xntsrv-reset left user settings behind")
  math(EXPR failures "${failures}+1")
endif()
expect(0 "Service XNTsrv WSL: +not installed.*0 folder" ${BIN}/xntsrv-reset.exe -y)

# Argument handling.
foreach(tool register unregister reset)
  expect(0 "^Usage: xntsrv-${tool} " ${BIN}/xntsrv-${tool}.exe --help)
  expect(0 "^xntsrv-${tool} [0-9]+\\.[0-9]+\\.[0-9]+\\.[0-9][0-9][0-9][0-9] \\([0-9a-z]+\\)\n$" ${BIN}/xntsrv-${tool}.exe -V)
  expect(2 "unrecognized argument '--bogus'" ${BIN}/xntsrv-${tool}.exe --bogus)
endforeach()

file(REMOVE ${BIN}/answer.txt)
if(failures GREATER 0)
  message(FATAL_ERROR "${failures} test(s) failed")
endif()
message("all system tests passed")
