# Checks whether the XNTsrv TCP service is relaying network connections to
# 127.0.0.1:6000 (X), or with -Port 4713 to the audio server, or refusing
# them (an unencrypted connection while the route enforces encryption).
#
# A stand-in for the server holds the port on every address with address
# reuse, as the stock server does, and tells each client where its connection
# came from.  Connecting to this computer's network address then answers
# "from=127.0.0.1" when the service took the connection and relayed it, and
# "from=<network address>" when it went straight to the stand-in.  A refused
# connection is closed without an answer.
#
# Everything runs on one thread: a TCP connection completes before the
# listener accepts it, so the script can connect first and accept afterwards.
#
# The client speaks first, as X and PulseAudio clients do: the service waits
# for a connection's first byte to tell an encrypted one from a plain one
# before it connects onwards.
param([Parameter(Mandatory)] [ValidateSet('relayed', 'direct', 'refused')] [string] $Expect, [int] $Port = 6000)

$ip = (Get-NetIPAddress -AddressFamily IPv4 |
    Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } |
    Select-Object -First 1).IPAddress
if (-not $ip) { Write-Output 'no network address on this machine'; exit 1 }

$listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Any, $Port)
$listener.Server.SetSocketOption([Net.Sockets.SocketOptionLevel]::Socket,
    [Net.Sockets.SocketOptionName]::ReuseAddress, $true)
$listener.Start()

$want = switch ($Expect) { 'relayed' { 'from=127.0.0.1' } 'direct' { "from=$ip" } 'refused' { '(closed)' } }
$reply = ''
# The service looks at addresses and settings every few seconds, so allow for that.
foreach ($attempt in 1..15) {
    $client = $null
    try {
        $client = [Net.Sockets.TcpClient]::new($ip, $Port)
        $client.ReceiveTimeout = 3000
        $hello = [Text.Encoding]::ASCII.GetBytes("hello`n")
        $client.GetStream().Write($hello, 0, $hello.Length)

        # Wait for the connection (ours, or the service's on our behalf) to arrive.
        $deadline = (Get-Date).AddSeconds(3)
        while (-not $listener.Pending() -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 50 }
        if ($listener.Pending()) {
            $accepted = $listener.AcceptTcpClient()
            $accepted.ReceiveTimeout = 3000
            # Take the client's line first: closing with it unread would reset
            # the connection, and the client could lose the answer.
            $null = (New-Object IO.StreamReader($accepted.GetStream())).ReadLine()
            $writer = New-Object IO.StreamWriter($accepted.GetStream())
            $writer.WriteLine('from=' + $accepted.Client.RemoteEndPoint.Address)
            $writer.Flush()
            $accepted.Close()
        }
        $reply = (New-Object IO.StreamReader($client.GetStream())).ReadLine()
        if ($null -eq $reply) { $reply = '(closed)' }
    } catch {
        # A reset (the service closing at once) comes wrapped, a SocketException
        # inside an IOException inside PowerShell's own.
        $reset = $false
        for ($e = $_.Exception; $e; $e = $e.InnerException) {
            if ($e -is [Net.Sockets.SocketException] -and $e.SocketErrorCode -eq 'ConnectionReset') { $reset = $true }
        }
        $reply = if ($reset) { '(closed)' } else { "error: $($_.Exception.Message)" }
    } finally {
        if ($client) { $client.Close() }
    }
    if ($reply -eq $want) { break }
    Start-Sleep -Seconds 1
}

$listener.Stop()
if ($reply -eq $want) {
    Write-Output "$Expect ($reply via ${ip}:$Port)"
    exit 0
}
Write-Output "expected $want via $ip, got: $reply"
exit 1
