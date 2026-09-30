# OpenJoy — Contexto del Proyecto

> Documento de handoff generado el 2026-09-29. Resume todo el trabajo realizado
> sobre el fork de ManicEMU → OpenJoy. Pensado para que cualquier IA o dev que
> clone este repo entienda el estado actual sin explorar a ciegas.

## 1. Qué es esto

Fork personal de **ManicEMU** (emulador multi-sistema iOS, AGPL-3.0, upstream:
`github.com/Daiuno/ManicEMU`), rebranded como **OpenJoy**.

**Objetivo del proyecto:** app iOS personal optimizada para correr un par de
juegos específicos —principalmente **Pokémon Omega Ruby (3DS/Azahar)**— con
mínimo consumo de CPU/GPU, calor, batería, memoria y dependencias online.
Privacidad primero: sin telemetría ni backend innecesario.

Plataformas soportadas por el codebase: 3DS (Azahar/Citra), PSP (PPSSPP), PS1,
Dreamcast, DS, GBA, y muchas más vía Libretro.

## 2. Identidad / Bundle IDs actuales

| Elemento | Valor |
|---|---|
| Bundle ID app | `com.chajinom.openjoy` |
| JIT extension | `com.chajinom.openjoy.JITEnabler` |
| Packet tunnel ext | `com.chajinom.openjoy.OpenJoyTunnel` |
| iCloud container | `iCloud.com.chajinom.openjoy` |
| App group | `group.com.chajinom.openjoy` |
| OneDrive OAuth callback | `msauth.com.chajinom.openjoy` |
| StikJIT URL | `stikjit://enable-jit?bundle-id=com.chajinom.openjoy&script-name=universal.js` |
| Team ID | `322UZS56SC` (cuenta individual pagada) |
| Version/build | 2.0.1 (12) |
| Product name | `OpenJoy` (el target Xcode sigue llamándose `ManicEmuSideload`) |

**Bundle ID viejo:** `com.chajinom.manicemu` — ya no se usa. En App Store
Connect existe el record `6816538898` ("OpenJoy") atado al ID viejo; el nuevo
ID requiere record separado (borrar el viejo y dejar que Xcode cree el nuevo).

## 3. Estructura del repo

- `ManicEmu/ManicEmu/` — app principal (sources, Resources, Info.plist)
- `System.core/` — recursos por plataforma: `.manicskin` (ZIPs con
  info.json+PDFs/PNGs), `.keymapping`, `.skininfo` (JSON), shaders, BIOS info,
  sonidos. El build phase **"Gen System.core"** (`Scripts/GenSystemCore.sh`)
  comprime esto a `ManicEmu/ManicEmu/Resources/System.core` (zip ~127MB,
  **gitignored**).
- `Cores/*.framework` — binarios precompilados de cores (azahar, mame, fbneo…)
- `Dependencies/` — submódulos git (ver §7)
- `StikJIT/` — submódulo con la infra de JIT-by-debugger
- `patches/` — diffs locales de submódulos (reaplicar tras clone)

Archivos clave:
- `ManicEmu/ManicEmu/Resources/Config-Base.xcconfig` — bundle ID, team, versions
- `ManicEmu/ManicEmu/Resources/JITEnablerExtension.xcconfig`
- `ManicEmu/ManicEmu/ManicEmu.entitlements`
- `ManicEmu/ManicEmu/Resources/Info.plist`
- `ManicEmu/ManicEmu/Sources/Base/Constants.swift` — URLs, IDs, constantes
- `ManicEmu/ManicEmu/Sources/Tools/JIT/OpenJoyTunnelManager.swift`
- `ManicEmu/ManicEmu/Sources/Tools/JIT/OpenJoyTunnel/` — target del tunnel
- `ManicEmu/ManicEmu/Sources/Tools/JIT/JITEnablerExtension/` — target JIT
- `ManicEmu/ManicEmu/Sources/Business/Games/Models/GameOption*.swift` —
  opciones por juego (JIT, cámara, motion)

## 4. Trabajo realizado (cronológico)

### Optimización de rendimiento (Pokémon Omega Ruby)
- Profiling con Time Profiler: ~96% del trabajo en main thread, el intérprete
  ARM dominaba; Vulkan/Metal worker ~1.2%. Cuello = emulación CPU, no GPU.
- Se integró JIT (ver §5) → Omega Ruby fluido, el iPhone ya no se calienta.
- Pokémon-Amie seguía pesada: camera capture ~9.1%→1.2% al desactivarla;
  motion ~22%. Se agregaron **toggles por juego** en el menú de opciones:
  - `camera_allow` (cámara)
  - `citra_motion_enabled` (motion)
  - JIT toggle
  Ambos aparecen para juegos 3DS, default ON para no romper otros juegos.

