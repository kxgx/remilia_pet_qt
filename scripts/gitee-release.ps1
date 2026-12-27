param(
    [Parameter(Mandatory=$true)][string]$Tag,
    [Parameter(Mandatory=$true)][string]$AssetDir
)

# Publish a GitHub Release's assets to Gitee.
# Gitee repository attachment quota is 1 GB total: old releases are pruned first
# (only the current tag's release is kept), every upload HTTP status is checked,
# and attachments are listed back before reporting success.
# NOTE: keep this file ASCII-only (Windows PowerShell 5.1 reads BOM-less .ps1 as ANSI).
$ErrorActionPreference = 'Stop'
if ($Tag -notmatch '^v[0-9]+\.[0-9]+\.[0-9]+$') { throw "Invalid release tag: $Tag" }
if (-not $env:GITEE_TOKEN) { throw 'GITEE_TOKEN environment variable is missing' }
if (-not $env:GH_TOKEN) { throw 'GH_TOKEN environment variable is missing' }
if (-not (Test-Path -LiteralPath $AssetDir)) { throw "Asset directory missing: $AssetDir" }

$repo = 'https://gitee.com/api/v5/repos/xingguangk/remilia_pet_qt'
$ghRepo = 'kxgx/remilia_pet_qt'
$giteeHeaders = @{ Authorization = "token $env:GITEE_TOKEN" }
$ghHeaders = @{ Authorization = "token $env:GH_TOKEN"; 'User-Agent' = 'remilia-release-script' }

# Gitee mirrors non-Linux assets only (Windows / macOS + checksums): the 1 GB
# attachment quota and slow upload make mirroring Linux packages impractical.
# Linux .deb/.rpm/.tar.gz remain on the GitHub Release.
$files = @(Get-ChildItem -LiteralPath $AssetDir -File |
    Where-Object { (($_.Name -like 'RemiliaPet_Qt6-*') -and ($_.Name -notlike 'RemiliaPet_Qt6-linux-*')) -or $_.Name -in @('sums.txt', 'changelog.txt') } |
    Sort-Object Name)
if ($files.Count -lt 7) { throw "Unexpectedly few non-Linux Gitee assets: $($files.Count)" }
$totalBytes = ($files | Measure-Object -Property Length -Sum).Sum
if ($totalBytes -gt 1000MB) { throw "Gitee assets exceed safe quota: $([math]::Round($totalBytes / 1MB, 1)) MB" }
Write-Host "Gitee assets: $($files.Count) files, $([math]::Round($totalBytes / 1MB, 1)) MB"

# Release body comes from the GitHub Release so both remotes stay in sync.
try {
    $gh = Invoke-RestMethod -Uri "https://api.github.com/repos/$ghRepo/releases/tags/$Tag" -Headers $ghHeaders
    $releaseBody = $gh.body
    Write-Host "Got GitHub release body ($($releaseBody.Length) chars)"
} catch {
    throw "Failed to read GitHub release $Tag : $($_.Exception.Message)"
}

# Gitee quota is shared by ALL releases in the repository. Deleting a release
# alone does NOT reliably reclaim its attachments, so delete every attachment
# explicitly, then delete the release, then verify no old releases remain.
for ($pass = 0; $pass -lt 3; $pass++) {
    $oldReleases = @()
    $oldResp = Invoke-RestMethod -Uri "$repo/releases?page=1&per_page=100" -Headers $giteeHeaders
    if ($oldResp -is [System.Array]) { $oldReleases = $oldResp } elseif ($null -ne $oldResp) { $oldReleases = @($oldResp) }
    if ($oldReleases.Count -eq 0) { break }
    foreach ($rel in $oldReleases) {
        Write-Host "Pruning Gitee release $($rel.tag_name) (id=$($rel.id)) to free attachment quota..."
        $oldAttachments = @()
        try {
            $attResp = Invoke-RestMethod -Uri "$repo/releases/$($rel.id)/attach_files?page=1&per_page=100" -Headers $giteeHeaders
            if ($attResp -is [System.Array]) { $oldAttachments = $attResp } elseif ($null -ne $attResp) { $oldAttachments = @($attResp) }
        } catch { Write-Host "  (no attachment list: $($_.Exception.Message))" }
        foreach ($att in $oldAttachments) {
            Write-Host "  Deleting attachment $($att.name) (id=$($att.id))..."
            Invoke-RestMethod -Uri "$repo/releases/$($rel.id)/attach_files/$($att.id)" -Method Delete -Headers $giteeHeaders
        }
        Invoke-RestMethod -Uri "$repo/releases/$($rel.id)" -Method Delete -Headers $giteeHeaders
    }
    Start-Sleep -Seconds 3
}
$leftReleases = @()
$leftResp = Invoke-RestMethod -Uri "$repo/releases?page=1&per_page=100" -Headers $giteeHeaders
if ($leftResp -is [System.Array]) { $leftReleases = $leftResp } elseif ($null -ne $leftResp) { $leftReleases = @($leftResp) }
if ($leftReleases.Count -gt 0) {
    $leftTags = @($leftReleases | ForEach-Object { $_.tag_name }) -join ', '
    throw "Old Gitee releases still present after cleanup: $leftTags"
}
Write-Host 'Old Gitee releases and attachments cleaned'

