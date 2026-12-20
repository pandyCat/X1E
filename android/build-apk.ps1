param(
    [Parameter(Mandatory)][string]$Sdk,
    [Parameter(Mandatory)][string]$Ndk,
    [Parameter(Mandatory)][string]$Jdk,
    [ValidateSet('arm64-v8a', 'x86_64')][string]$Abi = 'arm64-v8a',
    [string]$Output,
    [string]$Keystore
)

$ErrorActionPreference = 'Stop'
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$sdkRoot = (Resolve-Path -LiteralPath $Sdk).Path
$ndkRoot = (Resolve-Path -LiteralPath $Ndk).Path
$jdkRoot = (Resolve-Path -LiteralPath $Jdk).Path
$tools = Join-Path $sdkRoot 'build-tools/34.0.0'
$cmake = Join-Path $sdkRoot 'cmake/3.22.1/bin/cmake.exe'
$ninja = Join-Path $sdkRoot 'cmake/3.22.1/bin/ninja.exe'
$platform = Join-Path $sdkRoot 'platforms/android-34/android.jar'
$lambdaStubs = Join-Path $tools 'core-lambda-stubs.jar'
$build = Join-Path $project 'build/android'
$native = Join-Path $build $Abi
$signingKey = if ($Keystore) {
    (Resolve-Path -LiteralPath $Keystore).Path
} else {
    Join-Path $build 'debug.keystore'
}
$stage = Join-Path $build ([IO.Path]::GetRandomFileName())
if (-not $Output) { $Output = Join-Path $project "out/SharpX1Pocket-$Abi.apk" }
$destination = [IO.Path]::GetFullPath($Output)
$manifestPath = Join-Path $PSScriptRoot 'AndroidManifest.xml'
[xml]$manifest = Get-Content -Raw -LiteralPath $manifestPath
$versionCode = [int]$manifest.DocumentElement.GetAttribute('versionCode', 'http://schemas.android.com/apk/res/android')

function Invoke-Tool([string]$program, [string[]]$arguments) {
    & $program @arguments
    if ($LASTEXITCODE -ne 0) { throw "$program failed with exit code $LASTEXITCODE" }
}

New-Item -ItemType Directory -Path $stage, (Split-Path -Parent $destination) -Force | Out-Null
try {
    $toolchain = Join-Path $ndkRoot 'build/cmake/android.toolchain.cmake'
    Invoke-Tool $cmake @('-S', $project, '-B', $native, '-G', 'Ninja',
        "-DCMAKE_TOOLCHAIN_FILE=$toolchain", "-DCMAKE_MAKE_PROGRAM=$ninja", "-DANDROID_ABI=$Abi",
        '-DANDROID_PLATFORM=android-26', '-DANDROID_STL=c++_static', '-DBUILD_TESTING=OFF', '-DCMAKE_BUILD_TYPE=Release')
    Invoke-Tool $cmake @('--build', $native, '--target', 'x1pocket')

    $classes = Join-Path $stage 'classes'
    $bytecode = Join-Path $stage 'classes.jar'
    $dex = Join-Path $stage 'dex'
    $generated = Join-Path $stage 'generated'
    $resources = Join-Path $stage 'resources.zip'
    $androidPackage = Join-Path $stage 'package.apk'
    $aligned = Join-Path $stage 'aligned.apk'
    New-Item -ItemType Directory -Path $classes, $dex, $generated -Force | Out-Null
    $aapt2 = Join-Path $tools 'aapt2.exe'
    Invoke-Tool $aapt2 @('compile', '--dir', (Join-Path $PSScriptRoot 'res'), '-o', $resources)
    Invoke-Tool $aapt2 @('link', '-o', $androidPackage, '-I', $platform, '--java', $generated,
        '--manifest', $manifestPath, $resources)

    $sources = @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'java'), $generated -Recurse -Filter '*.java' -File |
        ForEach-Object { $_.FullName })
    Invoke-Tool (Join-Path $jdkRoot 'bin/javac.exe') (@('-encoding', 'UTF-8', '-source', '8', '-target', '8',
        '-bootclasspath', "$platform;$lambdaStubs", '-d', $classes) + $sources)
    Invoke-Tool (Join-Path $jdkRoot 'bin/jar.exe') @('cf', $bytecode, '-C', $classes, '.')
    $java = Join-Path $jdkRoot 'bin/java.exe'
    Invoke-Tool $java @('-cp', (Join-Path $tools 'lib/d8.jar'), 'com.android.tools.r8.D8',
        '--release', '--min-api', '26', '--lib', $platform, '--output', $dex, $bytecode)

    $lib = Join-Path $stage "lib/$Abi"
    New-Item -ItemType Directory -Path $lib | Out-Null
    $strip = Join-Path $ndkRoot 'toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-strip.exe'
    Invoke-Tool $strip @('--strip-unneeded', '-o', (Join-Path $lib 'libx1pocket.so'), (Join-Path $native 'libx1pocket.so'))
    Invoke-Tool (Join-Path $jdkRoot 'bin/jar.exe') @('uf', $androidPackage, '-C', $dex, 'classes.dex', '-C', $stage, 'lib')
    Invoke-Tool (Join-Path $tools 'zipalign.exe') @('-f', '4', $androidPackage, $aligned)

    if (-not (Test-Path -LiteralPath $signingKey)) {
        Invoke-Tool (Join-Path $jdkRoot 'bin/keytool.exe') @('-genkeypair', '-keystore', $signingKey, '-storetype', 'JKS',
            '-storepass', 'android', '-alias', 'androiddebugkey', '-keypass', 'android', '-dname', 'CN=Android Debug',
            '-keyalg', 'RSA', '-keysize', '2048', '-validity', '10000')
    }
    $signer = Join-Path $tools 'lib/apksigner.jar'
    $signed = Join-Path $stage 'signed.apk'
    Invoke-Tool $java @('-jar', $signer, 'sign', '--ks', $signingKey, '--ks-pass', 'pass:android', '--key-pass',
        'pass:android', '--v4-signing-enabled', 'false', '--out', $signed, $aligned)
    Invoke-Tool $java @('-jar', $signer, 'verify', '--verbose', $signed)
    Copy-Item -LiteralPath $signed -Destination $destination -Force
    $metadata = [ordered]@{
        versionCode = $versionCode
        sha256 = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    $metadata | ConvertTo-Json | Set-Content -LiteralPath ([IO.Path]::ChangeExtension($destination, 'update.json')) -Encoding ASCII
    Write-Output $destination
} finally {
    $resolvedStage = (Resolve-Path -LiteralPath $stage).ProviderPath
    $resolvedBuild = (Resolve-Path -LiteralPath $build).ProviderPath
    if ([IO.Path]::GetDirectoryName($resolvedStage) -eq $resolvedBuild -and $resolvedStage -eq $stage) {
        Remove-Item -LiteralPath $resolvedStage -Recurse -Force
    }
}
