param(
    [ValidateSet('Status', 'InitBranches', 'SyncBranchesFromMain', 'SetupWorktrees', 'MergeToMain', 'RemoveWorktrees')]
    [string]$Action = 'Status'
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$parentDir = Split-Path -Parent $repoRoot
$codexBranch = 'track/codex-core'
$agyBranch = 'track/agy-ui'
$codexWt = Join-Path $parentDir "$(Split-Path -Leaf $repoRoot)-codex"
$agyWt = Join-Path $parentDir "$(Split-Path -Leaf $repoRoot)-agy"

function Ensure-Junction([string]$LinkPath, [string]$TargetPath) {
    if (-not (Test-Path -LiteralPath $TargetPath)) {
        New-Item -ItemType Directory -Force -Path $TargetPath | Out-Null
    }
    if (Test-Path -LiteralPath $LinkPath) { return }
    New-Item -ItemType Junction -Path $LinkPath -Target $TargetPath | Out-Null
}

function Seed-WorktreeLocalFiles([string]$WtPath, [string]$TrackFile) {
    foreach ($f in @('AGENTS.md', 'handoff.ps1')) {
        $src = Join-Path $repoRoot $f
        if (Test-Path -LiteralPath $src) {
            Copy-Item -LiteralPath $src -Destination (Join-Path $WtPath $f) -Force
        }
    }
    Ensure-Junction (Join-Path $WtPath 'docs') (Join-Path $repoRoot 'docs')
    Ensure-Junction (Join-Path $WtPath 'runtime') (Join-Path $repoRoot 'runtime')
    $wtHandoffDir = Join-Path $WtPath 'work\handoff'
    New-Item -ItemType Directory -Force -Path $wtHandoffDir | Out-Null
    $trackSrc = Join-Path $repoRoot "work\handoff\$TrackFile"
    if (Test-Path -LiteralPath $trackSrc) {
        Copy-Item -LiteralPath $trackSrc -Destination (Join-Path $wtHandoffDir $TrackFile) -Force
    }
    $currSrc = Join-Path $repoRoot 'HANDOFF_CURRENT.md'
    if (Test-Path -LiteralPath $currSrc) {
        Copy-Item -LiteralPath $currSrc -Destination (Join-Path $WtPath 'HANDOFF_CURRENT.md') -Force
    }
}

Push-Location $repoRoot
try {
    switch ($Action) {
        'InitBranches' {
            foreach ($b in @($codexBranch, $agyBranch)) {
                $exists = git branch --list $b
                if (-not $exists) {
                    git branch $b main
                    Write-Host "Created branch: $b (from main)"
                } else {
                    Write-Host "Branch already exists: $b"
                }
            }
        }
        'SyncBranchesFromMain' {
            foreach ($b in @($codexBranch, $agyBranch)) {
                $exists = git branch --list $b
                if (-not $exists) {
                    git branch $b main
                }
            }
            if (Test-Path -LiteralPath $codexWt) {
                git -C $codexWt merge main --no-edit
                Seed-WorktreeLocalFiles $codexWt 'track_codex.md'
            } else {
                git branch -f $codexBranch main
            }
            if (Test-Path -LiteralPath $agyWt) {
                git -C $agyWt merge main --no-edit
                Seed-WorktreeLocalFiles $agyWt 'track_antigravity.md'
            } else {
                git branch -f $agyBranch main
            }
            Write-Host "Synced $codexBranch and $agyBranch with main."
        }
        'SetupWorktrees' {
            & $PSCommandPath -Action InitBranches
            if (-not (Test-Path -LiteralPath $codexWt)) {
                git worktree add $codexWt $codexBranch
            }
            if (-not (Test-Path -LiteralPath $agyWt)) {
                git worktree add $agyWt $agyBranch
            }
            Seed-WorktreeLocalFiles $codexWt 'track_codex.md'
            Seed-WorktreeLocalFiles $agyWt 'track_antigravity.md'
            Write-Host "Worktrees ready:"
            Write-Host "  Codex (Core)      -> $codexWt [$codexBranch]"
            Write-Host "  Antigravity (UI)  -> $agyWt [$agyBranch]"
        }
        'MergeToMain' {
            git switch main
            git merge $codexBranch --no-edit
            git merge $agyBranch --no-edit
            Write-Host "Merged $codexBranch and $agyBranch into main."
        }
        'RemoveWorktrees' {
            foreach ($wt in @($codexWt, $agyWt)) {
                if (Test-Path -LiteralPath $wt) {
                    foreach ($j in @('docs', 'runtime')) {
                        $jp = Join-Path $wt $j
                        if (Test-Path -LiteralPath $jp) {
                            cmd /c rmdir "$jp" | Out-Null
                        }
                    }
                    git worktree remove --force $wt
                    Write-Host "Removed worktree: $wt"
                }
            }
        }
        'Status' {
            Write-Host "=== Branches ==="
            git branch -vv
            Write-Host "`n=== Worktrees ==="
            git worktree list
            Write-Host "`n=== Working Tree Status ==="
            git status --short
        }
    }
} finally {
    Pop-Location
}
