# ios-daisy (En versión alpha)

(Dame créditos si haces uso del REPO porfis, gracias <3)

Xiaomi Redmi 6 Pro 64/4 (Daisy / Qualcomm MSM8953 Snapdragon 625), targeting iOS 16

The actual REPO where i'm working on updates :P

Pruebas de bring-up de iOS 16.7.16 en el **Xiaomi Mi A2 Lite (daisy, MSM8953)** de **4 GB**, mediante un kernel XNU
(línea vince, CI de proxer05) con un shim de arranque propio. :))
**Estado: experimental. No es un sistema operativo estable ni usable, puede dejar tu móvil como un ladrillo :P.**

El kernel y el shim se cargan siempre con `fastboot boot` (solo RAM). Lo único que se escribe en el móvil es la raíz
de iOS en la partición `userdata`.

**Advertencia:** la raíz de iOS ocupa `userdata`, así que Android no está en el móvil.
La copia de Android deberás guardarla en tu PC (ver docs/RESTORE_ANDROID.md). 
No flashear imágenes de terceros sin verificar su hash.

_Última actualización: 2026-12-16_

## Estado (verificado en el dispositivo)

| Paso | Resultado |
|---|---|
| Shim con `fastboot boot`, MMU de 4 KiB, GIC, temporizador | OK |
| Lectura de la eMMC (GPT, `userdata` de 107069407 sectores) | OK |
| Raíz de iOS 16.7.16 (20H392) de 50 GB en `userdata` (HFS+, construida con las herramientas de ios-sweet) | OK: arranca hasta la pantalla de inicio |
| Táctil: alimentación L10/L6 por RPM e identidad del controlador (id 0x5422) | OK (línea base FT5446) |
| Táctil: variante Goodix GT917D (`0x5d`, parche 0223) | Implementada y probada en host; pendiente de prueba en el móvil |
| Táctil: desbloqueo, Ajustes, cambio de idioma y región | OK, lento e irregular |
| 1 núcleo (`cpus=1`) | Es lento de cojones, puedes irte a echar un café volver y aún seguirá cargando, este modo es para poder hacer un log de arranque de todo el SO con daisylog=1 al construir la imagen, si no quieres log, usa el de abajo. |
| 8 núcleos (`cpus=8`) | Arranca, es estable pero tarda como 5 mins en arrancar; sin medir con exactitud |
| Registro de consola persistente (`daisylog=1`, solo con 1 núcleo) | OK |
| Leer el registro desde TWRP sin copiar `userdata` (SleuthKit ARM64 estático) | Compilado, pendiente de la primera prueba real |
| Brillo fijo de la pantalla (WLED del PMI8950, ~6 %) | OK (parche 0217) |
| Apagar la retroiluminación con la pantalla apagada y volver a encenderla | OK (parche 0219) |
| Control de brillo de iOS | No enganchado a iOS aún |
| Standby de la CPU (100 MHz con la pantalla apagada) y apagado del móvil por PMIC | En pruebas (parche 0221) |
| Aceleración GPU (Adreno 506) | No activada (ver Pendiente) |
| WiFi (WCNSS "Pronto") | No implementado |
| Bluetooth | No implementado |
| Tarjeta SD como almacenamiento | No: el controlador no genera comandos |
| Audio, cámara, sensores | No implementado |
| Modem LTE/GSM | No implementado |
| Blaster IR | No implementado |

## Brillo (cómo se hizo)

La pantalla es un LCD (hx8399c, 1080x2280) y su retroiluminación la regula el **WLED del PMI8950** (bus SPMI, páginas
`0xD8` de control y `0xD9` de sink), no el panel. Lo que hizo falta:

- Escribir el nivel de 12 bits (byte bajo y alto) en las **tres tiras**: `D957/D958`, `D967/D968` y `D977/D978`.
- Pulsar el registro de sincronización **`D947`** (`0x0F` y después `0x00`) para que el controlador aplique el valor.
  Sin ese pulso los registros guardaban el valor, pero el panel no cambiaba.
- Los registros se localizaron comparando `cat /sys/class/leds/wled/dump_regs` en TWRP con dos brillos distintos,
  y la secuencia se verificó contra el driver `leds-qpnp-wled.c` de Android.

Argumentos de arranque: `daisywled=1` (volcado de solo lectura), `daisywledw=1` (activa la escritura) y
`daisywledlvl=N` (nivel entre 16 y 4095; por defecto 256, ~6 %).

Con `daisywledw=1`, cuando iOS apaga la pantalla el parche 0219 desactiva el módulo del WLED (`D846` a `0x00`),
porque en un LCD el negro no apaga la luz de atrás; al encenderla vuelve a fijar el nivel y activa el módulo.

## Táctil: variantes FT5446 y Goodix GT917D

