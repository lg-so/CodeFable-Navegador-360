# Auditoria de Licenças e Proveniência — CodeFable Navegador 360 (v0.3)

Este documento registra as revisões públicas efetivas, licenças e obrigações de todos os componentes próprios e de terceiros utilizados ou avaliados no **CodeFable Navegador 360**. Nenhuma licença foi atribuída por conta própria a código de terceiros.

## 1. Código próprio e marca

- Todo o código em `src/`, `apps/`, `tools/xsdk_patches/`, `scripts/`, `tests/` e `docs/` (exceto `src/ui/cf_font_latin.h`, de domínio público) foi escrito do zero para o **CodeFable Navegador 360**.
- Símbolo da marca: `assets/brand/codefable-symbol.svg` — marca autorizada da **CodeFable** (SHA-256: `133c129fada9475f56acf3bb2d562314b2ad741c1b921b033416902447c867f3`).
- Fonte bitmap 10×20 Latin-1 (`src/ui/cf_font_latin.h`): X11 `misc-fixed` 10×20 (`font-misc-misc 1.1.3`) — **Domínio Público** (usada como fallback automático).

## 2. Bibliotecas abertas e ativos vinculados no pacote v0.3

| Componente | Origem / Revisão na VM | Licença | Uso no binário / pacote |
|---|---|---|---|
| **xenosworks/xsdk** | `9e6de98f6b5d737bce0fecd2864edae94bdd2637` (+ patch `0001-xam-keystroke-usb-keyboard.patch`) | **MIT** (`LICENSE`), com avisos **BSD-3-Clause** | Runtime C17, XEX2, GPU/vídeo 720p, XAudio 48 kHz (`xsdk/audio.h`), threads Xenon (`xsdk/thread.h`), XAM e sockets. |
| **xenosworks/mbedtls-xenon** | `591b04a` (Mbed TLS 3.6) | **Apache-2.0** | TLS 1.2 e verificação X.509. |
| **xenosworks/curl-xenon** | `a6b70bd` (libcurl 8.23) | **curl (MIT-like)** | Cliente HTTP/HTTPS (GET/POST/PUT/DELETE) e **WebSockets RFC 6455 (`ws://`/`wss://`)**. |
| **QuickJS-NG** | `6daaa0f` (`2026-06-04`) | **MIT** | Motor JavaScript ES2023 ligado ao DOM, `fetch`, `XHR`, `WebSocket`, `MutationObserver`. |
| **stb_image.h** (`nothings/stb`) | `nothings/stb` (`master`) | **MIT / Domínio Público** | Decodificação de **PNG, JPEG, GIF (estático e animado) e BMP**. |
| **stb_truetype.h** (`nothings/stb`) | `nothings/stb` (`master`) | **MIT / Domínio Público** | Rasterização proporcional TrueType com anti-aliasing e cache LRU de glifos. |
| **libwebp** (`webmproject/libwebp`) | `v1.5.0` (`a4d7a715337ded4451fec90ff8ce79728e04126c`) | **BSD-3-Clause** | Decodificação de imagens **WebP** (`libwebpdecoder`). |
| **NanoSVG** (`memononen/nanosvg`) | `nanosvg.h` + `nanosvgrast.h` | **zlib License** | Parser e rasterizador anti-aliased de **SVG** (inline e externo). |
| **dr_libs** (`mackron/dr_libs`) | `dr_wav.h` + `dr_mp3.h` | **MIT-0 / Domínio Público** | Decodificação streaming de áudio HTML5 **WAV** e **MP3**. |
| **pl_mpeg** (`phoboslab/pl_mpeg`) | `pl_mpeg.h` | **MIT** | Decodificação experimental de vídeo HTML5 **MPEG-1** + áudio **MP2**. |
| **Noto Sans** (`font.ttf` + `font_b.ttf`) | `notofonts/noto-fonts` (Regular + Bold estáticos) | **SIL Open Font License 1.1 (OFL-1.1)** | Tipografia proporcional com cobertura completa do português brasileiro (`á é í ó ú â ê ô ã õ ç à ü °`). |
| **Bundle CA (`cacert.pem`)** | `/etc/ssl/certs/ca-certificates.crt` (Debian 13 / Mozilla CA) | **MPL-2.0** | Raízes confiáveis para validação estrita de certificados HTTPS e WSS. |
| **Toolchain (`powerpc-xsdk-elf`)** | GCC 15.3.0 / binutils 2.47 / newlib 4.6 | GPL-3.0 + GCC Runtime Library Exception / LGPL / newlib | Compilação cruzada na VM Debian. |

## 3. Referências externas avaliadas apenas para estudo (isoladas em `.work/`)

| Projeto | Revisão efetiva | Licença / Aviso encontrado | Situação |
|---|---|---|---|
| **VelaBrowser** (`devx360/VelaBrowser`) | `dd080910599ca9a2f1f5527e784f794f8fd297f8` | `LICENSES.md`: licença não definida para código novo; depende de WPE WebKit e **Microsoft XEDK proprietário**. | Apenas estudo local em `.work/`. Nenhum arquivo copiado. |
| **xenon-netsurf** (`dfsf2151/xenon-netsurf`) | `cb3be7d39943d2e37181318c8b2401c79c62621e` | **GPL-2.0**. | Apenas referência comparativa em `.work/`. |
