# probe_windows.ps1
# Faro: how much of your Claude plan is left, on every computer you use.
#
# Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
# Date: December 14, 2026
# SPDX-License-Identifier: GPL-2.0-only
#
# Runs on the Windows computer whose Claude account is measured: Faro feeds it to
# powershell.exe through standard input, locally or over SSH. It reads the sign-in Claude Code
# keeps on that computer, asks Anthropic for the usage of the plan and prints one line of JSON
# with percentages and reset times only. The token never leaves the computer and nothing is
# written to disk. Plain ASCII on purpose: it travels through a console pipe.
$ErrorActionPreference = 'Stop'
$o = [ordered]@{ ok = $false }
try {
  $dir = $env:CLAUDE_CONFIG_DIR
  if (-not $dir) { $dir = Join-Path ([Environment]::GetFolderPath('UserProfile')) '.claude' }
  $f = Join-Path $dir '.credentials.json'
  if (-not (Test-Path $f)) { throw 'NOLOGIN' }
  $c = (Get-Content -Raw -Encoding UTF8 $f | ConvertFrom-Json).claudeAiOauth
  if (-not $c -or -not $c.accessToken) { throw 'NOLOGIN' }
  $now = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
  if ([int64]($c.expiresAt / 1000) -lt ($now + 120)) {
    # The access token lasts a few hours. Claude Code renews it itself; this asks it to, in
    # print mode, without the user's settings or hooks and without keeping a session. It is a
    # local command: no model turn, nothing spent from the plan.
    $cl = Join-Path ([Environment]::GetFolderPath('UserProfile')) '.local\bin\claude.exe'
    if (-not (Test-Path $cl)) { $cl = (Get-Command claude -ErrorAction SilentlyContinue).Source }
    if (-not $cl) { throw 'NOCLAUDE' }
    # Under 'Stop', Windows PowerShell ends the script at the first line a program writes to its
    # error output. What counts here is the sign-in, read again below.
    Push-Location ([Environment]::GetFolderPath('UserProfile'))
    $ErrorActionPreference = 'Continue'
    try { & $cl -p '/usage' '--setting-sources=' --no-session-persistence 2>&1 | Out-Null }
    finally { $ErrorActionPreference = 'Stop'; Pop-Location }
    $c = (Get-Content -Raw -Encoding UTF8 $f | ConvertFrom-Json).claudeAiOauth
    if ([int64]($c.expiresAt / 1000) -lt $now) { throw 'EXPIRED' }
  }
  $o.plan = $c.subscriptionType
  $o.tier = $c.rateLimitTier
  if ($c.refreshTokenExpiresAt) { $o.login_ends = [int64]($c.refreshTokenExpiresAt / 1000) }
  # curl.exe, IPv4 only: with a broken IPv6 route the client waits for its whole timeout. The
  # headers go through standard input, so the token is not on a command line. The last line it
  # prints is the HTTP status.
  $head = "Authorization: Bearer $($c.accessToken)`nanthropic-beta: oauth-2025-04-20`nUser-Agent: claude-code/2.1"
  $ErrorActionPreference = 'Continue'
  $txt = @($head | & curl.exe -4 -s -S -m 20 -w '\n%{http_code}' -H '@-' 'https://api.anthropic.com/api/oauth/usage' 2>&1)
  $code = $LASTEXITCODE
  $ErrorActionPreference = 'Stop'
  if ($code -ne 0) { throw ('NET ' + (@($txt | Where-Object { $_ -isnot [string] }) -join ' ')) }
  if ($txt[-1] -eq '401' -or $txt[-1] -eq '403') { throw 'EXPIRED' }
  $txt = $txt[0..($txt.Count - 2)]
  $u = ($txt -join "`n") | ConvertFrom-Json
  if ($null -eq $u.five_hour -and $null -eq $u.seven_day) { throw ('REPLY ' + ($txt -join ' ')) }
  if ($u.five_hour) { $o.s5h = $u.five_hour.utilization; $o.s5h_reset = $u.five_hour.resets_at }
  if ($u.seven_day) { $o.week = $u.seven_day.utilization; $o.week_reset = $u.seven_day.resets_at }
  # Weekly limits of one model (Fable, for one), when the plan has them: m1_*, m2_*.
  $k = 0
  foreach ($l in @($u.limits)) {
    if ($k -ge 2 -or -not $l -or $l.kind -ne 'weekly_scoped' -or -not $l.scope.model.display_name) { continue }
    $k++
    $o["m$($k)_name"] = $l.scope.model.display_name
    $o["m$k"] = $l.percent_precise
    if ($null -eq $o["m$k"]) { $o["m$k"] = $l.percent }
    $o["m$($k)_reset"] = $l.resets_at
  }
  $o.ok = $true
} catch {
  $m = ($_.Exception.Message -replace '\s+', ' ')
  $o.error = $m.Substring(0, [Math]::Min(200, $m.Length))
}
[Console]::Out.WriteLine(($o | ConvertTo-Json -Compress))
