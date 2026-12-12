# Age2HDFix

[![Build](https://github.com/alexdzindzik/Age2HDFix/actions/workflows/build.yml/badge.svg)](https://github.com/alexdzindzik/Age2HDFix/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

[English](README.md) | **Português (Brasil)**

Wrapper **100% não-destrutivo** (`version.dll`) para correção de escala do HUD e upscaling nítido no **Age of Empires II: HD Edition** (`AoK HD.exe`, Steam, x86) no Windows 10/11.

> Nenhuma alteração é feita no `AoK HD.exe` nem em arquivos originais do jogo. Todas as correções são aplicadas dinamicamente em memória durante a execução via AoB pattern scanning, *subclassing* de `WndProc` e hooks diretos nos *call sites* de renderização.

---

## Por que usar o Age2HDFix?

O *Age of Empires II: HD Edition* chama `SetProcessDPIAware()` na inicialização e renderiza a interface em partida na proporção `1:1` de pixels físicos. Em monitores `1440p`, `4K` ou *ultrawide*, a barra de recursos no topo fica minúscula (muitas vezes coberta pelo overlay da Steam), o minimapa e os ícones encolhem e o pergaminho inferior vira uma faixa vazia enorme.

Forçar compatibilidade de DPI pelo Windows deixa a janela inteira borrada e pode desalinhar cliques ou o overlay da Steam. O **Age2HDFix** usa o próprio sistema nativo de resolução virtual da engine (`SetVirtualRes`) mantendo a janela e o Steam Overlay na resolução nativa `1440p`/`4K`, e recompõe o frame em `1:1` através de um shader Direct3D 9 `ps_2_0` embutido (**SharpCAS**) para manter sprites, terreno e textos do HUD bem nítidos.

---

## Principais Recursos

- **Escala Nativa de HUD pela Engine (`Mode=Auto`):**
  - **`1440p` (`2560×1440`):** aplica **`1600×900`** por padrão (escala `1.60×` — barras superior e inferior proporcionais, minimapa legível e ótimo campo de visão).
  - **`4K+` (`3840×2160`):** aplica **`1920×1080`** (escala inteira exata `2×`).
  - **`<= 1080p`:** mantém resolução nativa (`1:1`).
  - Menus de tamanho fixo permanecem intactos por padrão (`ScaleMenus=0`), e as caixas de seleção e cliques do mouse continuam 100% precisos.
- **Upscaling Nítido em Direct3D 9 (`UpscaleFilter=SharpCAS`):**
  - Intercepta os 5 *call sites* internos de renderização do `AoK HD.exe` (`SetRenderTarget`, `DrawPrimitive` em `CombineTerrainSprite` e `UIOverlay`, `EndScene` e `OnLostDevice`), renderizando a cena em `1:1` fora da tela antes do passe final para o backbuffer nativo.
  - Shaders `ps_2_0` pré-compilados e embutidos (zero DLLs extras de runtime):
    - **`SharpCAS`** *(padrão)*: interpolação *Sharp-Bilinear* + *Contrast-Adaptive Sharpening* (`SharpenStrength=0.65`).
    - **`SharpBilinear`**: interpolação nítida sem nitidez adicional.
    - **`Point`**: *nearest-neighbor* (ideal para escalas inteiras `2×` exatas, como `1280×720` em `1440p` ou `1920×1080` em `4K`).
    - **`Linear`**: filtro bilinear original do jogo.
- **Atalhos ao Vivo In-Game Sem Conflito (`EnableHotkeys=1`):**
  - **`Ctrl + F8`** — Alterna a resolução / escala do HUD em tempo real (`INI/Auto` → `1280×720 (2×)` → `1600×900` → `1920×1080` → `Nativo`).
  - **`Ctrl + F9`** — Alterna o filtro de nitidez em tempo real (`SharpCAS` → `SharpBilinear` → `Point` → `Linear`).
  - **`Ctrl + F7`** — Liga/desliga o confinamento do mouse (`ClipCursor`) na janela do jogo.
  - Interceptados via `WndProc` para nunca vazarem para o jogo (como o menu `F10`).
- **Confinamento de Mouse Multi-Monitor (`EnforceMouseClamp=0`):** Opcional (*opt-in*), mantém o cursor dentro da área do jogo quando em foco e libera automaticamente no `Alt+Tab`.
- **Diagnóstico & Segurança (`Age2HDFix.log`):** Gera `Age2HDFix.ini` automaticamente na primeira execução e registra hooks aplicados, transições de resolução, telemetria de crash via VEH e módulos carregados.

---

## Instalação (Usuários)

1. Baixe o ZIP da versão mais recente em [Releases](https://github.com/alexdzindzik/Age2HDFix/releases) e copie **`version.dll`** para a pasta `Age2HD` ao lado de `AoK HD.exe`  
   (caminho padrão na Steam: `...\SteamLibrary\steamapps\common\Age2HD\`).
2. Abra o **Age of Empires II (2013)** normalmente pela Steam. Os arquivos `Age2HDFix.ini` e `Age2HDFix.log` são gerados automaticamente na primeira execução.
3. Para desinstalar, basta apagar `version.dll`, `Age2HDFix.ini` e `Age2HDFix.log`.

---

## Atalhos ao Vivo In-Game

| Atalho | Ação | Ciclo / Comportamento |
| :--- | :--- | :--- |
| **`Ctrl + F8`** | Alternar Resolução / Escala do HUD | `INI/Auto` → `1280×720 (2×)` → `1600×900` → `1920×1080` → `Nativo` |
| **`Ctrl + F9`** | Alternar Filtro de Nitidez | `SharpCAS` → `SharpBilinear` → `Point` → `Linear` |
| **`Ctrl + F7`** | Alternar Trava de Mouse na Janela | `OFF` ↔ `ON` (libera automaticamente fora de foco) |

---

## Referência de Configuração (`Age2HDFix.ini`)

| Seção | Chave | Padrão | Valores / Descrição |
| :--- | :--- | :---: | :--- |
| `[General]` | `EnableLog` | `1` | `1` grava `Age2HDFix.log`; `0` desativa |
| `[General]` | `LogLevel` | `2` | `0` = Erro, `1` = Aviso, `2` = Info, `3` = Debug |
| `[HUD]` | `EnableHudScale` | `1` | `1` ativa a escala de HUD por resolução virtual; `0` desativa |
| `[HUD]` | `Mode` | `Auto` | `Auto` (`900p` em `1440p`, `1080p` em `4K+`), `Scale` ou `Custom` |
| `[HUD]` | `HUDScale` | `1.60` | Divisor usado quando `Mode=Scale` (`1.00` a `4.00`) |
| `[HUD]` | `VirtualWidth` | `1600` | Largura customizada quando `Mode=Custom` |
| `[HUD]` | `VirtualHeight` | `900` | Altura customizada quando `Mode=Custom` |
| `[HUD]` | `ScaleMenus` | `0` | `0` mantém menus fixos nativos; `1` escala todas as telas |
| `[Upscaling]` | `UpscaleFilter` | `SharpCAS` | `SharpCAS`, `SharpBilinear`, `Point` ou `Linear` |
| `[Upscaling]` | `SharpenStrength` | `0.65` | Intensidade de nitidez do `SharpCAS` (`0.00` a `1.00`) |
| `[QoL]` | `EnableHotkeys` | `1` | `1` habilita os atalhos `Ctrl+F7`/`F8`/`F9`; `0` desativa |
| `[QoL]` | `EnforceMouseClamp` | `0` | `0` = padrão do jogo; `1` = prende o cursor na janela quando em foco |

---

## Notas de Compatibilidade

- **Por que `version.dll`?** O `Launcher.exe` não importa `version.dll`, enquanto `AoK HD.exe` importa (e `version.dll` não faz parte das `KnownDLLs` do Windows). Deixar `d3d9.dll` livre evita conflitos com **Steam Overlay**, **DXVK** ou **ReShade**.
- **Hooks nos Call Sites Direct3D 9:** A `d3d9.dll` do Windows usa uma vtable mutável dentro do objeto que pode sobrescrever ponteiros de métodos durante `SetRenderTarget`. Interceptar os 5 *call sites* internos no `AoK HD.exe` garante que o upscaling rode em 100% dos frames sem interferir nos exports de `d3d9.dll`.

---

## Compilação a partir do Código-Fonte

Requer **Visual Studio 2022 Build Tools** (C++ Desktop / toolchain x86), **CMake 3.20+** e **Ninja**.

```bat
set VSLANG=1033
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x86
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --clean-first
```

Binário gerado: `build\version.dll` (`14C machine (x86)`, CRT estático `/MT`, 0 avisos em `/W4`, depende apenas de `KERNEL32.dll` e `USER32.dll`).

---

## Licença

Distribuído sob a licença **MIT**. Consulte [LICENSE](LICENSE) para mais detalhes.