### Rebrand ManicEMU → OpenJoy
- Display name, strings localizados (todos los `.lproj`), splash, logo del
  menú, textos de settings/about.
- Nuevo icono iOS 26 en `AppIcon.appiconset` (variantes Default/Dark/Clear/
  Tinted, formato `universal`). Los 9 iconos alternativos restantes (Lily,
  Unity, ChineseNewYear, Xmas, Pixel32, Halloween, Dark, Retro, Color) usan
  arte de fénix generado con Seedream 5 Pro. Los 3 Rainbow/Pride fueron
  eliminados del catálogo, del picker (DesktopIconCollectionViewCell) y de
  `ASSETCATALOG_COMPILER_ALTERNATE_APPICON_NAMES`.
- `NSUbiquitousContainerName` → `OpenJoy` (nombre de carpeta en Files.app).
- Product name del archive → `OpenJoy.app`.
- Los skins de gamepad `.manicskin` aún dicen "MANIC EMU" (pendiente: editar
  los PNGs/PDFs dentro de los ZIPs).

### JIT integrado (StikJIT embebido)
Arquitectura: `OpenJoy.app` contiene `JITEnabler.appex` + `OpenJoyTunnel.appex`.
- `OpenJoyTunnel` levanta un packet-tunnel **loopback local** (`10.7.0.1`) —
  igual que SideStore/StikDebug; nada sale del teléfono.
- `JITEnabler` habla con debugserver vía ese túnel para obtener
  `get-task-allow` → dynarmic puede ejecutar código JIT.
- El Mac solo se necesita una vez (instalar + pairing file). En runtime es
  standalone.
- `OpenJoyTunnelManager.swift` orquesta el arranque del túnel al lanzar juego.

### Fixes de distribución (TestFlight/archive)
- `JITEnablerExtension.xcconfig`: `DEVELOPMENT_TEAM` corregido
  `EJ5A2Y9ZRJ` → `322UZS56SC`.
- `JITEnabler.appex` versión fija 1.0/1 → `$(MARKETING_VERSION)`/
  `$(CURRENT_PROJECT_VERSION)` para igualar a la app padre.
- `get-task-allow` removido del entitlements file (rompe export a App Store;
  Xcode lo agrega solo en dev builds).

### Repo / GitHub
- Repo git inicializado en raíz. Commits: `fde40a9` checkpoint,
  `9d34355` context doc, `01477d7` debrand de skins (JPEGs), `f706739`
  watermark vectorial FLEX + build 13, `6e9d667` doc, `1589aaf` wordmark
  PNG `app_title`→OPENJOY + strings sweep (148 .lproj), `a08f213`
  iconos fénix Seedream, `4ef758a` doc, `742df60` eliminación
  Pride/Rainbow + fix Package.resolved realm local.
- Push a **`github.com/Chajinom/OpenJoy`** (privado), branch `main`.
- `git-lfs` 3.8.0 instalado (brew); los `.manicskin` ahora sí pasan por
  LFS. Otra máquina que clone necesita `brew install git-lfs`.

## 5. JIT: lo que funciona y lo que NO

| Canal | ¿JIT? | Notas |
|---|---|---|
| Dev-signed (Xcode install, cuenta pagada) | ✅ | Dura ~1 año |
| Sideload cert. gratis | ✅ | 7 días |
| TestFlight / App Store | ❌ | `get-task-allow` se pierde al firmar distribución |

### Pairing file 100% remoto (HECHO 2026-09-30, iPad de Omar)

Se logró generar e inyectar `pairingFile.plist` **sin cable USB y sin
permiso de Local Network**, usando el pairing Xcode/CoreDevice ya
existente entre el iPad y el Mac:

1. `pymobiledevice3` (v11.20.2) abre un **RSD nativo** al iPad vía
   `remotepairingd` (`establish_native_rsd(serial=UDID)`).
2. El iPad expone 84 servicios RSD; el relevante es
   `com.apple.dt.remotepairingdeviced.lockdown.shim.remote` — canal de
   control de pairing como shim lockdown sobre RSD
   (`start_lockdown_service`).
3. `RemotePairingLockdownService.connect(autopair=True)` ejecuta
   **pair-setup promptless**; al terminar lanza
   `RemotePairingCompletedError` — es ÉXITO, no fallo (el dispositivo
   cierra la conexión tras grabar la identidad del host).
