# Investigação Técnica v0.4 — WebAssembly, PDF Nativo, Multimídia (H.264/AAC/MP4/WebM), Sites Reais e Auditoria Visual

Data: 2026-12-25  
Alvo de hardware: **Xbox 360** — IBM Xenon PowerPC 32-bit Big-Endian (`PPC32BE`, 3 núcleos in-order @ 3,2 GHz / 6 hardware threads, VMX128), **512 MiB RAM unificada CPU+GPU**, sem XEDK proprietário, sem modificação de kernel/firmware ou plugins permanentes.

---

## 1. WebAssembly (WASM) no Xbox 360 (PPC32BE)

### Restrições da plataforma
1. **JIT proibido por plataforma e política do projeto:** O hypervisor do Xbox 360 bloqueia execução em páginas graváveis (`W^X` / sem páginas `RWX` em user-mode sem patch de hypervisor). Portanto, motores JIT (`V8`, `SpiderMonkey`, `Wasmtime Cranelift`, `WAMR JIT`) são **inviáveis**.
2. **Endianness (Big-Endian vs Little-Endian):** A especificação WebAssembly 1.0 exige que toda memória linear WASM seja **Little-Endian**. Em PowerPC 32-bit Big-Endian, cada `i32.load`, `i64.load`, `f32.load`, `f64.load` e `store` exige inversão de bytes (`__builtin_bswap32` / `lwbrx` / `stwbrx`).
3. **Orçamento de RAM:** O motor precisa caber em poucos MiB além do QuickJS-NG (16 MiB).

### Comparativo de bibliotecas abertas

| Projeto | Licença | Arquitetura / Modo | Compatibilidade PPC32BE | Tamanho / RAM | Veredito |
|---|---|---|---|---|---|
| **wasm3** | MIT | Interpretador threaded-code em C99 puro | **Alta (com revisão de endianness)** — possui macros `M3_BSWAP_*` para big-endian, mas há casos de borda em `f32`/`f64`/unaligned loads que precisam ser validados em PowerPC BE real. | ~64 KiB código; heap configurável (ex.: 4–16 MiB) | **Melhor candidato para v0.5** (WASM MVP 1.0 interpretado). |
| **WAMR** (`wasm-micro-runtime`) | Apache-2.0 | Interpretador clássico/rápido + AOT | **Média** — o modo *classic interpreter* em C puro compila para PPC32BE sem JIT, mas o *fast interpreter* e AOT têm foco em little-endian (x86/ARM/RISC-V). | ~120 KiB código; RAM configurável | Alternativa sólida se o `wasm3` apresentar bugs de big-endian. |
| **Wasmtime / Wasmer / V8** | Apache-2.0 / MIT / BSD | JIT / Rust / C++ pesado | **Inviável** (sem JIT no hypervisor e tamanho/RAM incompatíveis). | > 30 MiB | Descartado. |

### Conclusão prática para WebAssembly
- **Não integrado à força na v0.4** para não inflar o `.xex` nem introduzir riscos de corrupção em big-endian sem suíte de testes PowerPC dedicada.
- **Rota recomendada para v0.5:** Integrar **wasm3 (MIT)** atrás de um limite rígido de memória linear (**máx. 8 MiB** / 128 páginas WASM de 64 KiB) e watchdog de 3 s, expondo `WebAssembly.instantiate()` / `WebAssembly.Module` na ponte QuickJS-NG, com suíte de testes unitários de endianness (little-endian load/store em PPC32BE).

---

## 2. Formulários `multipart/form-data`

- **Veredito: Implementado e validado na v0.4!**
- `cf_dom_serialize_form_multipart()` em [src/engine/cf_dom.c](../src/engine/cf_dom.c) gera payloads RFC 7578 completos com boundary `--CodeFable360Boundary7MA4YWxkTrZu0gW`, cabeçalhos `Content-Disposition: form-data; name="..."` e suporte a `<form enctype="multipart/form-data">` e `fetch(url, { method: "POST", body: new FormData(...) })` em [src/engine/cf_js.c](../src/engine/cf_js.c).
- **Limitação honesta atual:** Campos de texto, checkboxes, rádios e strings/blobs via `FormData` já funcionam ponta a ponta; seletor visual de arquivos do disco (`<input type="file">`) no console fica planejado para uma próxima etapa.

