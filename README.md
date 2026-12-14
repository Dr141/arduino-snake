# Snake 16x4 v2.0 — Arduino Uno + LCD Keypad Shield + Painel Arcade no PC

Jogo da Cobrinha completo para o **Arduino Uno** com o **LCD Keypad Shield (16x2)** encaixado diretamente em cima, agora com **efeitos sonoros 8-bit**, **Campanha de 5 Fases com Obstáculos** e **Painel Arcade Ao Vivo no PC**!

## Demonstração

| Painel Arcade Ao Vivo no PC (`make dashboard`) | Rodando no Hardware (Arduino Uno + LCD Shield) |
| :---: | :---: |
| ![Painel Arcade Ao Vivo no PC](assets/arcade-dashboard.png) | <img src="assets/lcd-hardware.jpg" alt="Arduino Uno + LCD Keypad Shield rodando o jogo" width="320" /> |

## Como funciona na tela 16x2?
- O display 16x2 possui 16 colunas por 2 linhas de caracteres (`5x8` pixels cada).
- Usamos **7 caracteres customizados na memória CGRAM** para dividir cada caractere em metade superior e metade inferior, formando um tabuleiro real de **16×4 células** quase quadradas.
- Os obstáculos das fases usam o bloco cheio `0xFF` nativo da ROM do controlador HD44780, diferenciando visualmente paredes, cobra e fruta sem estourar o limite de 8 slots CGRAM!

## Montagem Física
1. Encaixe o **LCD Keypad Shield** em cima do **Arduino Uno** (deixe 1–2 mm de folga ou uma fita isolante sobre a carcaça metálica do conector USB do Uno para não encostar nas soldas do Shield).
2. **(Opcional — Som no Hardware):** Se tiver um **Buzzer** (passivo ou módulo), ligue direto nos pinos expostos no canto direito do próprio LCD Shield:
   - Pino **`+` / Sinal** do Buzzer → pino **`A1`** do Shield
   - Pino **`-` / GND** do Buzzer → pino **`GND`** do Shield
   - *(Mesmo sem buzzer físico, o Painel Ao Vivo no PC toca todos os sons 8-bit pelas caixas de som do seu Linux!)*

## Modos de Jogo e Níveis
No menu inicial, use `LEFT` / `RIGHT` (ou teclas `1`, `2`, `3` no PC) para escolher:
1. **`<LIVRE>`**: Atravessa as bordas da tela livremente, acelerando a cada fruta.
2. **`<PAREDE>`**: Bater nas bordas é fim de jogo!
3. **`<FASES>` (Campanha de 5 Níveis)**: A cada 5 frutas você avança de fase:
   - **Fase 1:** Aquecimento (campo aberto).
   - **Fase 2:** Pilares Duplos (zigue-zague).
   - **Fase 3:** Portão Cruzado (3 pilares alternados).
   - **Fase 4:** Arena Fechada (**bordas sólidas ativadas** + pilares).
   - **Fase 5:** Labirinto Final (bordas sólidas + slalom de 3 pilares em alta velocidade).

Cada um dos 3 modos salva seu próprio **Recorde na EEPROM** (migrando automaticamente recordes da v1).

## Controles
- **No LCD Keypad Shield:**
  - `LEFT` / `RIGHT` (no menu): Troca o modo (`LIVRE` / `PAREDE` / `FASES`).
  - `DOWN` (no menu): Liga / Muta o som do Buzzer (`SNAKEx` indica mudo).
  - `SELECT` (ou `UP`): Inicia a partida.
  - `UP` / `DOWN` / `LEFT` / `RIGHT` (em jogo): Move a cobrinha.
  - `SELECT` (em jogo): Pausa / Continua.
- **No Painel Arcade do PC (`make dashboard`):**
  - `Setas` ou `W`/`A`/`S`/`D`: Move a cobrinha / navega no menu.
  - `1` / `2` / `3`: Escolhe diretamente o modo no menu.
  - `Espaço` ou `Enter`: Inicia / Pausa.
  - `M`: Liga / Muta o som geral (Arduino + PC).
  - `P`: Liga / Muta apenas o áudio sintetizado no PC.
  - `Q`: Fecha o painel.

## Comandos Rápidos
```bash
make build      # Compila o código
make upload     # Compila e grava no Arduino Uno conectado
make dashboard  # Abre o Painel Arcade Ao Vivo colorido (com som 8-bit no PC!)
make check      # Testa rapidamente a comunicação e telemetria USB
make monitor    # Abre o monitor serial bruto (115200 baud)
```
