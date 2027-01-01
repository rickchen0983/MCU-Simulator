# 在 Keil µVision 的除錯器清單加入「MCU 模擬器」;-Remove 移除。修改前會先備份 TOOLS.INI。
param([string]$Keil = 'C:\Keil_v5', [switch]$Remove)
$ErrorActionPreference = 'Stop'
$ini = Join-Path $Keil 'TOOLS.INI'
$dll = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\build\native-msvc\mcusim_keil.dll'))
if (-not (Test-Path $ini)) { throw "找不到 $ini,請用 -Keil 指定 Keil 的安裝資料夾" }
if (-not $Remove -and -not (Test-Path $dll)) { throw "找不到 $dll,請先執行 MCUSimulator\keil\build.cmd" }
if (Get-Process UV4 -ErrorAction SilentlyContinue) { throw '請先關閉 Keil µVision:它結束時可能會覆寫 TOOLS.INI' }

# 以 Latin-1 讀寫,保留檔案中原有的每一個位元組;新增的中文名稱使用系統編碼(µVision 不是 Unicode 程式)
$raw = [Text.Encoding]::GetEncoding(28591)
[Text.Encoding]::RegisterProvider([Text.CodePagesEncodingProvider]::Instance)
$acp = [Text.Encoding]::GetEncoding([int](Get-ItemPropertyValue 'HKLM:\SYSTEM\CurrentControlSet\Control\Nls\CodePage' ACP))
$text = $raw.GetString([IO.File]::ReadAllBytes($ini))
$nl = if ($text.Contains("`r`n")) { "`r`n" } else { "`n" }
$lines = [Collections.Generic.List[string]]($text -split "`r?`n")

# 先移除舊的項目
$section = ''; $old = @{}
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match '^\[(.+?)\]') { $section = $Matches[1] }
    if ($lines[$i] -match '^(TDRV\d+)=.*mcusim_keil\.dll') { $old[$section] = $Matches[1]; $lines.RemoveAt($i); $i-- }
}
function Edit-List([string]$line, [string]$drop, [string]$add) {
    if ($line -notmatch '^(CPUDLL1=SARMCM3\.DLL\()([^)]*)(\).*)$') { return $line }
    $head, $tail = $Matches[1], $Matches[3]; $d = @($Matches[2] -split ',' | Where-Object { $_ -ne $drop }); if ($add) { $d += $add }
    "$head$($d -join ',')$tail"
}
$done = @()
foreach ($want in 'ARM', 'ARMADS') {
    $start = $lines.FindIndex([Predicate[string]] { param($l) $l -eq "[$want]" }); if ($start -lt 0) { continue }
    $end = $start + 1; while ($end -lt $lines.Count -and $lines[$end] -notmatch '^\[') { $end++ }
    $last = -1; $max = -1
    for ($i = $start; $i -lt $end; $i++) { if ($lines[$i] -match '^TDRV(\d+)=') { $last = $i; $max = [Math]::Max($max, [int]$Matches[1]) } }
    $key = if ($Remove) { '' } else { "TDRV$($max + 1)" }
    for ($i = $start; $i -lt $end; $i++) { $lines[$i] = Edit-List $lines[$i] $old[$want] $key }
    if ($key) { $lines.Insert($last + 1, "$key=" + $raw.GetString($acp.GetBytes("$dll(`"MCU 模擬器`")"))); $done += "[$want] $key" }
}
$new = $lines -join $nl
if ($new -eq $text) { '不需要變更。'; return }
$backup = "$ini.$(Get-Date -Format yyyyMMdd-HHmmss).bak"
Copy-Item $ini $backup
[IO.File]::WriteAllBytes($ini, $raw.GetBytes($new))
"已備份原檔:$backup"
if ($Remove) { '已移除「MCU 模擬器」。' } else { "已加入「MCU 模擬器」:$($done -join '、')" }
