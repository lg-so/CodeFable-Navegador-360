# Roteiro Curto de Teste Físico no Xbox 360 (v0.4)

Os pacotes compilados sobre o **XSDK aberto** estão em `release/` (sem `XBDM`, sem XEDK, nomes 100% FATX). Confira os hashes SHA-256 antes de transferir para um pendrive FAT32 (`Usb0:\`) ou HD interno (`Hdd1:\Apps\`).

> **Versões anteriores preservadas intactas para comparação:**
> - **v0.1:** `release/v0.1-ref/CodeFable-Navegador-360.zip` (`b6fa8ffbbb70406828f2181d952981785511872eec217d48edf67d02ae6d5960`)
> - **v0.2:** `release/v0.2-ref/CodeFable-Navegador-360.zip` (`ea0decfb9a75bdd0189b6b1265d6683f39b4fd29f3567f017abb6d4fb89f035a`)
> - **v0.3:** `release/v0.3-ref/CodeFable-Navegador-360.zip` (`f7180e4b4165534ef0f36a39e0ee34211017ccca4074a948076ed4631e406bca`)

---

## Parte 1 — Executável de Diagnóstico (`release/CodeFable-Diag-360.zip`)

- **SHA-256 do ZIP:** `eb512d854592964d27d4329501d5b8a43175a3bab453eff877e2aadba549dcf7`
- **SHA-256 de `CodeFableDiag360/default.xex`:** `048864756c51b8918143ffd9bcf0f6919d578758d72f66704fa537f12877318e`

1. Extraia `CodeFableDiag360/` para `Usb0:\CodeFableDiag360\` ou `Hdd1:\Apps\CodeFableDiag360\`.
2. Abra `default.xex` pelo **Aurora** (com o PC desligado) e valide RAM (`MmQueryStatistics`), controle (`origem=CONTROLE_XINPUT`) e teclado USB ABNT2 (`origem=TECLADO_USB`).
3. Pressione **BACK** ou **ESC** para retornar ao Aurora com segurança.

---

## Parte 2 — CodeFable Navegador 360 v0.4 (`release/CodeFable-Navegador-360.zip`)

- **SHA-256 do ZIP (v0.4):** `995f91ccf5cbcb4909a52c39a1eb1a5780fa3d1d8b20b61aa53da898e1630685`
- **SHA-256 de `CodeFableNavegador360/default.xex` (v0.4):** `a546ae70ffb07c8d0f4a260664faf0e224b368320ae1e755a290e978eaa80c0f`
- **Conteúdo obrigatório na mesma pasta (`CodeFableNavegador360/`):** `default.xex`, `font.ttf`, `font_b.ttf`, `cacert.pem`, `local_test_page.html` e `sample.wav`.

1. **Inicialização e Página Inicial v0.4:** abra `CodeFableNavegador360/default.xex` pelo Aurora. Confirme a página inicial em **CSS Grid 3 colunas**, logo SVG CodeFable (`#0048F7`), tipografia proporcional **Noto Sans** PT-BR e barra superior com botão **`Ler`** (Modo Leitura), **`*`** (Favoritos), **`DL`** (Downloads) e **`Menu`** (2 colunas).
2. **MouseKeys + Navegação por Teclado (`Tab`/`Shift+Tab` + `Ctrl+A/C/X/V`):**
   - Pressione **`Alt+Shift+M`** (ou ative `MouseKeys` no Menu) e mova o cursor usando o teclado numérico (**`1–9`**, clique **`5`/`0`**, scroll **`+`/`-`**) ou **`Alt+Shift+Setas`**.
   - Pressione **`Tab`** e **`Shift+Tab`** na página inicial e no formulário local para navegar entre links, campos e botões com anel de foco azul.
   - Em um campo de texto ou na barra de endereços (`Ctrl+L`), teste **`Ctrl+A`** (selecionar tudo com destaque visual), **`Ctrl+C`**, **`Ctrl+X`** e **`Ctrl+V`**.
3. **Sites Reais + Modo Leitura:**
   - Acesse **`https://example.com`**, **`http://info.cern.ch`** e **`https://pt.wikipedia.org/wiki/Xbox_360`**. Confirme o badge **`TLS`** verde e a URL correta na barra de endereços.
   - Na Wikipédia, clique no botão **`Ler`** (ou pressione **`Ctrl+Alt+R`**) para ativar o **Modo Leitura** (coluna de estudo 780 px, contagem de palavras e tempo estimado; teste também o tema claro sépia no Menu).
4. **Histórico Pesquisável, Downloads e Restauração de Sessão:**
   - Pressione **`Ctrl+H`** (ou acesse `about:history`), busque por `xbox` e confirme o filtro instantâneo.
   - Pressione **`Ctrl+J`** (ou clique em **`DL`**) para abrir `about:downloads`.
   - Abra 2 abas, saia pelo botão vermelho **`Sair com Segurança`** no Menu e reabra o navegador: confirme a restauração das abas (ou clique em **`Restaurar Sessao`** no Menu).
5. **Laboratório Local (`file://local_test_page.html`) e Diagnóstico:**
   - Confirme `.topbar` sticky visível com SVG, DOM/MutationObserver, formulário PT-BR e áudio WAV via XAudio 48 kHz.
   - Abra `Menu → Modo Diagnostico` para conferir RAM física (`MmQueryStatistics`), tempo de quadro (`µs`), contagem de histórico/IndexedDB/downloads, WebSockets e segurança (`CSP`, `Mixed-Content`, `CORS`).