La línea base del tacto (parches 0184–0194) sigue siendo la del **FT5446** en `0x38`, con
`daisytouch=1 daisytouch_gpio=1 daisytouch_power=1 daisytouch_busywait=1 daisytouch_hid=1`.
Su comportamiento no cambia si no se pide la nueva variante.

El **Goodix GT917D** (dirección `0x5d`, presente en la unidad de pruebas) se activa de forma
explícita con `daisytouch_goodix=1` (parche 0223). Requiere `daisytouch=1` y
`daisytouch_gpio=1`, usa el mismo bus GPIO bit-bang y la misma entrega HID filtrada, y
rechaza `daisytouch_reports!=0` (la captura de informes de 63 bytes no aplica a Goodix).
Solo se acepta el valor `1`; otros valores se rechazan antes de tocar el bus.

Antes de entregar HID, el parche reinicia el controlador, comprueba la identidad
(`0x917D`, sensor 0) y envía una vez la configuración DT embebida de 228 bytes a `0x8047`
(con comprobación de checksum/fresh y hasta tres reintentos); la lectura de versión de
configuración solo se registra en el log. El pin INT se usa como salida y entrada durante
el reset, y el direccionamiento de registros es de 16 bits big-endian con START repetido
para las lecturas.

Argumentos para Goodix (añadir a la línea base):

`daisytouch=1 daisytouch_gpio=1 daisytouch_power=1 daisytouch_busywait=1 daisytouch_hid=1 daisytouch_goodix=1`

Con `daisytouch_probe=1` se repiten las comprobaciones de alimentación e identidad a los
30 y 60 s. Los marcadores de consola son `DAISY GTS:` (reset, identidad, configuración y
puertas de opciones), `DAISY HID: enabled GTS ...` / `DAISY HID: ms...` y los eventos
`SWEET HID: touch` cuando SweetHID está enganchado. Si la identidad o la configuración
fallan, aparece `DAISY HID: blocked by identity` y no se emite HID.

Las pruebas de host (`tools/tests/test_daisy_touch_probe.py`) aplican también el parche
0223 y comprueban el transporte, el reset, la configuración de 228 bytes, la decodificación
y el bucle HID Goodix contra el modelo de cable.

## Standby y apagado (en pruebas, parche 0221)

Ambas funciones son opcionales y no hacen nada sin su argumento de arranque:

- **`daisystandby=1`**: mientras la pantalla está apagada, el clúster 0 (la CPU de arranque) pasa de 800 MHz a
  **100 MHz** dividiendo la misma fuente (GPLL0/8); al encender la pantalla vuelve a 800 MHz. Solo actúa si el
  multiplexor (`0x0b111050/54`) está en el estado que deja LK (fuente GPLL0, divisor 1); la tensión no se toca.
- **`daisypoweroff=1`**: apagado real. Tras el apagado ordenado del kernel, configura el tipo de apagado en el botón
  de encendido del PM8953 (PPID `0x008`) y del PMI8950 (PPID `0x208`), con la misma secuencia que el driver de Android,
  y baja `PS_HOLD` (`0x004AB000`) para que el PMIC corte la alimentación. Solo intercepta el apagado, **no el
  reinicio**, para no reiniciar el móvil al instante cuando hay un pánico y poder fotografiarlo.

Todavía no se ha visto funcionar en el móvil: este apartado se actualizará con el resultado.

## Línea de comandos de referencia (1 núcleo, con registro)

```
debug=0xc serial=3 cpus=1 keepsyms=1 io=0x3f -noprogress wdt=-1 wdt_test=no_user_checkin rd=mmcroot0 mmcrw=1 rootrw=1
unentitled_ios_sim_launch=1 launchd_unsecure_cache=1 ignition_level=1 vincefix=bluetool vincetouch=0 vincekeys=1
daisytouch=1 daisytouch_gpio=1 daisytouch_power=1 daisytouch_hid=1 daisytouch_busywait=1 startup_debug=0
-disable_kprintf daisylog=1 daisywled=1 daisywledw=1
```

(Todo en una línea.) Para la variante Goodix se añade `daisytouch_goodix=1` a esa misma línea.
Para probar el parche 0221 se le añaden `daisystandby=1 daisypoweroff=1`.

El registro se guarda en `/private/var/log/daisy-console.log`, dentro del volumen de iOS. Se puede extraer con
SleuthKit (`fls` / `icat`) desde una copia de `userdata`, o, sin copiar los 54 GB, ejecutando `ifind` e `icat`
(compilados para ARM64 y estáticos) directamente en TWRP sobre `/dev/block/bootdevice/by-name/userdata`. Solo leen.

## Parches y componentes

- `patches/0001-*.patch`: corrección del mapa de memoria de la MMU para 4 GB
  (la RAM desde `0x10000000` debe ser memoria normal y ejecutable).
- Parches de kernel propios, que se aplican en `xnu/patches/` sobre la línea de proxer05, en este orden:

