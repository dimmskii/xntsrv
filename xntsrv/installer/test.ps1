# Installs, upgrades and uninstalls XNTsrv silently and checks the result.
# Changes the machine it runs on: needs an elevated prompt, meant for CI.
param(
    [Parameter(Mandatory)] [string] $Setup,
    # xntsrv-tls-probe.exe from the build, for the encrypted route's checks.
    [string] $Probe
)
$ErrorActionPreference = 'Stop'

$dir = Join-Path $env:ProgramFiles 'XNTsrv'
$startMenu = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\XNTsrv'
$shortcutPath = Join-Path $startMenu 'XNTsrv (Headless Start).lnk'
$uninstKey = 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\XNTsrv'
$script:failures = 0

function Check([string] $what, [bool] $ok) {
    if ($ok) { Write-Output "ok    $what" } else { Write-Output "FAIL  $what"; $script:failures++ }
}
function Run([string] $exe, [string[]] $arguments) {
    (Start-Process -FilePath $exe -ArgumentList $arguments -Wait -PassThru).ExitCode
}
function ServiceState { (Get-Service XNTsrvWSL -ErrorAction SilentlyContinue).Status }

$compKey = 'HKLM:\SOFTWARE\XNTsrv\Components'
function Component([string] $name) { (Get-ItemProperty $compKey -ErrorAction SilentlyContinue).$name }

function CheckInstalled([string] $pass, [bool] $services = $true) {
    if ($services) {
        Check "$pass`: service running" ((ServiceState) -eq 'Running')
        Check "$pass`: Session service running" ((Get-Service XNTsrvSession -ErrorAction SilentlyContinue).Status -eq 'Running')
        $tcp = Get-Service XNTsrvTCP -ErrorAction SilentlyContinue
        Check "$pass`: TCP service installed, disabled and stopped" ($tcp.Status -eq 'Stopped' -and $tcp.StartType -eq 'Disabled')
        Check "$pass`: Bridge Service Setup Wizard in the Start menu" (Test-Path (Join-Path $startMenu 'Bridge Service Setup Wizard.lnk'))
    } else {
        Check "$pass`: no services" ($null -eq (Get-Service XNTsrvWSL, XNTsrvTCP, XNTsrvSession -ErrorAction SilentlyContinue))
        Check "$pass`: no wizard in the Start menu" (-not (Test-Path (Join-Path $startMenu 'Bridge Service Setup Wizard.lnk')))
    }
    Check "$pass`: Start menu group with the Headless Start shortcut" (Test-Path $shortcutPath)
    foreach ($f in 'xntsrv.exe', 'xntsrvw.exe', 'xntsrv-server.exe', 'xntsrv-service.exe', 'xntsrv-register.exe',
                   'xntsrv-unregister.exe', 'xntsrv-reset.exe', 'xntsrv-appearance.exe', 'xntsrvbwiz.exe', 'xkbcomp.exe', 'vcruntime140.dll',
                   'theme\gtk-3.0\gtk.css', 'theme\gtk-2.0\gtkrc', 'theme\index.theme', 'NOTICE.txt', 'uninstall.exe', 'xkbdata', 'fonts', 'locale') {
        Check "$pass`: installed $f" (Test-Path (Join-Path $dir $f))
    }
    Check "$pass`: no vcxsrv.exe, xlaunch.exe or installer leftovers" (-not ((Test-Path "$dir\vcxsrv.exe") -or
        (Test-Path "$dir\xlaunch.exe") -or (Test-Path "$dir\`$PLUGINSDIR")))
    Check "$pass`: listed in Apps" ((Get-ItemProperty $uninstKey -ErrorAction SilentlyContinue).DisplayName -eq 'XNTsrv')
    Check "$pass`: publisher is Dmitri Poterianski" ((Get-ItemProperty $uninstKey -ErrorAction SilentlyContinue).Publisher -eq 'Dmitri Poterianski')
    Check "$pass`: firewall rule present" ($null -ne (Get-NetFirewallRule -DisplayName 'XNTsrv server (block inbound)' -ErrorAction SilentlyContinue))
    Check "$pass`: install location registered" ((Get-ItemProperty 'HKLM:\SOFTWARE\XNTsrv').InstallDir -eq $dir)
}

