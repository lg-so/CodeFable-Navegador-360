# Matriz de Verificação — CodeFable Navegador 360 (v0.4)

Legenda de ambientes:
- **Análise de código:** inspeção direta de fontes, diffs e tabelas de exports.
- **Execução no PC (Windows):** `Node.js v24.18.0`, `PowerShell 7`, `Git 2.55.0`.
- **Execução na VM Debian (`CodeFable-Build`):** `GCC 14.2.0` (ASan/UBSan + pthreads + libcurl 8.14.1 TLS/WS) e cross-compiler `powerpc-xsdk-elf-gcc 15.3.0`.
- **Xbox físico:** execução em console Xbox 360 RGH/JTAG real via Aurora.

---

## 1. Preservação de Releases e Compilação Nativa Xbox 360

| ID | Artefato / Versão | Ambiente | Resultado esperado | Resultado observado | Estado |
|---|---|---|---|---|---|
| **R01** | `release/v0.1-ref/` | PC | Preservar v0.1 (`Diag360` e `Navegador360`) intacta. | `b6fa8ffb...` (`Navegador360` v0.1) e `eb512d85...` (`Diag360`) preservados. | **PASS** |
| **R02** | `release/v0.2-ref/` | PC | Preservar v0.2 (`Diag360` e `Navegador360`) intacta. | `ea0decfb...` (`Navegador360` v0.2) e `eb512d85...` (`Diag360`) preservados. | **PASS** |
| **R03** | `release/v0.3-ref/` | PC | Preservar v0.3 (`Diag360` e `Navegador360`) intacta. | `f7180e4b...` (`Navegador360` v0.3) e `eb512d85...` (`Diag360`) preservados. | **PASS** |
| **B01** | `release/CodeFable-Diag-360.zip` | VM Debian | `XEX2`, `0 XBDM`, `FATX_OK=True`. | `479.232 bytes`, `XEX2`, `xbdm=False`, SHA-256 `.zip`: `eb512d85...`. | **PASS** |
| **B04** | `release/CodeFable-Navegador-360.zip` (**v0.4**) | VM Debian (`powerpc-xsdk-elf-gcc 15.3.0`) | `XEX2`, `0 XBDM`, 6/6 arquivos `FATX_OK=True`, 14 símbolos PPC32BE vinculados (`cf_async_net_submit`, `cf_reader_build_html`, `cf_dom_attach_shadow`, `cf_dom_set_inner_html`, `cf_dom_serialize_form_multipart`, `cf_dom_next_focusable`, `cf_idb_put`, `cf_history_search`, `cf_session_restore`, `curl_ws_send`, `stbtt_InitFont`, `nsvgParse`, `xsdk_audio_open`, `XamInputGetKeystrokeEx`). | `default.xex` = `3.665.920 bytes` (~3,50 MiB), `magic=XEX2`, `xbdm=False`, 14/14 símbolos confirmados via `powerpc-xsdk-elf-nm`, 6/6 arquivos `FATX_OK=True`. SHA-256 `default.xex`: `934dab2c...`; SHA-256 `.zip`: `2b2ff7cef4a0069df5a2a11c8d4071fec565c88be8b6ed7fdd0940579aed5a32`. | **PASS** |

---

## 2. Testes Reais C17 (ASan/UBSan + pthreads), Sites Reais, WebSockets Reais e Capturas 720p

| ID | Cenário | Ambiente | Resultado observado | Estado |
|---|---|---|---|---|
| **C01** | `tests/c/test_cf_core.c` (v0.4) | VM Debian (`GCC 14.2 -Werror -fsanitize=address,undefined`) | `PASS: test_cf_core v0.4 (MouseKeys + Tab + History + Session + IndexedDB + Downloads + Security)` — 0 warnings, 0 vazamentos. | **PASS** |
| **C02** | `tests/c/test_cf_engine.c` (v0.4) | VM Debian (`GCC 14.2 -fsanitize=address,undefined -pthread`) | `PASS: test_cf_engine v0.4 (AsyncFetch/XHR + ShadowDOM + IndexedDB + Selectors/Var + Bubbling + Multipart + Tab + ReaderMode + Render 720p avg=3567 us)` — 0 vazamentos, 0 data races. | **PASS** |
| **L01** | `tools/cf_live_eval.c` — Sites reais via HTTP/HTTPS + TLS estrito | VM Debian (`libcurl 8.14.1` + motor C17) | HTTP 200 em `about:home`, `file://local_test_page.html`, `https://example.com/`, `http://info.cern.ch/`, `https://html.duckduckgo.com/html/`, `https://pt.wikipedia.org/wiki/Xbox_360` (normal + Modo Leitura com 2.300 palavras) e `about:history?q=xbox`. | **PASS** |
| **L02** | `tools/cf_live_eval.c` — WebSockets RFC 6455 reais | VM Debian (`curl_ws_send`/`curl_ws_recv` + `poll()`) | Eco real em servidor RFC 6455 local (`ws://127.0.0.1:18765/` → `ECHO_RFC6455:CodeFable360-WS-Real-OK`) e servidor público TLS (`wss://ws.postman-echo.com/raw` → `CodeFable360-WS-Real-OK`). | **PASS** |
| **V01** | Auditoria visual de 6 capturas 1280×720 (`docs/screenshots/01..06_*.png`) | Motor próprio `cf_render_frame()` + inspeção visual | 4 bugs reais detectados e corrigidos (use-after-free URL, `z-index` container, teto DOM Wikipédia e filtro `<body>` no Modo Leitura); todas as 6 capturas revalidadas. | **PASS** |
| **T01–T07** | `tests/run_tests.mjs` + `scripts/verify-clean.ps1` | PC Windows (pasta temporária limpa sem `.work/`) | `7/7 PASS, 0 FAIL`. | **PASS** |

---

## 3. Verificações no Xbox 360 Físico

| ID | Cenário | Ambiente | Estado | Observação |
|---|---|---|---|---|
| **X01–X12** | Boot pelo Aurora, tipografia TrueType PT-BR, MouseKeys (`Alt+Shift+M`), `Tab`/`Shift+Tab`, seleção/copiar/colar (`Ctrl+A/C/X/V`), Histórico (`Ctrl+H`), Downloads (`Ctrl+J`), Restauração de Sessão, Modo Leitura (`Ctrl+Alt+R` / botão `Ler`), `fetch`/`XHR` assíncronos sem travar UI, WSS real e RAM real (`MmQueryStatistics`) | Xbox físico (Aurora) | **PENDENTE** | Pacote v0.4 pronto em `release/CodeFable-Navegador-360.zip`, com v0.1, v0.2 e v0.3 preservadas para comparação. |
| **X13** | Mouse USB físico sem modificação de kernel/firmware ou plugins permanentes | Xbox físico (Aurora) | **BLOQUEADO POR PLATAFORMA** | Nenhum driver USB experimental foi ativado; **MouseKeys** via teclado USB implementado como alternativa 100% compatível. |
