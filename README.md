# CodeFable Navegador 360

Navegador web independente para **Xbox 360** (RGH/JTAG sob **Aurora**), compilado 100% com ferramentas e bibliotecas de código aberto (**xenosworks/xsdk** + **FFmpeg 7.1.1 LGPL-2.1** + **QuickJS-NG** + **wasm3** + **mbedtls-xenon** + **curl-xenon** + **zlib** + **libwebp** + **stb_truetype** + **stb_image** + **NanoSVG** + **dr_libs** + **pl_mpeg** + **Noto Sans**), sem Microsoft XEDK, sem `XBDM` e sem depender de computador auxiliar.

## Pacote Definitivo de Instalação (`release/CodeFable-Navegador-360.zip`)

| Arquivo no pacote (`CodeFableNavegador360/`) | Tamanho | SHA-256 | FATX |
|---|---:|---|---|
| **`default.xex`** (`XEX2`, versão `1.0.0.0`, `HAS_XBDM=False`) | 8.421.376 bytes (~8,03 MiB) | `633338808b13693d88b1240ce2e5f63cfeab19fd00d533248b51e8c3cd13572d` | OK |
| **`cacert.pem`** (certificados raiz TLS) | 222.073 bytes | `e9c7b63ee2623386e9b0a3ee32f499d01a8ea23dc83b8383ddff9f8e749543b7` | OK |
| **`font.ttf`** (Noto Sans Regular PT-BR, OFL-1.1) | 569.208 bytes | `b85c38ecea8a7cfb39c24e395a4007474fa5a4fc864f6ee33309eb4948d232d5` | OK |
| **`font_b.ttf`** (Noto Sans Bold PT-BR, OFL-1.1) | 575.740 bytes | `c976e4b1b99edc88775377fcc21692ca4bfa46b6d6ca6522bfda505b28ff9d6a` | OK |
| **`LICENSES.txt`** (avisos LGPL-2.1, MIT, BSD, OFL-1.1, zlib) | 2.032 bytes | `b92540e25cdfc4380e48acdc352543182a497079d01ed5207fe4b787caa715fb` | OK |
| **`release/CodeFable-Navegador-360.zip`** | **4.543.313 bytes (~4,33 MiB)** | **`ef8ee7d07472016b19adea46027ebeeb67e7b4a015f5f181d07b2a4e093104c8`** | OK |

Versões anteriores preservadas intactas em `release/v0.1-ref/`, `release/v0.2-ref/`, `release/v0.3-ref/` e `release/v0.4-ref/`.

## Instalação no Xbox 360 (Aurora)

1. Extraia a pasta `CodeFableNavegador360/` de `release/CodeFable-Navegador-360.zip`.
2. Copie a pasta completa para `Hdd1:\Apps\CodeFableNavegador360\` ou `Usb0:\CodeFableNavegador360\`.
3. Inicie `default.xex` diretamente pelo **Aurora** (sem PC ligado nem servidor auxiliar).

## Documentação e Capturas Reais

- Capturas 1280×720 renderizadas pelo motor: `docs/screenshots/01_inicio_escuro.png` .. `08_video_h264_aac.png`
- Avisos legais: [docs/THIRD_PARTY_LICENSES.txt](docs/THIRD_PARTY_LICENSES.txt)
- Pesquisa técnica, auditoria e compatibilidade: [docs/INVESTIGACAO_V04_WASM_PDF_MIDIA.md](docs/INVESTIGACAO_V04_WASM_PDF_MIDIA.md), [docs/BLOQUEIOS_E_COMPATIBILIDADE.md](docs/BLOQUEIOS_E_COMPATIBILIDADE.md), [docs/MATRIZ_VERIFICACAO.md](docs/MATRIZ_VERIFICACAO.md)