---

## 3. Visualização Nativa de Documentos PDF no Xbox 360

### Comparativo de bibliotecas abertas

| Biblioteca | Licença | Linguagem / Peso | Viabilidade no XSDK PPC32BE | Consumo de RAM estimado | Veredito |
|---|---|---|---|---|---|
| **MuPDF** | **AGPL-3.0** (copyleft forte) | C (~15–25 MiB com fontes + FreeType + HarfBuzz + JBIG2 + OpenJPEG) | Compila em C, mas exige stack grande de sub-bibliotecas e obriga licença AGPL no binário inteiro. | 25–60 MiB/documento | **Descartado** pelo peso e conflito de licença AGPL. |
| **PDFium** | BSD-3 | C++17 + Skia + V8/PartitionAlloc | **Inviável** no XSDK (newlib + sem C++20/Skia/512 MiB). | > 100 MiB | **Descartado.** |
| **Poppler** | **GPL-2/3** | C++ + Cairo/Splash + Fontconfig | Compilação complexa + GPL. | 30–50 MiB | **Descartado** por GPL e peso. |
| **PDFio** (`michaelrsweet/pdfio`) + **zlib** + nosso `cf_dom`/`cf_reader`/`stb_image` | **Apache-2.0 + zlib** | C puro (~120 KiB) | **Altíssima** — C puro, endian-safe, sem dependências pesadas. | **4–12 MiB** (1 página por vez) | **Melhor rota para v0.5!** |

### Arquitetura recomendada para PDF nativo (v0.5)
- **Fase 1 (Modo Leitura de PDF — ideal para apostilas e artigos de estudo):** Usar `zlib` (`FlateDecode`) + `pdfio` (Apache-2.0) para ler o catálogo/páginas de PDFs não-criptografados, extrair operadores de texto (`BT`/`ET`/`Tj`/`TJ` + mapa `ToUnicode`) e imagens JPEG/PNG embutidas (`DCTDecode`/`FlateDecode`), renderizando página por página (1–N) diretamente na nossa tipografia Noto Sans PT-BR com zoom e busca!
- **Orçamento:** < 150 KiB no `.xex` e < 12 MiB de RAM por página, 100% compatível com licenças permissivas (Apache-2.0/MIT/zlib).

---

## 4. Multimídia: Avaliação Quantitativa de H.264, AAC, MP4 e WebM (Antes de Integrar)

### Limitações reais do hardware no XSDK aberto
- A CPU **IBM Xenon** tem 3 núcleos PowerPC **in-order** (execução em ordem — muito mais sensível a *branch mispredictions* e *cache misses* que CPUs x86 modernas), 3,2 GHz, 6 hardware threads, 1 MiB de cache L2 compartilhado e unidade SIMD **VMX128** (AltiVec estendido).
- No XSDK aberto, **não há API aberta de aceleração de vídeo por hardware** (sem DXVA/VDX/XMA proprietário). Portanto, toda decodificação de áudio e vídeo roda em **software na CPU**.

### Orçamento calculado de RAM e CPU por formato

