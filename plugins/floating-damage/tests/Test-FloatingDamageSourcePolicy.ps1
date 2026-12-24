param(
    [Parameter(Mandatory = $true)]
    [string]$PluginDirectory
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Assert-Policy {
    param(
        [bool]$Condition,
        [string]$Message
    )
    if (-not $Condition) {
        throw "Floating Damage source policy failed: $Message"
    }
}

$sourceDirectory = Join-Path $PluginDirectory 'src'
$painter = Get-Content -Raw -LiteralPath (
    Join-Path $sourceDirectory 'text_painter.cpp')
$painterHeader = Get-Content -Raw -LiteralPath (
    Join-Path $sourceDirectory 'text_painter.hpp')
$floating = Get-Content -Raw -LiteralPath (
    Join-Path $sourceDirectory 'floating_damage.cpp')
$floatingHeader = Get-Content -Raw -LiteralPath (
    Join-Path $sourceDirectory 'floating_damage.hpp')
$configParser = Get-Content -Raw -LiteralPath (
    Join-Path $sourceDirectory 'config_parser.cpp')
$plugin = Get-Content -Raw -LiteralPath (
    Join-Path $sourceDirectory 'plugin.cpp')
$resource = Get-Content -Raw -LiteralPath (
    Join-Path $sourceDirectory 'plugin.rc')
$hpLoss = Get-Content -Raw -LiteralPath (
    Join-Path $sourceDirectory 'hp_loss.hpp')
$config = Get-Content -Raw -LiteralPath (
    Join-Path $PluginDirectory 'config\ruffneckk-floating-damage.toml')

# The loader draws. No graphics API, window hook, game code or other module
# may come back.
$allCode = [regex]::Replace(
    (Get-ChildItem -LiteralPath $sourceDirectory -Include '*.cpp', '*.hpp' -Recurse |
        ForEach-Object { Get-Content -Raw -LiteralPath $_.FullName }) -join "`n",
    '//[^\r\n]*', '')
foreach ($retired in @(
    'ImGui', 'D3D12', 'DXGI', 'MinHook', 'MH_', 'SetWindowLong', 'WndProc',
    'GetProcAddress', 'GetModuleHandle', 'LoadLibrary', 'CreateThread', 'std::thread',
    'InstallInlineHook', 'exeBase', 'Rva', 'NativeHooks', 'OverlayHostApi', 'GetOverlayApi'
)) {
    Assert-Policy (-not $allCode.Contains($retired)) `
        "the plugin draws and places numbers through the PluginSDK only: $retired"
}
Assert-Policy ($plugin -match 'registerFrameListener\(' -and $plugin -match 'unitToScreen\(') `
    'numbers must be drawn in a frame listener and placed by the loader'
Assert-Policy ($plugin -match 'Phase::AfterGameUi') `
    'numbers must draw over the game UI, as in earlier versions'
Assert-Policy ($plugin -match 'bool __cdecl RuffnecKkFloatingDamageUseMapSenseOverlayHost\(\) noexcept \{\s*return true;') `
    'MapSense 2.4.0 refuses to start unless this export returns true'
Assert-Policy ($painterHeader -match 'FontCount\s*=\s*14') `
    'the public font range must include Exocet index 13'
$faces = [regex]::Matches($painterHeader, '\{D2RL::Overlay::FontSource::(\w+),\s*"([^"]+)"')
Assert-Policy ($faces.Count -eq 14 -and
    $faces[12].Groups[2].Value -eq 'data/hd/ui/fonts/kodia.ttf' -and
    $faces[13].Groups[2].Value -eq 'data/hd/ui/fonts/exocetblizzardot-medium.otf') `
    'font indices are public: Kodia stays 12 and Exocet stays 13'
Assert-Policy ($painter -match 'SnapTextSize\(lineSize \* em\)') `
    'text sizes must be snapped, or the pop animation fills the font'

Assert-Policy ($config -match '(?m)^font_index\s*=\s*13\s*$') `
    'the shipped configuration must default to Exocet index 13'
Assert-Policy ($config -match '(?m)^enabled\s*=\s*true\s*$') `
    'the shipped configuration must enable the plugin by default'
Assert-Policy ($config -match '(?ms)^\[diagnostics\].*?^enabled\s*=\s*false\s*$') `
    'the shipped configuration must disable detailed diagnostics by default'
Assert-Policy ($config -match 'Kodia') `
    'the shipped configuration must identify index 12 as Kodia'

$disabledLoad = [regex]::Match(
    $plugin,
    'if\s*\(!FloatingDamage::GetConfig\(\)\.enabled\)\s*\{[\s\S]*?return true;')
Assert-Policy $disabledLoad.Success `
    'the master disabled path must return before drawing and combat listeners'
Assert-Policy (-not $disabledLoad.Value.Contains('RegisterLifecycleListeners')) `
    'the master disabled path must not register gameplay listeners'
Assert-Policy (-not $disabledLoad.Value.Contains('RegisterInputAction')) `
    'the master disabled path must not register an input action'
Assert-Policy ($plugin -match 'D2RL::InputService') `
    'the toggle must use the SDK Input service'
Assert-Policy ($plugin -match '\.logicalId\s*=\s*"toggle-floating-damage"') `
    'the native input action must keep its stable logical id'
Assert-Policy ($plugin -match '\.displayName\s*=\s*"Toggle Floating Damage"') `
    'the native input action must use its approved player-facing name'
Assert-Policy ($plugin -match '\.category\s*=\s*"RuffnecKk Suite"') `
    'the native input action must appear in the Suite category'
Assert-Policy ($plugin -match 'D2RL::Input::Key::Z[\s\S]*?D2RL::Input::Modifier::Shift') `
    'the native input action must default to Shift+Z'
Assert-Policy ($plugin -match 'D2RL::Input::Key::None[\s\S]*?D2RL::Input::Modifier::None') `
    'the native input action must default its secondary binding to None'
Assert-Policy ($plugin -match 'ActionEventKind::Pressed[\s\S]*?FloatingDamage::RequestToggle\(\)') `
    'only the Pressed event may request a session-state toggle'
$inputCallback = [regex]::Match(
    $plugin,
    'auto\s+__cdecl\s+OnToggleInputAction\([\s\S]*?(?=\r?\nvoid\s+UnregisterInputAction)')
Assert-Policy $inputCallback.Success `
    'the native Input callback could not be audited'
Assert-Policy (-not $inputCallback.Value.Contains('SetEnabled')) `
    'the Input callback must not mutate render-thread state'
Assert-Policy (-not $inputCallback.Value.Contains('GetConfig')) `
    'the Input callback must not access the shared configuration'
Assert-Policy ($floating -match 'std::atomic_bool\s+g_toggleRequested') `
    'the Input callback request must cross threads through an atomic flag'
Assert-Policy ($floating -match 'void\s+RequestToggle\(\)\s+noexcept[\s\S]*?g_toggleRequested\.store\(true,\s*std::memory_order_release\)') `
    'the Input callback request must only arm the atomic flag'
Assert-Policy ($floating -match 'void\s+Update\(float\s+dt\)[\s\S]*?g_toggleRequested\.exchange\(false,\s*std::memory_order_acq_rel\)[\s\S]*?SetEnabled\(!IsEnabled\(\)\)') `
    'the render-thread update must consume and apply the toggle request'
Assert-Policy ($plugin -match 'OnToggleInputAction[\s\S]*?ActionResult::Ignored') `
    'the native action must preserve input pass-through to D2R'
Assert-Policy ($plugin -match 'unregisterAction') `
    'the native input action must be explicitly unregistered'
Assert-Policy (-not $plugin.Contains('ActionResult::Handled')) `
    'the Floating Damage toggle must never consume the input action'
Assert-Policy (-not $config.Contains('[hotkey]')) `
    'the shipped TOML must not own a hotkey table'
Assert-Policy (-not $config.Contains('toggle_hotkey')) `
    'the shipped TOML must not expose obsolete hotkey keys'
Assert-Policy ($configParser -match 'table\s*==\s*"hotkey"[\s\S]*?key\s*==\s*"toggle_hotkey_enabled"[\s\S]*?key\s*==\s*"toggle_hotkey"') `
    'the parser must retain the narrow 1.3.x hotkey migration shim'
$inputSources = $painter + $floating + $floatingHeader + $configParser + $plugin
foreach ($obsoleteInputToken in @(
    'GetAsyncKeyState',
    'PollToggleHotkey',
    'HotkeyBinding',
    'toggleHotkey',
    'VK_MBUTTON',
    'VK_XBUTTON1',
    'VK_XBUTTON2'
)) {
    Assert-Policy (-not $inputSources.Contains($obsoleteInputToken)) `
        "obsolete private input token remains: $obsoleteInputToken"
}

Assert-Policy (-not $plugin.Contains('NativeStatCompat')) `
    'no pinned Core stat provider may be admitted (loader 1.4.1 relays it)'
Assert-Policy ($plugin -match 'registerHitListener\([\s\S]*?registerHitResultListener\([\s\S]*?registerLifeTickListener\(') `
    'hits and ticks must come from the loader hit, hit result and life tick listeners'
Assert-Policy ($plugin -match 'constexpr auto Last = std::numeric_limits<std::int32_t>::min\(\)' -and
    [regex]::Matches($plugin, '\.priority = Last,').Count -eq 4) `
    'every combat listener must run after the listeners that change a hit or tick'
Assert-Policy ($plugin -match 'Crushing Blow numbers are off' -and
    -not ($plugin -match 'refused = "[^"]*Crushing Blow')) `
    'a missing Crushing Blow listener must log a line and not refuse the plugin'
Assert-Policy ($plugin -match 'UnregisterCombatListeners\(\);\s*FloatingDamage::Guests::Stop\(\);\s*UnregisterInputAction') `
    'unload must remove the combat listeners first'

# D2RLoader 1.4.2 moved the direct HP commit out of the game image, and other
# plugins hook UnitHasState and SetUnitStat. None of these may be read, called
# or changed again, so none of them can stop this plugin from loading.
$codeOnly = [regex]::Replace($plugin + $hpLoss, '//[^\r\n]*', '')
foreach ($retiredSite in @(
    '0x44D083', '0x44D093', '0x448D3B', '0x448D4C', '0x3351B0', '0x2F7D10', '0x2F5020'
)) {
    Assert-Policy (-not ($codeOnly -match $retiredSite)) `
        "combat site $retiredSite must not return"
}
foreach ($retiredName in @('CheckState', 'UnitHasState', 'SetUnitStat', 'CommitSite')) {
    Assert-Policy (-not $codeOnly.Contains($retiredName)) `
        "native combat code must not return: $retiredName"
}
Assert-Policy (-not (Test-Path -LiteralPath (Join-Path $sourceDirectory 'hp_commit_sites.asm'))) `
    'the HP commit relays must not return'
Assert-Policy ($plugin -match 'plugin refused: %s') `
    'a refusal must name its reason'

Assert-Policy ($plugin -match 'direct=%llu;\s*periodic=%llu') `
    'runtime status must expose separate direct and periodic counters'
Assert-Policy (-not ($plugin -match 'strcmp\s*\(\s*runtimeBuild')) `
    'build-name diagnostics must never become a runtime compatibility allowlist'
Assert-Policy (-not $plugin.Contains('only D2R builds')) `
    'compatibility refusal must be based on the loader services, not named builds'
Assert-Policy ($plugin -match '\.version\s*=\s*"2\.0\.0\+v142\.1"') `
    'the plugin metadata must identify the loader 1.4.2 build as 2.0.0+v142.1'
Assert-Policy ($resource -match 'FILEVERSION\s+2,0,0,142') `
    'the Windows file version must identify the loader 1.4.2 build'
Assert-Policy ($plugin -match 'EnsureConfig\(ModDefaultConfigToml\.c_str\(\)\)[\s\S]*?ApplyModDefaultToShippedConfig\(activeMod,\s*modDefaultApplied\)[\s\S]*?LoadConfig\(ConfigLoad::Start\)') `
    'a fresh (loader-written, never-edited) configuration must get the active mod default before it is loaded'
Assert-Policy ($plugin -match 'WriteConfig\(ModDefaultConfigToml\.c_str\(\)\)\s*\|\| !LoadConfig\(ConfigLoad::Command\)') `
    'the reset command must save the active mod default and use it'
Assert-Policy ($plugin -match 'writeConfigValue\(\s*Context, "general\.enabled"' -and
    [regex]::Matches($plugin, '->WriteConfig\(').Count -eq 2) `
    'the on/off state must be saved as one value; only a default replaces the whole file'
Assert-Policy ($plugin -match 'registerConfigChangedListener\(' -and
    $plugin -match 'UnregisterConfigListener\(\);\s*UnregisterCombatListeners\(\)') `
    'saved settings must apply live, and unload must stop that first'
$gameThread = [regex]::Match($plugin,
    'void LogFirstCapture\([\s\S]*?(?=void UnregisterCombatListeners)')
$queue = [regex]::Match($floating, 'void QueueGameDamage\([\s\S]*?(?=void QueuePreviewAt)')
Assert-Policy ($gameThread.Success -and $queue.Success -and
    -not $gameThread.Value.Contains('GetConfig') -and -not $queue.Value.Contains('g_config')) `
    'the game thread must not read the settings, which change while the game runs'
$guests = Get-Content -Raw -LiteralPath (Join-Path $sourceDirectory 'guest_channel.cpp')
Assert-Policy ($plugin -match 'PluginFlags::Client,' -and -not $plugin.Contains('PluginFlags::Shared')) `
    'a Shared plugin that one side lacks stops a TCP/IP join'
Assert-Policy ($gameThread.Value -match 'Guests::Share\([^;]+;\s*if \(!FloatingDamage::IsEnabled\(\)\) return;') `
    'the host''s own switch must not stop the numbers of its guests'
$hostFrame = [regex]::Match($guests, 'void SendTo\([\s\S]*?(?=// ---- guest ----)')
$clientUpdate = [regex]::Match($guests, 'void __cdecl OnClientUpdate\([\s\S]*?(?=const char\* BindServices)')
Assert-Policy ($hostFrame.Success -and $clientUpdate.Success -and
    [regex]::Matches($guests, '->sendToClient\(').Count -eq 1 -and $hostFrame.Value.Contains('->sendToClient(')) `
    'only the host frame callback, on the game thread, may send to a guest'
foreach ($call in @('->connectToHost(', '->sendToHost(', '->getChannelInfo(')) {
    Assert-Policy ($clientUpdate.Value.Contains($call) -and
        ($guests.Length - $guests.Replace($call, '').Length) -eq $call.Length) `
        "only the client update callback, on the UI thread, may use $call"
}
Assert-Policy ($config -match '(?m)^color_by_damage_type\s*=\s*true\s*$' -and
    $config -match '(?m)^bleed\s*=\s*\[') `
    'the shipped configuration colors numbers by damage type, with a bleed color'
Assert-Policy ($config -match '(?m)^show_dps_counter\s*=\s*true\s*$') `
    'the shipped configuration keeps the DPS counter on; only pd2rX turns it off'
Assert-Policy ($plugin -match 'D2RL::LifecycleService') `
    'the Lifecycle service must own the gameplay boundary'
foreach ($eventName in @('GameJoined', 'GameLeft', 'LocalPlayerReady')) {
    Assert-Policy ($plugin -match "GameplayEventKind::$eventName") `
        "the $eventName lifecycle event must be handled"
}
Assert-Policy ($plugin -match 'unregisterGameplayEventListener') `
    'lifecycle listeners must be explicitly unregistered'
Assert-Policy ($floating -match 'std::atomic_bool\s+g_gameplayActive') `
    'gameplay activity must remain distinct from the enabled configuration'
Assert-Policy ($floating -match 'void\s+Render\([\s\S]*?if\s*\(!IsGameplayActive\(\)') `
    'rendering must be gated outside gameplay'
Assert-Policy ($floating -match 'void\s+QueueGameDamage\([\s\S]*?if\s*\(!IsGameplayActive\(\)') `
    'game damage queuing must be gated outside gameplay'
Assert-Policy ($floating -match 'void\s+Update\([\s\S]*?if\s*\(!IsGameplayActive\(\)') `
    'DPS and display updates must be gated outside gameplay'
Assert-Policy (-not $floating.Contains('SHIFT+Z')) `
    'the DPS overlay must not show a stale static binding hint'
Assert-Policy (-not ($plugin.Contains('MapsStatCompat') -or $plugin.Contains('NativeStatCompat'))) `
    'no stat provider is read, so none needs a validator'
Write-Host 'Floating Damage source policy: PASS'
