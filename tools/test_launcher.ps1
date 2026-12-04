# SPDX-License-Identifier: GPL-3.0-or-later
# Run with Windows PowerShell 5 and PowerShell 7 on Windows.
$ErrorActionPreference = 'Stop'
$originalCulture = [Threading.Thread]::CurrentThread.CurrentCulture
$originalEnv = @{}
$privateRoot = [IO.Path]::GetFullPath((Join-Path (Split-Path $PSScriptRoot -Parent) 'private'))
$testRoot = Join-Path $privateRoot ('launcher-test-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path (Join-Path $testRoot 'tools') -Force | Out-Null
$launcher = Join-Path $testRoot 'tools\launcher.ps1'
$source = Get-Content (Join-Path $PSScriptRoot 'launcher.ps1') -Raw -Encoding UTF8
foreach ($match in [regex]::Matches($source, '(?m)^\$env:(\w+)\s*=')) {
    $name = $match.Groups[1].Value
    $originalEnv[$name] = [Environment]::GetEnvironmentVariable($name)
}
$tokens = $null; $errors = $null
$ast = [Management.Automation.Language.Parser]::ParseInput($source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors | Out-String) }
# Construct the real controls and execute Play's save/env path without a game.
$source = $source.Replace($ast.EndBlock.Traps[0].Extent.Text, 'trap { throw $_ }')
$source = $source.Replace('$form.ShowDialog()', '(& $choose)')
Set-Content -LiteralPath $launcher -Value $source -Encoding UTF8

function Assert($condition, $message) { if (!$condition) { throw $message } }
function Start-Process($FilePath, $WorkingDirectory) {
    Assert ($FilePath -eq (Join-Path $testRoot 'RunGame.cmd')) 'Wrong launch target'
    Assert ($WorkingDirectory -eq $testRoot) 'Wrong working directory'
    $script:launched = @{}
    foreach ($name in $expected.Keys) { $script:launched[$name] = [Environment]::GetEnvironmentVariable($name) }
}
function Check-Launch($json, $choose, $expected) {
    $path = Join-Path $testRoot 'private\launcher.json'
    New-Item -ItemType Directory -Path (Split-Path $path) -Force | Out-Null
    Set-Content -LiteralPath $path -Value $json -Encoding UTF8
    # Opposite inherited values must not override the selected settings.
    foreach ($name in $expected.Keys) { [Environment]::SetEnvironmentVariable($name, 'inherited') }
    $script:launched = $null
    try {
        . $launcher
        Assert ($null -ne $script:launched) 'Play did not launch'
        foreach ($name in $expected.Keys) {
            Assert ($script:launched[$name] -ceq $expected[$name]) "Wrong ${name}: got '$($script:launched[$name])', expected '$($expected[$name])'"
        }
        $saved = Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json
        Assert ($saved.fog -eq $fog.Checked) 'Fog did not persist'
        Assert ($saved.textureFolder -ceq $textureFolder.Text) 'Texture path did not persist'
        Assert ($saved.rtgiStrength -eq $strength.Value) 'Strength did not persist'
        Assert ([int]$saved.keyboardPort -eq $keyboardPortValues[$keyboardPort.SelectedIndex]) 'Keyboard port did not persist'
    } finally { if ($form) { $form.Dispose() } }
}

