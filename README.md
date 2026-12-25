# OniNative: Onimusha 3: Demon Siege (Android)

[Español](#español) · [English](#english)

## Español

**Creador del port: fernanfez00**

Port no oficial de la versión de PC de *Onimusha 3* a Android ARM64, mediante **recompilación estática**: el código x86 del juego se traduce a C y se compila de forma nativa.

> **Estado:** en desarrollo (0.1-dev). Puede haber fallos, y las escenas con muchos efectos bajan bastante de FPS en GPU modestas.

**No incluye el juego.** Necesitas tu propia copia de Onimusha 3 para PC.

### Características

- **Ejecución nativa ARM64** del código recompilado, con una capa propia para Win32 y Direct3D 9.
- **Dos renderizadores:** OpenGL ES 3.2 (predeterminado) y Vulkan 1.1 o superior.
- **Driver Vulkan propio** opcional (`.so` o ZIP de adrenotools).
- **Controles táctiles** tipo mando de Xbox 360, con tema Samurái o Clásico.
- **Mandos físicos** compatibles.
- **Resolución configurable:** la del juego, de 640x480 a 1920x1080 o personalizada.
- **Límite de 30 o 60 FPS** y contador de FPS en pantalla.
- **Idiomas del juego:** español, inglés, francés, alemán, italiano, japonés, coreano y chino simplificado o tradicional (según los archivos de tu copia).
- **Opciones de rendimiento:** ADPF, hilo de renderizado para OpenGL ES y espacio de direcciones de 4 GB.
- **Lanzador** en español e inglés.

### Requisitos

- Android 8.0 o superior, dispositivo ARM64 y OpenGL ES 3.2.
- `Oni3.exe`, `d3dx9_27.dll` y el resto de archivos de tu instalación de PC.

### Instalación

1. Instala el APK.
2. Copia la carpeta de tu instalación de PC en `Oni3/game` (ver abajo).
3. Concede el permiso de acceso a archivos.
4. Elige las opciones en el lanzador y pulsa jugar.

#### Dónde va la carpeta del juego

```
Almacenamiento interno/          (/storage/emulated/0/)
└── Oni3/
    └── game/
        ├── Oni3.exe
        ├── d3dx9_27.dll
        └── (resto de archivos y carpetas del juego)
```

`Oni3.exe` debe quedar directamente dentro de `game`, no en una subcarpeta adicional.

La app usa además una carpeta interna (`files/lifted-oni3`) para sus imágenes de código. No tienes que copiar nada en ella.

### Rendimiento

Se está probando en este equipo:

| Componente | Detalle |
| --- | --- |
| Teléfono | Samsung Galaxy A15 5G (SM-A156U) |
| SoC | MediaTek Dimensity 6100+ (MT6835) |
| RAM | 4 GB |
| GPU | Mali-G57 MC2 |

**Buenas tasas de FPS:** en las escenas habituales ronda los **57–60 FPS** con Vulkan (límite de 60).

Análisis de los registros de prueba (backbuffer de 1280x720):

- En escenas normales la GPU tarda unos 10–13 ms por fotograma, dentro de los 16,7 ms que exigen 60 FPS.
- En escenas con muchos efectos puede **bajar a 17–21 FPS** con Vulkan. El motivo es que se pasa de unos 8 a 60–85 pases de render por fotograma, y la GPU pasa a tardar 40–48 ms.
- Con OpenGL ES se midieron 46–56 FPS en escenas ligeras y unos 13 FPS en una pesada, así que en este equipo se recomienda **Vulkan**.
- Si hay caídas, prueba a bajar la resolución.

Las cifras son de pruebas puntuales, no de un benchmark de todo el juego. Los resultados en otros dispositivos pueden variar.

### Compilación (GitHub Actions)

1. Usa un repositorio **privado** y coloca `Oni3.exe` y `d3dx9_27.dll` en `inputs/`.
2. Ejecuta el workflow `lift-oni3`, que genera el código recompilado.
3. Ejecuta `build-oni3-apk` indicando la etiqueta del release creado en el paso anterior.

No publiques los binarios del juego ni el código generado a partir de ellos.

### Inspiración y base

| Proyecto | Aporte |
| --- | --- |
| [pcrecomp](https://github.com/sp00nznet/pcrecomp) (sp00nz) | Recompilación estática de x86 a C |
| `pc_decomp_bs1` (BioShock) | Método seguido en la primera etapa del port |
| Port Android de Heroes of Might and Magic V | Base del motor y de los renderizadores |
| Port de The Void | Origen de la capa de compatibilidad Win32 |
| [pc_decomp_ts2](https://github.com/phys-winner/pc_decomp_ts2) | Base del lanzador |
| [nfsu2-recompiled](https://github.com/codepdbh/nfsu2-recompiled) (sistemas3cecasem) | Optimización de la FPU x87 |

### Componentes de terceros

MojoShader, DXVK, adrenotools, Mesa Turnip, astcenc, etcpak, bcdec, zlib, XZ Embedded, dlmalloc y FidelityFX FSR, entre otros. Las versiones y licencias completas están en [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

### Licencia y aviso legal

El código del port se distribuye bajo **GPL-3.0-or-later** (ver [`LICENSE`](LICENSE)); los componentes de terceros conservan sus propias licencias.

*Onimusha* es propiedad de Capcom. Este proyecto no está afiliado ni respaldado por Capcom.

---

## English

**Port creator: fernanfez00**

Unofficial Android ARM64 port of the PC version of *Onimusha 3*, built through **static recompilation**: the game's x86 code is translated to C and compiled natively.

> **Status:** in development (0.1-dev). Bugs are possible, and effect-heavy scenes lose a lot of FPS on modest GPUs.

**The game is not included.** You need your own copy of Onimusha 3 for PC.

### Features

- **Native ARM64 execution** of the recompiled code, with its own Win32 and Direct3D 9 layer.
- **Two renderers:** OpenGL ES 3.2 (default) and Vulkan 1.1 or newer.
- Optional **custom Vulkan driver** (`.so` or adrenotools ZIP).
- **Touch controls** laid out as an Xbox 360 pad, with Samurai or Classic themes.
- **Physical gamepads** supported.
- **Configurable resolution:** game default, 640x480 to 1920x1080, or custom.
- **30 or 60 FPS limit** and an on-screen FPS counter.
- **Game languages:** Spanish, English, French, German, Italian, Japanese, Korean, and Simplified or Traditional Chinese (depending on the files in your copy).
- **Performance options:** ADPF, OpenGL ES render thread and 4 GB address space.
- **Launcher** in Spanish and English.

### Requirements

- Android 8.0 or newer, an ARM64 device and OpenGL ES 3.2.
- `Oni3.exe`, `d3dx9_27.dll` and the rest of the files from your PC installation.

### Installation

1. Install the APK.
2. Copy your PC installation folder to `Oni3/game` (see below).
3. Grant the file access permission.
4. Choose your options in the launcher and press play.

#### Where the game folder goes

```
Internal storage/                (/storage/emulated/0/)
└── Oni3/
    └── game/
        ├── Oni3.exe
        ├── d3dx9_27.dll
        └── (the rest of the game's files and folders)
```

`Oni3.exe` must be directly inside `game`, not in an extra subfolder.

The app also uses an internal folder (`files/lifted-oni3`) for its code images. You don't need to copy anything into it.

### Performance

It is being tested on this device:

| Component | Details |
| --- | --- |
| Phone | Samsung Galaxy A15 5G (SM-A156U) |
| SoC | MediaTek Dimensity 6100+ (MT6835) |
| RAM | 4 GB |
| GPU | Mali-G57 MC2 |

**Good frame rates:** typical scenes run at around **57–60 FPS** with Vulkan (60 cap).

Analysis of the test logs (1280x720 backbuffer):

- In normal scenes the GPU takes about 10–13 ms per frame, within the 16.7 ms needed for 60 FPS.
- Effect-heavy scenes can **drop to 17–21 FPS** with Vulkan. Render passes go from about 8 to 60–85 per frame, and GPU time rises to 40–48 ms.
- OpenGL ES measured 46–56 FPS in light scenes and about 13 FPS in a heavy one, so **Vulkan** is recommended on this device.
- If you get drops, try lowering the resolution.

These figures come from specific test sessions, not a benchmark of the whole game. Results on other devices may vary.

### Building (GitHub Actions)

1. Use a **private** repository and put `Oni3.exe` and `d3dx9_27.dll` in `inputs/`.
2. Run the `lift-oni3` workflow, which generates the recompiled code.
3. Run `build-oni3-apk`, giving it the tag of the release created in the previous step.

Do not publish the game binaries or the code generated from them.

### Inspiration and foundations

| Project | Contribution |
| --- | --- |
| [pcrecomp](https://github.com/sp00nznet/pcrecomp) (sp00nz) | Static x86-to-C recompilation |
| `pc_decomp_bs1` (BioShock) | Method followed in the port's first stage |
| Heroes of Might and Magic V Android port | Engine and renderer base |
| The Void port | Origin of the Win32 compatibility layer |
| [pc_decomp_ts2](https://github.com/phys-winner/pc_decomp_ts2) | Launcher base |
| [nfsu2-recompiled](https://github.com/codepdbh/nfsu2-recompiled) (sistemas3cecasem) | x87 FPU optimization |

### Third-party components

MojoShader, DXVK, adrenotools, Mesa Turnip, astcenc, etcpak, bcdec, zlib, XZ Embedded, dlmalloc and FidelityFX FSR, among others. Full versions and licenses are in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

### License and legal notice

The port code is distributed under **GPL-3.0-or-later** (see [`LICENSE`](LICENSE)); third-party components keep their own licenses.

*Onimusha* is the property of Capcom. This project is not affiliated with or endorsed by Capcom.