# The machine PATH, as Windows keeps it.
function OnPath { ([Environment]::GetEnvironmentVariable('Path', 'Machine') -split ';' | ForEach-Object { $_.TrimEnd('\') }) -contains $dir }

# Which optional components are there, on disk and as remembered for the next upgrade.
function CheckComponents([string] $pass, [bool] $services, [bool] $guest, [bool] $audio, [bool] $path) {
    Check "$pass`: guest files $(if ($guest) { 'installed' } else { 'absent' })" ((Test-Path "$dir\guest\xntsrv-bridge") -eq $guest)
    if ($guest) {
        $script = [IO.File]::ReadAllBytes("$dir\guest\xntsrv-install.sh")
        Check "$pass`: the bridge install script beside it, with LF line endings" ($script.Length -gt 0 -and -not ($script -contains 13))
    }
    Check "$pass`: audio component $(if ($audio) { 'installed' } else { 'absent' })" ((Test-Path "$dir\audio\bin\pulseaudio.exe") -eq $audio)
    Check "$pass`: install folder $(if ($path) { 'on' } else { 'not on' }) PATH" ((OnPath) -eq $path)
    Check "$pass`: choices remembered" ((Component 'Services') -eq [int]$services -and (Component 'Guest') -eq [int]$guest -and
        (Component 'Audio') -eq [int]$audio -and (Component 'Path') -eq [int]$path)
}

Check 'install exits 0' ((Run $Setup @('/S')) -eq 0)
CheckInstalled 'install'
CheckComponents 'install' $true $true $true $false

# The X server alone: no services, no audio; and on PATH.
Check 'install without services and audio, on PATH, exits 0' ((Run $Setup @('/S', '/NOSERVICES', '/NOAUDIO', '/PATH')) -eq 0)
CheckInstalled 'minimal' $false
CheckComponents 'minimal' $false $true $false $true

Check 'upgrade keeping the choices exits 0' ((Run $Setup @('/S')) -eq 0)
CheckComponents 'upgrade' $false $true $false $true

# Back to everything: the services come back enabled (there were none).
Check 'upgrade adding them back exits 0' ((Run $Setup @('/S', '/SERVICES', '/AUDIO', '/NOPATH')) -eq 0)
CheckInstalled 'full again'
CheckComponents 'full again' $true $true $true $false

# An upgrade keeps the services' settings, their start types and the display table.
$tcpKey = 'HKLM:\SOFTWARE\XNTsrv\TCP'
if (-not (Test-Path $tcpKey)) { New-Item $tcpKey -Force | Out-Null }
New-ItemProperty $tcpKey -Name Encryption -Value 1 -PropertyType DWord -Force | Out-Null
Set-Service XNTsrvTCP -StartupType Manual
Check 'upgrade over settings exits 0' ((Run $Setup @('/S')) -eq 0)
Check 'upgrade: a route setting is kept (TCP\Encryption)' ((Get-ItemProperty $tcpKey -ErrorAction SilentlyContinue).Encryption -eq 1)
Check 'upgrade: a service start type is kept (TCP, manual)' ((Get-Service XNTsrvTCP).StartType -eq 'Manual')
Check 'upgrade: the services are running again' ((ServiceState) -eq 'Running' -and (Get-Service XNTsrvSession).Status -eq 'Running')
Remove-ItemProperty $tcpKey -Name Encryption
& "$dir\xntsrv-register.exe" --disable=tcp | Out-Null
Check 'xntsrv-register --disable=tcp disables it again' ((Get-Service XNTsrvTCP).StartType -eq 'Disabled')

$lines = @(& "$dir\xntsrv.exe" --dry-run --no-auth)
Check "launcher finds its server: $($lines[0])" ($lines[0] -like "`"$dir\xntsrv-server.exe`" :0 *")
# It names the audio server it would start, unless one already runs (the
# Session service may have started the X server, and audio with it, by now).
# Judged by what the launcher answered, since the Session service may be
# starting one at this very moment: a check for the process taken before or
# after the dry run can disagree with it.
if ($lines.Count -eq 1) {
    Check 'launcher leaves a running audio server be' ($null -ne (Get-Process pulseaudio -ErrorAction SilentlyContinue))
} else {
    Check "launcher would start the audio server: $($lines[1])" ($lines[1] -like "`"$dir\audio\bin\pulseaudio.exe`" -n *")
}

# The Session service starts the server for whoever is logged in.  A CI runner
# may have no logged-in session for it to find; then start the server the way
# the Start menu shortcut does.  Either way, talk to it with one of the X
# clients it ships: with the cookie, then without.
foreach ($second in 1..15) {
    if (Get-Process xntsrv-server -ErrorAction SilentlyContinue) { break }
    Start-Sleep -Seconds 1
}
$byService = $null -ne (Get-Process xntsrv-server -ErrorAction SilentlyContinue)
if ($byService) {
    Write-Output 'the Session service started the server'
} else {
    Write-Output 'no server from the Session service (no logged-in session here?); starting it by hand'
    & "$dir\xntsrv.exe"
}
Start-Sleep -Seconds 10
Check 'server is running' ($null -ne (Get-Process xntsrv-server -ErrorAction SilentlyContinue))
$env:XAUTHORITY = Join-Path $env:LOCALAPPDATA 'XNTsrv\Xauthority'
$info = & "$dir\xwininfo.exe" -root -display 127.0.0.1:0 2>&1 | Out-String
Check 'an X client can query the server' ($info -match 'Width: \d+')
# The appearance helper, started with the server, has published the Windows
# settings as X resources; read them back the way any X program would.
Check 'appearance helper is running' ($null -ne (Get-Process xntsrv-appearance -ErrorAction SilentlyContinue))
$resources = & "$dir\xrdb.exe" -display 127.0.0.1:0 -query 2>&1 | Out-String
Write-Output ($resources.Trim() -split "`r?`n" | Select-Object -First 4)
Check 'display scale published (Xft.dpi)' ($resources -match 'Xft\.dpi:\s+\d+')
Check 'pointer size published (Xcursor.size)' ($resources -match 'Xcursor\.size:\s+\d+')
Check 'terminal colours published' ($resources -match '\*color1:\s+#[0-9a-f]{6}' -and $resources -match 'XTerm\*background:\s+#[0-9a-f]{6}')
Check 'pointer scheme published (Xcursor.theme)' ($resources -match 'Xcursor\.theme:\s+XNTsrv')
# The user's key for the encrypted routes, made with the server: 32 bytes.
$userKey = Get-Item (Join-Path $env:LOCALAPPDATA 'XNTsrv\user-key') -ErrorAction SilentlyContinue
Check 'the user key for the encrypted routes exists (32 bytes)' ($userKey -and $userKey.Length -eq 32)
$themeDir = Join-Path $env:LOCALAPPDATA 'XNTsrv\share\icons\XNTsrv'
Check 'pointer scheme converted into the user data folder' ((Test-Path "$themeDir\index.theme") -and (Get-ChildItem "$themeDir\cursors" -ErrorAction SilentlyContinue).Count -ge 40)
$gtkDir = Join-Path $env:LOCALAPPDATA 'XNTsrv\share\themes\XNTsrv'
Check 'GTK themes written with generated colours' ((Test-Path "$gtkDir\gtk-3.0\gtk.css") -and (Test-Path "$gtkDir\gtk-2.0\gtkrc") -and ((Get-Content "$gtkDir\gtk-3.0\colors.css" -Raw) -match '@define-color xnt_selection #[0-9a-f]{6};') -and ((Get-Content "$gtkDir\gtk-2.0\colors.rc" -Raw) -match 'gtk-color-scheme'))
Check 'terminal font and size published' ($resources -match 'XTerm\*faceSize:\s+\d+' -and $resources -match 'XTerm\*geometry:\s+\d+x\d+')
Write-Output "what the helper reads from this machine: $((& "$dir\xntsrv-appearance.exe" --print) -join ', ')"
# The audio server started with it, answers with its cookie, and refuses without.
Check 'audio server is running' ($null -ne (Get-Process pulseaudio -ErrorAction SilentlyContinue))
$pactl = "$dir\audio\bin\pactl.exe"
$env:PULSE_COOKIE = Join-Path $env:LOCALAPPDATA 'XNTsrv\pulse-cookie'
$pinfo = & $pactl -s tcp:127.0.0.1:4713 info 2>&1 | Out-String
Write-Output ($pinfo.Trim() -split "`r?`n" | Select-Object -First 3)
Check 'an audio client with the cookie is served' ($pinfo -match 'Server Name:\s+pulseaudio')
Check 'there is an output to play to' ($pinfo -match 'Default Sink:\s+\S+')
$env:PULSE_COOKIE = Join-Path $env:TEMP 'no-such-cookie'
$pinfo = & $pactl -s tcp:127.0.0.1:4713 info 2>&1 | Out-String
Check 'an audio client without the cookie is refused' ($pinfo -notmatch 'Server Name:')
Remove-Item Env:PULSE_COOKIE
$plog = Join-Path $env:LOCALAPPDATA 'XNTsrv\audio\pulseaudio.log'
if (Test-Path $plog) { Write-Output '--- pulseaudio.log'; Get-Content $plog -Tail 15 }

# Why a client without the cookie got in: the cookie file and the servers,
# what the client saw, the server's own list of hosts it admits without a
# cookie (asked with the cookie), X0.hosts beside it, and what the server made
# of its cookie file each time it loaded it (a line our build adds to its log).
function CookieDiagnostics([string] $info) {
    $real = Join-Path $env:LOCALAPPDATA 'XNTsrv\Xauthority'
    $cookie = Get-Item $real -ErrorAction SilentlyContinue
    Write-Output "  cookie file: $(if ($cookie) { "$($cookie.Length) bytes, written $($cookie.LastWriteTime.ToString('HH:mm:ss.fff'))" } else { 'missing' }); servers: $(@(Get-Process xntsrv-server -ErrorAction SilentlyContinue | ForEach-Object { "$($_.Id) started $($_.StartTime.ToString('HH:mm:ss.fff'))" }) -join ', ')"
    Write-Output "  client got: $(($info -split "`r?`n" | Select-Object -First 3) -join ' / ')"
    $hosts = & { $env:XAUTHORITY = $real; $env:DISPLAY = '127.0.0.1:0'; & "$dir\xhost.exe" 2>&1 } | Out-String
    Write-Output "  xhost: $(($hosts.Trim() -split "`r?`n") -join ' / ')"
    Write-Output "  X0.hosts beside the server: $(if (Test-Path "$dir\X0.hosts") { (Get-Content "$dir\X0.hosts") -join ', ' } else { 'none' })"
    $log = Join-Path $env:TEMP 'XNTsrv.0.log'
    if (Test-Path $log) {
        Select-String -Path $log -Pattern 'Authorization file|authorization file' | ForEach-Object { "  server log: $($_.Line)" }
        Write-Output '  server log, last lines:'; Get-Content $log -Tail 12 | ForEach-Object { "    $_" }
    }
}

# Without the cookie nobody gets in, whichever name this computer is reached by.
$env:XAUTHORITY = Join-Path $env:TEMP 'no-such-cookie'
foreach ($address in '127.0.0.1:0', 'localhost:0', '[::1]:0') {
    $info = & "$dir\xwininfo.exe" -root -display $address 2>&1 | Out-String
    $refused = $info -notmatch 'Width: \d+'
    Check "a client without the cookie is refused at $address" $refused
    if (-not $refused) { CookieDiagnostics $info }
}
# What the server made of its cookie file each time it loaded it (a line our
# build adds to its log), whether or not the checks above passed.
$serverLog = Join-Path $env:TEMP 'XNTsrv.0.log'
if (Test-Path $serverLog) {
    Select-String -Path $serverLog -Pattern 'Authorization file|authorization file' | ForEach-Object { "server log: $($_.Line)" }
}
# The server's own window manager and clipboard connect to it as clients.  If
# they were refused it would give up after about 25 seconds, so see it outlive that.
$started = (Get-Process xntsrv-server -ErrorAction SilentlyContinue | Select-Object -First 1).StartTime
while ($started -and ((Get-Date) - $started).TotalSeconds -lt 40) { Start-Sleep -Seconds 1 }
Check 'server still running after its own clients connected' ($null -ne (Get-Process xntsrv-server -ErrorAction SilentlyContinue))
Write-Output "server product name: $((Get-Item "$dir\xntsrv-server.exe").VersionInfo.ProductName)"

# Until the condition holds, for at most that many seconds.
function WaitFor([scriptblock] $condition, [int] $seconds) {
    foreach ($i in 1..$seconds) { if (& $condition) { return $true }; Start-Sleep -Seconds 1 }
    return [bool](& $condition)
}

# The TCP service serves :0 and every display given to a user, each on
# 6000+N of this computer's network addresses.  A made-up user with display 5
# stands in for a second user.
$displays = 'HKLM:\SOFTWARE\XNTsrv\Displays'
$fake = 'S-1-5-21-0-0-0-4242'
if (-not (Test-Path $displays)) { New-Item $displays -Force | Out-Null }
New-ItemProperty $displays -Name $fake -Value 5 -PropertyType DWord -Force | Out-Null
& "$dir\xntsrv-register.exe" --enable=tcp | Out-Null
Check 'xntsrv-register --enable=tcp starts the TCP service' (WaitFor { (Get-Service XNTsrvTCP).Status -eq 'Running' } 15)
$tcpPid = (Get-CimInstance Win32_Service -Filter "Name='XNTsrvTCP'").ProcessId
function TcpListening([int] $port) { $null -ne (Get-NetTCPConnection -State Listen -LocalPort $port -OwningProcess $tcpPid -ErrorAction SilentlyContinue) }
Check 'the TCP service listens for display :0 (6000)' (WaitFor { TcpListening 6000 } 15)
Check 'the TCP service listens for a display given to a user (:5, 6005)' (WaitFor { TcpListening 6005 } 15)
$ip = (Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress -ne '127.0.0.1' -and $_.AddressState -eq 'Preferred' -and $_.IPAddress -notlike '169.254.*' } | Select-Object -First 1).IPAddress
if ($ip) {
    $env:XAUTHORITY = Join-Path $env:LOCALAPPDATA 'XNTsrv\Xauthority'
    # Encryption is enforced unless the route says otherwise (TCP\Encryption).
    $tcpKey = 'HKLM:\SOFTWARE\XNTsrv\TCP'
    if (-not (Test-Path $tcpKey)) { New-Item $tcpKey -Force | Out-Null }
    function SetEncryption($value) {
        if ($null -eq $value) { Remove-ItemProperty $tcpKey -Name Encryption -ErrorAction SilentlyContinue }
        else { New-ItemProperty $tcpKey -Name Encryption -Value $value -PropertyType DWord -Force | Out-Null }
    }
    $info = & "$dir\xwininfo.exe" -root -display "${ip}:0" 2>&1 | Out-String
    Check "encryption enforced (the default): an unencrypted X client is refused at ${ip}:0" ($info -notmatch 'Width: \d+')
    SetEncryption 1
    $info = & "$dir\xwininfo.exe" -root -display "${ip}:0" 2>&1 | Out-String
    Check "encryption optional (1): an unencrypted X client reaches the server through the TCP service at ${ip}:0" ($info -match 'Width: \d+')
    if ($Probe -and (Test-Path $Probe)) {
        $out = & $Probe $ip 6000 2>&1 | Out-String
        Check 'encryption optional (1): an encrypted one too' ($LASTEXITCODE -eq 0 -and $out -match 'X server: Success')
        SetEncryption 0
        $null = & $Probe $ip 6000 2>&1
        Check 'encryption disabled (0): an encrypted client is refused' ($LASTEXITCODE -eq 2)
        $info = & "$dir\xwininfo.exe" -root -display "${ip}:0" 2>&1 | Out-String
        Check 'encryption disabled (0): an unencrypted one gets through' ($info -match 'Width: \d+')
    }
    SetEncryption $null
    if ($Probe -and (Test-Path $Probe)) {
        # Encrypted: TLS 1.3 with this user's key, as the bridge does it.
        $out = & $Probe $ip 6000 2>&1 | Out-String
        Write-Output ($out.Trim())
        Check "an encrypted X client (TLS with the user key) reaches the server at ${ip}:6000" ($LASTEXITCODE -eq 0 -and $out -match 'X server: Success')
        Check 'the encrypted connection uses the hybrid key exchange (X25519MLKEM768)' ($out -match 'X25519MLKEM768')
        $null = & $Probe $ip 6000 --other-key 2>&1
        Check 'an encrypted client with another key is refused' ($LASTEXITCODE -eq 2)
        # The key, not the port, says whose display: 6005 is the made-up
        # user's, but this user's key leads to this user's display.
        $out = & $Probe $ip 6005 2>&1 | Out-String
        Check "an encrypted client reaches its key's display whatever port it uses (${ip}:6005)" ($LASTEXITCODE -eq 0 -and $out -match 'X server: Success')
    } else {
        Write-Output 'skipped the encrypted checks: no xntsrv-tls-probe.exe given'
    }
} else {
    Write-Output 'skipped the TCP relay check: no network address'
}
& "$dir\xntsrv-register.exe" --disable=tcp | Out-Null
Remove-ItemProperty $displays -Name $fake
# The log is XNTsrv.0.log from a build of this repository, VCXSrv.0.log from the upstream release.
foreach ($log in 'XNTsrv.0.log', 'VCXSrv.0.log') {
    if (Test-Path "$env:TEMP\$log") { Write-Output "--- $log"; Get-Content "$env:TEMP\$log" -Tail 15 }
}

# The Session service owns the servers it starts: it starts them again when
# they end, and ends them when it stops.
function ServerIds { @(Get-Process xntsrv-server -ErrorAction SilentlyContinue | ForEach-Object { $_.Id }) }
# The server's process ID when exactly one runs, else $null.  Read once, so a
# server ending between two looks cannot leave an empty list to index.
function OneServer { $ids = ServerIds; if (@($ids).Count -eq 1) { @($ids)[0] } else { $null } }
if ($byService) {
    $first = Get-Process xntsrv-server | Select-Object -First 1

    # It gave the user a display of their own, kept under their SID; the only
    # user here gets the first one.
    $owner = (Get-CimInstance Win32_Process -Filter "ProcessId=$($first.Id)" | Invoke-CimMethod -MethodName GetOwnerSid).Sid
    $given = (Get-ItemProperty 'HKLM:\SOFTWARE\XNTsrv\Displays' -ErrorAction SilentlyContinue).$owner
    Check "the Session service gave the logged-in user a display (:$given)" ($given -eq 0)

    # Starting XNTsrv again in the same session (the Start menu, say) finds
    # the display already served there and leaves it be.
    if ((Get-Process -Id $PID).SessionId -eq $first.SessionId) {
        & "$dir\xntsrv.exe"
        $again = $LASTEXITCODE
        Start-Sleep -Seconds 5
        Check 'a second start in the same session exits 0 and adds no server' ($again -eq 0 -and (OneServer) -eq $first.Id)
    } else {
        Write-Output 'skipped the second-start check: the server runs in another session than this test'
    }

    Stop-Process -Id $first.Id -Force
    Check 'the Session service starts the server again after it ends' (WaitFor { $id = OneServer; $null -ne $id -and $id -ne $first.Id } 30)

    Stop-Service XNTsrvSession
    Check 'stopping the Session service ends the server and its helpers' (WaitFor {
        -not (Get-Process xntsrv-server, xntsrv-appearance, pulseaudio, xntsrvw -ErrorAction SilentlyContinue) } 15)
    Start-Service XNTsrvSession
    Check 'starting the Session service starts the server' (WaitFor { (ServerIds).Count -eq 1 } 30)

    # A cookie file with no cookie in it (a write cut short) would let local
    # clients in without one; the launcher replaces it.
    Stop-Service XNTsrvSession
    if (-not (WaitFor { (ServerIds).Count -eq 0 } 15)) {
        Write-Output "  note: a server still runs before the cookie file is emptied: $((ServerIds) -join ', ')"
    }
    $cookiePath = Join-Path $env:LOCALAPPDATA 'XNTsrv\Xauthority'
    Set-Content -Path $cookiePath -Value $null -NoNewline
    Start-Service XNTsrvSession
    $null = WaitFor { (ServerIds).Count -eq 1 } 30
    Start-Sleep -Seconds 5
    Check 'an empty cookie file is replaced by a real one' ((Get-Item $cookiePath).Length -ge 44)
    $env:XAUTHORITY = Join-Path $env:TEMP 'no-such-cookie'
    $info = & "$dir\xwininfo.exe" -root -display 127.0.0.1:0 2>&1 | Out-String
    $refused = $info -notmatch 'Width: \d+'
    Check 'after that, a client without the cookie is still refused at 127.0.0.1:0' $refused
    if (-not $refused) { CookieDiagnostics $info }
    $env:XAUTHORITY = $cookiePath

    # A cookie holding the bytes Windows' text mode mangles (0x1A ends the
    # file, 0x0D 0x0A shrinks) is still read whole: once, read as no entry,
    # it let local clients in without a cookie.
    Stop-Service XNTsrvSession
    $null = WaitFor { (ServerIds).Count -eq 0 } 15
    $magic = [Text.Encoding]::ASCII.GetBytes('MIT-MAGIC-COOKIE-1')
    $secret = [byte[]](0x1A, 0x0D, 0x0A, 0x1A, 0x41, 0x0D, 0x0A, 0x00, 0xFF, 0x1A, 0x10, 0x20, 0x0D, 0x0A, 0x1A, 0x7F)
    [IO.File]::WriteAllBytes($cookiePath, [byte[]](0xFF, 0xFF, 0, 0, 0, 0, 0, 18) + $magic + [byte[]](0, 16) + $secret)
    Start-Service XNTsrvSession
    $null = WaitFor { (ServerIds).Count -eq 1 } 30
    Start-Sleep -Seconds 5
    $env:XAUTHORITY = Join-Path $env:TEMP 'no-such-cookie'
    $info = & "$dir\xwininfo.exe" -root -display 127.0.0.1:0 2>&1 | Out-String
    $refused = $info -notmatch 'Width: \d+'
    Check 'a cookie with bytes 0x1A and 0x0D 0x0A in it: a client without it is refused at 127.0.0.1:0' $refused
    if (-not $refused) { CookieDiagnostics $info }
    $env:XAUTHORITY = $cookiePath
    $info = & "$dir\xwininfo.exe" -root -display 127.0.0.1:0 2>&1 | Out-String
    Check 'a cookie with bytes 0x1A and 0x0D 0x0A in it: a client with it is served' ($info -match 'Width: \d+')
    Remove-Item $cookiePath

    # A server it did not start is left alone, and none is added beside it.
    Stop-Service XNTsrvSession
    $null = WaitFor { (ServerIds).Count -eq 0 } 15
    & "$dir\xntsrv.exe"
    $null = WaitFor { (ServerIds).Count -eq 1 } 15
    $own = Get-Process xntsrv-server -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($own -and $own.SessionId -eq $first.SessionId) {
        Start-Service XNTsrvSession
        Start-Sleep -Seconds 8
        Check 'the Session service leaves a server it did not start alone' ((OneServer) -eq $own.Id)
    } else {
        Write-Output 'skipped the left-alone check: a server started here runs in another session than the service uses'
        Start-Service XNTsrvSession
    }
} else {
    Write-Output 'skipped the Session service ownership checks: it found no logged-in session'
}

# _?= makes the uninstaller run in place and wait, so its own file stays behind.
Check 'uninstall exits 0' ((Run "$dir\uninstall.exe" @('/S', "_?=$dir")) -eq 0)
Check 'service removed' ($null -eq (ServiceState))
Check 'the uninstaller closed the running server' ($null -eq (Get-Process xntsrv-server -ErrorAction SilentlyContinue))
Check 'the appearance helper ended with it' ($null -eq (Get-Process xntsrv-appearance -ErrorAction SilentlyContinue))
Check 'the audio server ended with it' ($null -eq (Get-Process pulseaudio -ErrorAction SilentlyContinue))
Check 'program files removed' (-not (Test-Path "$dir\xntsrv-server.exe"))
Check 'Start menu group removed' (-not (Test-Path $startMenu))
Check 'Apps entry removed' (-not (Test-Path $uninstKey))
Check 'firewall rule removed' ($null -eq (Get-NetFirewallRule -DisplayName 'XNTsrv server (block inbound)' -ErrorAction SilentlyContinue))
Check 'registration removed' (-not (Test-Path 'HKLM:\SOFTWARE\XNTsrv'))

if ($script:failures -gt 0) { throw "$($script:failures) installer check(s) failed" }
Write-Output 'all installer checks passed'
# The refused client above left a non-zero exit code behind; the checks decide the result.
exit 0