4. pymobiledevice3 guarda el record en
   `~/.pymobiledevice3/remote_<DEVICE_IDENTIFIER>.plist` con keys
   `public_key`/`private_key` (ed25519), `remote_unlock_host_key`,
   `peer_alt_irk`. El host identifier es `generate_host_id()`
   (determinístico del hostname del Mac).
5. Se reformatea al formato que lee `rp_pairing_file_read` (idevice):
   `public_key` (32B Data), `private_key` (32B Data), `identifier`
   (String = host_id). Se copia al iPad con
   `devicectl device copy to --domain-type appDataContainer
   --domain-identifier com.chajinom.openjoy --source pairingFile.plist
   --destination Library/StikJIT/pairingFile.plist`.
6. Verificación: segundo handshake con `autopair=False` → pair-verify
   OK (el iPad confía criptográficamente en el host). En el iPad la app
   muestra "JIT disponible" ✅ y "Computadoras enlazadas" lista el Mac
   por IP. En iOS 27 la ruta JIT resultante es **PPL** (SPTM/PPL).

**Lo que NO funcionó** (iOS 27.2): `pymobiledevice3 remote pair` por
Bonjour (mDNS crudo bloqueado por permiso Local Network), `remote
pair-host` con anuncio `_remotepairing-pairable-host._tcp` vía `dns-sd`
(el servicio se publicaba OK en el Mac pero el iPad nunca lo listó en
Desarrollador → Computadoras enlazadas — ni con el VPN de OpenJoy
apagado), y pair-setup directo TCP al servicio `_remotepairing._tcp`
del iPad (conexión reseteada — solo acepta pair-verify de hosts ya
conocidos). Requisito del método que sí funciona: el dispositivo debe
estar previamente pareado con el Mac por Xcode/CoreDevice.

### Solicitud de entitlement a Apple (2026-09-30)

`com.apple.developer.kernel.allow-jit` **no es solicitable** desde
Capability Requests para este App ID: la pestaña solo muestra las
capabilities de browser EU-DMA ("Web Browser JIT Access" y
"Web Browser JIT Write Allowlist" /
`com.apple.developer.cs.jit-write-allowlist`).

Se presentó solicitud manual por **developer.apple.com/contact →
Other**:
- **Case ID: 102981760180** (2026-09-30)
- Argumento: performance/térmico/batería (~60% menos CPU con dynarec,
  throttling eliminado), uso exclusivo MAP_JIT para cores propios, sin
  código tercero, cumplimiento guideline 4.7.
- **Expectativa honesta: baja** — Apple ha negado JIT a casi todos los
  emuladores (UTM SE/Delta corren sin JIT en App Store; Provenance lo
  retiró del build de App Store tras probarlo).

**Si Apple aprueba:** agregar el entitlement a `ManicEmu.entitlements`
y cablear el path nativo `JITAuthorizer` (iOS 26+) en StikJIT — hoy el
código solo usa el túnel de debug.

**Plan B vigente:** pairing-file-una-vez. Posible futuro: herramienta
de escritorio "OpenJoy Pair" (wrapper de `pymobiledevice3`) que genere
el plist automáticamente.

**Alternativa de testing con JIT:** registrar UDIDs de testers (hasta
100/año) en el portal y firmar dev builds. Cada dispositivo necesita su
pairing file (método RSD remoto de arriba, o cable USB +
`pymobiledevice3 lockdown save-pair-record`).

## 6. Performance: estado y hallazgos

- Con JIT activo: Omega Ruby fluido, térmico bajo. 
- Bottleneck restante: emulación GPU (Pica) en escenas 3D pesadas como Amie —
  corre en main thread (~65% en esa escena). No lo resuelve nada del lado CPU.
- Idea futura explorada pero **no implementada**: recompilación estática AOT
  (estilo Mikage/Zelda64Recompiled/XenonRecomp). Beneficio real: evitar
  entitlements de JIT (código pre-firmado) + cache persistente de bloques.
  Esfuerzo estimado: meses; por ahora queda el camino pragmático de **cache
  persistente de bloques dynarmic** (equivalente a lo que ya existe para
  shaders: `shaders/vulkan/transferable/*.vkch`).

## 7. Submódulos y patches

`.gitmodules` cubre: Libretro(RetroArch/Daiuno, branch `manicemu`), DeltaCore,
CollectionViewPagingLayout, DNSPageView, IceCream, ProHUD, SwiftCloudDrive,
HXPhotoPicker, PLzmaSDK, StikJIT.

Tras `git clone --recurse-submodules`, reaplicar los cambios locales:

```bash
git -C Dependencies/IceCream apply ../../patches/IceCream.patch
git -C Dependencies/Libretro apply ../../patches/Libretro.patch
```

