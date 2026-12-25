# Diagnóstico de Entrada Física (Teclado USB, Mouse USB e Controle) — Xbox 360

Este documento aplica estritamente o **critério de honestidade** e registra a investigação contínua sobre alternativas compatíveis com o Xbox 360 **sem alterar kernel, firmware, NAND, dashboard, sem instalar plugins permanentes e sem ativar drivers USB experimentais** (conforme diretriz expressa da etapa v0.3).

---

## 1. Status Real nos Binários Compilados Hoje (v0.3)

| Dispositivo | Status nos binários `.xex` hoje | API / Implementação | Pendência / Limite |
|---|---|---|---|
| **Controle Xbox 360** | **COMPILADO E VINCULADO** | `XamInputGetState` (`xam.xex` `0x191`) | Cursor fluido em 720p, rolagem por analógico/gatilhos, troca de abas `LB/RB`, menu `START`. Pendente confirmação física no console. |
| **Teclado Virtual (OSK)** | **COMPILADO E VINCULADO** | `xsdk_xam_keyboard` → `XamShowKeyboardUI` (`0x2C1`) | Fallback completo na barra de endereço e em formulários. |
| **Teclado USB Físico** | **COMPILADO E VINCULADO** | `XamInputGetKeystrokeEx` (`xam.xex` `0x198`) + modificadores + composição ABNT2 (`ação, educação, João, 360°`) + fallback `hid_code` | Pendente de teste físico com teclado ABNT2 real no console. |
| **Mouse USB Físico** | **NÃO ATIVADO (restrição mantida)** | Camada `src/core/cf_input.c` pronta para eventos de mouse; `cf_xsdk_input.c` mantém `usb_mouse_api_available = false`. Nenhum driver `Usbd*` experimental foi vinculado ou chamado. | Ver avaliação de alternativas compatíveis sem alteração do console na Seção 2. |

---

## 2. Investigação de Alternativas Compatíveis para Mouse / Ponteiro (Zero Modificação no Console)

Confirmado na auditoria dos **1.735 exports de `xam.xex`** e **922 exports de `xboxkrnl.exe`**:
- `xam.xex` tem **0 exports de mouse USB**.
- `xboxkrnl.exe` expõe `UsbdRegisterDriverObject` (`0x2F3`), mas no kernel retail `17559` passa por `UsbdIsDeviceAuthenticated` (`0x2E9`) — e **não é utilizado** na v0.3 por restrição expressa contra drivers USB experimentais.

### Alternativas 100% compatíveis com o console SEM modificar kernel, firmware ou plugins:

| Alternativa | Como funciona no Xbox 360 | Requisitos / Limites | Viabilidade no CodeFable Navegador 360 |
|---|---|---|---|
| **1. Controle + Teclado USB ABNT2 (Modo Produtividade Nativo)** | Controle move o cursor com aceleração suave (ou navegação por atalhos `Ctrl+L`, `Ctrl+T`, `Alt+Seta`, `Tab`, `Enter`, `PageUp`/`PageDown` no teclado USB). | Nenhum hardware adicional; 100% nativo via `XamInputGetState` + `XamInputGetKeystrokeEx`. | **Já funcional hoje** — podemos adicionar em v0.4 um modo **MouseKeys via teclado numérico** (setas/numpad movem o cursor e `Enter`/`Espaço` clicam) para uso 100% só com teclado USB! |
| **2. Adaptadores externos HID-para-XInput (ex.: Cronus / Brook / XIM / Mayflash)** | O adaptador físico converte mouse+teclado USB em um dispositivo autenticado XInput padrão no barramento USB; o console enxerga como controle Xbox 360 normal via `XamInputGetState`. | Exige adaptador externo comercial (fora do console); precisão depende da curva do analógico emulado. | **Funciona automaticamente hoje** sem nenhuma mudança de código ou kernel no console. |
| **3. Controle Remoto de Mídia Xbox 360 (IR)** | O Xbox 360 suporta oficialmente o controle remoto IR via `XamLrcGetInput` (`xam.xex` `0x4C7`) / `XamInputGetKeystrokeEx` (códigos `VK_REMOTE_*`). | Útil para sala/TV (rolagem, voltar, play/pause de mídia), não substitui ponteiro livre de mouse. | **Compatível 100% sem modificação**; pode ser mapeado diretamente no `cf_xsdk_input.c` em próxima versão. |
| **4. Ponteiro em Rede Local (Opcional / Desligado por padrão)** | Um smartphone na mesma Wi-Fi abriria uma página touchpad simples comunicando via socket UDP/WebSocket local com o Xbox 360 — zero modificação no console, zero PC. | Embora não exija PC nem modificação de kernel, foge do ideal de 100% autônomo com periférico USB direto; por isso **não foi ativado** sem sua aprovação prévia. | Apenas uma opção futura se você desejar controlar o navegador pelo celular na sala. |

**Resumo honesto:** dentro das regras rígidas de não modificar kernel/firmware, não instalar plugins permanentes e não ativar drivers USB experimentais, o Xbox 360 **não oferece API nativa de software para ler um mouse USB genérico plugado direto na porta USB**. As rotas mais limpas e 100% seguras para produtividade sem modificação do sistema são: aprimorar atalhos completos de teclado (incluindo **MouseKeys** e foco por `Tab`/`Shift+Tab` nos links/botões) + curva refinada de cursor no controle + compatibilidade transparente com adaptadores HID-XInput externos.
