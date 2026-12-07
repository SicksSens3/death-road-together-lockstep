# TEST ONLY. Runs tests/two_copies.ps1 without getting in the owner's way:
#  - if the owner is playing (default: Hollow Knight Silksong is the foreground window), opens that game's pause
#    menu first (Esc), then the test copies start. The owner unpauses it themselves. If the game isn't the window
#    in front, nothing is pressed (an Esc there could close a menu that's already open);
#  - drops the test copies to low priority (two_copies.ps1 already puts them on the secondary monitor, unfocused).
# Usage: tests/bench.ps1 [-Pause "Hollow Knight Silksong"] <two_copies.ps1 arguments...>
param([string[]]$Pause = @("Hollow Knight Silksong"), [Parameter(ValueFromRemainingArguments = $true)] $Rest)
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class PauseKey {
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  public static uint ForegroundPid() { uint pid; GetWindowThreadProcessId(GetForegroundWindow(), out pid); return pid; }
  public static void Esc() { keybd_event(0x1B, 0x01, 0, UIntPtr.Zero); System.Threading.Thread.Sleep(60); keybd_event(0x1B, 0x01, 2, UIntPtr.Zero); }
}
"@
$games = @(Get-Process -Name $Pause -ErrorAction SilentlyContinue)
$front = [PauseKey]::ForegroundPid()
foreach ($g in $games) {
    if ($g.Id -eq $front) { [PauseKey]::Esc(); Start-Sleep -Milliseconds 400; "opened the pause menu of $($g.ProcessName)" }
    else { "$($g.ProcessName) isn't in front: left as is" }
}
# lower the test copies' priority as they appear
$lower = Start-Job -ScriptBlock {
    for ($i = 0; $i -lt 600; $i++) {
        Get-Process prog -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "*_test*" } |
            ForEach-Object { try { if ($_.PriorityClass -ne 'BelowNormal') { $_.PriorityClass = 'BelowNormal' } } catch {} }
        Start-Sleep -Milliseconds 500
    }
}
try {
    $splat = @{}; $positional = @()
    for ($i = 0; $i -lt $Rest.Count; $i++) {
        $a = "$($Rest[$i])"
        if ($a -like '-*') {
            $name = $a.TrimStart('-')
            if ($i + 1 -lt $Rest.Count -and "$($Rest[$i + 1])" -notlike '-*') { $splat[$name] = $Rest[$i + 1]; $i++ } else { $splat[$name] = $true }
        } else { $positional += $a }
    }
    & (Join-Path $PSScriptRoot 'two_copies.ps1') @splat @positional
} finally {
    Stop-Job $lower -ErrorAction SilentlyContinue; Remove-Job $lower -Force -ErrorAction SilentlyContinue
}