## 8. Pendientes conocidos

- [ ] Solicitud `allow-jit` a Apple — ENVIADA 2026-09-30 vía contact/Other,
  **Case ID 102981760180** (ver §5). Pendiente respuesta de Apple.
- [ ] Decidir si el build de TestFlight quita `JITEnabler.appex`/`OpenJoyTunnel.appex`
- [ ] Crear record nuevo en App Store Connect para `com.chajinom.openjoy`
- [ ] Registrar `msauth.com.chajinom.openjoy` en Azure (OneDrive login)
- [ ] Reimportar el ROM grande de Omega Ruby (2GB) por el web uploader de la app
- [x] ~~Skins de gamepad~~ — HECHO 2026-09-30: 205 logos "MANIC EMU"
  removidos de JPEGs embebidos en PDFs de 37 skins (inpaint por
  interpolación + rebuild de PDF/xref); info.json de 70 skins y 14
  `.skininfo` renombrados a OpenJoy. **Corrección:** los FLEX SÍ tenían
  logo — vectorial, no JPEG: bloque `q…Q` de glifos (122x10pt, 10
  subpaths) en el content stream Flate de cada background PDF.
  Eliminado en `f706739`: 204 PDFs en 34 skins FLEX, xref reconstruido,
  `/Length` indirecto actualizado. Pipeline: /tmp/flex_dewatermark2.py.
  Decisión: arte limpio sin marca (no se estampa OPENJOY).
- [x] ~~Iconos alternativos~~ — HECHO 2026-09-30 en `a08f213`: el
  usuario exportó el fénix OpenJoy nuevo (`openjy_icon Exports/` estilo
  Icon Composer). AppIcon principal actualizado (Default/Dark/Tinted/
  Clear). Los 12 alternativos se regeneraron con **Seedream v5.0 Pro
  Edit vía WaveSpeed** (`api.wavespeed.ai/api/v3/bytedance/
  seedream-v5.0-pro/edit`, ~$0.04/gen, key en `.wavespeed_key` —
  gitignored) usando el icono default como referencia img2img.
  Previews `AppIcons/appicon_*.imageset` actualizados (ojo: retro/
  color/dark usan .jpg). `icon_corner` del LaunchScreen también.
- [ ] Borrar la app vieja `com.chajinom.manicemu` del iPhone cuando sea seguro
- [ ] Considerar cache persistente de bloques dynarmic

## 9. Notas operativas

- Build: `xcodebuild` sobre `ManicEmu/ManicEmu.xcodeproj`, scheme
  `ManicEmuSideload`, flags `-skipPackagePluginValidation
  -allowProvisioningUpdates -allowProvisioningDeviceRegistration`.
- Device de pruebas: iPhone 17 Pro Max, UDID `00008150-000622411E00C01C`,
  nombre "iOCS17" — instalar con `xcodebuild` + `devicectl`.
- **iPad de Omar** (Air 5, `00008103-000148A81150801E`, iOS 27.2):
  build 13 desplegado vía devicectl. **JIT activo** — pairing file
  generado e inyectado 2026-09-30 vía RSD remoto sin cable (ver §5);
  la app muestra "JIT disponible" y ruta PPL. Save de Omega Ruby inyectado manualmente desde el
  iPhone vía `devicectl copy` →
  `Documents/3DS/sdmc/Nintendo 3DS/<id0>/<id1>/title/00040000/0011c400/data/00000001/main`.
- **Sincronización de partidas:** `FilesSyncManager`/`Engine`/`Policy`
  y `Settings.iCloudSyncEnableValue` retornan early-return/false bajo
  `#if SIDE_LOAD` — el sync de archivos está compilado FUERA del build
  sideload aunque el equipo de firma tiene entitlements de iCloud.
  Para sync automático habría que destapar esos gates (~6 archivos) o
  seguir con transferencias manuales por devicectl.
- **Realm local:** `Dependencies/IceCream/Package.swift` apunta a
  `Dependencies/realm-swift` vendored (patch s2geometry/Xcode-27);
  edición local SIN commitear en el submódulo (upstream Daiuno no es
  nuestro). `Dependencies/realm-swift` recibió `include/` y `Carthage/`
  restaurados del checkout remoto.
- iCloud: los documentos de usuario deben vivir en `container/Documents/` —
  Files.app solo expone ese directorio (ver AGENTS.md del usuario).
- Warnings de build conocidos (no fatales): duplicado de package
  CollectionViewPagingLayout, umbrella header de Libretro, icon sizes legacy,
  scripts sin output dependencies.