try {
    [Threading.Thread]::CurrentThread.CurrentCulture = 'de-DE'
    $defaults = @{ RECOMP_D3D_VRR = '0'; RECOMP_D3D_FOG = '1'; RECOMP_TEXTURES = $null; RECOMP_TEXTURE_DUMP = '0'; RECOMP_TEXTURE_DUMP_DIR = (Join-Path $testRoot 'private\textures'); RECOMP_D3D_PIXEL_LIGHTING = '0'; RECOMP_D3D_SMOOTH_NORMALS = '0'; RECOMP_D3D_RTGI = '0'; RECOMP_D3D_RTGI_STRENGTH = '1'; RECOMP_D3D_RTGI_HITCOLOR = '1'; RECOMP_AUDIO_GAIN = '1'
        RECOMP_D3D_SUN_SHADOW = '0'; RECOMP_TITLE_IDLE = 'default'; RECOMP_UNLOCK_SWIMSUITS = '0'; RECOMP_DEMO_CUT_HOLD = $null; RECOMP_FREE_CAMERA = $null; RECOMP_RENDERER = 'd3d11'
        RECOMP_KEYBOARD_PORT = '0'; RECOMP_KEYBOARD_SETTINGS = (Join-Path $testRoot 'private\keyboard.json') }
    $chooseDefaults = {
        Assert ($fog.Checked -and !$rtgi.Checked -and !$vrr.Checked -and !$textures.Checked) 'Wrong new-option defaults'
        Assert (!$strength.Enabled -and !$hitColor.Enabled) 'RTGI controls must be disabled'
        'OK'
    }
    Check-Launch '{"height":720,"msaa":4,"smaa":true}' $chooseDefaults ($defaults + @{ RECOMP_D3D_SCALE = '1.5'; RECOMP_D3D_MSAA = '4'; RECOMP_D3D_SMAA = '1' })
    Check-Launch '{"fog":null,"volume":null}' $chooseDefaults $defaults
    Check-Launch '{invalid json' $chooseDefaults $defaults
    $pack = Join-Path $testRoot ('pack ' + [char]0x00e9)
    $all = @{ height = 1080; msaa = 8; smaa = $true; volume = 75; shuffle = $true; vrr = $true; fog = $false; textures = $true; textureFolder = $pack; textureDump = $true; pixelLighting = $true; smoothNormals = $true; rtgi = $true; rtgiStrength = 1.25; rtgiHitColor = $false
        sun_shadows = $true; demo_cut_hold = $true; title_idle = 'cpu-exhibition'; unlock_swimsuits = $true; free_camera = $true; keyboardPort = 2 } | ConvertTo-Json
    Check-Launch $all {
        Assert ($rtgi.Checked -and $strength.Enabled -and $hitColor.Enabled) 'RTGI controls must be enabled'
        Assert ($keyboardPort.SelectedIndex -eq 2) 'Keyboard port P3 did not load'
        'OK'
    } @{ RECOMP_D3D_SCALE = '2.25'; RECOMP_D3D_MSAA = '8'; RECOMP_D3D_SMAA = '1'; RECOMP_AUDIO_GAIN = '0.75'; RECOMP_MUSIC_SHUFFLE = '1'; RECOMP_D3D_VRR = '1'; RECOMP_D3D_FOG = '0'; RECOMP_TEXTURES = $pack; RECOMP_TEXTURE_DUMP = '1'; RECOMP_D3D_PIXEL_LIGHTING = '1'; RECOMP_D3D_SMOOTH_NORMALS = '1'; RECOMP_D3D_RTGI = '1'; RECOMP_D3D_RTGI_STRENGTH = '1.25'; RECOMP_D3D_RTGI_HITCOLOR = '0'
        RECOMP_D3D_SUN_SHADOW = '1'; RECOMP_TITLE_IDLE = 'cpu-exhibition'; RECOMP_UNLOCK_SWIMSUITS = '1'; RECOMP_DEMO_CUT_HOLD = '12'; RECOMP_FREE_CAMERA = '1'; RECOMP_KEYBOARD_PORT = '2'; RECOMP_KEYBOARD_SETTINGS = (Join-Path $testRoot 'private\keyboard.json') }
    Check-Launch $all {
        $rtgi.Checked = $false; $vrr.Checked = $false; $fog.Checked = $true; $textures.Checked = $false
        $textureDump.Checked = $false; $pixelLighting.Checked = $false; $smoothNormals.Checked = $false
        Assert (!$strength.Enabled -and !$hitColor.Enabled) 'RTGI toggle did not disable controls'
        'OK'
    } @{ RECOMP_D3D_VRR = '0'; RECOMP_D3D_FOG = '1'; RECOMP_TEXTURES = $null; RECOMP_TEXTURE_DUMP = '0'; RECOMP_D3D_PIXEL_LIGHTING = '0'; RECOMP_D3D_SMOOTH_NORMALS = '0'; RECOMP_D3D_RTGI = '0'; RECOMP_D3D_RTGI_STRENGTH = '1.25'; RECOMP_D3D_RTGI_HITCOLOR = '0' }
    $vulkan = @{ renderer = 'vulkan'; sun_shadows = $true; rtgi = $true; textures = $true; textureFolder = $pack; textureDump = $true } | ConvertTo-Json
    Check-Launch $vulkan {
        Assert ($fog.Enabled -and !$sun.Enabled -and !$rtgi.Enabled -and !$strength.Enabled -and !$hitColor.Enabled) 'Vulkan must keep fog and disable the Direct3D 11 options'
        Assert (!$textures.Enabled -and !$browse.Enabled -and !$textureDump.Enabled) 'Vulkan must disable texture packs'
        'OK'
    } @{ RECOMP_RENDERER = 'vulkan'; RECOMP_D3D_SUN_SHADOW = '0'; RECOMP_D3D_FOG = '1'; RECOMP_TEXTURES = $null; RECOMP_TEXTURE_DUMP = '0' }
    Check-Launch $vulkan {
        $renderer.SelectedIndex = 0
        Assert ($sun.Enabled -and $rtgi.Enabled -and $strength.Enabled -and $hitColor.Enabled -and $textures.Enabled) 'Direct3D 11 must enable its options'
        # Keyboard bindings JSON load/swap/save round-trip.
        $kbPath = Join-Path $testRoot 'private\keyboard.json'
        $kbDefault = Read-KeyboardBindings $kbPath
        Assert ($kbDefault.Count -eq 14 -and $kbDefault[6] -ceq 'Z' -and $kbDefault[7] -ceq 'X') 'Wrong keyboard binding defaults'
        Set-KeyboardBinding $kbDefault 6 'X'
        Assert ($kbDefault[6] -ceq 'X' -and $kbDefault[7] -ceq 'Z') 'Rebinding A to X must swap B to Z'
        Set-KeyboardBinding $kbDefault 6 'Space'
        Write-KeyboardBindings $kbPath $kbDefault
        $kbReloaded = Read-KeyboardBindings $kbPath
        Assert ($kbReloaded[6] -ceq 'Space' -and $kbReloaded[7] -ceq 'Z') 'Keyboard bindings did not round-trip'
        Set-Content -LiteralPath $kbPath -Value '{"a": "j", "b": "z", "y": ""}' -Encoding UTF8
        $kbPartial = Read-KeyboardBindings $kbPath
        Assert ($kbPartial[6] -ceq 'J' -and $kbPartial[7] -ceq 'Z' -and $kbPartial[9] -ceq '' -and $kbPartial[8] -ceq 'A') 'Partial keyboard.json did not load cleanly'
        Assert ((Get-KeyNameFromKeyCode ([Windows.Forms.Keys]::Space)) -ceq 'Space') 'Space key mapping failed'
        Assert ((Get-KeyNameFromKeyCode ([Windows.Forms.Keys]::F12)) -ceq 'F12') 'F12 key mapping failed'
        Assert ($null -eq (Get-KeyNameFromKeyCode ([Windows.Forms.Keys]::F11))) 'F11 must not be bindable'
        'OK'
    } @{ RECOMP_RENDERER = 'd3d11'; RECOMP_D3D_SUN_SHADOW = '1'; RECOMP_TEXTURES = $pack; RECOMP_TEXTURE_DUMP = '1' }

    # Controller: each new press once, held directions repeat after 350 ms then every 120 ms.
    $steps = (0, 0, $null), (1, 10, 'up'), (1, 359, $null), (1, 360, 'up'), (1, 479, $null), (1, 480, 'up'),
        (0x30, 500, 'a'), (0x30, 530, 'b'), (0x30, 900, $null), (0, 930, $null), (0x80, 960, 'lb')
    foreach ($step in $steps) {
        $got = [DOAXBV.Pad]::Step($step[0], $step[1])
        Assert ($got -ceq $step[2]) "Pad step at $($step[1]) ms: got '$got', expected '$($step[2])'"
    }
    # Update check: only a newer tag on the owner's GitHub releases shows the notice.
    $newer = $ast.Find({ param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Get-NewerRelease' }, $true)
    Invoke-Expression $newer.Extent.Text
    $tag = 'https://github.com/NoRain211/doaxvb-re/releases/tag/v'
    $cases = ("${tag}0.8.0", '0.7.0', '0.8.0'), ("${tag}0.10.0", '0.9.9', '0.10.0'), ("${tag}0.8.0", '0.8.0-rc1', $null),
        ("${tag}0.8.0", '0.7.0-rc1', '0.8.0'), ("${tag}0.7.0", '0.7.0', $null), ("${tag}0.6.2", '0.7.0', $null),
        ("${tag}0.8.0-rc1", '0.7.0', $null), ('https://github.com/NoRain211/doaxvb-re/releases', '0.7.0', $null),
        ('https://evil.example/NoRain211/doaxvb-re/releases/tag/v9.0.0', '0.7.0', $null),
        ('http://github.com/NoRain211/doaxvb-re/releases/tag/v9.0.0', '0.7.0', $null),
        ('https://github.com/someone/doaxvb-re/releases/tag/v9.0.0', '0.7.0', $null), ("${tag}0.8.0", 'garbage', $null),
        ("${tag}0.8", '0.7.0', $null), ("${tag}0.8.0.1", '0.7.0', $null), ("${tag}1..2", '0.7.0', $null)
    foreach ($case in $cases) {
        $got = Get-NewerRelease $case[0] $case[1]
        Assert ($got -ceq $case[2]) "Update check for $($case[0]) from $($case[1]): got '$got', expected '$($case[2])'"
    }
    Write-Output "Launcher settings checks passed (PowerShell $($PSVersionTable.PSVersion))."
} finally {
    [Threading.Thread]::CurrentThread.CurrentCulture = $originalCulture
    foreach ($entry in $originalEnv.GetEnumerator()) { [Environment]::SetEnvironmentVariable($entry.Key, $entry.Value) }
    $resolved = (Resolve-Path -LiteralPath $testRoot).Path
    if (!$resolved.StartsWith($privateRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) { throw 'Unsafe test cleanup path' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