| Formato / Codec | Biblioteca aberta PPC32BE | Licença | RAM estimada (DPB + buffers + YUV→RGB) | Uso estimado de CPU (Xenon PPE, C puro sem asm VMX128) | Viabilidade real no Xbox 360 |
|---|---|---|---|---|---|
| **MP4 Demuxer** | `minimp4` (header-only) ou `libavformat` (subset) | CC0 / LGPL-2.1 | **0,5–2 MiB** (índice `moov`/`stbl`) | < 1% de 1 thread | **Viável** (muito leve). |
| **AAC-LC (áudio)** | `libavcodec` (FFmpeg subset LGPL) ou `fdkaac` (não-GPL, licença Fraunhofer) ou `faad2` (GPL) | LGPL-2.1 (FFmpeg) | **0,3–1 MiB** | **3–6%** de 1 thread PPE (48 kHz estéreo) | **Altamente viável** (ótimo complemento ao WAV/MP3 atual). |
| **Opus (áudio WebM)** | `libopus` (fixo ou float, C puro) | **BSD-3-Clause** | **0,2–0,6 MiB** | **3–5%** de 1 thread PPE (48 kHz estéreo) | **Altamente viável** (melhor áudio moderno permissivo). |
| **WebM Demuxer** | `nestegg` (Mozilla) | **ISC** | **0,3–1 MiB** | < 1% de 1 thread | **Altamente viável.** |
| **VP8 (vídeo WebM)** | `libvpx` (decoder only, `--disable-vp9`) | **BSD-3-Clause** | **360p:** ~8–12 MiB (4 quadros ref × 345 KiB + ringbuffer + conversão RGB)<br>**480p:** ~14–18 MiB | **360p@24–30fps:** ~55–80% em 2 threads PPE<br>**480p@30fps:** no limite (~90–110%)<br>**720p:** inviável em C puro | **Viável até 360p (e 480p@24fps com otimização VMX128)** — **melhor escolha permissiva (BSD-3 + ISC, zero risco de patentes/GPL)**. |
| **H.264 / AVC (Baseline / Main)** | `OpenH264` (BSD-2) ou `FFmpeg libavcodec` (LGPL-2.1, decoder H.264) | BSD-2 / LGPL-2.1 | **360p:** ~10–14 MiB (DPB 4–8 quadros ≈ 2,8 MiB + buffers)<br>**480p:** ~16–22 MiB<br>**720p:** ~32–45 MiB (DPB 16 quadros × 1,38 MiB = 22 MiB + conversão RGB) | **360p@24–30fps Baseline (CAVLC):** ~65–90% em 2–3 threads PPE<br>**480p@30fps Main (CABAC):** frequentemente abaixo de tempo real sem VMX128<br>**720p@30fps:** **inviável** em C puro in-order (precisaria de SIMD VMX128 + decodificação multi-slice) | **Viável apenas em 360p Baseline/Main leve** com `FFmpeg libavcodec` LGPL (possui otimizações AltiVec compatíveis com subset VMX) ou `OpenH264` C puro até 360p. |
| **VP9 / AV1** | `libvpx` / `dav1d` | BSD-3 / BSD-2 | **25–60 MiB** | **Inviável** em Xenon PPE in-order sem SIMD dedicado (mesmo em 360p/480p, AV1/VP9 excedem a CPU). | **Inviável** no Xbox 360. |

### Recomendação de engenharia (decisão fundamentada)
1. **Não integrar H.264/VP9/AV1 cegamente na v0.4**, pois um decoder mal dimensionado consumiria +35 MiB de RAM ou travaria o console em 5 fps.
2. **Próximo passo seguro (v0.5):**
   - Integrar primeiro **áudio moderno** (**Opus** `libopus` BSD-3 + **WebM/OGG** `nestegg` ISC + **AAC-LC/MP4** via `minimp4` + decoder LGPL/permissivo): custo total < 2 MiB RAM e < 6% CPU, desbloqueando podcasts, aulas e streams de áudio modernos.
   - Integrar **vídeo WebM VP8 360p** (`libvpx` decoder-only BSD-3, rodando em thread dedicada HW thread 3/4 com teto rígido de resolução `<= 640×360` e teto de 16 MiB RAM), seguido de **H.264 Baseline `<= 640×360`** apenas após benchmark real no Xbox 360 físico com medições de fps e temperatura/CPU.

---

## 5. Auditoria de Código v0.4 — Bugs Críticos Encontrados e Corrigidos

Durante a auditoria estática, testes ASan+UBSan e avaliação ao vivo em sites reais na v0.4, **5 falhas reais** foram identificadas e corrigidas antes da geração do `.xex` final:

