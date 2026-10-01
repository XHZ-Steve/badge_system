param(
    [string]$BuildDirectory = "build-codex-verify",
    [string]$TestPattern = "^(BadgeSystemCoreUnitTests|BadgeSystemXlsxSamples|BadgeStudentImportTests|BadgeStudentTableTests|BadgeStudentDialogTests|BadgeTaskTableTests|BadgeStudentFilterTests|BadgeTableHeaderTests|BadgePrintPreviewTests|BadgeFilterWidgetsTests|BadgePreviewWidgetsTests|BadgeSystemRoleStartupManagement|BadgeSystemRoleStartupRegistration)$"
)

$ErrorActionPreference = "Stop"
$projectDirectory = Split-Path -Parent $PSScriptRoot
Push-Location $projectDirectory
try {
    # The configured build retains the project's existing Qt/compiler choices.
    & cmake --build $BuildDirectory --target BadgeDomainHeadersCheck BadgeSystem BadgeSystemCoreTests BadgeStudentImportTests BadgeStudentTableTests BadgeStudentDialogTests BadgeTaskTableTests BadgeStudentFilterTests BadgeTableHeaderTests BadgePrintPreviewTests BadgeFilterWidgetsTests BadgePreviewWidgetsTests -j 4
    if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }
    & ctest --test-dir $BuildDirectory --output-on-failure --no-tests=error --timeout 30 --output-junit refactor-test-results.xml -R $TestPattern
    if ($LASTEXITCODE -ne 0) { throw "Regression checks failed ($LASTEXITCODE)" }
    Write-Host "Regression checks passed. Report: $BuildDirectory/refactor-test-results.xml"
} finally {
    Pop-Location
}
