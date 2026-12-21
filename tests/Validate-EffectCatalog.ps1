#Requires -Version 7.0
param([switch]$CatalogOnly)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot -Parent
& (Join-Path $repoRoot 'scripts/Generate-EffectCatalog.ps1') -Check
$review = & (Join-Path $repoRoot 'scripts/Read-EffectCatalogReview.ps1')
function Get-CanonicalHash([string]$Path) {
    $bytes = [Text.Encoding]::UTF8.GetBytes([Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes($Path)).Replace("`r`n", "`n"))
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
}
if ($review.effects.Count -ne 10 -or $review.families.Count -ne 1 -or $review.subfamilies.Count -ne 0) { throw 'Slim review coverage differs.' }
foreach ($entry in $review.effects) {
    if ($entry.review.status -ne 'source-reviewed') { throw "Unreviewed effect: $($entry.id)" }
    $sourcePath = Join-Path $repoRoot $entry.source.path
    if ((Get-FileHash -LiteralPath $sourcePath -Algorithm SHA256).Hash -ine $entry.source.sha256) {
        # Git may check out reviewed LF sources as CRLF on Windows.
        if ((Get-CanonicalHash $sourcePath) -ine $entry.source.sha256) { throw "Source changed since review: $($entry.id)" }
    }
    foreach ($path in $entry.review.runtimeEvidence) {
        if (!(Test-Path -LiteralPath (Join-Path $repoRoot $path) -PathType Leaf)) { throw "Missing review evidence: $path" }
    }
    $hashes = $entry.review.runtimeEvidenceSha256
    if ($entry.id -match '^(NvidiaVFX|RTXVideo|FSR3FG|FrayxelFG)\\' -and !$hashes) { throw "Missing native review hashes: $($entry.id)" }
    if ($hashes) {
        $paths = @($hashes.PSObject.Properties.Name)
        if (!$paths.Count -or @(Compare-Object @($entry.review.runtimeEvidence) $paths).Count) { throw "Incomplete backend evidence: $($entry.id)" }
        if (!$CatalogOnly) {
            foreach ($path in $paths) {
                if ((Get-CanonicalHash (Join-Path $repoRoot $path)) -ine $hashes.$path) { throw "Backend changed since description review: $($entry.id) / $path" }
            }
        }
    }
    foreach ($language in @('zh-Hans', 'en-US')) {
        if ($entry.$language.summary.Contains("`n") -or $entry.$language.summary.Length -gt 90) { throw "Summary is too long: $language $($entry.id)" }
    }
}
$catalog = Get-Content -LiteralPath (Join-Path $repoRoot 'src/Magpie/EffectCatalog/zh-Hans.json') -Raw | ConvertFrom-Json
$englishCatalogText = Get-Content -LiteralPath (Join-Path $repoRoot 'src/Magpie/EffectCatalog/en-US.json') -Raw
if ($englishCatalogText -match '[\u3400-\u9fff]') { throw 'Chinese text remains in the English catalog.' }
$englishCatalog = $englishCatalogText | ConvertFrom-Json
$effectRoot = Join-Path $repoRoot 'src/Effects'
$ids = @(Get-ChildItem -LiteralPath $effectRoot -Filter '*.hlsl' -Recurse -File | ForEach-Object { [IO.Path]::GetRelativePath($effectRoot, $_.FullName).Replace('.hlsl', '') })
if (@(Compare-Object $ids @($catalog.effects.id)).Count -or @($catalog.effects.id | Group-Object | Where-Object Count -gt 1).Count) { throw 'Catalog and installed IDs differ or contain duplicates.' }
if (@(Compare-Object @($catalog.effects.id) @($englishCatalog.effects.id) -SyncWindow 0).Count) { throw 'English catalog effect IDs or ordering differ.' }
if (@(Compare-Object @($catalog.categories.id) @($englishCatalog.categories.id) -SyncWindow 0).Count) { throw 'English catalog category IDs or ordering differ.' }
# Slim modules: only 补帧 (frame) and 通用 (upscale) are user-facing modules.
# 抗锯齿 (antialiasing) and 锐化细节 (sharpen) remain as purpose interfaces.
$expectedCategories = @('frame', 'upscale', 'antialiasing', 'sharpen')
if ((@($catalog.categories.id) -join '|') -ne ($expectedCategories -join '|')) { throw 'Slim category set/order regression.' }
if ($catalog.categories[0].name -ne '补帧' -or $englishCatalog.categories[0].name -ne 'Frame generation') { throw 'Frame module name regression.' }
if ($catalog.categories[1].name -ne '通用' -or $englishCatalog.categories[1].name -ne 'General purpose') { throw 'General-purpose module name regression.' }
if ($catalog.categories[2].name -ne '抗锯齿' -or $englishCatalog.categories[2].name -ne 'Anti-aliasing') { throw 'Antialiasing interface name regression.' }
if ($catalog.categories[3].name -ne '锐化细节' -or $englishCatalog.categories[3].name -ne 'Sharpening') { throw 'Sharpening interface name regression.' }
for ($i = 0; $i -lt $catalog.categories.Count; ++$i) {
    if (@($catalog.categories[$i].subcategories).Count -ne @($englishCatalog.categories[$i].subcategories).Count) { throw 'English catalog subcategory structure differs.' }
}
for ($i = 0; $i -lt $catalog.effects.Count; ++$i) {
    $source = $catalog.effects[$i]
    $translated = $englishCatalog.effects[$i]
    foreach ($field in @('id','category','level')) {
        if ($source.$field -ne $translated.$field) { throw "English catalog changed structural field $field for $($source.id)" }
    }
    if (($source.purposes -join '|') -ne ($translated.purposes -join '|') -or
        $source.family.id -ne $translated.family.id -or $source.subfamily.id -ne $translated.subfamily.id) {
        throw "English catalog changed classification metadata for $($source.id)"
    }
    foreach ($field in @('name','summary','details','category','search')) {
        if (!$translated.$field) { throw "Missing English $field for $($source.id)" }
        if ($translated.$field -match '[\u3400-\u9fff]') { throw "Chinese text remains in English $field for $($source.id)" }
    }
    $zhCategory = $catalog.categories | Where-Object id -eq $source.category
    $enCategory = $englishCatalog.categories | Where-Object id -eq $translated.category
    if (@($zhCategory.subcategories).Count) {
        $zhIndex = [Array]::IndexOf(@($zhCategory.subcategories.name), $source.subcategory)
        $enIndex = [Array]::IndexOf(@($enCategory.subcategories.name), $translated.subcategory)
        if ($zhIndex -lt 0 -or $enIndex -ne $zhIndex) { throw "Missing or mismatched bilingual subcategory: $($source.id)" }
    } elseif ($source.subcategory -or $translated.subcategory) { throw "Unexpected subcategory: $($source.id)" }
}
foreach ($entry in $catalog.effects) {
    foreach ($field in @('name','summary','details','category','search')) { if (!$entry.$field) { throw "Missing $field for $($entry.id)" } }
    if ($entry.category -notin $catalog.categories.id) { throw 'Unknown category' }
    $category = $catalog.categories | Where-Object id -eq $entry.category
    if ($entry.subcategory -and $entry.subcategory -notin $category.subcategories.name) { throw "Unknown subcategory: $($entry.id)" }
    if ($entry.category -notin @('frame', 'upscale')) { throw "Effect outside slim modules: $($entry.id)" }
    if (@($entry.purposes).Count -ne 1 -or $entry.purposes[0] -ne $entry.category) { throw "Unexpected purpose classification: $($entry.id)" }
    foreach ($family in @($entry.family, $entry.subfamily)) {
        if ($family -and (!$family.id -or !$family.name -or !$family.summary)) { throw "Incomplete family: $($entry.id)" }
    }
    if ($entry.subfamily -and !$entry.family) { throw 'Subfamily without a parent' }
}
$frameIds = @('DLSSFG\DLSS_FrameGeneration', 'XeSSFG\XeSS_FrameGeneration', 'FSR3FG\FSR3_FrameGeneration', 'FrayxelFG\Frayxel_FrameGeneration', 'NvidiaVFX\VFG')
$upscaleIds = @('Bicubic', 'Bilinear', 'Lanczos', 'Nearest', 'NvidiaVFX\Upscale')
if (@(Compare-Object @($catalog.effects | Where-Object category -eq 'frame').id $frameIds).Count) { throw 'Frame module membership regression.' }
if (@(Compare-Object @($catalog.effects | Where-Object category -eq 'upscale').id $upscaleIds).Count) { throw 'General-purpose module membership regression.' }
$fgNames = @{
    'DLSSFG\DLSS_FrameGeneration' = 'DLSS FrameGeneration'
    'XeSSFG\XeSS_FrameGeneration' = 'XeSS FrameGeneration'
    'FSR3FG\FSR3_FrameGeneration' = 'FSR3 FrameGeneration'
    'FrayxelFG\Frayxel_FrameGeneration' = 'Frayxel FrameGeneration'
    'NvidiaVFX\VFG' = 'Nvidia VFX VFG'
    'NvidiaVFX\Upscale' = 'Nvidia VFX Upscale'
}
$helper = Get-Content -LiteralPath (Join-Path $repoRoot 'src/Magpie/EffectHelper.h') -Raw
foreach ($id in $fgNames.Keys) {
    $mapping = 'if (fullName == L"' + $id.Replace('\', '\\') + '") return L"' + $fgNames[$id] + '";'
    if (!$helper.Contains($mapping)) { throw "Helper/catalog name mismatch: $id" }
    foreach ($languageCatalog in @($catalog, $englishCatalog)) {
        $entry = $languageCatalog.effects | Where-Object id -eq $id
        if ($entry.name -cne $fgNames[$id]) { throw "Display name mismatch: $id" }
        if (!$entry.search.Contains($entry.name)) { throw "Missing current display name in search: $id" }
        if (!$entry.search.Contains(($id -split '\\')[-1])) { throw "Missing legacy filename search alias: $id" }
    }
}
$model = Get-Content -LiteralPath (Join-Path $repoRoot 'src/Magpie/EffectPickerModel.h') -Raw
$advancedBlock = $model.Substring($model.IndexOf('ADVANCED_PICKER_EFFECTS[] = {')).Split('};')[0]
foreach ($id in $frameIds + @('NvidiaVFX\Upscale')) {
    if (!$advancedBlock.Contains('"' + $id.Replace('\', '\\') + '"')) { throw "Advanced shortcut missing: $id" }
}
foreach ($languageCatalog in @($catalog, $englishCatalog)) {
    $fsr = $languageCatalog.effects | Where-Object id -eq 'FSR3FG\FSR3_FrameGeneration'
    foreach ($alias in @('FSR3FG', 'FSR 3 FG', 'FSR3_FrameGeneration')) {
        if (!$fsr.search.Contains($alias)) { throw "Missing legacy FSR search alias: $alias" }
    }
    if ($fsr.summary -notmatch 'SDR' -or $fsr.summary -notmatch '2[×x]' -or
        $fsr.details -notmatch '实验性|Experimental') { throw 'FSR fixed scale, SDR scope and experimental status must remain visible.' }
    $frayxel = $languageCatalog.effects | Where-Object id -eq 'FrayxelFG\Frayxel_FrameGeneration'
    if ($frayxel.summary -notmatch '实验性|experimental') { throw 'Frayxel experimental status must remain visible.' }
    if ($frayxel.details -notmatch 'frayxel_gpu\.dll' -or $frayxel.details -notmatch 'D3D11') { throw 'Frayxel runtime requirement must remain visible.' }
    $vfg = $languageCatalog.effects | Where-Object id -eq 'NvidiaVFX\VFG'
    if ($vfg.details -notmatch 'SDR' -or $vfg.details -notmatch 'Ada' -or $vfg.details -notmatch 'Blackwell') { throw 'VFG hardware/SDR guidance regression.' }
}
"Catalog validated: $($ids.Count) source effects, $($catalog.effects.Count) slim picker entries; frame/general modules with antialiasing/sharpen interfaces."