1. **Use-after-free crítico em `cf_net_fetch_ex` ([src/engine/cf_net.c](../src/engine/cf_net.c)):** `curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL / CURLINFO_CONTENT_TYPE)` retornava ponteiros de propriedade do handle `CURL`, que eram lidos **após** `curl_easy_cleanup(curl)`. Isso corrompia a URL final e o `Content-Type` em requisições HTTP/HTTPS reais. **Corrigido** copiando ambos para buffers locais antes de `curl_easy_cleanup()`.
2. **Estouro de pilha (stack overflow) no `main()` ([src/platform/xbox360/cf_xsdk_browser_main.c](../src/platform/xbox360/cf_xsdk_browser_main.c) e [src/core/cf_session.c](../src/core/cf_session.c)):** Com a expansão do DOM para 1.536 nós (~4,5 MiB) e novos módulos na `CfBrowserShell`, alocar `CfDomDocument`, `CfBrowserShell` e `CfTabManager` na stack estourava a pilha (detectado pelo ASan e fatal na pilha reduzida do Xbox 360). **Corrigido** alocando `static` no executável principal e via `calloc()` nos utilitários/testes.
3. **Sobreposição de `z-index` em containers ([src/engine/cf_dom.c](../src/engine/cf_dom.c)):** Containers com `z-index > 0` (como `.topbar` sticky `z-index: 20` na página local) eram desenhados *depois* de seus próprios filhos (`z-index: 0`), cobrindo o conteúdo. **Corrigido** herdando o `z-index` mínimo do pai para os descendentes durante `layout_walk`.
4. **Risco de bloqueio em `cf_ws_poll_recv` ([src/engine/cf_ws.c](../src/engine/cf_ws.c)) e race condition em `cf_net.c`:** Adicionado `poll(&pfd, 1, 0)` sobre `CURLINFO_ACTIVESOCKET` para garantir leitura WebSocket 0 ms non-blocking a 60 Hz, e `pthread_mutex_t g_net_shell_lock` protegendo cache, cookies e downloads entre a thread principal (HW 0), o carregador de página (HW 2) e o worker `fetch`/`XHR` (HW 3).
5. **Colisão de códigos do teclado numérico (`MouseKeys`) e filtragem do `<body>` no Modo Leitura:** Códigos `0x61..0x69` colidiam com `'a'..'i'` em `upper_ascii()` — movidos para faixa isolada `0x5900..0x590B` ([src/core/cf_input.h](../src/core/cf_input.h) e [src/platform/xbox360/cf_xsdk_input.c](../src/platform/xbox360/cf_xsdk_input.c)); e `inside_boilerplate()` em [src/engine/cf_reader.c](../src/engine/cf_reader.c) passou a ignorar classes de `<body>` (como `vector-feature-main-menu-pinned-disabled` da Wikipédia) e a coletar texto inline de links `<a>` dentro de `<p>`, elevando a extração da Wikipédia de 0 para **2.300 palavras (~13 min de leitura)**.

---

## 6. Resultados Reais em Sites Públicos, WebSockets e Capturas 1280×720

Executado na VM Debian (`CodeFable-Build`) usando o **mesmo motor C17** compilado para o Xbox 360 ([tools/cf_live_eval.c](../tools/cf_live_eval.c)) via `libcurl` + TLS estrito + `QuickJS-NG` + `Noto Sans` TrueType + `NanoSVG` + `stb_image` + `libwebp` + `cf_render` 1280×720:

### Páginas reais testadas