| Parche | Qué hace |
|---|---|
| 0212 | Volcado de solo lectura del WLED (páginas `0xD8` y `0xD9`) y amplía la caché de canales del PMIC |
| 0214 | Escritura del WLED (`daisywledw=1`) y prueba repetida con lectura de vuelta |
| 0216 | Registro de los valores que manda iOS al framebuffer y escritura de las tres tiras |
| 0217 | Función de nivel de brillo con el pulso de sincronización `D947` (la pieza que faltaba) |
| 0218 | Traza de diagnóstico de llamadas y escrituras de propiedades IOKit (opcional) |
| 0219 | Apaga y enciende la retroiluminación con el estado de la pantalla |
| 0220 | Prueba visual de cuatro formas de apagar la luz (`daisywledtest=1`); diagnóstico opcional, ya no hace falta con el 0219 |
| 0221 | Standby de la CPU (`daisystandby=1`) y apagado real por PMIC (`daisypoweroff=1`) |
| 0222 | Mejora el sistema de detección del estado de la batería para prevenir errores de lectura (en pruebas) |
| 0223 | Variante táctil Goodix GT917D en `0x5d` (`daisytouch_goodix=1`), con configuración DT de 228 bytes; opt-in y sin cambiar la línea base FT5446 |

- `shim/`: sources del shim (MMU, GIC, temporizador, consola, lectura de eMMC).
- `tools/`: borrador del generador del árbol de dispositivo (ADT) para daisy.
- `research/device_dumps/live_fdt.dtb`: mapa de hardware del dispositivo.

El kernel XNU, el árbol de dispositivo de Apple y los IPSW no están en este repositorio:
se obtienen de los proyectos de origen (ver Créditos).

## Pendiente

- **WiFi.** La parte de XNU (interfaz `en0`, driver `wcn36xx` adaptado) viene en la línea vince. Según un comentario de
  su código, el chip lo arranca el shim antes de entregar el control, y esa parte no está en el repositorio público.
  En daisy el chip es un Pronto v3 (según el árbol de dispositivo) y habría que escribir el arranque: alimentar las
  seis fuentes por RPM, configurar pines y relojes, cargar `wcnss.mdt` y sus segmentos, autenticarlo y liberarlo con
  llamadas SCM, esperar el aviso por SMP2P y hacer el protocolo `WCNSS_CTRL` por SMD con la calibración. Es un
  proyecto largo; el firmware y la calibración ya se han podido leer de las particiones del móvil.
- **GPU Adreno 506.** Es la causa principal de la lentitud (todo se renderiza por software). El kernel de proxer05 ya
  incluye el arranque de la GPU, con el firmware embebido, y lo dan por validado en un daisy. Falta compilar e instalar
  en la raíz el userland (Mesa/freedreno y la inyección de renderizado). Sus propias medidas dan unos 4 fps, limitados
  por la copia del resultado con la CPU, así que mejoraría el aspecto más que la fluidez.
- **Control de brillo de iOS.** La orden de brillo no llega por las llamadas al framebuffer que vigilamos;
  falta averiguar por dónde sale (parche 0218).
- **Táctil.** Coherencia de los informes, alineación y fluidez.
- **Reinicio desde iOS y reposo profundo de la CPU** (el parche 0221 solo cubre el apagado y la bajada de frecuencia).

## Qué NO está en este R.E.P.O

- Copias de particiones (`userdata`, `gpt`, `ssd`, `keystore`, `boot`...). Son MIOSSS ;P
- Firmware propietario del móvil (WiFi, GPU) y la calibración/MAC.
- IPSW de iOS ni el árbol de dispositivo de Apple (`DeviceTree.d22ap`). Hay que obtenerlos del propio IPSW de Apple.
- Binarios del kernel XNU compilados.

## Créditos

- mi queridísimo compa el Claude
- arabaci0711-ux/ios-vince: base del shim y de los parches XNU para vince.
- proxer05/ios-vince: rama daisy, sonda táctil, configuración de alimentación, registro persistente y arranque de la GPU.
- dipa-studio/ios-sweet: scripts de construcción de la raíz de iOS.
- blacktop/darwin-xnu-build: compilación del kernel en el CI.
- LineageOS/android_kernel_xiaomi_msm8953 (`leds-qpnp-wled.c`, `qpnp-power-on.c`, `msm-poweroff.c`): referencia de la secuencia
  de brillo del WLED y del apagado por PMIC.
- sleuthkit/sleuthkit (4.12.1): lectura de HFS+; y el compilador cruzado `zig` para generar sus binarios ARM64.
- hectorpro587/darwin-ocean: referencia de la pila de GPU para Adreno 506.
- Dumped files from https://github.com/frost2k5-org/xiaomi_daisy_sprout_dump
- postmarketOS y msm8953-mainline: referencia de hardware.
- Apple: XNU de código abierto.
