<#
team.ps1: one git worktree + branch per teammate (Branch, 2026-11-08; Chris approved 2026-11-08).

  powershell -ExecutionPolicy Bypass -File "D:\Lost Planet Combined\work\merge\team.ps1" new    -Name Stride3
  powershell -ExecutionPolicy Bypass -File "D:\Lost Planet Combined\work\merge\team.ps1" list
  powershell -ExecutionPolicy Bypass -File "D:\Lost Planet Combined\work\merge\team.ps1" update -Name Stride3
  powershell -ExecutionPolicy Bypass -File "D:\Lost Planet Combined\work\merge\team.ps1" remove -Name Stride3 [-Force] [-KeepBranch]
  powershell -ExecutionPolicy Bypass -File "D:\Lost Planet Combined\work\merge\team.ps1" path   -Name Stride3

new     git worktree add -b team/<name-lower> <wt> main, then copies in the gitignored pieces a build / the tools need
        (MinHook's *.c, the Steamworks SDK, merge\golden, the big function-map dumps), prints the build commands.
        Default <wt> = D:\Lost Planet Combined\work-<Name>: a DIRECT child of the project folder, because every Python
        tool finds game\, source-files\, tools\ as the parent of its work folder (mtlib.ROOT, scenarios\lib.ROOT,
        lp1door.ROOT, mergelib.ROOT, convert_all ...). Under work\scratch\wt\<Name> they would look in
        work\scratch\wt\game\... instead. -Path overrides (it warns when the parent isn't the project folder).
        An existing team/<name> branch without a worktree (remove -KeepBranch) is checked out again.
list    every team/* branch: worktree, commits ahead of / behind main, uncommitted files, last commit.
update  merges main into the branch, in the teammate's worktree (refuses with uncommitted changes there). On a
        conflict the merge is left open in the worktree, files listed: fix, git add, git commit (or git merge --abort).
remove  git worktree remove + git branch -d. Refuses when the branch has commits main doesn't have, or the worktree
        has uncommitted changes, unless -Force. -KeepBranch removes only the worktree.
path    prints the worktree folder (for scripts).

Never touches the main checkout's files, index or branch. Never pushes. Stops when work\STOP exists.
#>
param(
    [Parameter(Position = 0)][ValidateSet("new", "list", "update", "remove", "path", "help")][string]$Command = "help",
    [string]$Name,
    [string]$Path,
    [string]$Base = "main",
    [switch]$Force,
    [switch]$KeepBranch,
    [switch]$NoExtras
)
$ErrorActionPreference = "Stop"

# the main checkout, also when this script is run from a teammate's worktree (its merge\ is a copy of this file)
$common = (& git -C $PSScriptRoot rev-parse --path-format=absolute --git-common-dir).Trim()
if ($LASTEXITCODE -ne 0 -or -not $common) { throw "team.ps1: $PSScriptRoot is not inside the work repo" }
$Work = [IO.Path]::GetFullPath((Split-Path $common -Parent))      # D:\Lost Planet Combined\work
$Root = Split-Path $Work -Parent                                  # D:\Lost Planet Combined

function Stop-IfRequested([string]$where) {
    if (Test-Path (Join-Path $Work "STOP")) { Write-Host "STOP file found ($Work\STOP): stopping cleanly before $where"; exit 3 }
}

function G {
    # G <folder> <git args...>: git in a folder; returns stdout lines; throws on failure. A plain function on purpose:
    # its -b / --porcelain arguments must reach git, not PowerShell's parameter binder.
    $Dir = $args[0]
    $GitArgs = @($args | Select-Object -Skip 1)
    $out = & git -C $Dir @GitArgs
    if ($LASTEXITCODE -ne 0) { throw ("git {0} failed ({1})" -f ($GitArgs -join " "), $LASTEXITCODE) }
    return $out
}

function Branch-Of([string]$n) {
    if ($n -notmatch '^[A-Za-z][A-Za-z0-9]*(-[A-Za-z0-9]+)*$') { throw "bad -Name '$n' (letters/digits, e.g. Stride3 or demo-a)" }
    return "team/" + $n.ToLower()
}

function Worktrees {
    # [ {path, branch, head} ] from git worktree list --porcelain
    $list = @(); $cur = $null
    foreach ($l in (G $Work worktree list --porcelain)) {
        if ($l -like "worktree *") { if ($cur) { $list += $cur }; $cur = [ordered]@{ path = [IO.Path]::GetFullPath($l.Substring(9)); branch = ""; head = "" } }
        elseif ($l -like "HEAD *") { $cur.head = $l.Substring(5) }
        elseif ($l -like "branch *") { $cur.branch = $l.Substring(7) -replace '^refs/heads/', '' }
    }
    if ($cur) { $list += $cur }
    return $list
}

function Has-Ref([string]$ref) {
    & git -C $Work rev-parse --verify -q "refs/heads/$ref" *> $null
    return ($LASTEXITCODE -eq 0)
}

function Copy-Ignored([string]$wt, [bool]$full = (-not $NoExtras)) {
    # the gitignored files of the main checkout that a build / the tools need (copied only when missing; they stay
    # ignored in the worktree, so it stays clean). Same idea as mergelib.prepare_worktree (gate's worktree).
    $sets = @("dll/third_party")                                   # MinHook src\*.c (".gitignore: *.c"): C1083 without
    if ($full) {
        $sets += @("third_party", "merge/golden",                  # Steamworks SDK (xlive Steam backend); HUD known-good images
                   "function-map/calls.csv", "function-map/vtables_raw.csv", "function-map/dti_vtables.csv",
                   "structure/props_raw.csv", "structure/lp1/dti_vtables.csv")
    }
    $n = 0; $bytes = 0
    $files = & git -C $Work ls-files --others --ignored --exclude-standard -- @sets
    foreach ($f in $files) {
        if (-not $f -or $f -match '__pycache__') { continue }
        $src = Join-Path $Work $f
        $dst = Join-Path $wt $f
        if ((Test-Path -LiteralPath $src -PathType Leaf) -and -not (Test-Path -LiteralPath $dst)) {
            $d = Split-Path $dst -Parent
            if (-not (Test-Path -LiteralPath $d)) { New-Item -ItemType Directory -Force -Path $d | Out-Null }
            Copy-Item -LiteralPath $src -Destination $dst
            $n++; $bytes += (Get-Item -LiteralPath $src).Length
        }
    }
    return "{0} gitignored files copied ({1:N1} MB)" -f $n, ($bytes / 1MB)
}

function Build-Help([string]$wt, [string]$branch, [string]$name) {
    $bat = Join-Path $wt "dll\build.bat"
    @"

Worktree : $wt
Branch   : $branch (from $Base)

Build (from PowerShell; the output folder is relative to the worktree's dll\, inside its gitignored dll\build):
  & "$bat"                       # -> $wt\dll\build\dinput8.dll
  & "$bat" build\split split     # -> $wt\dll\build\split (host dinput8.dll + lpc_game.dll)Install into YOUR copy (never game\LP2):
  powershell -ExecutionPolicy Bypass -File "$wt\gamecopy\install_build.ps1" -Build "$wt\dll\build" -Copy LP2<x>
Python tools: run the worktree's own copy, e.g.  python "$wt\lp1-port\lp1_doors.py" ... --out <your copy>
Commit on your branch (small commits, normal messages, Co-Authored-By trailer); never push, never touch main:
  git -C "$wt" add <files>
  git -C "$wt" commit -m "<what> ($name)"
Get main's newest commits:   powershell -ExecutionPolicy Bypass -File "$Work\merge\team.ps1" update -Name $name
When done, tell the lead:    python "$Work\merge\gate.py" $name      (merges $branch into main in a gate worktree)
"@
}

function Show-Help { Get-Content $PSCommandPath -TotalCount 26 | Select-Object -Skip 1 | Where-Object { $_ -ne "#>" } }

switch ($Command) {
    "help" { Show-Help }

    "path" {
        $b = Branch-Of $Name
        $w = Worktrees | Where-Object { $_.branch -eq $b } | Select-Object -First 1
        if (-not $w) { throw "no worktree has $b checked out" }
        $w.path
    }

    "new" {
        Stop-IfRequested "new"
        if (-not $Name) { throw "new needs -Name <Teammate>" }
        $b = Branch-Of $Name
        if (-not $Path) { $Path = Join-Path $Root ("work-" + $Name) }
        $Path = [IO.Path]::GetFullPath($Path)
        if ((Split-Path $Path -Parent) -ne $Root) {
            Write-Warning "$Path is not a direct child of $Root : Python tools there will look for game\ / source-files\ in $(Split-Path $Path -Parent)"
        }
        if ($Path.TrimEnd('\') -ieq $Work.TrimEnd('\')) { throw "refusing: that is the main checkout" }
        if (Test-Path -LiteralPath $Path) { throw "$Path already exists (team.ps1 list; remove it first or pick -Path)" }
        $taken = Worktrees | Where-Object { $_.branch -eq $b }
        if ($taken) { throw "$b is already checked out in $($taken.path)" }
        & git -C $Work rev-parse --verify -q "$Base^{commit}" *> $null
        if ($LASTEXITCODE -ne 0) { throw "base '$Base' not found" }
        if (Has-Ref $b) {
            Write-Host "branch $b exists: checking it out in a new worktree (its commits are kept)"
            G $Work worktree add $Path $b | Out-Host
        } else {
            G $Work worktree add -b $b $Path $Base | Out-Host
        }
        Write-Host (Copy-Ignored $Path)
        $st = G $Path status --porcelain
        if ($st) { Write-Warning "worktree not clean after the copy:`n$($st -join "`n")" }
        Build-Help $Path $b $Name
    }

    "list" {
        $wts = Worktrees
        $branches = G $Work for-each-ref --format="%(refname:short)" refs/heads/team/
        if (-not $branches) { Write-Host "no team/* branches"; break }
        "{0,-22} {1,6} {2,7} {3,6}  {4,-44} {5}" -f "branch", "ahead", "behind", "dirty", "worktree", "last commit"
        foreach ($b in $branches) {
            $ab = (G $Work rev-list --left-right --count "$Base...$b") -split '\s+'
            $w = $wts | Where-Object { $_.branch -eq $b } | Select-Object -First 1
            $dirty = "-"
            if ($w) { $dirty = @(G $w.path status --porcelain).Where({ $_ }).Count }
            $last = (G $Work log -1 --format="%h %cr: %s" $b)
            if ($last.Length -gt 70) { $last = $last.Substring(0, 70) }
            "{0,-22} {1,6} {2,7} {3,6}  {4,-44} {5}" -f $b, $ab[1], $ab[0], $dirty, ($(if ($w) { $w.path } else { "(no worktree)" })), $last
        }
    }

    "update" {
        Stop-IfRequested "update"
        if (-not $Name) { throw "update needs -Name <Teammate>" }
        $b = Branch-Of $Name
        $w = Worktrees | Where-Object { $_.branch -eq $b } | Select-Object -First 1
        if (-not $w) { throw "no worktree has $b checked out (team.ps1 new -Name $Name)" }
        $st = @(G $w.path status --porcelain --untracked-files=no).Where({ $_ })
        if ($st.Count) { throw "uncommitted changes in $($w.path): commit them on $b first`n$($st -join "`n")" }
        $behind = (G $Work rev-list --count "$b..$Base").Trim()
        if ($behind -eq "0") { Write-Host "$b already has everything in $Base"; break }
        Write-Host "merging $behind commit(s) of $Base into $b in $($w.path)"
        & git -C $w.path merge --no-edit $Base
        if ($LASTEXITCODE -ne 0) {
            $u = G $w.path diff --name-only --diff-filter=U
            Write-Host "`nCONFLICT merging $Base into $b. Files:"
            $u | ForEach-Object { Write-Host "  $_" }
            Write-Host "Fix them in $($w.path), then: git -C `"$($w.path)`" add <files>; git -C `"$($w.path)`" commit --no-edit"
            Write-Host "or back out:            git -C `"$($w.path)`" merge --abort"
            exit 1
        }
        # MinHook always; the extras only where the worktree was made with them (new without -NoExtras)
        Write-Host (Copy-Ignored $w.path (Test-Path -LiteralPath (Join-Path $w.path "third_party")))
    }

    "remove" {
        Stop-IfRequested "remove"
        if (-not $Name) { throw "remove needs -Name <Teammate>" }
        $b = Branch-Of $Name
        $w = Worktrees | Where-Object { $_.branch -eq $b } | Select-Object -First 1
        if ((Has-Ref $b) -and -not $KeepBranch) {
            $ahead = (G $Work rev-list --count "$Base..$b").Trim()
            if ($ahead -ne "0" -and -not $Force) {
                Write-Host "refused: $b has $ahead commit(s) that $Base doesn't have:"
                G $Work log --oneline "$Base..$b" | ForEach-Object { Write-Host "  $_" }
                Write-Host "merge them first (gate.py $Name), keep the branch (-KeepBranch), or throw them away (-Force)"
                exit 1
            }
        }
        if ($w) {
            if ($w.path.TrimEnd('\') -ieq $Work.TrimEnd('\')) { throw "refusing: that is the main checkout" }
            $st = @(G $w.path status --porcelain).Where({ $_ })
            if ($st.Count -and -not $Force) {
                Write-Host "refused: $($w.path) has uncommitted changes (commit them, or -Force to throw them away):"
                $st | ForEach-Object { Write-Host "  $_" }
                exit 1
            }
            if ($Force) { G $Work worktree remove --force $w.path | Out-Host } else { G $Work worktree remove $w.path | Out-Host }
            Write-Host "removed worktree $($w.path)"
        } else { Write-Host "no worktree for $b" }
        if (-not $KeepBranch -and (Has-Ref $b)) {
            if ($Force) { G $Work branch -D $b | Out-Host } else { G $Work branch -d $b | Out-Host }
        }
        G $Work worktree prune | Out-Null
    }
}