| URL / Página | HTTP | Bytes | Rede | Nós DOM | Imagens | Render 720p | O que funcionou / Limitação honesta |
|---|---:|---:|---:|---:|---:|---:|---|
| `about:home` | 200 | 2.363 | 0 ms | 31 | 1 (SVG) | 2,91 ms | Layout 3 colunas CSS Grid, logo SVG vetorial, contadores reais de histórico/downloads/favoritos. |
| `file://local_test_page.html` | 200 | 5.414 | 0 ms | 30 | 1 (SVG) | 3,32 ms | `.topbar` sticky com `z-index: 20`, grid 2 colunas, botões, formulário PT-BR, menu 2 colunas aberto sem glitches. |
| `https://example.com/` | 200 | 577 | 213 ms | 6 | 0 | 0,32 ms | TLS estrito OK (badge verde `TLS`), renderizou fielmente o `<p>` principal. |
| `http://info.cern.ch/` | 200 | 646 | 420 ms | 17 | 0 | 0,37 ms | Carregou 100% (nota: `https://info.cern.ch` é corretamente rejeitado com `curl=60` por certificado inválido no servidor do CERN). |
| `https://html.duckduckgo.com/html/` | 200 | 3.108 | 233 ms | 15 | 0 | 0,35 ms | Página de pesquisa HTML sem JS carregada com formulário real pronto para submissão. |
| `https://pt.wikipedia.org/wiki/Xbox_360` | 200 | 441.382 | 405 ms | 1.536 (teto) | 6 decodificadas | 4,61 ms | Texto em português com acentuação completa legível; por atingir o teto de 1.536 nós em páginas muito extensas (> 400 KiB), o final do artigo concatena parágrafos no bloco pai. |
| `https://pt.wikipedia.org/wiki/Xbox_360` (**Modo Leitura**) | 200 | 441.382 | 354 ms | 37 | 0 | 3,21 ms | Extraiu **2.300 palavras (~13 min de leitura)** em coluna de 780 px com tema claro sépia `#faf6ee`. Limitação honesta: como o DOM ainda não armazena nós `#text` intercalados entre filhos `<a>`, palavras dentro de links aparecem agrupadas ao fim de cada parágrafo. |
| `about:history?q=xbox` | 200 | 878 | 0 ms | 13 | 0 | 0,46 ms | Pesquisa por termo `"xbox"` filtrou e deduplicou visitas (`2x`) instantaneamente. |

### Validação de WebSockets com servidores reais (RFC 6455)

| Servidor | Protocolo | Envio | Recebimento | Payload retornado | Resultado |
|---|---|---|---|---|---|
| `ws://127.0.0.1:18765/` (servidor RFC 6455 real em Python) | `WS` | OK | OK | `ECHO_RFC6455:CodeFable360-WS-Real-OK` | **PASS** |
| `wss://ws.postman-echo.com/raw` (servidor público real na internet) | `WSS` (TLS) | OK | OK | `CodeFable360-WS-Real-OK` | **PASS** |

### Capturas de tela reais renderizadas pelo motor (1280×720)

Todas as capturas foram geradas diretamente pelo framebuffer A8R8G8B8 de `cf_render_frame()` e salvas em `docs/screenshots/`:
1. [01_inicio_v04.png](screenshots/01_inicio_v04.png) — Página inicial `about:home` em tema escuro CodeFable (`#0048F7`), CSS Grid 3 colunas e SVG vetorial.
2. [02_laboratorio_menu.png](screenshots/02_laboratorio_menu.png) — Laboratório local com `.topbar` sticky (`z-index: 20`), formulário PT-BR e novo **Menu moderno em 2 colunas** + barra vermelha *Sair com Segurança*.
3. [03_example_com.png](screenshots/03_example_com.png) — `https://example.com/` ao vivo com badge **TLS verde**.
4. [04_wikipedia_xbox360.png](screenshots/04_wikipedia_xbox360.png) — Artigo real `https://pt.wikipedia.org/wiki/Xbox_360` renderizado em PT-BR com Noto Sans TrueType.
5. [05_wikipedia_modo_leitura.png](screenshots/05_wikipedia_modo_leitura.png) — Mesmo artigo da Wikipédia em **Modo Leitura** (tema claro sépia, 2.300 palavras, ~13 min de leitura, botão `Ler` destacado).
6. [06_historico_pesquisa.png](screenshots/06_historico_pesquisa.png) — `about:history?q=xbox` mostrando busca real no histórico com contagem deduplicada (`2x`).
