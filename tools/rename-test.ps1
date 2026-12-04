<#
.SYNOPSIS
  Tests whether TotalMix FX lets an OSC client rename a channel.

.DESCRIPTION
  RME's OSC table lists "trackname" only as text TotalMix FX sends out. This script checks whether
  TotalMix FX also accepts a name sent to it. It:
    1. selects OSC page 2 (Channel Settings) and reads the current channel's name;
    2. sends a new name to /2/trackname as an OSC string;
    3. selects page 2 again and reads the name back;
    4. if the name changed, sends the old name back to put it right.
  The result is printed as plain sentences.

  Close TotalMix Access first: it listens on the same port. In TotalMix FX, OSC control must be on
  (Options > Enable OSC Control) and a Remote Controller set up as the README describes.
  The channel tested is the one TotalMix FX's OSC page 2 is on: the last channel selected there.

.EXAMPLE
  pwsh -File tools\rename-test.ps1
  pwsh -File tools\rename-test.ps1 -NewName "Vocal" -TotalMixHost 192.168.1.20
#>
param(
    [string]$TotalMixHost = "127.0.0.1",
    [int]$SendPort = 7001,     # TotalMix FX "Port incoming"
    [int]$ListenPort = 9001,   # TotalMix FX "Port outgoing"
    [string]$NewName = "Rename Test",
    [string]$Address = "/2/trackname",
    [int]$WaitMs = 1500
)

$ErrorActionPreference = "Stop"

# ---- OSC encoding ------------------------------------------------------------------------------
function ConvertTo-OscString([string]$s) {
    $bytes = [System.Text.Encoding]::UTF8.GetBytes($s)
    $len = $bytes.Length + 1
    $padded = [byte[]]::new([int]([math]::Ceiling($len / 4) * 4))
    [Array]::Copy($bytes, $padded, $bytes.Length)
    return , $padded
}

function New-OscMessage([string]$addr, [string[]]$stringArgs = @()) {
    $parts = [System.Collections.Generic.List[byte]]::new()
    $parts.AddRange((ConvertTo-OscString $addr))
    $parts.AddRange((ConvertTo-OscString ("," + ("s" * $stringArgs.Count))))
    foreach ($a in $stringArgs) { $parts.AddRange((ConvertTo-OscString $a)) }
    return , $parts.ToArray()
}

# ---- OSC decoding: returns address/text pairs for string arguments ------------------------------
function Read-OscString([byte[]]$b, [ref]$pos) {
    $start = $pos.Value
    $end = [Array]::IndexOf($b, [byte]0, $start)
    if ($end -lt 0) { throw "bad string" }
    $pos.Value = $start + [int]([math]::Ceiling(($end - $start + 1) / 4) * 4)
    return [System.Text.Encoding]::UTF8.GetString($b, $start, $end - $start)
}

function Read-OscPacket([byte[]]$b, [int]$offset, [int]$length, $out) {
    $p = $offset
    $first = Read-OscString $b ([ref]$p)
    if ($first -eq "#bundle") {
        $p = $offset + 16  # "#bundle" padded to 8, then the 8-byte time tag
        while ($p + 4 -le $offset + $length) {
            $size = ([int]$b[$p] -shl 24) -bor ([int]$b[$p + 1] -shl 16) -bor ([int]$b[$p + 2] -shl 8) -bor [int]$b[$p + 3]
            $p += 4
            Read-OscPacket $b $p $size $out
            $p += $size
        }
        return
    }
    $tags = ""
    if ($p -lt $offset + $length) { $tags = Read-OscString $b ([ref]$p) }
    foreach ($t in $tags.TrimStart(",").ToCharArray()) {
        switch ($t) {
            "s" { $out.Add([pscustomobject]@{ Address = $first; Text = (Read-OscString $b ([ref]$p)) }) }
            { $_ -in "f", "i" } { $p += 4 }
            default { return }
        }
    }
}

# ---- Network ------------------------------------------------------------------------------------
try {
    $udp = [System.Net.Sockets.UdpClient]::new($ListenPort)
} catch {
    Write-Output "Could not listen on UDP port $ListenPort. Another program has it, most likely TotalMix Access. Close it and run this again."
    exit 1
}
$udp.Client.ReceiveTimeout = 200
$target = [System.Net.IPEndPoint]::new([System.Net.Dns]::GetHostAddresses($TotalMixHost)[0], $SendPort)

function Send-Osc([string]$addr, [string[]]$stringArgs = @()) {
    $m = New-OscMessage $addr $stringArgs
    [void]$udp.Send($m, $m.Length, $target)
}

# Collects string messages for $WaitMs and returns the last text sent to $Address, or $null.
function Get-Name {
    $found = $null
    $until = [DateTime]::UtcNow.AddMilliseconds($WaitMs)
    while ([DateTime]::UtcNow -lt $until) {
        try {
            $from = [System.Net.IPEndPoint]::new([System.Net.IPAddress]::Any, 0)
            $data = $udp.Receive([ref]$from)
        } catch [System.Net.Sockets.SocketException] { continue }
        $msgs = [System.Collections.Generic.List[object]]::new()
        try { Read-OscPacket $data 0 $data.Length $msgs } catch { continue }
        foreach ($m in $msgs) { if ($m.Address -eq $Address) { $found = $m.Text } }
    }
    return $found
}

function Get-PageName {
    Send-Osc "/2"
    return Get-Name
}

try {
    Write-Output "Asking TotalMix FX at ${TotalMixHost}:$SendPort for the channel name on page 2."
    $before = Get-PageName
    if ($null -eq $before) {
        Write-Output "No name came back from TotalMix FX. Check that it is running, that Options > Enable OSC Control is on, and that a Remote Controller sends to port $ListenPort on this computer and listens on port $SendPort."
        exit 1
    }
    Write-Output "The channel is named `"$before`"."

    Write-Output "Sending the name `"$NewName`" to $Address."
    Send-Osc $Address @($NewName)
    $immediate = Get-Name
    $after = Get-PageName
    if ($null -ne $immediate) { Write-Output "Straight after sending, TotalMix FX sent the name `"$immediate`"." }
    if ($null -eq $after) {
        Write-Output "TotalMix FX did not send the name again. The result is unknown; run the test again."
        exit 1
    }
    Write-Output "Read back again, the channel is named `"$after`"."

    if ($after -eq $NewName) {
        Write-Output "Result: renaming works. TotalMix FX accepted the new name over OSC."
        Write-Output "Putting the old name `"$before`" back."
        Send-Osc $Address @($before)
        $restored = Get-PageName
        if ($restored -eq $before) { Write-Output "The old name is back." }
        else { Write-Output "The old name may not be back: TotalMix FX now says `"$restored`". Rename the channel in TotalMix FX." }
        exit 0
    }
    if ($after -eq $before) {
        Write-Output "Result: renaming does not work this way. TotalMix FX kept the old name."
        exit 2
    }
    Write-Output "Result unclear: the name changed to something else, `"$after`". Perhaps the channel shown changed during the test. Run it again."
    exit 3
} finally {
    $udp.Close()
}
