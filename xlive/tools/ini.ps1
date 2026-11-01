# Set-IniValue <file> <section> <key> <value>: sets key=value inside [section], keeping comments elsewhere.
# Adds the key (and the section) when missing. Keeps a trailing "; comment" on the line. Writes plain ASCII.
function Set-IniValue([string]$File, [string]$Section, [string]$Key, [string]$Value) {
    $lines = [System.Collections.Generic.List[string]]::new()
    if (Test-Path $File) { foreach ($l in [IO.File]::ReadAllLines($File)) { $lines.Add($l) } }
    $sec = -1; $end = $lines.Count; $done = $false
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $t = $lines[$i].Trim()
        if ($t -match '^\[(.+)\]$') {
            if ($sec -ge 0) { $end = $i; break }
            if ($Matches[1] -ieq $Section) { $sec = $i }
            continue
        }
        if ($sec -ge 0 -and $t -match "^$([regex]::Escape($Key))\s*=") {
            $comment = if ($lines[$i] -match '(\s+;.*)$') { $Matches[1] } else { '' }
            $lines[$i] = "$Key=$Value$comment"; $done = $true; break
        }
    }
    if (-not $done) {
        if ($sec -lt 0) { $lines.Add("[$Section]"); $lines.Add("$Key=$Value") }
        else {
            while ($end -gt $sec + 1 -and $lines[$end - 1].Trim() -eq '') { $end-- }
            $lines.Insert($end, "$Key=$Value")
        }
    }
    [IO.File]::WriteAllLines($File, $lines, [Text.Encoding]::ASCII)
}