$body = @{ tag_name = $Tag; name = $Tag; body = $releaseBody; target_commitish = 'master' } | ConvertTo-Json -Compress
$utf8NoBom = New-Object System.Text.UTF8Encoding $false
$bodyFile = Join-Path $env:TEMP 'gitee_body.json'
$respFile = Join-Path $env:TEMP 'gitee_release_resp.json'
[System.IO.File]::WriteAllText($bodyFile, $body, $utf8NoBom)
$code = & curl.exe -sS -o $respFile -w '%{http_code}' -X POST "$repo/releases" -H "Authorization: token $env:GITEE_TOKEN" -H 'Content-Type: application/json; charset=utf-8' --data-binary "@$bodyFile"
Remove-Item -LiteralPath $bodyFile -Force -ErrorAction SilentlyContinue
$respText = if (Test-Path -LiteralPath $respFile) { Get-Content -LiteralPath $respFile -Raw -Encoding UTF8 } else { '' }
Remove-Item -LiteralPath $respFile -Force -ErrorAction SilentlyContinue
if ("$code" -notmatch '^2\d\d$') { throw "Create Gitee release failed HTTP $code : $respText" }
$RELEASE_ID = ($respText | ConvertFrom-Json).id
if (-not $RELEASE_ID) { throw "Gitee create release returned no id: $respText" }
Write-Host "Created Gitee release: $RELEASE_ID"

foreach ($file in $files) {
    $name = $file.Name
    $uploaded = $false
    for ($attempt = 0; $attempt -lt 3; $attempt++) {
        $outFile = Join-Path $env:TEMP ("gitee_upload_" + [guid]::NewGuid().ToString('N') + '.json')
        $http = & curl.exe -sS -o $outFile -w '%{http_code}' -X POST "$repo/releases/$RELEASE_ID/attach_files" -H "Authorization: token $env:GITEE_TOKEN" -F "file=@$($file.FullName);filename=$name"
        $text = if (Test-Path -LiteralPath $outFile) { Get-Content -LiteralPath $outFile -Raw -Encoding UTF8 } else { '' }
        Remove-Item -LiteralPath $outFile -Force -ErrorAction SilentlyContinue
        if ("$http" -match '^2\d\d$' -and $text -notmatch '"message"') {
            Write-Host "  Uploaded $name (HTTP $http)"
            $uploaded = $true
            break
        }
        Write-Host "  Upload failed $name HTTP $http : $text"
        if ($attempt -lt 2) { Start-Sleep -Seconds 15 }
    }
    if (-not $uploaded) { throw "Failed to upload $name to Gitee release $RELEASE_ID" }
}

$attached = @()
$attachedResp = Invoke-RestMethod -Uri "$repo/releases/$RELEASE_ID/attach_files?page=1&per_page=100" -Headers $giteeHeaders
if ($attachedResp -is [System.Array]) { $attached = $attachedResp } elseif ($null -ne $attachedResp) { $attached = @($attachedResp) }
$attachedNames = @($attached | ForEach-Object { $_.name })
$missing = @($files | Where-Object { $attachedNames -notcontains $_.Name } | ForEach-Object { $_.Name })
if ($missing.Count -gt 0) { throw "Gitee attachments missing after upload: $($missing -join ', ')" }
Write-Host "Verified $($attachedNames.Count) Gitee attachments for $Tag"
