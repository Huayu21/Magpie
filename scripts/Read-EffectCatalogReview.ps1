#Requires -Version 7.0
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot -Parent
# Slim distribution: the slim review is the authoritative catalog source.
# Upstream 20260908 audits and the 166-entry experimental review remain
# historical; only effects shipped in src/Effects are listed.
$review = Get-Content -LiteralPath (Join-Path $repoRoot 'docs/experimental/reviews/20261221-slim-effect-catalog-review.json') -Raw | ConvertFrom-Json
$review
